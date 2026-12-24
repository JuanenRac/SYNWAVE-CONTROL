// =============================================================================
// SYNWAVE - include/synwave/load_shed.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Switches off, in order, what is not needed to stay on air when power runs short: first the service USB, then the
// colour LEDs of the front. They come back one at a time, in the reverse order, as they were. The reference outputs
// (10 MHz and 1PPS) are not among the loads this can name, and nothing here touches the RF. It is for slow sags: a fast
// fall is left to the hardware. A missing reading changes nothing. The thresholds are read from a private file; without
// it nothing is switched. It follows the host model of SYNWAVE-POWER. Simulation.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "synwave/private_file.hpp"

namespace synwave::control {

// In the order they are switched off.
enum class ShedLoad { ServiceUsb = 0, FrontLeds = 1 };
inline constexpr std::size_t kShedLoadCount = 2;

class ShedSwitches {
public:
    virtual ~ShedSwitches() = default;
    virtual bool on(ShedLoad load) const = 0;
    // False: it could not be written; it is tried again.
    virtual bool set(ShedLoad load, bool on) = 0;
};

// The service USB is off until a person switches it on.
class SimulatedShedSwitches final : public ShedSwitches {
public:
    bool on(ShedLoad load) const override { return on_[static_cast<std::size_t>(load)]; }
    bool set(ShedLoad load, bool on) override {
        if (fail) {
            return false;
        }
        on_[static_cast<std::size_t>(load)] = on;
        return true;
    }
    bool fail = false;  // a bench fault: writes are not taken

private:
    bool on_[kShedLoadCount] = {false, true};
};

struct ShedLimits {
    bool loaded = false;
    std::uint32_t start_below_mv = 0;
    std::uint32_t start_below_ms = 0;
    std::uint32_t start_above_load_pct = 0;  // of the limit of the busiest supply branch
    std::uint32_t start_load_ms = 0;
    std::uint32_t copy_wait_ms = 0;
    std::uint32_t next_step_ms = 0;
    std::uint32_t restore_above_mv = 0;
    std::uint32_t restore_below_load_pct = 0;
    std::uint32_t restore_hold_ms = 0;
};

// All names are required. Switching off and coming back need a gap between them.
inline bool parse_shed_limits(const std::string& text, ShedLimits& limits) {
    std::vector<std::uint32_t> v;
    if (!detail::parse_named_numbers(text,
                                     {"start_below_mv", "start_below_ms", "start_above_load_pct", "start_load_ms", "copy_wait_ms",
                                      "next_step_ms", "restore_above_mv", "restore_below_load_pct", "restore_hold_ms"},
                                     v) ||
        v[0] == 0 || v[0] >= v[6] || v[7] == 0 || v[7] >= v[2]) {
        return false;
    }
    limits = {true, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]};
    return true;
}

inline bool load_shed_limits(const std::string& path, ShedLimits& limits) {
    std::string text;
    return detail::read_text_file(path, text) && parse_shed_limits(text, limits);
}

class LoadShedder {
public:
    explicit LoadShedder(const ShedLimits& limits = {}) : limits_(limits) {}

    // How many loads are off: 0, 1 (service USB) or 2 (and the front LEDs).
    std::size_t level() const { return level_; }

    // One reading: the input voltage and the busiest branch as a percentage of its limit.
    void sample(ShedSwitches& switches, std::uint64_t now_ms, std::optional<std::uint32_t> input_mv,
                std::optional<std::uint32_t> load_pct, bool copying) {
        if (!limits_.loaded) {
            return;
        }
        const bool low = input_mv && *input_mv < limits_.start_below_mv;
        const bool busy = load_pct && *load_pct > limits_.start_above_load_pct;
        const bool good = input_mv && load_pct && *input_mv > limits_.restore_above_mv && *load_pct < limits_.restore_below_load_pct;
        since(low_since_, low, now_ms);
        since(busy_since_, busy, now_ms);
        since(good_since_, good, now_ms);
        const bool shortage = (low_since_ && now_ms - *low_since_ >= limits_.start_below_ms) ||
                              (busy_since_ && now_ms - *busy_since_ >= limits_.start_load_ms);
        if (shortage && level_ < kShedLoadCount) {
            if (level_ == 0 && copying) {
                // A copy being written to the service USB gets a limited time to finish.
                since(copy_since_, true, now_ms);
                if (now_ms - *copy_since_ < limits_.copy_wait_ms) {
                    return;
                }
            } else if (level_ > 0 && now_ms - stepped_at_ < limits_.next_step_ms) {
                return;
            }
            const auto load = static_cast<ShedLoad>(level_);
            const bool was_on = switches.on(load);
            if (switches.set(load, false)) {
                was_on_[level_++] = was_on;
                step_taken(now_ms);
            }
            return;
        }
        if (!shortage) {
            copy_since_.reset();
        }
        if (level_ > 0 && good_since_ && now_ms - (*good_since_ > stepped_at_ ? *good_since_ : stepped_at_) >= limits_.restore_hold_ms &&
            switches.set(static_cast<ShedLoad>(level_ - 1), was_on_[level_ - 1])) {
            --level_;
            step_taken(now_ms);
        }
    }

private:
    static void since(std::optional<std::uint64_t>& from, bool holds, std::uint64_t now_ms) {
        if (!holds) {
            from.reset();
        } else if (!from) {
            from = now_ms;
        }
    }

    void step_taken(std::uint64_t now_ms) {
        stepped_at_ = now_ms;
        copy_since_.reset();
    }

    ShedLimits limits_;
    std::size_t level_ = 0;
    bool was_on_[kShedLoadCount] = {false, false};
    std::optional<std::uint64_t> low_since_;
    std::optional<std::uint64_t> busy_since_;
    std::optional<std::uint64_t> good_since_;
    std::optional<std::uint64_t> copy_since_;
    std::uint64_t stepped_at_ = 0;
};

}  // namespace synwave::control
