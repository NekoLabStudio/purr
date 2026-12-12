#pragma once

#include "vr_shared.hpp"
#include "xr_math.hpp"
#include <string>

namespace psvr2 {

// The wired display's refresh rate, or zero when it cannot take the session.
double start();
void stop();
bool active();
bool locate(vr_shared::HostState &state, double ahead);

void start_sense();
void stop_sense();
void recenter_sense(XrQuaternionf yaw);
std::string sense_stats();
void observe_sense(const uint8_t *data, size_t size, XrPosef head, double age);
void inputs(vr_shared::InputState &out, double ahead = 0);
void vibrate(int index, float duration, float frequency, float amplitude);

}  // namespace psvr2
