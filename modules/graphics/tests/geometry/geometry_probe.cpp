// Consume the little-endian GEO1 stream from a single captured camera.
// Measures CPU geometry decisions only, prior to engine occlusion culling.
#include "cluster_tree.h"
#include "page_probe.h"

#include <chrono>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <string>

namespace {
using namespace geometry_probe;
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point t) {
	return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

template <class T>
T read(std::istream &s) {
	T v{};
	s.read(reinterpret_cast<char *>(&v), sizeof(v));
	return v;
}

List read_indices(std::istream &s, size_t count) {
	size_t n = read<Index>(s);
	if (!n || n % 3 || n > 16000000) throw std::runtime_error("Invalid index count");
	List values(n);
	s.read(reinterpret_cast<char *>(values.data()), n * sizeof(Index));
	for (Index i : values) if (i >= count) throw std::runtime_error("Invalid vertex");
	return values;
}

struct Slice {
	Bounds bounds;
	Index count = 0;
};
struct Level {
	float error;
	Index count;
	std::vector<Slice> slices;
};
struct Surface {
	std::string name;
	Bounds bounds;
	float range = 0;
	std::vector<Level> levels;
	Tree tree;
};
struct Stats {
	uint64_t source = 0, leaf = 0, groups = 0, proxies = 0, rejected = 0;
	uint64_t vertex_bytes = 0, lod_bytes = 0, encoded = 0, hierarchy_bytes = 0, flat_bytes = 0;
	double build_ms = 0, flat_ms = 0;
};
size_t compressed(const List &indices, size_t vertices) {
	const size_t capacity = meshopt_encodeIndexBufferBound(indices.size(), vertices);
	std::vector<unsigned char> out(capacity);
	const size_t n = meshopt_encodeIndexBuffer(out.data(), capacity, indices.data(), indices.size());
	if (!n) throw std::runtime_error("Index codec failed");
	return n;
}

struct Packet {
	std::vector<Vertex> vertices;
	List source, cpu, whole;
	struct SliceData {
		Bounds box;
		Index start, count;
	};
	std::vector<SliceData> clusters;
	void append(const View &view, const Vertices &verts, const Surface &s, const List &indices) {
		Frustum eye(view);
		if (!eye.sees(s.bounds) || (s.range > 0 && s.bounds.distance(view.eye) > s.range)) return;
		const Index first = vertices.size();
		vertices.insert(vertices.end(), verts.begin(), verts.end());
		for (Index i : indices) whole.push_back(first + i);
		for (const Group &g : meshlets(verts, indices)) {
			const bool visible = eye.sees(g.bounds);
			clusters.push_back({ g.bounds, Index(source.size()), Index(g.indices.size()) });
			for (Index i : g.indices) {
				source.push_back(first + i);
				if (visible) cpu.push_back(first + i);
			}
		}
	}
	void save(const View &v, const char *path) {
		std::ofstream f(path, std::ios::binary);
		f.exceptions(std::ios::failbit | std::ios::badbit);
		if (vertices.empty() || cpu.empty() || whole.size() != source.size()) throw std::runtime_error("Empty selection");
		const Index counts[] = { Index(vertices.size()), Index(source.size()), Index(cpu.size()), Index(clusters.size()) };
		auto write = [&](const void *data, size_t bytes) { f.write(reinterpret_cast<const char *>(data), bytes); };
		write("RDP1", 4);
		write(counts, sizeof(counts));
		write(&v, sizeof(v));
		for (const Vertex &vert : vertices) write(&vert.p, sizeof(Point));
		for (const auto &c : clusters) {
			write(&c.box.lo, sizeof(Point));
			write(&c.start, 4);
			write(&c.box.hi, sizeof(Point));
			write(&c.count, 4);
		}
		write(whole.data(), whole.size() * 4);
		write(source.data(), source.size() * 4);
		write(cpu.data(), cpu.size() * 4);
	}
};

Surface load_surface(const View &view, residency::Scene *pages, Packet *packet, std::istream &s, std::string name, Stats &stats) {
	Surface result;
	result.name = name.substr(0, name.find('+'));
	result.range = read<float>(s);
	const Index flags = read<Index>(s);
	const Index n = read<Index>(s);
	if (!n || n > 8000000) throw std::runtime_error("Invalid vertex count");
	Vertices vertices(n);
	s.read(reinterpret_cast<char *>(vertices.data()), sizeof(Vertex) * n);
	for (const auto &v : vertices) result.bounds.add(v.p);
	stats.vertex_bytes += n * (24 + 16 * (flags & 1) + 8 * bool(flags & 2) + 8 * bool(flags & 4));
	const List source = read_indices(s, n);
	stats.source += source.size() / 3;
	auto start = Clock::now();
	result.tree.build(vertices, source, flags & 8);
	auto &tree = result.tree;
	if (pages) pages->append(vertices, tree, result.bounds, result.range);
	stats.build_ms += elapsed(start);
	stats.leaf += tree.leaves;
	stats.groups += tree.groups.size();
	stats.rejected += tree.rejected;
	for (const Group &g : tree.groups) {
		stats.hierarchy_bytes += 40 + 4 * g.children.size();
		if (!g.indices.empty()) {
			stats.encoded += compressed(g.indices, n);
			stats.hierarchy_bytes += g.indices.size() * 4;
			stats.proxies += !g.children.empty();
		}
	}
	auto add_level = [&](float error, const List &idx, const auto &groups, size_t count) {
		Level level{ error, Index(idx.size() / 3), {} };
		for (size_t j = 0; j < count; ++j) {
			level.slices.push_back({ groups[j].bounds, Index(groups[j].indices.size() / 3) });
		}
		stats.lod_bytes += idx.size() * 4;
		stats.flat_bytes += level.slices.size() * sizeof(Slice);
		result.levels.push_back(std::move(level));
	};
	start = Clock::now();
	auto base = meshlets(vertices, source);
	add_level(0, source, base, base.size());
	stats.flat_ms += elapsed(start);
	List chosen;
	const float limit = result.bounds.distance(view.eye) * view.units_per_pixel() * view.tolerance;
	const Index levels = read<Index>(s);
	if (levels > 16) throw std::runtime_error("Invalid LOD count");
	for (size_t j = 0; j < levels; ++j) {
		const float error = read<float>(s);
		auto idx = read_indices(s, n);
		if (error <= limit) chosen = idx;
		start = Clock::now();
		auto clusters = meshlets(vertices, idx);
		add_level(error, idx, clusters, clusters.size());
		stats.flat_ms += elapsed(start);
	}
	if (packet) packet->append(view, vertices, result, chosen.empty() ? source : chosen);
	return result;
}

struct Pick {
	uint64_t tested = 0, ranges = 0, tris = 0, surfaces = 0;
};

void descend(const Tree &tree, Index id, const Frustum &eye, float limit, Pick &pick) {
	const auto &g = tree.groups[id];
	++pick.tested;
	if (!eye.sees(g.bounds)) return;
	if (!g.indices.empty() && (g.children.empty() || g.error <= g.bounds.distance(eye.eye) * limit)) {
		pick.tris += g.indices.size() / 3;
		++pick.ranges;
	} else {
		for (Index child : g.children) descend(tree, child, eye, limit, pick);
	}
}

enum Mode { CASCADE, LEAVES, FLAT, HIERARCHY };
Pick select(const std::vector<Surface> &surfaces, const View &view, Mode mode) {
	const Frustum eye(view);
	const float limit = view.units_per_pixel() * view.tolerance;
	Pick result;
	for (const auto &s : surfaces) {
		if (!eye.sees(s.bounds)) continue;
		const float distance = s.bounds.distance(eye.eye);
		if (s.range > 0 && distance > s.range) continue;
		const uint64_t start = result.ranges;
		if (mode == HIERARCHY) {
			for (Index id : s.tree.roots) descend(s.tree, id, eye, limit, result);
		} else {
			size_t level = 0;
			if (mode != LEAVES) {
				while (level + 1 < s.levels.size() && s.levels[level + 1].error <= distance * limit) ++level;
			}
			const Level &l = s.levels[level];
			if (mode == CASCADE) {
				result.tris += l.count;
				++result.ranges;
			} else {
				for (const Slice &slice : l.slices) {
					++result.tested;
					if (eye.sees(slice.bounds)) {
						result.tris += slice.count;
						++result.ranges;
					}
				}
			}
		}
		result.surfaces += result.ranges != start;
	}
	return result;
}

void measure(const std::vector<Surface> &surfaces, const View &view, Mode mode) {
	const char *names[] = { "cascade", "leaf_only", "cascade_clusters", "hierarchy" };
	const Pick cut = select(surfaces, view, mode);
	std::vector<double> times;
	uint64_t checksum = 0;
	for (int i = -10; i < 160; ++i) {
		View moving = view;
		moving.eye = view.eye + view.forward * (i * .06f);
		auto t = Clock::now();
		const Pick p = select(surfaces, moving, mode);
		const double ms = elapsed(t);
		checksum += p.tris;
		if (i >= 0) times.push_back(ms);
	}
	std::sort(times.begin(), times.end());
	std::cout << names[mode] << " surfaces=" << cut.surfaces << " tris=" << cut.tris << " ranges=" << cut.ranges << " tested=" << cut.tested
			  << " median_ms=" << times[79] << " p95_ms=" << times[151] << " p99_ms=" << times[158] << " checksum=" << checksum << '\n';
}
} // namespace

