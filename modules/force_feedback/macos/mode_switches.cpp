#include "mode_switches.h"

#include "../drivers/lg4ff/lg4ff.h"
#include "../drivers/thrustmaster/boot_switch.h"
#include "../wheel_log.h"
#include "usb_device.h"
#include "wheel_registry.h"

#include <IOKit/IOKitLib.h>

namespace {

using wheel_registry::Choice;

// USB and HID can both announce the same wheel. A replug has a new registry
// entry, even when the product and port stay the same.
constexpr auto kSwitchAgain = std::chrono::seconds(2);
constexpr auto kPollInterval = std::chrono::seconds(10);

std::uint64_t entry_id(io_service_t service) {
    std::uint64_t entry = 0;
    IORegistryEntryGetRegistryEntryID(service, &entry);
    return entry;
}

}  // namespace

ModeSwitches& ModeSwitches::shared() {
    // Never destroyed: it's watching on the main run loop until the process
    // ends, and taking it down as statics go could run under a run loop
    // already gone.
    static ModeSwitches* switches = new ModeSwitches;
    return *switches;
}

bool ModeSwitches::take(FoundDevice& device) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    switch (wheel_registry::choose(device.facts).kind) {
    case Choice::Kind::switch_logitech:
        switch_logitech(device);
        return true;
    case Choice::Kind::switch_thrustmaster:
        scan_usb(device.facts.vendor, device.facts.product);
        return true;
    default:
        return false;
    }
}

void ModeSwitches::prepare(HidManager& devices) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    for (FoundDevice& device : devices.devices()) {
        take(device);
    }
    for (const auto& [vendor, product] : wheel_registry::usb_switch_products()) {
        scan_usb(vendor, product);
    }
}

void ModeSwitches::poll_usb() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto now = Clock::now();
    if (!watched_ || now < next_poll_) {
        return;
    }
    // A busy interface can outlast the quick retry. Only rescan while a
    // caller is looking for a wheel, including if USB notifications failed.
    next_poll_ = now + kPollInterval;
    for (const auto& [vendor, product] : wheel_registry::usb_switch_products()) {
        scan_usb(vendor, product);
    }
}

void ModeSwitches::scan_usb(std::uint16_t vendor, std::uint16_t product) {
    io_iterator_t services = IO_OBJECT_NULL;
    CFMutableDictionaryRef wanted = usb_device::matching(vendor, product);
    if (wanted && IOServiceGetMatchingServices(MACH_PORT_NULL, wanted, &services) == KERN_SUCCESS) {
        on_usb_matched(this, services);
        IOObjectRelease(services);
    }
}

void ModeSwitches::watch() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (watched_) {
        return;
    }
    watched_ = true;
    next_poll_ = Clock::now() + kPollInterval;
    // The known wheels only, not every controller: nothing else switches.
    watching_ = std::make_unique<HidManager>(false, [this](FoundDevice& device) { take(device); });
    IONotificationPortRef port = IONotificationPortCreate(MACH_PORT_NULL);
    if (!port) {
        wheel_log("couldn't watch for USB wheels, so checking those already connected");
        prepare(*watching_);
        return;
    }
    CFRunLoopAddSource(CFRunLoopGetMain(), IONotificationPortGetRunLoopSource(port), kCFRunLoopDefaultMode);
    for (const auto& [vendor, product] : wheel_registry::usb_switch_products()) {
        io_iterator_t arrivals = IO_OBJECT_NULL;
        CFMutableDictionaryRef wanted = usb_device::matching(vendor, product);
        if (wanted && IOServiceAddMatchingNotification(port, kIOFirstMatchNotification, wanted,
                                                       &ModeSwitches::on_usb_matched, this, &arrivals) == KERN_SUCCESS) {
            on_usb_matched(this, arrivals);  // those there already; this also arms it
        } else {
            wheel_log("couldn't watch for " + usb_id(vendor, product) + " over USB");
            scan_usb(vendor, product);
        }
    }
}

