#pragma once

#include "xr_math.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>

// Steam Link sends a wrist in stage space and parent-relative OpenVR bones.
// Invert the joint transforms documented by OpenVRLink (svl-tracking-input/skeleton.md).
namespace steam_hand {
template <typename T>
T read(const uint8_t *bytes) {
    T result;
    std::memcpy(&result, bytes, sizeof(T));
    return result;
}

inline bool offset(const uint8_t *bytes, XrPosef &out) {
    out.position = {read<float>(bytes), read<float>(bytes + 4), read<float>(bytes + 8)};
    out.orientation = {read<float>(bytes + 16), read<float>(bytes + 20), read<float>(bytes + 24), read<float>(bytes + 12)};
    const auto &q = out.orientation;
    const auto &p = out.position;
    return std::abs(q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w - 1) < 0.001f && p.x*p.x + p.y*p.y + p.z*p.z < 1.0f;
}

inline XrPosef bone(const uint8_t *bytes) {
    const uint32_t position = read<uint32_t>(bytes);
    const uint32_t rotation = read<uint32_t>(bytes + 4);
    auto axis = [&](int shift) { return (static_cast<int>((position >> shift) & 1023) - 512) * (0.175f / 511.5f); };
    float q[4]{};
    const int largest = rotation >> 30;
    float remaining = 1;
    int shift = 20;
    for (int i = 0; i < 4; ++i) {
        if (i == largest) {
            continue;
        }
        const unsigned bits = rotation >> shift;
        q[i] = (bits & 511) * ((bits & 512) ? -0.70710678f : 0.70710678f) / 511;
        remaining -= q[i] * q[i];
        shift -= 10;
    }
    q[largest] = std::sqrt(std::max(0.0f, remaining));
    return {{q[1], q[2], q[3], q[0]}, {axis(0), axis(10), axis(20)}};
}

inline bool joints(const uint8_t *packet, bool right, XrPosef wrist, XrPosef *out) {
    constexpr float s = 0.70710678f;
    const XrQuaternionf basis{s, right ? -s : s, 0, 0};
    const XrQuaternionf finger = right ? XrQuaternionf{0, s, 0, -s} : XrQuaternionf{-s, 0, s, 0};
    out[1] = wrist;
    for (int i = 2; i < XR_HAND_JOINT_COUNT_EXT; ++i) {
        XrPosef relative = bone(packet + 8 * i);
        auto &q = relative.orientation;
        if (std::abs(q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w - 1) > 0.001f) {
            return false;
        }
        if (i == 2 || (i >= 6 && (i - 6) % 5 == 0)) {
            relative.position = quat_rotate(quat_conjugate(basis), relative.position);
            q = quat_multiply(quat_multiply(quat_conjugate(basis), q), quat_conjugate(finger));
            out[i] = pose_multiply(wrist, relative);
        } else {
            relative.position = {0, 0, -std::abs(relative.position.x)};
            q = {-q.z, right ? q.y : -q.y, right ? q.x : -q.x, q.w};
            out[i] = pose_multiply(out[i - 1], relative);
        }
    }
    // OpenVR has no palm joint. Estimate it halfway along the middle metacarpal.
    out[0] = wrist;
    out[0].position = vec_add(out[11].position, out[12].position);
    out[0].position.x *= 0.5f;
    out[0].position.y *= 0.5f;
    out[0].position.z *= 0.5f;
    return true;
}
}  // namespace steam_hand
