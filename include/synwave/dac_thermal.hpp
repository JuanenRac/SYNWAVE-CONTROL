// =============================================================================
// SYNWAVE - include/synwave/dac_thermal.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Silence when the converter module is too hot: above 85 degrees it is not usable, and neither is it without a reading
// or with one that is not a temperature. Once over, it stays out until it is back at the release figure. It only takes
// away: a module that cools down arms nothing. A unit may set both figures from a private file, only downwards: the cut
// never above the factory 85 and the release at least 5 degrees under the cut. The figures are proposals, not measured.
// SIMULATED: no sensor is read.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "synwave/private_file.hpp"

namespace synwave::control {

inline constexpr std::uint32_t kDacMuteAboveC = 85;   // factory, and the highest there is
inline constexpr std::uint32_t kDacReleaseC = 80;     // factory
inline constexpr std::uint32_t kDacMinHysteresisC = 5;

struct DacThermalLimits {
    std::uint32_t mute_above_c = kDacMuteAboveC;
    std::uint32_t release_c = kDacReleaseC;

    bool valid() const {
        return mute_above_c <= kDacMuteAboveC && mute_above_c >= kDacMinHysteresisC &&
               release_c <= mute_above_c - kDacMinHysteresisC;
    }
};

// `dac_mute_above_c` and `dac_release_c`, both. A file that is not that, or a figure out of range, changes nothing: the
// limits given stay, and false says so.
inline bool parse_dac_thermal_limits(const std::string& text, DacThermalLimits& limits) {
    std::vector<std::uint32_t> v;
    if (!detail::parse_named_numbers(text, {"dac_mute_above_c", "dac_release_c"}, v)) {
        return false;
    }
    const DacThermalLimits asked{v[0], v[1]};
    if (!asked.valid()) {
        return false;
    }
    limits = asked;
    return true;
}

class DacThermalGuard {
public:
    // Limits out of range are not taken: the factory ones stay.
    explicit DacThermalGuard(const DacThermalLimits& limits = {})
        : limits_(limits.valid() ? limits : DacThermalLimits{}) {}

    const DacThermalLimits& limits() const { return limits_; }

    // A reading, or none. Returns whether the module may be used.
    bool sample(std::optional<double> celsius) {
        if (!celsius || !(*celsius >= -55.0 && *celsius <= 200.0)) {  // also refuses a value that is not a number
            usable_ = false;
            return usable_;
        }
        if (*celsius > limits_.mute_above_c) {
            hot_ = true;
        } else if (*celsius <= limits_.release_c) {
            hot_ = false;
        }
        usable_ = !hot_;
        return usable_;
    }

    // False until a first reading.
    bool usable() const { return usable_; }
    bool hot() const { return hot_; }

private:
    DacThermalLimits limits_;
    bool usable_ = false;
    bool hot_ = false;
};

}  // namespace synwave::control
