// =============================================================================
// SYNWAVE - include/synwave/dac_thermal.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Silence when the converter module is too hot: above 85 degrees it is not usable, and neither is it without a reading
// or with one that is not a temperature. Once over, it stays out until it is back at the release figure. It only takes
// away: a module that cools down arms nothing. The figures are proposals, not measured. SIMULATED: no sensor is read.
#pragma once

#include <optional>

namespace synwave::control {

inline constexpr double kDacMuteAboveC = 85.0;
inline constexpr double kDacReleaseC = 80.0;

class DacThermalGuard {
public:
    // A reading, or none. Returns whether the module may be used.
    bool sample(std::optional<double> celsius) {
        if (!celsius || !(*celsius >= -55.0 && *celsius <= 200.0)) {  // also refuses a value that is not a number
            usable_ = false;
            return usable_;
        }
        if (*celsius > kDacMuteAboveC) {
            hot_ = true;
        } else if (*celsius <= kDacReleaseC) {
            hot_ = false;
        }
        usable_ = !hot_;
        return usable_;
    }

    // False until a first reading.
    bool usable() const { return usable_; }
    bool hot() const { return hot_; }

private:
    bool usable_ = false;
    bool hot_ = false;
};

}  // namespace synwave::control
