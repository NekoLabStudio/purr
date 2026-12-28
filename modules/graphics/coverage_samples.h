#pragma once

#include <algorithm>
#include <cmath>

// Split a triangle into n^2 equal areas. Distribute those areas instead
// of counting vertices, so a folded card and a flat card of equal area
// have the same extinction. Input positions are in units of a voxel.
template <typename V, typename Emit>
inline void distribute_card_area(const V &a, const V &ab, const V &ac, float coverage, Emit emit) {
	const float area = 0.5f * ab.cross(ac).length();
	const float length = std::max({ ab.length(), ac.length(), (ac - ab).length() });
	const int n = std::max(1, int(std::ceil(length * 1.5f)));
	const float tau = area * 0.5f * coverage / float(n * n);
	for (int y = 0; y < n; ++y) {
		for (int x = 0; x < n - y; ++x) {
			for (int side = 1; side <= (x + y + 1 < n ? 2 : 1); ++side) {
				const float offset = side / 3.f;
				emit(a + ab * ((x + offset) / n) + ac * ((y + offset) / n), tau);
			}
		}
	}
}

