#include "psvr2.hpp"
#include "psvr2_sense.hpp"
#include "psvr2_optical.hpp"
#include "platform.hpp"
#include "runtime_log.hpp"

#import <Foundation/Foundation.h>
#import <IOKit/hid/IOHIDManager.h>

#include <condition_variable>
#include <mutex>
#include <thread>

namespace psvr2 {
namespace {

double now() {
    return platform::monotonic_ns() * 1e-9;
}

struct Hand {
    IOHIDDeviceRef device = nullptr;
    Sense sense;
    unsigned sequence = 0;
    float amplitude = 0, frequency = 0;
    double end = 0, next = 0;
    bool changed = false;
    optical::Position position;
    uint32_t cycle = 0;
    uint8_t latch = 0;
    double next_light = 0;
    bool lit = false;
    unsigned generation = 0;
};

Hand hands[2];
std::mutex mutex;
std::atomic<bool> stopping{false};
std::thread reader, solver;
std::atomic<bool> calibrated{false};
std::atomic<uint64_t> detector_tick{0};
optical::Calibration calibration;
XrQuaternionf local_yaw = quat_identity();
unsigned generation = 0;

struct Exposure {
    uint8_t bytes[optical::Observations::packet_size];
    XrPosef head;
    double time;
};
std::mutex exposure_mutex;
std::condition_variable ready;
Exposure latest{};
bool pending = false;

void solve() {
    for (;;) {
        Exposure frame;
        {
            std::unique_lock<std::mutex> guard(exposure_mutex);
            ready.wait(guard, [] { return stopping || pending; });
            if (stopping) {
                return;
            }
            frame = latest;
            pending = false;
        }
        optical::Observations observations;
        if (!observations.decode(frame.bytes, sizeof(frame.bytes), calibration)) {
            continue;
        }
        XrVector3f points[2]{};
        bool found[2]{};
        unsigned ids[2]{};
        for (int i = 0; i < 2; ++i) {
            XrQuaternionf rotation;
            {
                std::lock_guard<std::mutex> guard(mutex);
                const auto &hand = hands[i];
                const double delta = frame.time - hand.sense.received;
                if (!hand.lit || !hand.sense.centred || std::abs(delta) > 0.03) {
                    continue;
                }
                ids[i] = hand.generation;
                rotation = quat_multiply(quat_conjugate(frame.head.orientation),
                        quat_multiply(local_yaw, hand.sense.predict(delta)));
            }
            found[i] = observations.solve(calibration.rings[i], rotation, points[i]);
        }
        const auto d = vec_sub(points[0], points[1]);
        if (found[0] && found[1] && optical::dot(d,d) < 0.0036f) {
            continue; // both hands claimed the same constellation
        }
        std::lock_guard<std::mutex> guard(mutex);
        for (int i = 0; i < 2; ++i) {
            if (found[i] && ids[i] == hands[i].generation && now() - frame.time < 0.05) {
                const auto stage = vec_add(frame.head.position, quat_rotate(frame.head.orientation, points[i]));
                hands[i].position.update(stage, frame.time);
            }
        }
    }
}

void connected(void *, IOReturn, void *, IOHIDDeviceRef device) {
    NSNumber *product = (__bridge NSNumber *)IOHIDDeviceGetProperty(device, CFSTR(kIOHIDProductIDKey));
    const int index = product.intValue == 0x0e46;
    {
        std::lock_guard<std::mutex> guard(mutex);
        hands[index] = Hand{};
        hands[index].device = device;
        hands[index].generation = ++generation;
    }
    // Reading both parts of feature report 5 enables the full Bluetooth stream.
    for (int part = 0; part < 2; ++part) {
        uint8_t feature[64] = {5};
        CFIndex length = sizeof(feature);
        if (IOHIDDeviceGetReport(device, kIOHIDReportTypeFeature, 5, feature, &length) != kIOReturnSuccess) {
            runtime_log("PS VR2 Sense: could not read calibration report");
            break;
        }
    }
}

void removed(void *, IOReturn, void *, IOHIDDeviceRef device) {
    std::lock_guard<std::mutex> guard(mutex);
    for (Hand &hand : hands) {
        if (hand.device == device) {
            hand = Hand{};
        }
    }
}

void report(void *, IOReturn result, void *sender, IOHIDReportType, uint32_t id, uint8_t *data, CFIndex length) {
    if (result != kIOReturnSuccess || id != 0x31) {
        return;
    }
    std::lock_guard<std::mutex> guard(mutex);
    for (int i = 0; i < 2; ++i) {
        Hand &hand = hands[i];
        if (hand.device == sender) {
            const bool first = !hand.sense.received;
            if (hand.sense.input(i == 1, data, length, now()) && first) {
                runtime_logf("PS VR2 Sense: %s input started", i ? "right" : "left");
            }
        }
    }
}

// HID reads and writes stay on one thread. Neither the frame loop nor the
// headset's much faster USB stream has to wait for Bluetooth.
void output(Hand &hand, bool shutdown) {
    std::unique_lock<std::mutex> guard(mutex);
    const double time = now();
    const bool light = calibrated && !shutdown && hand.sense.device_ticks && time - hand.sense.received < 0.25 &&
            platform::monotonic_ns() - detector_tick.load() < 250000000;
    const bool refresh = light != hand.lit || (light && time >= hand.next_light);
    if (!hand.device || (!refresh && !hand.changed && !(hand.amplitude && (shutdown || time >= hand.next)))) {
        return;
    }
    if (shutdown || time >= hand.end) {
        hand.amplitude = 0;
    }
    Rumble rumble(hand.sequence++, hand.frequency, hand.amplitude);
    if (light || hand.lit) {
        if (refresh) {
            ++hand.latch;
            hand.cycle = hand.sense.device_ticks + 150000;
            hand.next_light = time + 0.5;
        }
        rumble.lights(light, hand.latch, hand.cycle, static_cast<uint32_t>(static_cast<uint64_t>(time * 1e6)));
        hand.lit = light;
    }
    hand.changed = false;
    hand.next = std::min(hand.end, time + 2);
    IOHIDDeviceRef device = hand.device;
    guard.unlock();
    if (IOHIDDeviceSetReport(device, kIOHIDReportTypeOutput, 0x31, rumble.bytes, sizeof(rumble.bytes)) != kIOReturnSuccess) {
        runtime_log("PS VR2 Sense: vibration failed");
    }
}

void run() {
    @autoreleasepool {
        IOHIDManagerRef manager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
        if (!manager) {
            return;
        }
        NSArray *matches = @[
            @{@kIOHIDVendorIDKey: @0x054c, @kIOHIDProductIDKey: @0x0e45, @kIOHIDTransportKey: @"Bluetooth"},
            @{@kIOHIDVendorIDKey: @0x054c, @kIOHIDProductIDKey: @0x0e46, @kIOHIDTransportKey: @"Bluetooth"}
        ];
        IOHIDManagerSetDeviceMatchingMultiple(manager, (__bridge CFArrayRef)matches);
        IOHIDManagerRegisterDeviceMatchingCallback(manager, connected, nullptr);
        IOHIDManagerRegisterDeviceRemovalCallback(manager, removed, nullptr);
        IOHIDManagerRegisterInputReportCallback(manager, report, nullptr);
        IOHIDManagerScheduleWithRunLoop(manager, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
        if (IOHIDManagerOpen(manager, kIOHIDOptionsTypeNone) == kIOReturnSuccess) {
            while (!stopping) {
                @autoreleasepool {
                    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.005, false);
                    for (auto &hand : hands) {
                        output(hand, false);
                    }
                }
            }
            for (auto &hand : hands) {
                output(hand, true);
            }
        } else {
            runtime_log("PS VR2 Sense: Bluetooth input unavailable");
        }
        IOHIDManagerUnscheduleFromRunLoop(manager, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
        IOHIDManagerClose(manager, kIOHIDOptionsTypeNone);
        CFRelease(manager);
    }
}

}  // namespace

void start_sense() {
    stopping = false;
    if (const char *file = std::getenv("PURR_VR_SENSE_CALIBRATION")) {
        if (FILE *input = std::fopen(file, "r")) {
            calibrated = calibration.load(input);
            std::fclose(input);
        }
        if (calibrated) {
            solver = std::thread(solve);
        } else {
            runtime_log("PS VR2 Sense: missing or invalid optical calibration");
        }
    }
    reader = std::thread(run);
}

void stop_sense() {
    {
        std::lock_guard<std::mutex> guard(exposure_mutex);
        stopping = true;
        pending = false;
        calibrated = false;
        detector_tick = 0;
    }
    ready.notify_one();
    if (solver.joinable()) {
        solver.join();
    }
    if (reader.joinable()) {
        reader.join();
    }
    for (auto &hand : hands) {
        hand = Hand{};
    }
}

void observe_sense(const uint8_t *data, size_t size, XrPosef head, double age) {
    if (!calibrated || size != sizeof(latest.bytes) || data[0] != 'L' || data[1] != 'D') {
        return;
    }
    std::lock_guard<std::mutex> guard(exposure_mutex);
    if (stopping) {
        return;
    }
    detector_tick = platform::monotonic_ns();
    latest.time = now() - std::max(0.0, age);
    latest.head = head;
    std::memcpy(latest.bytes, data, size);
    pending = true;
    ready.notify_one();
}

void recenter_sense(XrQuaternionf yaw) {
    std::lock_guard<std::mutex> guard(mutex);
    local_yaw = yaw;
    for (auto &hand : hands) {
        hand.sense.centred = false;
        hand.position = {};
        hand.generation = ++generation;
    }
}

std::string sense_stats() {
    @autoreleasepool {
        NSMutableDictionary *stats = [NSMutableDictionary dictionary];
        {
            std::lock_guard<std::mutex> guard(mutex);
            for (int i = 0; i < 2; ++i) {
                const auto &s = hands[i].sense;
                if (!s.received || now() - s.received >= 0.25) {
                    continue;
                }
                NSString *side = i ? @"right_" : @"left_";
                if ((s.power & 15) <= 10 && (s.power >> 4) <= 2) {
                    stats[[side stringByAppendingString:@"battery"]] = @((s.power & 15) / 10.0);
                    stats[[side stringByAppendingString:@"charging"]] = @((s.power >> 4) == 1);
                }
                stats[[side stringByAppendingString:@"trigger_proximity"]] = @(s.trigger / 255.0);
                stats[[side stringByAppendingString:@"grip_proximity"]] = @(s.grip / 255.0);
                stats[[side stringByAppendingString:@"grip_touch"]] = @(s.grip_touch);
                stats[[side stringByAppendingString:@"position_tracked"]] = @(hands[i].position.fresh(now()));
            }
        }
        NSData *json = [NSJSONSerialization dataWithJSONObject:stats options:0 error:nil];
        return std::string(static_cast<const char *>(json.bytes), json.length);
    }
}

void inputs(vr_shared::InputState &out, double ahead) {
    std::lock_guard<std::mutex> guard(mutex);
    for (int i = 0; i < 2; ++i) {
        const auto &sense = hands[i].sense;
        if (now() - sense.received < 0.25) {
            auto &state = out.hands[i];
            state = sense.state;
            const auto q = sense.predict(now() - sense.received + ahead);
            std::memcpy(state.orientation, &q, sizeof(q));
            const auto &position = hands[i].position;
            if (position.fresh(now())) {
                const auto dt = static_cast<float>(std::clamp(now() - position.time + ahead, 0.0, 0.03));
                const auto point = vec_add(position.point, optical::scale(position.velocity, dt));
                std::memcpy(state.position, &point, sizeof(point));
                std::memcpy(state.linear_velocity, &position.velocity, sizeof(position.velocity));
                state.reserved0 = 1; // runtime-local optical fix
            }
        }
    }
}

void vibrate(int index, float duration, float frequency, float amplitude) {
    std::lock_guard<std::mutex> guard(mutex);
    Hand &hand = hands[index];
    hand.amplitude = amplitude;
    hand.frequency = frequency;
    hand.end = now() + std::max(0.01f, duration);
    hand.changed = true;
}

}  // namespace psvr2
