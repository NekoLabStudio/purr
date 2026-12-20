#include "../party/bridge.h"

#include <cstring>

namespace {
int step;

void *open_test(const char *, const char *user, const char *token, uint32_t capacity, const char *, const char *, bool voice) {
	step = 0;
	return capacity == 4 && !voice && !std::strcmp(user, "A") && !std::strcmp(token, "token-A") ? &step : nullptr;
}

bool poll_test(void *, PartyBridge::Callback callback, void *context) {
	if (step == 0) {
		callback(context, PartyBridge::READY, nullptr, nullptr, 0);
		callback(context, PartyBridge::JOIN, "B", nullptr, 0);
		step++;
	} else if (step == 2) {
		const uint8_t packet[] = { 2, 5, 42 };
		callback(context, PartyBridge::MESSAGE, "B", packet, sizeof(packet));
		step++;
	}
	return true;
}

bool send_test(void *, const char *target, const void *data, uint32_t size, uint32_t flags) {
	const uint8_t expected[] = { 2, 5, 42 };
	if (step != 1 || std::strcmp(target, "B") || size != sizeof(expected) || std::memcmp(data, expected, size) || flags != 3) {
		return false;
	}
	step++;
	return true;
}
} //namespace

extern "C" __declspec(dllexport) const PartyBridge *purr_party_v1() {
	static const PartyBridge fixture = { open_test, [](void *) {}, poll_test, send_test,
		[](void *, const char *text) { return !std::strcmp(text, "hello"); },
		[](void *, bool) { return false; } };
	return &fixture;
}
