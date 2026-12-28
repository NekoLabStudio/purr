#include "sparse_coverage.h"

#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>

namespace {
using namespace visibility_probe;
using Clock = std::chrono::steady_clock;
using Buffer = std::vector<uint8_t>;
struct Corner { Vec p; float u, v; };
static_assert(sizeof(Corner) == 20);
struct Mask {
	int w,h;
	Buffer alpha;
	bool opaque(float u, float v) const {
		return alpha[std::clamp(int(v*h),0,h-1)*w+std::clamp(int(u*w),0,w-1)] >= 128;
	}
};
int word(std::istream &f) {
	int n;
	f.read(reinterpret_cast<char *>(&n),4);
	if (n < 0 || n > 1000000) throw std::runtime_error("Invalid size");
	return n;
}

constexpr int N = 192;
constexpr int BLOCK = 12;
struct Sweep {
	Vec start, u, v, step;
	int count;
	Vec ray(int x, int y) const { return start + u*(x+.5f) + v*(y+.5f); }
};

Buffer reference(const std::vector<Corner> &mesh, const Mask &mask, const Sweep &s) {
	// Orthographically rasterise the original, double-sided textured cards.
	// In a binary visibility query the closest opaque fragment always wins.
	Buffer clear(N*N, 1);
	const Vec x = s.u*(1.f/s.u.dot(s.u)), y = s.v*(1.f/s.v.dot(s.v));
	for (size_t i = 0; i < mesh.size(); i+=3) {
		auto a = mesh[i], b = mesh[i+1], c = mesh[i+2];
		auto project = [&](Corner p) -> Vec {
			Vec d = p.p - s.start;
			return { x.dot(d), y.dot(d), 0 };
		};
		Vec p = project(a), q = project(b), r = project(c);
		Vec pq = q-p, pr = r-p;
		float det = pq.cross(pr).z;
		if (std::abs(det) < 1e-6f) continue;
		int minx = std::max(0,int(std::min({p.x,q.x,r.x}))), maxx = std::min(N-1,int(std::max({p.x,q.x,r.x})));
		int miny = std::max(0,int(std::min({p.y,q.y,r.y}))), maxy = std::min(N-1,int(std::max({p.y,q.y,r.y})));
		for (int j=miny; j<=maxy; ++j) for (int k=minx; k<=maxx; ++k) {
			Vec t{ k+.5f-p.x,j+.5f-p.y,0 };
			float ub = t.cross(pr).z/det, uc = pq.cross(t).z/det, ua = 1-ub-uc;
			if (ua>=0 && ub>=0 && uc>=0 && mask.opaque(a.u*ua+b.u*ub+c.u*uc, a.v*ua+b.v*ub+c.v*uc)) clear[j*N+k]=0;
		}
	}
	return clear;
}

struct Result {
	uint64_t bytes = 0, dense = 0, steps = 0, visited = 0, checksum = 0;
	double build = 0, plain = 0, skip = 0, blocked = 0, estimate = 0, mae = 0;
	int bins = 0, models = 0;
};
double elapsed(Clock::time_point t) {
	return std::chrono::duration<double,std::milli>(Clock::now()-t).count();
}

void test(Result &out, const std::vector<Corner> &mesh, const Mask &mask, float spacing, float coverage) {
	SparseCoverage field;
	std::vector<Vec> p;
	for (auto &v : mesh) p.push_back(v.p);
	auto t = Clock::now();
	if (!field.build(p.data(),p.size(),spacing,coverage)) throw std::runtime_error("Failed to build field");
	out.build += elapsed(t);
	out.bytes += field.bytes();
	out.dense += field.directory.size()*64;
	out.models++;
	Vec dims{float(field.nx*4),float(field.ny*4),float(field.nz*4)};
	Vec centre = field.origin+dims*(spacing*.5f);
	// Match the physical extent across resolutions.
	const float diameter = 24.f;
	for (Vec d : { Vec{0,-1,0},Vec{.6f,-1,.2f},Vec{-.8f,-.38f,1} }) {
		Vec du = d.cross({1,0,0}).unit()*(diameter/N);
		Vec dv = d.cross(du).unit()*(diameter/N);
		Sweep s{centre-(du+dv)*(N*.5f)-d.unit()*(diameter*.5f),du,dv,d,int(std::ceil(diameter/(d.length()*spacing)))};
		auto exact = reference(mesh,mask,s);
		std::vector<unsigned> values(N*N);
		for (int rep=0; rep<6; ++rep) {
			const bool skip = (rep%2)==1;
			unsigned visited = 0;
			uint64_t sum = 0;
			t = Clock::now();
			for (int j=0; j<N; ++j) for (int k=0; k<N; ++k) {
				Vec from = (s.ray(k,j)-field.origin)*(1.f/spacing);
				unsigned tau = field.depth(from,s.step,s.count,visited,skip);
				if (skip && values[j*N+k]!=tau) throw std::runtime_error("Skipped occupied cell");
				values[j*N+k] = tau;
				sum += tau;
			}
			double ms = elapsed(t);
			if (rep>=2) (skip ? out.skip : out.plain) += ms*.5;
			if (rep==0) out.steps += visited;
			if (rep==1) out.visited += visited;
			out.checksum += sum;
		}
		for (int by=0; by<N; by+=BLOCK) for (int bx=0; bx<N; bx+=BLOCK) {
			float exact_loss = 0, predicted_loss = 0;
			for (int j=by; j<by+BLOCK; ++j) for (int k=bx; k<bx+BLOCK; ++k) {
				const int a=j*N+k;
				exact_loss += 1-exact[a];
				predicted_loss += 1.f-std::exp(-float(values[a])*d.length()/64.f);
			}
			if (exact_loss==0 && predicted_loss==0) continue;
			out.blocked += exact_loss/(BLOCK*BLOCK);
			out.estimate += predicted_loss/(BLOCK*BLOCK);
			out.mae += std::abs(exact_loss-predicted_loss)/(BLOCK*BLOCK);
			out.bins++;
		}
	}
}
} // namespace

