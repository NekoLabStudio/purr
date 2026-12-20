#include "../save_retry.h"

#include <cassert>

int main() {
	SaveRetry retry;
	assert(!retry.pending() && retry.begin(0));
	retry.defer(100, 0);
	assert(!retry.due(1099) && retry.due(1100));
	assert(!retry.begin(1099));
	// A later slot can extend a pass's deadline but never shorten it.
	retry.defer(500, 12.125);
	retry.defer(600, 0.5);
	assert(retry.remaining(500) == 12.125);
	assert(!retry.begin(12624) && retry.begin(12625));
	assert(!retry.pending());
	uint64_t now = 12625;
	for (unsigned i = 1; i <= 12; i++) {
		retry.defer(now, 0);
		const uint64_t wait = i < 8 ? 1U << i : 256;
		assert(retry.remaining(now) == wait);
		now += wait * 1000;
		assert(retry.begin(now));
	}
	retry.defer(now, 300);
	assert(retry.remaining(now) == 300);
	retry = SaveRetry();
	assert(retry.begin(now));
	retry.defer(now, -10);
	assert(retry.remaining(now) == 1);
}
