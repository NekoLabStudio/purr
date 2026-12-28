// CPU experiment on captured geometry, independent of the shipping renderer.
// The store owns compressed blocks. Only the fixed slots hold decoded data.
#pragma once

#include "cluster_tree.h"

#include <chrono>
#include <cstring>
#include <iostream>
#include <unordered_map>

namespace geometry_probe {
namespace residency {
constexpr unsigned BLOCK = 64 * 1024;
constexpr unsigned REQUESTS = 8;
using Bytes = std::vector<unsigned char>;
using Corners = std::vector<uint16_t>;

struct Decoded {
	Vertices vertices;
	Corners indices;
	size_t size() const { return sizeof(Vertex) * vertices.size() + sizeof(uint16_t) * indices.size(); }
};

struct Page {
	Bytes vertices, indices;
	Index nv, ni;
	size_t size() const { return vertices.size() + indices.size(); }

	Decoded decode() const {
		if (nv > BLOCK / sizeof(Vertex) || ni > BLOCK / 2 || nv * sizeof(Vertex) + ni * 2 > BLOCK) {
			throw std::runtime_error("Oversize geometry page");
		}
		Decoded d{ Vertices(nv), Corners(ni) };
		if (meshopt_decodeVertexBuffer(d.vertices.data(), nv, sizeof(Vertex), vertices.data(), vertices.size()) ||
				meshopt_decodeIndexSequence(d.indices.data(), ni, 2, indices.data(), indices.size())) {
			throw std::runtime_error("Invalid page payload");
		}
		return d;
	}
};

struct Writer {
	std::vector<Page> pages;
	std::unordered_map<Index, Index> local;
	Decoded data;
	size_t encoded = 0, raw = 0;

	void flush() {
		if (data.indices.empty()) return;
		Index nv = data.vertices.size(), ni = data.indices.size();
		Page p{ Bytes(meshopt_encodeVertexBufferBound(nv, sizeof(Vertex))), Bytes(meshopt_encodeIndexSequenceBound(ni, nv)), nv, ni };
		p.vertices.resize(meshopt_encodeVertexBuffer(p.vertices.data(), p.vertices.size(), data.vertices.data(), nv, sizeof(Vertex)));
		p.indices.resize(meshopt_encodeIndexSequence(p.indices.data(), p.indices.size(), data.indices.data(), ni));
		if (!p.vertices.size() || !p.indices.size()) throw std::runtime_error("Page encoding failed");
		// Preserve exact corner order, seams and all eleven attributes.
		const Decoded check = p.decode();
		if (check.indices != data.indices || std::memcmp(check.vertices.data(), data.vertices.data(), sizeof(Vertex) * nv)) {
			throw std::runtime_error("Lossy page");
		}
		raw += data.size();
		encoded += p.size();
		pages.push_back(std::move(p));
		data.vertices.clear();
		data.indices.clear();
		local.clear();
	}

	bool full() const { return data.size() + 3 * (sizeof(Vertex) + sizeof(uint16_t)) > BLOCK; }

	void append(const Vertices &v, const List &ids) {
		for (size_t i = 0; i < ids.size(); i += 3) {
			if (full()) flush();
			for (size_t j = i; j < i + 3; ++j) {
				auto item = local.emplace(ids[j], data.vertices.size());
				if (item.second) data.vertices.push_back(v[ids[j]]);
				data.indices.push_back(item.first->second);
			}
		}
	}
};

// A shared cut is conservative for both asymmetric eyes. Compare against
// nearest forward depth. A box touching the near plane always refines.
struct Eye {
	Frustum volume;
	Point forward;
	float near_z, limit;
	Eye(View v, float offset, float skew) :
			volume(v), forward(v.forward), near_z(v.near_z),
			limit(v.tolerance * 2.f / std::max(v.width * v.px, v.height * v.py)) {
		volume.eye = v.eye + v.right * offset;
		volume.planes[0].normal = volume.planes[0].normal + v.forward * skew;
		volume.planes[1].normal = volume.planes[1].normal - v.forward * skew;
	}

