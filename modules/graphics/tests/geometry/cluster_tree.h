// Standalone experiment. Each group may only replace all of its children.
// Vertices always reference the source surface. No interpolation of packed UVs.
#pragma once

#include "meshoptimizer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace geometry_probe {
using Index = unsigned int;
using List = std::vector<Index>;
struct Point {
	float x, y, z;
	Point operator+(Point p) const { return { x + p.x, y + p.y, z + p.z }; }
	Point operator-(Point p) const { return { x - p.x, y - p.y, z - p.z }; }
	Point operator*(float f) const { return { x * f, y * f, z * f }; }
	float dot(Point p) const { return x * p.x + y * p.y + z * p.z; }
};

struct Vertex {
	Point p;
	float attributes[11]; // Normal, linear colour, UV, UV2.
};
static_assert(sizeof(Vertex) == 56);
using Vertices = std::vector<Vertex>;

struct Bounds {
	Point lo{ INFINITY, INFINITY, INFINITY };
	Point hi{ -INFINITY, -INFINITY, -INFINITY };
	void add(Point p) {
		lo = { std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z) };
		hi = { std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z) };
	}
	float distance(Point p) const {
		Point d = { std::max({ lo.x - p.x, 0.f, p.x - hi.x }), std::max({ lo.y - p.y, 0.f, p.y - hi.y }), std::max({ lo.z - p.z, 0.f, p.z - hi.z }) };
		return std::sqrt(d.dot(d));
	}
};

struct View {
	Point eye, right, up, forward;
	float px, py, near_z, far_z, width, height, tolerance;
	float units_per_pixel() const { return 2.f / (px * width); }
};

struct Frustum {
	Point eye;
	struct Plane {
		Point normal;
		float d;
	};
	Plane planes[6];
	explicit Frustum(const View &v) : eye(v.eye) {
		planes[0] = { v.forward + v.right * v.px, 0 };
		planes[1] = { v.forward - v.right * v.px, 0 };
		planes[2] = { v.forward + v.up * v.py, 0 };
		planes[3] = { v.forward - v.up * v.py, 0 };
		planes[4] = { v.forward, v.near_z };
		planes[5] = { v.forward * -1, -v.far_z };
	}
	bool sees(const Bounds &b) const {
		const Point lo = b.lo - eye, hi = b.hi - eye;
		for (const Plane &p : planes) {
			const Point n = p.normal;
			if (n.dot({ n.x >= 0 ? hi.x : lo.x, n.y >= 0 ? hi.y : lo.y, n.z >= 0 ? hi.z : lo.z }) < p.d - 0.001f) {
				return false;
			}
		}
		return true;
	}
};

struct Group {
	Bounds bounds;
	float error = 0;
	List indices;
	List children;
};

inline std::vector<Group> meshlets(const Vertices &verts, const List &indices) {
	constexpr size_t MAX_V = 64, MAX_T = 96;
	std::vector<meshopt_Meshlet> chunks(meshopt_buildMeshletsBound(indices.size(), MAX_V, MAX_T));
	List local(indices.size());
	std::vector<unsigned char> corners(indices.size());
	const size_t count = meshopt_buildMeshlets(chunks.data(), local.data(), corners.data(), indices.data(), indices.size(),
			&verts[0].p.x, verts.size(), sizeof(Vertex), MAX_V, MAX_T, 0.f);
	std::vector<Group> result(count);
	size_t total = 0;
	for (size_t i = 0; i < count; ++i) {
		const auto &m = chunks[i];
		Group &out = result[i];
		out.indices.reserve(3 * m.triangle_count);
		for (Index j = 0; j < 3 * m.triangle_count; ++j) {
			const Index id = local[m.vertex_offset + corners[m.triangle_offset + j]];
			out.indices.push_back(id);
			out.bounds.add(verts[id].p);
		}
		total += out.indices.size();
	}
	if (total != indices.size()) throw std::runtime_error("Lost source triangles");
	return result;
}

// Verify oriented boundary conservation, including multiplicities on
// non-manifold edges. Compare source IDs, stronger than coincident positions.
inline std::vector<int64_t> outline(const List &indices) {
	std::vector<int64_t> edges;
	for (size_t i = 0; i < indices.size(); i += 3) {
		for (size_t j = 0; j < 3; ++j) {
			const Index a = indices[i + j], b = indices[i + (j + 1) % 3];
			if (a != b) edges.push_back(a < b ? (int64_t(a) << 32) + b : -((int64_t(b) << 32) + a));
		}
	}
	std::sort(edges.begin(), edges.end(), [](int64_t a, int64_t b) { return std::abs(a) < std::abs(b); });
	size_t n = 0;
	for (int64_t e : edges) {
		if (n && edges[n - 1] == -e) --n;
		else edges[n++] = e;
	}
	edges.resize(n);
	return edges;
}

