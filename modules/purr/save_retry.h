#pragma once

#include <cmath>
#include <cstdint>

// Shared by all transfers in one account's sync pass. Count attempts, not
// individual slot failures. A successful pass or identity switch resets it.
class SaveRetry {
	uint64_t deadline = 0;
	uint32_t delay = 1;

public:
	void defer(uint64_t p_now, double p_server_seconds) {
		const double seconds = std::isfinite(p_server_seconds) && p_server_seconds > delay ? p_server_seconds : delay;
		const double milliseconds = std::ceil(seconds * 1000.0);
		const uint64_t target = milliseconds >= double(UINT64_MAX - p_now) ? UINT64_MAX : p_now + uint64_t(milliseconds);
		if (target > deadline) {
			deadline = target;
		}
	}

	bool pending() const { return deadline != 0; }
	bool due(uint64_t p_now) const { return pending() && p_now >= deadline; }
	double remaining(uint64_t p_now) const { return p_now < deadline ? (deadline - p_now) / 1000.0 : 0.0; }

	bool begin(uint64_t p_now) {
		if (p_now < deadline) {
			return false;
		}
		if (pending()) {
			if (delay < 256) {
				delay *= 2;
			}
			deadline = 0;
		}
		return true;
	}
};