int main(int argc,char **argv) try {
	if (argc != 2) throw std::runtime_error("Expected LEF1 canopy data");
	std::ifstream file(argv[1],std::ios::binary);
	file.exceptions(std::ios::badbit|std::ios::failbit);
	char header[4];
	file.read(header,4);
	if (std::string(header,4)!="LEF1") throw std::runtime_error("Invalid header");
	Mask mask{word(file),word(file),{}};
	if (mask.w<1 || mask.h<1 || mask.w>8192 || mask.h>8192) throw std::runtime_error("Invalid mask");
	mask.alpha.resize(mask.w*mask.h);
	file.read(reinterpret_cast<char*>(mask.alpha.data()),mask.alpha.size());
	float coverage = float(std::count_if(mask.alpha.begin(),mask.alpha.end(),[](uint8_t a){return a>=128;}))/mask.alpha.size();
	Result results[3];
	while (int len=word(file)) {
		std::vector<Corner> mesh(word(file));
		if (mesh.empty() || mesh.size()%3) throw std::runtime_error("Invalid cards");
		file.ignore(len);
		file.read(reinterpret_cast<char*>(mesh.data()),mesh.size()*sizeof(Corner));
		for (int i=0; i<3; ++i) test(results[i],mesh,mask,.125f*(1<<i),coverage);
	}
	for (int i=0; i<3; ++i) {
		const auto &r=results[i];
		if (!r.bins || !r.checksum) throw std::runtime_error("No coverage");
		std::cout << "spacing=" << .125f*(1<<i) << " models=" << r.models << " sparse=" << r.bytes << " dense=" << r.dense
				  << " build_ms=" << r.build << " visited=" << double(r.visited)/r.steps << " linear_ms=" << r.plain << " skip_ms=" << r.skip
				  << " bins=" << r.bins << " exact=" << r.blocked/r.bins << " estimate=" << r.estimate/r.bins << " mae=" << r.mae/r.bins << '\n';
	}
	return 0;
} catch (const std::exception &e) {
	std::cerr << e.what() << '\n';
	return 1;
}