	bool refine(const Bounds &b, float error) const {
		const Point p{ forward.x >= 0 ? b.lo.x : b.hi.x, forward.y >= 0 ? b.lo.y : b.hi.y, forward.z >= 0 ? b.lo.z : b.hi.z };
		const float z = forward.dot(p - volume.eye);
		return z <= near_z || error > (z - near_z) * limit;
	}
};

struct Slot {
	Decoded data;
	int page = -1, used = -1;
};

struct Cache {
	const std::vector<Page> &pages;
	std::vector<Slot> slots;
	std::vector<int> at;
	List queue;
	int frame = 0;
	size_t reads = 0, evicted = 0, traffic = 0, decoded = 0, peak = 0;
	Cache(const Writer &store, unsigned capacity) : pages(store.pages), slots(capacity), at(pages.size(), -1) {}

	bool lookup(Index first, Index last) {
		bool loaded = true;
		for (Index i = first; i <= last; ++i) {
			if (at[i] >= 0) {
				slots[at[i]].used = frame;
			} else {
				loaded = false;
				if (queue.size() < REQUESTS && std::find(queue.begin(), queue.end(), i) == queue.end()) queue.push_back(i);
			}
		}
		return loaded;
	}

	void begin() {
		++frame;
		size_t bytes = 0;
		// Out-of-order responses from the last frame. Drop a batch at
		// each camera jump, keeping missing pages eligible for retry.
		if (frame % 40 != 1) {
			for (auto it = queue.rbegin(); it != queue.rend(); ++it) {
				const Index id = *it;
				auto victim = std::min_element(slots.begin(), slots.end(), [](const Slot &a, const Slot &b) { return a.used < b.used; });
				if (victim->page >= 0) {
					at[victim->page] = -1;
					++evicted;
				}
				victim->data = pages[id].decode();
				victim->used = frame;
				victim->page = id;
				at[id] = int(victim - slots.begin());
				decoded += victim->data.size();
				bytes += pages[id].size();
				++reads;
			}
		}
		peak = std::max(peak, bytes);
		traffic += bytes;
		queue.clear();
	}
};

struct Node {
	Bounds bounds;
	float error;
	Index tris, first_page, last_page, first_corner, first_leaf, end_leaf;
	bool pinned;
	List children;
};

struct Root {
	Index id;
	Bounds surface;
	float range;
};

struct Camera {
	Eye eyes[2];
	explicit Camera(View v) : eyes{ Eye(v, -.032f, .09f), Eye(v, .032f, -.09f) } {}
	int visible(const Bounds &b) const {
		return int(eyes[0].volume.sees(b)) | (int(eyes[1].volume.sees(b)) << 1);
	}
	bool refine(int mask, const Node &n) const {
		return ((mask & 1) && eyes[0].refine(n.bounds, n.error)) || ((mask & 2) && eyes[1].refine(n.bounds, n.error));
	}
	bool active(const Root &r) const {
		return r.range <= 0 || r.surface.distance(eyes[0].volume.eye) <= r.range || r.surface.distance(eyes[1].volume.eye) <= r.range;
	}
};

struct Scene {
	Writer fixed, detail;
	std::vector<Node> nodes;
	std::vector<Root> roots;
	Index leaves = 0;
	size_t pinned_tris = 0;

	Index add(const Vertices &v, const Tree &tree, Index id, bool pinned) {
		const Group &g = tree.groups[id];
		const Index index = nodes.size();
		nodes.emplace_back();
		Node n{ g.bounds, g.error, Index(g.indices.size() / 3), 0, 0, 0, leaves, 0, pinned, {} };
		if (n.tris) {
			Writer &w = pinned ? fixed : detail;
			if (w.full()) w.flush();
			n.first_page = w.pages.size();
			n.first_corner = w.data.indices.size();
			w.append(v, g.indices);
			n.last_page = w.pages.size();
			if (pinned) pinned_tris += n.tris;
		}
		// Even if simplification failed at the root, there must be
		// a complete independently drawable cover below it.
		for (Index child : g.children) n.children.push_back(add(v, tree, child, pinned && !n.tris));
		if (g.children.empty()) ++leaves;
		n.end_leaf = leaves;
		nodes[index] = std::move(n);
		return index;
	}

	void append(const Vertices &v, const Tree &tree, const Bounds &b, float range) {
		// A source vertex ID is local to the surface.
		fixed.local.clear();
		detail.local.clear();
		for (Index id : tree.roots) roots.push_back({ add(v, tree, id, true), b, range });
	}

