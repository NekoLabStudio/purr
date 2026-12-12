#pragma once

#include "psvr2_tracking.hpp"
#include "vr_shared.hpp"

// Sense Bluetooth reports and IMU units from Monado's pssense driver (psvr2_license.txt).
namespace psvr2 {

inline uint32_t checksum(uint8_t prefix, const uint8_t *report) {
    uint32_t crc = 0xffffffff;
    for (int i = -1; i < 74; ++i) {
        crc ^= i < 0 ? prefix : report[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
        }
    }
    return ~crc;
}

struct Rumble {
    uint8_t bytes[78]{};

    // Timed PRESCAN in the tagged Bluetooth layout used by Monado.
    // Keep the LED schedule in rumble packets too.
    void lights(bool on, uint8_t serial, uint32_t start, uint32_t host_us) {
        std::memcpy(bytes + 18, &host_us, 4);
        bytes[22] = on ? 1 : 5;
        bytes[23] = serial;
        if (on) {
            bytes[24] = 42;
            const uint32_t period = 24000000;
            std::memcpy(bytes + 25, &start, 4);
            std::memcpy(bytes + 29, &period, 4);
            std::memset(bytes + 33, 255, 4);
        }
        bytes[41] = bytes[1] >> 4;
        const uint32_t crc = checksum(0xa2, bytes);
        std::memcpy(bytes + 74, &crc, 4);
    }

    Rumble(unsigned sequence, float frequency, float amplitude) {
        bytes[0] = 0x31;
        bytes[1] = (sequence & 15) << 4;
        bytes[2] = 0x10;
        bytes[3] = 3 | (frequency >= 110 ? 0 : frequency > 0 && frequency <= 70 ? 0x20 : 0x40);
        bytes[5] = static_cast<uint8_t>(std::round(255 * std::clamp(amplitude, 0.0f, 1.0f)));
        const uint32_t crc = checksum(0xa2, bytes);
        std::memcpy(bytes + 74, &crc, sizeof(crc));
    }
};

struct Sense {
    vr_shared::ControllerState state{};
    XrQuaternionf rotation = quat_identity();
    uint32_t ticks = 0;
    double received = 0;
    bool centred = false;
    XrVector3f bias{};
    float still = 0;
    uint8_t power = 0xff, trigger = 0, grip = 0;
    bool grip_touch = false;
    uint32_t device_ticks = 0;

    // Extrapolate from the sample, never from the last prediction.
    XrQuaternionf predict(double ahead) const {
        const auto &v = state.angular_velocity;
        const auto &q = state.orientation;
        const float speed = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
        const float angle = speed * static_cast<float>(std::clamp(ahead, -0.03, 0.03)) * 0.5f;
        const float scale = speed > 1e-6f ? std::sin(angle) / speed : 0;
        return quat_multiply({v[0]*scale, v[1]*scale, v[2]*scale, std::cos(angle)}, {q[0], q[1], q[2], q[3]});
    }

    void motion(const uint8_t *p, double now) {
        const uint32_t stamp = field<uint32_t>(p + 29);
        const float dt = static_cast<uint32_t>(stamp - ticks) / 3000000.0f;
        ticks = stamp;
        const bool reset = !centred || now - received > 0.25 || dt > 0.1f;
        if (reset) {
            rotation = quat_identity();
        }
        constexpr float scale = 3.14159265f / 1024;
        XrVector3f gyro{scale * field<int16_t>(p + 17), scale * field<int16_t>(p + 19), scale * field<int16_t>(p + 21)};
        XrVector3f accel{field<int16_t>(p + 23) / 4096.0f, field<int16_t>(p + 25) / 4096.0f,
                        field<int16_t>(p + 27) / 4096.0f};
        const float gravity = std::sqrt(accel.x * accel.x + accel.y * accel.y + accel.z * accel.z);
        // Learn the zero rate only after sustained rest. Keep the estimate
        // across manual recentres, but discard it on device replacement.
        const XrVector3f error = vec_sub(gyro, bias);
        if (!reset && std::abs(gravity - 1) < 0.025f &&
            error.x*error.x + error.y*error.y + error.z*error.z < 0.0004f) {
            still += dt;
            if (still > 0.6f) {
                const float alpha = 1 - std::exp(-dt);
                bias = vec_add(bias, {alpha*error.x, alpha*error.y, alpha*error.z});
            }
        } else {
            still = 0;
        }
        gyro = vec_sub(gyro, bias);
        if (gravity > 0.85f && gravity < 1.15f) {
            // Align measured up with world up. During motion correct tilt
            // gradually, leaving yaw to the gyro until the next recentre.
            const XrVector3f up = quat_rotate(rotation, accel);
            if (reset) {
                rotation = {up.z * -1, 0, up.x, gravity + up.y};
                if (rotation.w < 0.0001f) {
                    rotation = {1, 0, 0, 0};
                }
                centred = true;
            } else {
                rotation = quat_multiply({-dt * up.z, 0, dt * up.x, 1}, rotation);
            }
        }
        if (!reset) {
            rotation = quat_multiply(rotation, {gyro.x * dt / 2, gyro.y * dt / 2, gyro.z * dt / 2, 1});
        }
        auto &q = rotation;
        const float n = std::sqrt(q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w);
        q = {q.x/n, q.y/n, q.z/n, q.w/n};
        // The sensor board tilts 60 degrees relative to the grip.
        const auto grip = quat_multiply(q, {0.5f, 0, 0, 0.8660254f});
        const auto velocity = quat_rotate(q, gyro);
        std::memcpy(state.orientation, &grip, sizeof(grip));
        std::memcpy(state.angular_velocity, &velocity, sizeof(velocity));
    }

    bool input(bool right, const uint8_t *p, size_t size, double now) {
        if (size != 78 || p[0] != 0x31 || field<uint32_t>(p + 74) != checksum(0xa1, p)) {
            return false;
        }
        using namespace vr_shared;
        auto &v = state.inputs;
        const auto stick = [](int axis) { return std::clamp((axis - 128) / 127.0f, -1.0f, 1.0f); };
        v[kInputThumbstickX] = stick(p[2]);
        v[kInputThumbstickY] = -stick(p[3]);
        v[kInputTriggerValue] = p[4] / 255.0f;
        v[kInputSqueezeValue] = (p[9] & (right ? 32 : 16)) != 0;
        v[right ? kInputAClick : kInputXClick] = (p[9] & (right ? 2 : 1)) != 0;
        v[right ? kInputBClick : kInputYClick] = (p[9] & (right ? 4 : 8)) != 0;
        v[kInputMenuClick] = (p[10] & (right ? 2 : 1)) != 0;
        v[kInputSystemClick] = (p[10] & 16) != 0;
        v[kInputThumbstickClick] = (p[10] & (right ? 8 : 4)) != 0;
        v[kInputTriggerTouch] = (p[10] & 128) != 0;
        v[right ? kInputATouch : kInputXTouch] = (p[11] & 2) != 0;
        v[right ? kInputBTouch : kInputYTouch] = (p[11] & 1) != 0;
        v[kInputThumbstickTouch] = (p[11] & 4) != 0;
        power = p[43];
        trigger = p[5];
        grip = p[6];
        grip_touch = (p[11] & 8) != 0;
        device_ticks = field<uint32_t>(p + 49);
        motion(p, now);
        received = now;
        state.active = 1;
        return true;
    }
};

}  // namespace psvr2
