#pragma once

// Where a wheel's steering sits in its input reports, by its report
// descriptor: Simulation Steering or, as on most wheels, Generic Desktop X.
// The force feedback thread reads it directly for damping between frames.

#include "report_descriptor.h"

#include <optional>

struct SteeringAxis {
    std::uint8_t report_id = 0;
    bool numbered = false;
    std::uint32_t bit_offset = 0;
    std::uint32_t size = 0;
    std::int32_t logical_min = 0;
    std::int32_t logical_max = 0;
    std::size_t report_length = 0;
};

std::optional<SteeringAxis> steering_axis(const ReportDescriptor& descriptor);
// The axis from one input report, -1 to 1 over its logical range; nothing
// if the report isn't the one it's in.
std::optional<double> read_steering(const SteeringAxis& axis, const Bytes& report);
