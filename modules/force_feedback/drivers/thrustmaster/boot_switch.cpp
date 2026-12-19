#include "boot_switch.h"

#include <algorithm>
#include <iterator>

namespace thrustmaster {

bool is_boot(std::uint16_t product) {
    return std::find(std::begin(kBootProducts), std::end(kBootProducts), product) != std::end(kBootProducts);
}

std::optional<std::uint16_t> first_step(std::uint16_t product) {
    switch (product) {
    case kTmxBoot:
        return 0x0001;  // tmdrv's TMX step 1: comes back at B65D
    case kTxBoot:
        return 0x0001;  // tmdrv's TX step 1: comes back at B65D
    case kTsxwBoot:
        return 0x000A;  // tmdrv's TS-XW: comes back at B692
    default:
        return std::nullopt;
    }
}

std::uint16_t wheel_type(const Bytes& model_reply) {
    if (model_reply.size() < 8 || (model_reply[0] != 0x49 && model_reply[0] != 0x47) || model_reply[1] != 0) {
        return 0;
    }
    return static_cast<std::uint16_t>(model_reply[6] | (model_reply[7] << 8));
}

std::optional<std::uint16_t> switch_at_boot(const Bytes& model_reply, std::uint16_t came_from) {
    // The Ferrari 488 GT3 capture (hid-tmff2#161, packets 14 and 65) uses
    // advanced mode. Match the full reply: Linux also lists 020A for a
    // Sparco R383, which uses standard mode.
    static const Bytes ferrari = {0x49, 0x00, 0x03, 0x07, 0x01, 0x00, 0x0A, 0x02,
                                  0x17, 0x04, 0x00, 0x00, 0x05, 0x01, 0x00, 0x00};
    if (model_reply == ferrari) {
        return 0x000B;
    }
    const auto type = wheel_type(model_reply);
    if ((type >> 8) == 0x02) {  // T300RS
        return 0x0005;
    }
    if ((type >> 8) == 0x06) {  // TS-PC Racer, standard mode (B689).
        return 0x0009;
    }
    if (type == 0x0306) {  // T150RS
        return 0x0006;
    }
    if (type == 0x0407) {  // TMX
        return 0x0007;
    }
    // TX reports seen between B664 and B669 (hid-tmff2#48).
    if (type == 0x0104 || (came_from == kTxBoot && (type == 0x0001 || (type >> 8) == 0x01))) {
        return 0x0004;
    }
    // A different wheel (e.g. a T500RS) may now occupy that port. Only
    // fall back to the first step if the model request gave no reply.
    if (!model_reply.empty()) {
        return std::nullopt;
    }
    switch (came_from) {
    case kTmxBoot:
        return 0x0007;
    case kTxBoot:
        return 0x0004;
    default:
        return std::nullopt;
    }
}

void BootSteps::sent(std::uint32_t port, std::uint16_t product, Clock::time_point now) {
    if (port && (product == kTxBoot || product == kTmxBoot)) {
        ports_[port] = {product, now};
    } else {
        ports_.erase(port);
    }
}

std::optional<std::uint16_t> BootSteps::resolve(std::uint32_t port, std::uint64_t entry, const Bytes& model,
                                                Clock::time_point now) {
    const auto from = came_from(port, entry, now);
    const auto value = switch_at_boot(model, from);
    if (from && !model.empty() && value != switch_at_boot({}, from)) {
        // A contradictory reply also rules out the fallback on a later timeout.
        ports_.erase(port);
    }
    return value;
}

std::uint16_t BootSteps::came_from(std::uint32_t port, std::uint64_t entry, Clock::time_point now) {
    if (!entry) {
        return 0;
    }
    const auto it = ports_.find(port);
    if (it == ports_.end()) {
        return 0;
    }
    Step& step = it->second;
    if (now - step.at >= std::chrono::seconds(30) || (step.entry && step.entry != entry)) {
        ports_.erase(it);
        return 0;
    }
    step.entry = entry;
    return step.product;
}

}  // namespace thrustmaster