	bool select(Index id, const Camera &cam, Cache &cache, List &cut, size_t &fallback) const {
		const Node &n = nodes[id];
		const int mask = cam.visible(n.bounds);
		if (!mask) return true;
		const bool finer = !n.tris || (!n.children.empty() && cam.refine(mask, n));
		if (finer) {
			const size_t mark = cut.size();
			bool covered = true;
			for (Index child : n.children) {
				// Request all visible siblings even after the first miss.
				if (!select(child, cam, cache, cut, fallback)) covered = false;
			}
			if (covered) return true;
			cut.resize(mark);
		}
		if (!n.tris || (!n.pinned && !cache.lookup(n.first_page, n.last_page))) return false;
		if (finer) ++fallback;
		cut.push_back(id);
		return true;
	}

	// This oracle bypasses hierarchy culling. Check both eyes at every
	// leaf, also rejecting duplicate coverage and references to evictions.
	void verify(const Camera &cam, const Cache &cache, const List &cut, const std::vector<Decoded> &cover, size_t &single) const {
		Bytes marked(leaves);
		for (Index id : cut) {
			const Node &n = nodes[id];
			Index remaining = n.tris * 3;
			for (Index page = n.first_page; page <= n.last_page; ++page) {
				if (!n.pinned && cache.at[page] < 0) throw std::runtime_error("Stale page");
				const Decoded &d = n.pinned ? cover[page] : cache.slots[cache.at[page]].data;
				const Index offset = page == n.first_page ? n.first_corner : 0;
				if (!remaining || offset >= d.indices.size()) throw std::runtime_error("Invalid draw offset");
				remaining -= std::min(remaining, Index(d.indices.size() - offset));
			}
			if (remaining) throw std::runtime_error("Incomplete draw");
			for (Index i = n.first_leaf; i < n.end_leaf; ++i) {
				if (marked[i]++) throw std::runtime_error("Overlapping draws");
			}
		}
		for (const Root &r : roots) {
			if (!cam.active(r)) continue;
			for (Index i = r.id; i < nodes.size() && nodes[i].first_leaf < nodes[r.id].end_leaf; ++i) {
				const Node &n = nodes[i];
				if (!n.children.empty()) continue;
				const int mask = cam.visible(n.bounds);
				single += (mask == 1 || mask == 2);
				if (mask && !marked[n.first_leaf]) throw std::runtime_error("Uncovered visible leaf");
			}
		}
	}

	void run(View v) {
		fixed.flush();
		detail.flush();
		std::vector<Decoded> cover;
		for (const auto &page : fixed.pages) cover.push_back(page.decode());
		for (unsigned capacity : { 64u, 256u, 512u }) sweep(v, cover, capacity);
	}

	void sweep(View v, const std::vector<Decoded> &cover, unsigned capacity) const {
		Cache cache(detail, capacity);
		size_t single = 0, fallbacks = 0, tris = 0, ranges = 0;
		std::vector<double> timings;
		List cut;
		cut.reserve(leaves);
		for (int frame = 0; frame < 160; ++frame) {
			View step = v;
			step.eye = v.eye + v.forward * (.08f * frame) + v.right * (frame >= 80 ? 61.f : 0.f);
			if (frame / 40 % 2) {
				step.right = v.right * -1;
				step.forward = v.forward * -1;
			}
			if (frame >= 120) {
				step.width *= .7f;
				step.height *= .7f;
			}
			const Camera cam(step);
			auto started = std::chrono::steady_clock::now();
			cache.begin();
			cut.clear();
			for (const Root &r : roots) {
				if (cam.active(r) && !select(r.id, cam, cache, cut, fallbacks)) throw std::runtime_error("No fallback");
			}
			timings.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
			for (Index id : cut) tris += nodes[id].tris;
			ranges += cut.size();
			verify(cam, cache, cut, cover, single);
		}
		std::sort(timings.begin(), timings.end());
		std::cout << "pages total=" << fixed.pages.size() + detail.pages.size() << " pinned=" << fixed.pages.size()
				  << " pinned_tris=" << pinned_tris << " pinned_bytes=" << fixed.raw << " detail_bytes=" << detail.raw
				  << " pinned_encoded=" << fixed.encoded << " detail_encoded=" << detail.encoded
				  << " single_eye=" << single << " fallback=" << fallbacks << " ranges=" << ranges << " triangles=" << tris << '\n'
				  << "stream slots=" << capacity << " loaded=" << cache.reads << " evicted=" << cache.evicted << " bytes=" << cache.traffic
				  << " peak_bytes=" << cache.peak << " decoded=" << cache.decoded
				  << " median_ms=" << timings[79] << " p95_ms=" << timings[151] << " p99_ms=" << timings[158] << '\n';
	}
};
} // namespace residency
} // namespace geometry_probe