struct Tree {
	std::vector<Group> groups;
	List roots;
	size_t rejected = 0;
	size_t leaves = 0;

	void build(const Vertices &verts, const List &indices, bool coded) {
		groups = meshlets(verts, indices);
		leaves = groups.size();
		for (Index i = 0; i < leaves; ++i) roots.push_back(i);
		if (leaves < 2) return;
		List weld(verts.size());
		meshopt_generatePositionRemap(weld.data(), &verts.front().p.x, verts.size(), sizeof(Vertex));
		std::vector<unsigned char> lock(verts.size());
		// Split normals, seams and coincident vertices can carry different
		// category codes. Do not collapse or weld them.
		for (Index i = 0; i < verts.size(); ++i) {
			if (weld[i] != i) lock[i] = lock[weld[i]] = meshopt_SimplifyVertex_Lock;
		}
		if (coded) {
			for (size_t i = 0; i < indices.size(); i += 3) {
				for (size_t j = 0; j < 3; ++j) {
					const Index a = indices[i + j], b = indices[i + (j + 1) % 3];
					for (int k : { 9, 10 }) {
						if (verts[a].attributes[k] != verts[b].attributes[k]) lock[a] = lock[b] = meshopt_SimplifyVertex_Lock;
					}
				}
			}
		}
		// Temporary representatives for the next partition. A failed
		// simplification creates only a culling node, never a second draw.
		std::vector<List> frontier;
		for (const auto &g : groups) frontier.push_back(g.indices);
		for (int level = 0; roots.size() > 1 && level < 8; ++level) {
			List flat, sizes, assignment(frontier.size());
			for (const List &part : frontier) {
				sizes.push_back(part.size());
				flat.insert(flat.end(), part.begin(), part.end());
			}
			size_t n = meshopt_partitionClusters(assignment.data(), flat.data(), flat.size(), sizes.data(), sizes.size(),
					&verts.front().p.x, verts.size(), sizeof(Vertex), 4);
			if (n >= frontier.size()) break;
			std::vector<List> next(n);
			List parents;
			for (size_t i = 0; i < n; ++i) {
				parents.push_back(groups.size());
				groups.emplace_back();
			}
			for (size_t i = 0; i < roots.size(); ++i) {
				auto &part = next[assignment[i]];
				part.insert(part.end(), frontier[i].begin(), frontier[i].end());
				Group &p = groups[parents[assignment[i]]];
				const Group &child = groups[roots[i]];
				p.children.push_back(roots[i]);
				p.bounds.add(child.bounds.lo);
				p.bounds.add(child.bounds.hi);
				p.error = std::max(p.error, child.error);
			}
			for (size_t i = 0; i < n; ++i) {
				Group &p = groups[parents[i]];
				List &source = next[i];
				// Keep the maximum hardware draw range bounded. Large roots
				// without a useful proxy continue to their children.
				if (p.children.size() < 2 || source.size() > 3 * 4096) continue;
				List reduced(source.size());
				const float weights[] = { .1f, .1f, .1f, .2f, .2f, .2f, .2f, .01f, .01f, .01f, .01f };
				float error = 0;
				const unsigned int opts = meshopt_SimplifySparse | meshopt_SimplifyErrorAbsolute | meshopt_SimplifyLockBorder | meshopt_SimplifyErrorClamped;
				size_t size = meshopt_simplifyWithAttributes(reduced.data(), source.data(), source.size(),
						&verts.front().p.x, verts.size(), sizeof(Vertex), verts.front().attributes, sizeof(Vertex),
						weights, coded ? 9 : 11, lock.data(), (source.size() / 6) * 3, .30f, opts, &error);
				if (!size || size * 10 >= source.size() * 9) continue;
				reduced.resize(size);
				if (outline(source) != outline(reduced)) {
					++rejected;
					continue;
				}
				p.error += error;
				p.indices = reduced;
				source = std::move(reduced);
			}
			roots.swap(parents);
			frontier.swap(next);
		}
	}
};
} // namespace geometry_probe

