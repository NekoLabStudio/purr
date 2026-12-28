#pragma once

#include <algorithm>

// A single upload or shader compilation can span many refreshes. Make a
// sustained load count on its second sample without letting one hitch
// change the scale for the next few seconds.
struct ResolutionTiming {
	double previous = 0.0;
	double older = 0.0;
	double gpu_ms = 0.0;
	double recent_floor = 0.0;
	int consecutive_samples = 0;

	// Respect an explicit game cadence in either view. A 90 Hz headset
	// drawing every third refresh has 33 ms, not 11. Ignore a temporary
	// cap imposed by the engine while it tries to recover full rate.
	static float target(float p_rate, int p_max_fps, int p_engine_cap) {
		return p_max_fps > 0 && p_max_fps != p_engine_cap ? std::min(p_rate, float(p_max_fps)) : p_rate;
	}

	void sample(double p_ms) {
		recent_floor = 0.0;
		if (p_ms <= 0.0) {
			consecutive_samples = 0;
			return; // No timestamp yet.
		}
		consecutive_samples = std::min(consecutive_samples + 1, 3);
		if (older > 0.0) {
			recent_floor = std::min(p_ms, std::min(previous, older));
			const double median = std::clamp(p_ms, std::min(previous, older), std::max(previous, older));
			gpu_ms = gpu_ms == 0.0 ? median : gpu_ms + 0.15 * (median - gpu_ms);
		}
		older = previous;
		previous = p_ms;
	}

	// A headset has no spare refresh for a delayed stereo pass. Use
	// the cheapest of three consecutive samples, so a lone long frame
	// or two adjacent uploads cannot make a scene look GPU-bound.
	bool stereo_pressure(double p_budget_ms) const {
		// A street can get busier while both the timestamps and a new
		// render size are in flight. Reserve another 1.4 ms at 72 Hz.
		return consecutive_samples == 3 && recent_floor > p_budget_ms * 0.90;
	}

	// A streaming stall says little about work outside the measured view.
	// Sustained GPU overload still reduces scale through gpu_ms above.
	static bool late(double p_frame_ms, double p_budget_ms) {
		return p_frame_ms > p_budget_ms * 1.5 && p_frame_ms <= p_budget_ms * 3.0;
	}
};

// Geometry, shadows and shared GPU load can dominate a stereo frame.
// If removing pixels did little, measure a full second at this size
// before trying again. Allow a large new workload through immediately.
struct StereoScaleResponse {
	double before_ms = 0.0;
	double expected_gain = 0.0;
	double retry_ms = 0.0;

	void reduced(double p_ms, double p_ratio) {
		before_ms = p_ms;
		expected_gain = (1.0 - p_ratio * p_ratio) * 0.25;
		retry_ms = 0.0;
	}

	bool hold(int p_frames, double p_budget_ms, double p_gpu_ms) {
		if (p_gpu_ms >= 1.25 * p_budget_ms || p_frames * p_budget_ms >= 1000.0) {
			before_ms = retry_ms = 0.0;
			return false;
		}
		if (before_ms > 0.0) {
			// Discard the first three delayed timings and allow the
			// filter a dozen genuinely new samples after allocation.
			if (p_frames < 15) {
				return true;
			}
			if (p_gpu_ms > before_ms * (1.0 - expected_gain)) {
				retry_ms = p_gpu_ms * 1.10;
			}
			before_ms = 0.0;
		}
		if (p_gpu_ms >= retry_ms) {
			retry_ms = 0.0;
		}
		return retry_ms > 0.0;
	}
};

// A short burst of late frames while streaming can coincide with an
// inexpensive GPU pass. Reserve additional time for other views only
// after two consecutive checks show sustained pressure. Excess measured
// GPU cost still drives resolution down immediately, independently.
struct FramePressure {
	int consecutive = 0;

	bool sustained(int p_late, double p_gpu_fraction, double p_target_fraction) {
		if (p_late < 3 || p_gpu_fraction < 0.65 || p_gpu_fraction > p_target_fraction) {
			consecutive = 0;
			return false;
		}
		if (++consecutive < 2) {
			return false;
		}
		consecutive = 0;
		return true;
	}
};
