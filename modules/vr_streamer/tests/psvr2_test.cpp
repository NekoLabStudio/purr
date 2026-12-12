#include "../runtime/psvr2_optical.hpp"
#include "../runtime/psvr2_sense.hpp"
#include "../runtime/steam_hand.hpp"

#include <cassert>
#include <limits>

template <typename T>
void put(uint8_t *dst, T value) {
    std::memcpy(dst, &value, sizeof(value));
}

void controllers() {
    using namespace vr_shared;
    uint8_t data[78] = {0x31, 1, 255, 0, 128};
    data[9] = 0x3f;
    data[10] = 0x8f;
    data[11] = 0x07;
    put(data + 25, int16_t(4096));  // up
    put(data + 29, uint32_t(0xfffffff0));
    put(data + 74, psvr2::checksum(0xa1, data));
    for (int right = 0; right < 2; ++right) {
        psvr2::Sense hand;
        assert(!hand.input(right, data, 77, 1));
        assert(hand.input(right, data, 78, 1));
        const auto &v = hand.state.inputs;
        assert(hand.state.active && v[kInputThumbstickX] == 1 && v[kInputThumbstickY] == 1);
        assert(v[kInputTriggerValue] == 128 / 255.0f && v[kInputSqueezeValue] && v[kInputTriggerTouch]);
        assert(v[kInputThumbstickTouch] && v[kInputThumbstickClick] && v[kInputMenuClick]);
        assert(v[kInputAClick] == right && v[kInputXClick] == !right);
        assert(v[kInputBTouch] == right && v[kInputYTouch] == !right);
        assert(hand.centred && hand.state.orientation[0] == 0.5f);
    }
    psvr2::Sense hand;
    assert(hand.input(false, data, 78, 1));
    put(data + 19, int16_t(1024));
    put(data + 29, uint32_t(29984));  // ten milliseconds later
    data[9] = 0;
    assert(!hand.input(false, data, 78, 1.01));  // stale checksum
    assert(hand.state.inputs[kInputXClick]);
    put(data + 74, psvr2::checksum(0xa1, data));
    assert(hand.input(false, data, 78, 1.01));
    assert(!hand.state.inputs[kInputXClick]);
    assert(std::abs(hand.rotation.y - std::sin(0.005 * 3.14159265)) < 1e-5);
    hand.centred = false;
    assert(hand.input(false, data, 78, 1.02));
    assert(hand.rotation.y == 0);

    const psvr2::Rumble pulse(19, 60, 0.5f);
    assert(psvr2::field<uint32_t>(pulse.bytes + 74) == 0x666b1373u);
    const psvr2::Rumble stop(4, 0, 0);
    assert(stop.bytes[5] == 0);
}

void optical_tracking() {
    using namespace psvr2::optical;
    Calibration cal{};
    FILE *empty = std::tmpfile();
    assert(empty && !cal.load(empty));
    std::fclose(empty);
    assert(cal.rings[0].count == 17 && cal.rings[1].count == 17);
    Observations right;
    const XrQuaternionf rotated{0.5f, 0, 0, 0.8660254f};
    for (int i = 0; i < 10; ++i) {
        right.points[right.count++] = vec_add({0.2f, 0, -0.45f}, quat_rotate(rotated, cal.rings[1].leds[i]));
    }
    XrVector3f solved{};
    assert(right.solve(cal.rings[1], rotated, solved));
    assert(std::abs(solved.x - 0.2f) < 1e-5f);
    right.count = 5;
    assert(!right.solve(cal.rings[1], rotated, solved));
    auto &ring = cal.rings[0];
    ring.count = 5;
    ring.leds[0] = {-0.05f, -0.04f, 0};
    ring.leds[1] = {0.06f, -0.02f, 0};
    ring.leds[2] = {0, 0.07f, 0};
    ring.leds[3] = {0.03f, 0.01f, 0};
    ring.leds[4] = {-0.04f, 0.04f, 0};
    uint8_t data[Observations::packet_size] = {'L','D'};
    put(data+4, uint32_t(sizeof(data)));
    put(data+16, uint16_t(508));
    put(data+18, uint16_t(508));
    for (int c = 0; c < 2; ++c) {
        auto &camera = cal.cameras[c];
        camera.pose = pose_identity();
        camera.pose.position.x = c ? 0.05f : -0.05f;
        camera.fx = camera.fy = 200;
        camera.cx = camera.cy = 254;
        auto *block = data + 64 + c*0x2404;
        put(block, uint32_t(ring.count));
        for (int i = 0; i < ring.count; ++i) {
            const auto p = ring.leds[i];
            uint8_t *r = block + 4 + 36*i;
            const int x = std::round(254 + 400*(p.x - camera.pose.position.x));
            const int y = std::round(254 - 400*p.y);
            put(r+4, uint16_t(x-2));
            put(r+6, uint16_t(x+2));
            put(r+8, uint16_t(y-2));
            put(r+10, uint16_t(y+2));
        }
    }
    Observations obs;
    assert(!obs.decode(data, sizeof(data)-1, cal));
    assert(obs.decode(data, sizeof(data), cal));
    XrVector3f pos{};
    assert(obs.solve(ring, quat_identity(), pos));
    assert(std::abs(pos.z + 0.5f) < 0.001f);
    const int n = obs.count;
    for (int i = 0; i < n; ++i) {
        obs.points[obs.count++] = vec_add(obs.points[i], {0.3f, 0, 0});
    }
    assert(!obs.solve(ring, quat_identity(), pos));
    put(data+64, uint32_t(253));
    assert(!obs.decode(data, sizeof(data), cal));
    put(data+64, uint32_t(0));
    assert(!obs.decode(data, sizeof(data), cal));

    Position fix;
    fix.update({0, 0, -0.5f}, 1);
    fix.update({1, 0, 0}, 1.016);
    assert(fix.point.x == 0 && fix.fresh(1.04) && !fix.fresh(1.07));
    psvr2::Sense hand;
    uint8_t report[78]{0x31};
    report[5] = 42;
    report[6] = 98;
    report[11] = 8;
    report[43] = 0x17;
    put(report+25, int16_t(4096));
    put(report+19, int16_t(2));
    for (int i = 0; i < 600; ++i) {
        put(report+29, uint32_t(i*30000));
        put(report+74, psvr2::checksum(0xa1, report));
        assert(hand.input(true, report, sizeof(report), 1+i*0.01));
    }
    assert(hand.power == 0x17 && hand.grip_touch && hand.trigger == 42 && hand.grip == 98);
    assert(std::abs(hand.state.angular_velocity[1]) < 0.0001f);
    hand.state.angular_velocity[1] = 2;
    assert(hand.predict(0.02).y > hand.predict(0).y);
    assert(hand.predict(1).y == hand.predict(0.03).y);
    psvr2::Rumble r(4, 60, 0.5f);
    r.lights(true, 1, 12345, 7654);
    assert(r.bytes[22] == 1 && r.bytes[5] == 128);
    assert(psvr2::field<uint32_t>(r.bytes+74) == psvr2::checksum(0xa2, r.bytes));
}

