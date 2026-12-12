#pragma once

// PS VR2 packet layout and axes from Monado and GAV PSVR2 Player (psvr2_license.txt).
#include "xr_math.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace psvr2 {

// Little-endian reports. Read fields individually as they need not be aligned.
template <typename T>
T field(const uint8_t *p) {
    T value;
    std::memcpy(&value, p, sizeof(T));
    return value;
}

struct Tracking {
    struct Sample {
        uint32_t us;
        XrVector3f velocity;
    };
    static constexpr unsigned capacity = 256;
    Sample samples[capacity]{};
    unsigned next = 0, count = 0;
    uint32_t last_raw = 0, pose_us = 0;
    double pose_time = 0, imu_time = 0;
    XrPosef pose = pose_identity();
    XrVector3f origin{};
    float ipd = 0.063f;
    bool button = false;
    uint32_t recenter = 0;

    void slam(const uint8_t *p, size_t size, double now) {
        if (size < 512) {
            return;
        }
        XrVector3f position{field<float>(p + 24), field<float>(p + 20), -field<float>(p + 16)};
        XrQuaternionf q{-field<float>(p + 36), -field<float>(p + 32), field<float>(p + 40), field<float>(p + 28)};
        const float length = std::sqrt(q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w);
        if (!(length > 0.9f && length < 1.1f) || !std::isfinite(position.x) ||
            !std::isfinite(position.y) || !std::isfinite(position.z)) {
            return;
        }
        if (!pose_time) {
            origin = position;
        }
        pose.position = vec_sub(position, origin);
        // The headset gives us displacement, with no measurement of the floor.
        pose.position.y += 1.2f;
        const float scale = 0.70710678f / length;
        pose.orientation = quat_multiply({0, 0, scale, scale}, q);
        pose_us = field<uint32_t>(p + 8);
        pose_time = now;
    }

    void status(const uint8_t *p, size_t size, double now) {
        if (size < 32) {
            return;
        }
        if (p[2] && !button) {
            ++recenter;
        }
        button = p[2] != 0;
        if (p[5] >= 50 && p[5] <= 80) {
            ipd = p[5] * 0.001f;
        }
        constexpr float radians = 2000.0f / 32767.0f * 0.017453293f;
        for (size_t i = 32; i + 24 <= size; i += 24) {
            const uint32_t raw = field<uint32_t>(p + i);
            // The two 2 kHz samples in each millisecond share a timestamp.
            samples[next] = {raw + (count && raw == last_raw ? 500u : 0u),
                             {-radians * field<int16_t>(p + i + 12), radians * field<int16_t>(p + i + 14),
                              -radians * field<int16_t>(p + i + 10)}};
            last_raw = raw;
            next = (next + 1) % capacity;
            count = std::min(count + 1, capacity);
            imu_time = now;
        }
    }

    bool predict(double now, double ahead, XrPosef &out) const {
        if (!pose_time || now - pose_time > 0.1 || !count || now - imu_time > 0.1) {
            return false;
        }
        out = pose;
        auto integrate = [&](XrVector3f v, float dt) {
            const float speed = std::sqrt(v.x*v.x + v.y*v.y + v.z*v.z);
            if (speed > 1e-6f) {
                const float half = speed * dt * 0.5f;
                const float s = std::sin(half) / speed;
                out.orientation = quat_multiply(out.orientation, {s*v.x, s*v.y, s*v.z, std::cos(half)});
            }
        };
        for (unsigned i = 0; i < count; ++i) {
            const Sample &sample = samples[(next + capacity - count + i) % capacity];
            const int32_t elapsed = static_cast<int32_t>(sample.us - pose_us);
            if (elapsed > 0) {
                integrate(sample.velocity, std::min(500, elapsed) * 1e-6f);
            }
        }
        integrate(samples[(next + capacity - 1) % capacity].velocity, std::clamp(now - imu_time + ahead, 0.0, 0.04));
        return true;
    }
};

}  // namespace psvr2