int main(int argc, char **argv) try {
	if (argc != 2 && argc != 3) throw std::runtime_error("Expected a local .geo recording [output.rdp | --pages]");
	const bool paging = argc == 3 && std::string(argv[2]) == "--pages";
	residency::Scene pages;
	std::ifstream input(argv[1], std::ios::binary);
	input.exceptions(std::ios::badbit | std::ios::failbit);
	if (read<Index>(input) != 0x314f4547) throw std::runtime_error("Wrong format");
	static_assert(sizeof(View) == 19 * sizeof(float));
	auto view = read<View>(input);
	if (!(view.px > 0 && view.py > 0 && view.width > 0 && view.height > 0 && view.tolerance > 0)) throw std::runtime_error("Invalid projection");
	std::vector<Surface> surfaces;
	Stats stats;
	Packet packet;
	while (Index len = read<Index>(input)) {
		if (len > 4096) throw std::runtime_error("Invalid surface name length");
		std::string name(len, ' ');
		input.read(name.data(), len);
		surfaces.push_back(load_surface(view, paging ? &pages : nullptr, argc == 3 && !paging ? &packet : nullptr, input, name, stats));
	}
	if (paging) pages.run(view);
	else if (argc == 3) packet.save(view, argv[2]);
	if (surfaces.empty()) throw std::runtime_error("No surfaces");
	std::cout << std::fixed << std::setprecision(4)
			  << "baseline surfaces=" << surfaces.size() << " tris=" << stats.source << " vertex_bytes=" << stats.vertex_bytes << " index_bytes=" << stats.lod_bytes
			  << " cluster_bytes=" << stats.flat_bytes << " cluster_build_ms=" << stats.flat_ms << '\n'
			  << "tree leaves=" << stats.leaf << " nodes=" << stats.groups << " proxies=" << stats.proxies << " rejected=" << stats.rejected
			  << " build_ms=" << stats.build_ms << " index_and_node_bytes=" << stats.hierarchy_bytes << " coded_index_bytes=" << stats.encoded << '\n';
	for (Mode mode : { CASCADE, LEAVES, FLAT, HIERARCHY }) measure(surfaces, view, mode);
	return 0;
} catch (const std::exception &e) {
	std::cerr << e.what() << '\n';
	return 1;
}