int main() {
    optical_tracking();
    uint8_t packet[308]{};
    XrPosef joints[XR_HAND_JOINT_COUNT_EXT];
    XrPosef wrist = pose_identity();
    wrist.position = {1, 2, 3};
    for (int i = 2; i < XR_HAND_JOINT_COUNT_EXT; ++i) {
        put(packet + i * 8, uint32_t(512 | (512 << 10) | (512 << 20)));
    }
    assert(steam_hand::joints(packet, false, wrist, joints));
    assert(joints[0].position.y == 2 && joints[25].position.z == 3);
    assert(steam_hand::joints(packet, true, wrist, joints));
    put(packet + 20, uint32_t(0xffffffff));
    assert(!steam_hand::joints(packet, false, wrist, joints));
    XrPosef offset;
    assert(!steam_hand::offset(packet + 251, offset));
    put(packet + 263, 1.0f);
    assert(steam_hand::offset(packet + 251, offset));
    assert(offset.orientation.w == 1);

    controllers();
    psvr2::Tracking tracking;
    XrPosef pose;
    uint8_t slam[512]{};
    uint8_t status[80]{};
    tracking.slam(slam, sizeof(slam), 1);
    assert(!tracking.pose_time);
    put(slam + 28, 0.70710678f);
    put(slam + 40, -0.70710678f);
    put(slam + 8, uint32_t(0xffffff06));  // 250 us before the clock wraps
    put(slam + 16, 4.0f);
    tracking.slam(slam, 511, 1);
    assert(!tracking.pose_time);
    tracking.slam(slam, sizeof(slam), 1);
    assert(!tracking.predict(1, 0, pose));
    status[2] = 1;
    status[5] = 65;
    tracking.status(status, 31, 1);
    assert(tracking.recenter == 0);
    tracking.status(status, sizeof(status), 1);
    assert(tracking.recenter == 1 && std::abs(tracking.ipd - 0.065f) < 1e-6f);
    assert(tracking.predict(1, 0, pose));
    assert(pose.position.z == 0 && pose.position.y == 1.2f);
    assert(std::abs(pose.orientation.w - 1) < 1e-6f);

    put(slam + 16, 4.5f);
    put(slam + 20, 0.25f);
    put(slam + 24, -0.5f);
    tracking.slam(slam, sizeof(slam), 1);
    assert(tracking.predict(1, 0, pose));
    assert(pose.position.x == -0.5f && pose.position.y == 1.45f && pose.position.z == -0.5f);
    put(slam + 24, std::numeric_limits<float>::quiet_NaN());
    tracking.slam(slam, sizeof(slam), 2);
    assert(tracking.pose_time == 1);
    assert(!tracking.predict(1.2, 0, pose));

    // A pair of gyro readings at 2000 degrees/s. Integrate only the part
    // after the SLAM timestamp, then extrapolate another millisecond.
    tracking.count = tracking.next = 0;
    put(status + 46, int16_t(32767));
    put(status + 70, int16_t(32767));
    tracking.status(status, sizeof(status), 1);
    assert(tracking.recenter == 1);
    assert(tracking.predict(1, 0.001, pose));
    assert(std::abs(pose.orientation.y - std::sin(1.75 * 0.017453293)) < 1e-6);
    status[2] = 0;
    tracking.status(status, 32, 1);
    status[2] = 1;
    tracking.status(status, 32, 1);
    assert(tracking.recenter == 2);
}
