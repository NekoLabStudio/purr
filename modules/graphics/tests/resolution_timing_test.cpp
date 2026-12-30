#include "resolution_timing.h"

#include <cassert>

int main() {
	assert(ResolutionTiming::target(72, 0, 0) == 72);
	assert(ResolutionTiming::target(72, 36, 0) == 36);
	assert(ResolutionTiming::target(90, 30, 0) == 30);
	assert(ResolutionTiming::target(90, 30, 30) == 90);
	assert(ResolutionTiming::target(60, 120, 0) == 60);

	ResolutionTiming times;
	times.sample(900.0);
	times.sample(0.0);
	times.sample(10.0);
	times.sample(10.0);
	assert(times.gpu_ms == 10.0);
	times.sample(3000.0);
	times.sample(10.0);
	times.sample(10.0);
	assert(times.gpu_ms == 10.0);
	times.sample(25.0);
	times.sample(25.0);
	assert(times.gpu_ms > 10.0);
	for (int i = 0; i < 30; ++i) {
		times.sample(54.0);
	}
	assert(times.gpu_ms > 50.0);
	const double budget = 1000.0 / 72;
	assert(!ResolutionTiming::late(13.9, budget));
	assert(ResolutionTiming::late(28, budget));
	assert(!ResolutionTiming::late(150, budget));

	ResolutionTiming stereo;
	stereo.sample(9);
	stereo.sample(41);
	stereo.sample(16);
	assert(!stereo.stereo_pressure(budget));
	stereo.sample(0);
	stereo.sample(16);
	stereo.sample(17);
	assert(!stereo.stereo_pressure(budget));
	stereo.sample(15);
	assert(stereo.stereo_pressure(budget) && stereo.recent_floor == 15);
	stereo.sample(9);
	assert(!stereo.stereo_pressure(budget));

	// Keep the stereo pass under budget as geometry enters view.
	// One busy pixel pass alone must never be enough to downscale.
	stereo.sample(12.7);
	stereo.sample(12.9);
	assert(!stereo.stereo_pressure(budget));
	stereo.sample(12.8);
	assert(stereo.stereo_pressure(budget));
	assert(!stereo.stereo_pressure(1000.0 / 36.0));

	StereoScaleResponse response;
	assert(!response.hold(10, budget, 14));
	response.reduced(14.0, 0.8);
	assert(response.hold(7, budget, 14));
	assert(response.hold(18, budget, 13.9));
	assert(response.hold(65, budget, 13.9));
	assert(!response.hold(73, budget, 13.9));
	response.reduced(14.0, 0.8);
	assert(!response.hold(18, budget, 11.5)); // Removing pixels helped.
	response.reduced(14.0, 0.8);
	assert(!response.hold(7, budget, 20)); // A different workload.
	response.reduced(14.0, 0.8);
	assert(response.hold(18, budget, 14));
	assert(!response.hold(24, budget, 15.6));

	FramePressure pressure;
	// CPU stalls and loading must not permanently soften the image.
	assert(!pressure.sustained(4, 0.78, 0.85));
	assert(!pressure.sustained(0, 0.78, 0.85));
	assert(!pressure.sustained(4, 0.78, 0.85));
	assert(pressure.sustained(3, 0.80, 0.85));
	for (int i = 0; i < 5; ++i) {
		assert(!pressure.sustained(6, 0.57, 0.85));
	}
	assert(!pressure.sustained(5, 1.2, 0.85));
	assert(!pressure.sustained(4, 0.74, 0.80));
	assert(pressure.sustained(4, 0.74, 0.80));
}
