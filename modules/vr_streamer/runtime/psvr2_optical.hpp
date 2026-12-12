#pragma once

#include "psvr2_tracking.hpp"
#include <cstdio>

// A calibration uses metres and OpenXR axes. Each camera's pose is relative
// to the head, LED positions relative to each ring centre. No nominal
// geometry: incorrect calibration would turn reflections into tracked input.
namespace psvr2::optical {

inline float dot(XrVector3f a, XrVector3f b) {
    return a.x*b.x + a.y*b.y + a.z*b.z;
}

inline XrVector3f scale(XrVector3f a, float f) {
    return {a.x*f, a.y*f, a.z*f};
}

struct Camera {
    XrPosef pose{};
    float fx, fy, cx, cy, k1, k2;

    XrVector3f ray(float x, float y) const {
        const float u = (x - cx) / fx, v = (cy - y) / fy;
        float divisor = 1;
        for (int i = 0; i < 6; ++i) {
            const float rr = (u*u + v*v) / (divisor*divisor);
            divisor = 1 + rr*(k1 + rr*k2);
            if (!(divisor > 0.1f && divisor < 10)) {
                return {};
            }
        }
        const XrVector3f d{u/divisor, v/divisor, -1};
        return quat_rotate(pose.orientation, scale(d, 1/std::sqrt(dot(d, d))));
    }
};

struct Ring {
    int count = 0;
    XrVector3f leds[32]{};
};

struct Calibration {
    Camera cameras[4]{};
    Ring rings[2]{
#include "psvr2_rings.inc"
    };
    bool load(FILE *file) {
        auto number = [&](float &value) {
            return std::fscanf(file, "%f", &value) == 1 && std::isfinite(value);
        };
        auto point = [&](XrVector3f &v) { return number(v.x) && number(v.y) && number(v.z); };
        for (Camera &c : cameras) {
            auto &q = c.pose.orientation;
            if (!point(c.pose.position) || dot(c.pose.position, c.pose.position) > 0.09f ||
                !number(q.x) || !number(q.y) || !number(q.z) || !number(q.w) ||
                std::abs(q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w - 1) > 0.0001f ||
                !number(c.fx) || !number(c.fy) || !number(c.cx) || !number(c.cy) ||
                !number(c.k1) || !number(c.k2) || c.fx < 1 || c.fy < 1) {
                return false;
            }
        }
        // Refuse a degenerate rig. A single camera cannot establish depth.
        for (auto &c : cameras) {
            const auto separation = vec_sub(c.pose.position, cameras[0].pose.position);
            if (dot(separation, separation) > 0.001f) {
                return true;
            }
        }
        return false;
    }
};

struct Observations {
    static constexpr size_t packet_size = 36944;
    int count = 0;
    XrVector3f points[64]{};

    // Intersect two sight lines only when both see the point in front of
    // them, the baseline resolves depth, and the rays agree within 6 mm.
    void intersect(XrVector3f a, XrVector3f u, XrVector3f b, XrVector3f v) {
        const auto delta = vec_sub(b, a);
        const float cosine = dot(u, v);
        const float denominator = 1 - cosine*cosine;
        if (denominator < 0.003f) {
            return;
        }
        const float t = (dot(u, delta) - cosine*dot(v, delta)) / denominator;
        const float s = t*cosine - dot(v, delta);
        if (!(t > 0.08f && t < 1.8f && s > 0.08f && s < 1.8f)) {
            return;
        }
        const auto p = vec_add(a, scale(u, t)), q = vec_add(b, scale(v, s));
        const auto gap = vec_sub(p, q);
        if (dot(gap, gap) > 0.006f*0.006f) {
            return;
        }
        const auto centre = scale(vec_add(p, q), 0.5f);
        for (int i = 0; i < count; ++i) {
            const auto d = vec_sub(points[i], centre);
            if (dot(d, d) < 0.012f*0.012f) {
                return;
            }
        }
        if (count < 64) {
            points[count++] = centre;
        }
    }

