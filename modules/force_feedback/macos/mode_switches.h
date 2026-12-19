#pragma once

// Taking wheels out of the modes they start in: Logitech's older wheels in
// Driving Force mode and the G923 in PlayStation mode (lg4ff), Logitech's in
// Xbox mode (a vendor class USB device until switched), and Thrustmaster's
// at their boot IDs. A switched wheel leaves the bus and comes back under
// its own product ID and name, so it's switched as soon as it's plugged in
// (watch), before the game binds it: a binding names the device as it was,
// and a wheel switched after it lost both its steering and its forces.
// Also whenever the game asks (prepare) and as the output looks for a wheel
// to open. Process-wide, so a wheel is switched once, not by each looker.

#include "../drivers/thrustmaster/boot_switch.h"
#include "hid_device.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>

class ModeSwitches {
public:
    static ModeSwitches& shared();

    // Switches the device if it's in a starting mode; whether it was in one.
    bool take(FoundDevice& device);
    // Every wheel attached now in a starting mode.
    void prepare(HidManager& devices);
    // From now on, each wheel as it's plugged in (and those there already),
    // on the main run loop. Once a process; it's never undone.
    void watch();
    // Recover USB-only wheels that are still invisible to HID after startup.
    void poll_usb();

private:
    using Clock = std::chrono::steady_clock;

    bool switched_lately(std::uint64_t entry);
    void switch_logitech(FoundDevice& found);
    void switch_thrustmaster(io_service_t service, std::uint16_t product);
    void scan_usb(std::uint16_t vendor, std::uint16_t product);
    void switch_usb(io_service_t service, bool retry = false);
    static void on_usb_matched(void* context, io_iterator_t services);

    std::recursive_mutex mutex_;
    std::map<std::uint64_t, Clock::time_point> switched_;
    thrustmaster::BootSteps steps_;
    std::unique_ptr<HidManager> watching_;
    bool watched_ = false;
    Clock::time_point next_poll_{};
};
