// Object-space sparse coverage for *secondary* visibility. Open leaf cards
// have no meaningful sign. An empty brick stores a conservative lower bound
// on distance to the next occupied brick in the infinity norm.
#pragma once
#include "../../coverage_samples.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace visibility_probe {
struct Vec {
	float x, y, z;
	Vec operator+(Vec b) const { return { x+b.x, y+b.y, z+b.z }; }
	Vec operator-(Vec b) const { return { x-b.x, y-b.y, z-b.z }; }
	Vec operator*(float f) const { return { x*f, y*f, z*f }; }
	float dot(Vec b) const { return x*b.x + y*b.y + z*b.z; }
	Vec cross(Vec b) const { return { y*b.z-z*b.y, z*b.x-x*b.z, x*b.y-y*b.x }; }
	float length() const { return std::sqrt(dot(*this)); }
	Vec unit() const { return *this * (1.f / length()); }
};

struct SparseCoverage {
	Vec origin{};
	int nx = 0, ny = 0, nz = 0;
	float spacing = 0;
	std::vector<int16_t> directory;
	std::vector<std::array<uint8_t, 64>> bricks;
	int index(int x, int y, int z) const { return x + nx*(z+nz*y); }
	bool inside(int x, int y, int z) const { return unsigned(x)<unsigned(nx) && unsigned(y)<unsigned(ny) && unsigned(z)<unsigned(nz); }
	size_t bytes() const { return directory.size()*2 + bricks.size()*64; }

	// Build once per specimen, using triangle area rather than vertex count.
	bool build(const Vec *points, int count, float size, float covered) {
		if (!points || count < 3 || count % 3 || !(size > 0) || !(covered > 0 && covered <= 1)) return false;
		Vec lo = points[0], hi = points[0];
		for (int i = 0; i < count; ++i) {
			Vec p = points[i];
			if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return false;
			lo = { std::min(lo.x,p.x), std::min(lo.y,p.y), std::min(lo.z,p.z) };
			hi = { std::max(hi.x,p.x), std::max(hi.y,p.y), std::max(hi.z,p.z) };
		}
		Vec extent = (hi-lo)*(1.f/size);
		if (!(extent.x <= 160 && extent.y <= 160 && extent.z <= 160)) return false;
		spacing = size;
		origin = lo - Vec{size, size, size};
		nx = int(extent.x + 2)/4+1;
		ny = int(extent.y + 2)/4+1;
		nz = int(extent.z + 2)/4+1;
		if (nx*ny*nz > INT16_MAX) return false;
		directory.assign(nx*ny*nz, INT16_MIN);
		bricks.clear();
		// Integrate the projected area of cards with isotropic incidence.
		// Area density times one cell length gives optical depth.
		std::vector<float> density(nx*ny*nz*64, 0.f);
		for (int i = 0; i < count; i += 3) {
			const Vec a = (points[i]-origin)*(1.f/size);
			const Vec ab = (points[i+1]-points[i])*(1.f/size);
			const Vec ac = (points[i+2]-points[i])*(1.f/size);
			distribute_card_area(a, ab, ac, covered, [&](Vec p, float tau) {
				int ix = int(p.x), iy = int(p.y), iz = int(p.z);
				density[index(ix/4,iy/4,iz/4)*64 + (ix%4) + 4*(iz%4) + 16*(iy%4)] += tau;
			});
		}
		std::vector<int> front;
		for (int i = 0; i < int(directory.size()); ++i) {
			std::array<uint8_t,64> brick{};
			bool any = false;
			for (int j = 0; j < 64; ++j) {
				brick[j] = uint8_t(std::min(255.f, std::round(density[i*64+j]*64.f)));
				any |= brick[j] != 0;
			}
			if (any) {
				directory[i] = int16_t(bricks.size());
				bricks.push_back(brick);
				front.push_back(i);
			}
		}
		// Multi-source wavefront on the brick grid. Each diagonal step is
		// one brick. No skip may cross a sampled cell, even at grazing angles.
		for (size_t j = 0; j < front.size(); ++j) {
			int k = front[j], x = k%nx, y = k/(nx*nz), z = (k/nx)%nz;
			for (int a = x-1; a <= x+1; ++a) for (int b = y-1; b <= y+1; ++b) for (int c = z-1; c <= z+1; ++c) {
				if (!inside(a,b,c)) continue;
				int next = index(a,b,c);
				if (directory[next] == INT16_MIN) {
					directory[next] = directory[k] < 0 ? directory[k]-1 : -1;
					front.push_back(next);
				}
			}
		}
		return !bricks.empty();
	}

	// The direct lookup and the skip traversal use the very same ray lattice.
	unsigned depth(Vec from, Vec step, int count, unsigned &visited, bool jump) const {
		unsigned sum = 0;
		for (int i = 0; i < count;) {
			Vec p = from + step*float(i);
			if (p.x<0 || p.y<0 || p.z<0 || p.x>=nx*4 || p.y>=ny*4 || p.z>=nz*4) { ++i; continue; }
			++visited;
			const int x = int(p.x), y = int(p.y), z = int(p.z);
			const int id = directory[index(x/4,y/4,z/4)];
			if (id >= 0) {
				sum += bricks[id][(x%4)+4*(z%4)+16*(y%4)];
			} else if (jump) {
				i += (-id-1)*4;
			}
			++i;
		}
		return sum;
	}
};
} // namespace visibility_probe