    bool decode(const uint8_t *data, size_t size, const Calibration &cal) {
        count = 0;
        if (size != packet_size || data[0] != 'L' || data[1] != 'D' ||
            field<uint32_t>(data + 4) != size || field<uint16_t>(data + 16) != 508 || field<uint16_t>(data + 18) != 508) {
            return false;
        }
        XrVector3f rays[4][64];
        int n[4]{};
        for (int c = 0; c < 4; ++c) {
            const auto *block = data + 64 + c*0x2404;
            const auto blobs = field<uint32_t>(block);
            if (blobs > 252) {
                return false;
            }
            for (unsigned i = 0; i < blobs; ++i) {
                const auto *r = block + 4 + 36*i;
                const int x = field<uint16_t>(r+4), x2 = field<uint16_t>(r+6);
                const int y = field<uint16_t>(r+8), y2 = field<uint16_t>(r+10);
                if (x2 < x || y2 < y || x2 >= 508 || y2 >= 508 || x2-x > 24 || y2-y > 24) {
                    continue;
                }
                if (n[c] == 64) {
                    return false; // clutter, bound work on the USB reader
                }
                const auto ray = cal.cameras[c].ray((x+x2)*0.5f, (y+y2)*0.5f);
                if (dot(ray, ray) > 0.99f) {
                    rays[c][n[c]++] = ray;
                }
            }
        }
        for (int i = 0; i < 4; ++i) {
            for (int j = i+1; j < 4; ++j) {
                for (int a = 0; a < n[i]; ++a) {
                    for (int b = 0; b < n[j]; ++b) {
                        intersect(cal.cameras[i].pose.position, rays[i][a], cal.cameras[j].pose.position, rays[j][b]);
                    }
                }
            }
        }
        return count >= 4 && count < 64;
    }

    // The IMU supplies rotation. Every pairing of an LED with a triangulated
    // point votes for a translation. Require six matches on a full ring and
    // reject ties between spatially separate solutions.
    bool solve(const Ring &ring, XrQuaternionf rotation, XrVector3f &position) const {
        XrVector3f offsets[32];
        for (int i = 0; i < ring.count; ++i) {
            offsets[i] = quat_rotate(rotation, ring.leds[i]);
        }
        const int minimum = ring.count >= 10 ? 6 : 4;
        int best = minimum-1;
        bool ambiguous = false;
        for (int i = 0; i < count; ++i) {
            for (int j = 0; j < ring.count; ++j) {
                const auto seed = vec_sub(points[i], offsets[j]);
                int votes = 0;
                uint64_t used = 0;
                XrVector3f sum{};
                for (int k = 0; k < ring.count && votes + ring.count-k >= best; ++k) {
                    auto expected = vec_add(seed, offsets[k]);
                    int closest = -1;
                    float limit = 0.012f*0.012f;
                    for (int l = 0; l < count; ++l) {
                        if (used & (uint64_t(1) << l)) {
                            continue;
                        }
                        auto d = vec_sub(points[l], expected);
                        if (dot(d,d) < limit) {
                            limit = dot(d,d);
                            closest = l;
                        }
                    }
                    if (closest >= 0) {
                        ++votes;
                        used |= uint64_t(1) << closest;
                        sum = vec_add(sum, vec_sub(points[closest], offsets[k]));
                    }
                }
                if (votes > best) {
                    best = votes;
                    position = scale(sum, 1.0f/votes);
                    ambiguous = false;
                } else if (votes == best && best >= minimum) {
                    const auto diff = vec_sub(position, scale(sum, 1.0f/votes));
                    ambiguous |= dot(diff,diff) > 0.025f*0.025f;
                }
            }
        }
        return best >= minimum && !ambiguous;
    }
};

struct Position {
    XrVector3f point{}, velocity{};
    double time = 0;
    bool fresh(double now) const { return time > 0 && now >= time && now-time < 0.065; }

    void update(XrVector3f measured, double now) {
        const auto delta = vec_sub(measured, point);
        const float dt = static_cast<float>(now-time);
        if (fresh(now)) {
            if (dt < 0.005f || dot(delta,delta) > (8*dt + 0.02f)*(8*dt + 0.02f)) {
                return;
            }
            velocity = vec_add(scale(velocity, 0.5f), scale(delta, 0.5f/dt));
        } else {
            velocity = {};
        }
        point = measured;
        time = now;
    }
};

} // namespace psvr2::optical
