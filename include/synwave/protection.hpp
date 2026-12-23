// =============================================================================
// SYNWAVE - include/synwave/protection.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Limits and readings of the protections of the power amplifier, of its supply rail and of the RF measurement, as the
// supervisor uses them. The limits of a unit are read from a private file kept outside the repository; every key is
// required and until such a file is loaded no power stage is started. A reading that is missing, repeated or not
// possible is never read as a good one. These are software protections: they do not replace the hardware cut.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>

#include "synwave/private_file.hpp"

namespace synwave::control {

struct ProtectionLimits {
    bool loaded = false;
    // RF, in watts: foldback from reflected_foldback_w, recovery at or below reflected_release_w, trip at the trip value.
    double reflected_release_w = 0.0;
    double reflected_foldback_w = 0.0;
    double reflected_trip_w = 0.0;
    double forward_trip_w = 0.0;
    // Power amplifier temperature, degrees Celsius, and the range its sensor can give.
    double pa_temp_release_c = 0.0;
    double pa_temp_foldback_c = 0.0;
    double pa_temp_trip_c = 0.0;
    double pa_temp_min_valid_c = 0.0;
    double pa_temp_max_valid_c = 0.0;
    // Supply rail of the power amplifier.
    double pa_rail_min_v = 0.0;
    double pa_rail_max_v = 0.0;
    double pa_current_max_a = 0.0;
    // Steps without a new, readable sample before the fault is latched.
    int reading_stale_ticks = 0;
    // Drive: the RF starts at the minimum and moves one step per supervision step.
    int foldback_step_percent = 0;
    int foldback_min_percent = 0;
};

// `key = number` lines with # comments. Every key exactly once and nothing else: anything less, or limits that do not
// agree with each other, loads nothing and leaves `limits` as it was.
inline bool parse_protection_limits(const std::string& text, ProtectionLimits& limits) {
    struct Entry {
        const char* name;
        double value;
        bool seen;
    };
    Entry entries[] = {{"reflected_release_w", 0, false},   {"reflected_foldback_w", 0, false},
                       {"reflected_trip_w", 0, false},      {"forward_trip_w", 0, false},
                       {"pa_temp_release_c", 0, false},     {"pa_temp_foldback_c", 0, false},
                       {"pa_temp_trip_c", 0, false},        {"pa_temp_min_valid_c", 0, false},
                       {"pa_temp_max_valid_c", 0, false},   {"pa_rail_min_v", 0, false},
                       {"pa_rail_max_v", 0, false},         {"pa_current_max_a", 0, false},
                       {"reading_stale_ticks", 0, false},   {"foldback_step_percent", 0, false},
                       {"foldback_min_percent", 0, false}};
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        const std::size_t hash = line.find('#');
        const std::string content = detail::trim(hash == std::string::npos ? line : line.substr(0, hash));
        if (content.empty()) {
            continue;
        }
        const std::size_t equals = content.find('=');
        if (equals == std::string::npos) {
            return false;
        }
        const std::string name = detail::trim(content.substr(0, equals));
        Entry* found = nullptr;
        for (Entry& entry : entries) {
            if (name == entry.name) {
                found = &entry;
            }
        }
        if (found == nullptr || found->seen || !detail::to_double(detail::trim(content.substr(equals + 1)), found->value)) {
            return false;
        }
        found->seen = true;
    }
    for (const Entry& entry : entries) {
        if (!entry.seen) {
            return false;
        }
    }
    const auto whole = [](double v, double low, double high) { return v >= low && v <= high && v == std::floor(v); };
    const auto v = [&entries](int i) { return entries[i].value; };
    if (!(v(0) >= 0 && v(0) < v(1) && v(1) < v(2) && v(3) > 0 && v(7) < v(4) && v(4) < v(5) && v(5) < v(6) &&
          v(6) < v(8) && v(9) > 0 && v(9) < v(10) && v(11) > 0 && whole(v(12), 1, 1000000) && whole(v(13), 1, 100) &&
          whole(v(14), 1, 100))) {
        return false;
    }
    limits = {true,  v(0),  v(1),  v(2),  v(3),  v(4),  v(5), v(6), v(7),
              v(8),  v(9),  v(10), v(11), static_cast<int>(v(12)), static_cast<int>(v(13)), static_cast<int>(v(14))};
    return true;
}

inline bool load_protection_limits(const std::string& path, ProtectionLimits& limits) {
    std::string text;
    return detail::read_text_file(path, text) && parse_protection_limits(text, limits);
}

// One sample of the power amplifier: the RF measurement, the temperature and the supply rail.
struct PaReading {
    bool valid = false;
    bool overload = false;       // the RF measurement input is saturated: its figures mean nothing
    std::uint32_t sequence = 0;  // changes with every new sample
    double forward_w = 0.0;
    double reflected_w = 0.0;
    double temp_c = 0.0;
    double rail_v = 0.0;
    double current_a = 0.0;
};

// How the supervisor reaches the power amplifier: it reads it and it sets how much drive it gets, 0 to 100 percent.
class PaPlant {
public:
    virtual ~PaPlant() = default;
    virtual PaReading read() = 0;
    virtual void set_drive_percent(int percent) = 0;
};

// There is a sample with numbers in it.
inline bool reading_present(const PaReading& r) {
    return r.valid && !r.overload && std::isfinite(r.forward_w) && std::isfinite(r.reflected_w) &&
           std::isfinite(r.temp_c) && std::isfinite(r.rail_v) && std::isfinite(r.current_a);
}

// No working sensor can give these numbers. Only meaningful for a sample that is present.
inline bool reading_impossible(const PaReading& r, const ProtectionLimits& limits) {
    return r.forward_w < 0 || r.reflected_w < 0 || r.reflected_w > r.forward_w || r.rail_v < 0 || r.current_a < 0 ||
           r.temp_c < limits.pa_temp_min_valid_c || r.temp_c > limits.pa_temp_max_valid_c;
}

}  // namespace synwave::control