void ModeSwitches::on_usb_matched(void* context, io_iterator_t services) {
    auto* self = static_cast<ModeSwitches*>(context);
    while (const io_service_t service = IOIteratorNext(services)) {
        self->switch_usb(service);
        IOObjectRelease(service);
    }
}

bool ModeSwitches::switched_lately(std::uint64_t entry) {
    if (!entry) {
        return false;
    }
    const auto now = Clock::now();
    for (auto it = switched_.begin(); it != switched_.end();) {
        if (now - it->second >= kSwitchAgain) {
            it = switched_.erase(it);
        } else {
            ++it;
        }
    }
    return !switched_.emplace(entry, now).second;
}

void ModeSwitches::switch_logitech(FoundDevice& found) {
    const wheel_registry::Device& facts = found.facts;
    if (switched_lately(entry_id(found.service))) {
        return;
    }
    const std::optional<lg4ff::ModeSwitch> to = lg4ff::native_mode_switch(facts.product, facts.version);
    HidDevice device(found.service);
    bool sent = to && device.open(false, 0);
    if (sent) {
        for (const Bytes& command : to->commands) {
            sent = device.send(ReportType::output, to->report_id, command) && sent;
        }
    }
    wheel_log("switching " + usb_id(facts.vendor, facts.product) + " to its own mode (" +
              usb_id(facts.vendor, to ? to->native_product : 0) + ")" + (sent ? "" : ": the switch failed"));
}

void ModeSwitches::switch_thrustmaster(io_service_t service, std::uint16_t product) {
    const auto port = usb_device::location(service);
    auto value = thrustmaster::first_step(product);
    if (product == thrustmaster::kBoot) {
        const Bytes model = usb_device::request_in(service, thrustmaster::kModelRequestType,
                                                    thrustmaster::kModelRequest, thrustmaster::kModelLength)
                                .value_or(Bytes{});
        value = steps_.resolve(port, entry_id(service), model, Clock::now());
        if (!value) {
            wheel_log("a Thrustmaster wheel starting up (" + usb_id(thrustmaster::kVendor, product) +
                      ") answered model " + hex4(thrustmaster::wheel_type(model)) +
                      ", which isn't known; not switched");
            return;
        }
    }
    if (!value) {
        return;
    }
    const bool sent = usb_device::request_out(service, thrustmaster::kSwitchRequestType,
                                              thrustmaster::kSwitchRequest, *value);
    if (sent && product != thrustmaster::kBoot) {
        steps_.sent(port, product, Clock::now());
    }
    wheel_log("switching " + usb_id(thrustmaster::kVendor, product) + " to its own mode with " + hex4(*value) +
              (sent ? "" : ": the switch failed"));
}

void ModeSwitches::switch_usb(io_service_t service, bool retry) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto [vendor, product] = usb_device::ids(service);
    const auto entry = entry_id(service);
    if (switched_lately(entry)) {
        return;
    }
    if (vendor == thrustmaster::kVendor && thrustmaster::is_boot(product)) {
        switch_thrustmaster(service, product);
    } else if (const auto to = wheel_registry::usb_switch(vendor, product)) {
        const bool sent = usb_device::write_endpoint(service, to->endpoint, to->message);
        wheel_log("switching " + usb_id(vendor, product) + " to its own mode (" + usb_id(vendor, to->native_product) +
                  ")" + (sent ? "" : ": the switch failed"));
    } else {
        return;
    }

    // A quick retry if the USB notification preceded interface readiness.
    // Later attempts come from poll_usb while a caller is looking.
    if (entry && !retry) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, kSwitchAgain.count() * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
            const io_service_t remaining = IOServiceGetMatchingService(MACH_PORT_NULL, IORegistryEntryIDMatching(entry));
            if (remaining) {
                switch_usb(remaining, true);
                IOObjectRelease(remaining);
            }
        });
    }
}
