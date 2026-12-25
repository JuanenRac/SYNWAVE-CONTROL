// =============================================================================
// SYNWAVE - include/synwave/holdover.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// How long the transmitter may go on without its external reference. A unit that never had one may transmit, with an
// alarm, unless the strict option is on (off by default; meant for DAB in a single-frequency network). A DAB or
// single-frequency profile that had one is not armed without it. Once a reference that was there is lost, the time without it and the largest estimated frequency error are
// counted and kept across restarts; past the limit of the profile, transmission stops and needs a new order. Simulation.
#pragma once

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>

#include "synwave/private_file.hpp"
#include "synwave/shared.hpp"

namespace synwave::control {

// What an expired holdover is called, as a stop cause and as an alarm.
inline constexpr const char* kHoldoverCause = shared::name(shared::StopCause::HoldoverLimit);
inline constexpr const char* kHoldoverAlarm = "CLOCK_HOLDOVER_LIMIT";

struct Profile {
    bool dab = false;
    bool sfn = false;

    constexpr bool needs_reference() const { return dab || sfn; }
};

// The limits of a unit. They are read from a private file kept outside the repository; until one is loaded nothing that
// depends on them is allowed.
struct ReferenceLimits {
    bool loaded = false;
    std::uint32_t holdover_fm_days = 0;
    std::uint32_t holdover_dab_days = 0;
    std::uint32_t recover_s = 0;
    std::uint32_t freq_limit_fm_hz = 0;
    std::uint32_t freq_limit_dab_hz = 0;
    std::uint32_t resume_max = 0;
    std::uint32_t resume_window_s = 0;
    // A choice of the unit, not one of the numbers of the file: no order to transmit until a reference was seen once.
    bool require_first_reference = false;
};

// All names are required. Zero is refused except for `resume_max`, where it forbids every resume.
inline bool parse_reference_limits(const std::string& text, ReferenceLimits& limits) {
    std::vector<std::uint32_t> v;
    if (!detail::parse_named_numbers(text,
                                     {"holdover_fm_days", "holdover_dab_days", "holdover_recover_s", "freq_limit_fm_hz",
                                      "freq_limit_dab_hz", "resume_max", "resume_window_s"},
                                     v) ||
        v[0] == 0 || v[1] == 0 || v[2] == 0 || v[3] == 0 || v[4] == 0 || v[6] == 0) {
        return false;
    }
    limits = {true, v[0], v[1], v[2], v[3], v[4], v[5], v[6], false};
    return true;
}

inline bool load_reference_limits(const std::string& path, ReferenceLimits& limits) {
    std::string text;
    return detail::read_text_file(path, text) && parse_reference_limits(text, limits);
}

// What has to survive a restart.
struct HoldoverState {
    bool had_reference = false;
    std::int64_t spent_s = 0;
    double worst_error_hz = 0.0;

    bool operator==(const HoldoverState&) const = default;
};

// Larger than any limit: what an unreadable record is taken as.
inline constexpr std::int64_t kHoldoverExhausted = std::numeric_limits<std::int64_t>::max() / 2;

inline HoldoverState exhausted_holdover() { return {true, kHoldoverExhausted, 0.0}; }

inline std::string holdover_record(const HoldoverState& state) {
    char text[128];
    std::snprintf(text, sizeof text, "holdover 1 %d %lld %.6f end\n", state.had_reference ? 1 : 0,
                  static_cast<long long>(state.spent_s), state.worst_error_hz);
    return text;
}

// A record that is missing, cut short or altered in its shape reads as exhausted: it never gives more time.
inline HoldoverState parse_holdover_record(const std::string& text) {
    std::istringstream in(text);
    std::string tag;
    std::string end;
    std::string rest;
    int version = 0;
    int had = -1;
    long long spent = -1;
    double worst = -1.0;
    if (!(in >> tag >> version >> had >> spent >> worst >> end) || (in >> rest) || tag != "holdover" || version != 1 ||
        (had != 0 && had != 1) || spent < 0 || !(worst >= 0.0) || !std::isfinite(worst) || end != "end") {
        return exhausted_holdover();
    }
    return {had == 1, spent, worst};
}

inline HoldoverState load_holdover(const std::string& path) {
    std::ifstream file(path);
    if (!file) {
        return exhausted_holdover();
    }
    std::ostringstream content;
    content << file.rdbuf();
    return parse_holdover_record(content.str());
}

// Writes beside the file and renames over it, so a cut leaves the old record or none.
inline bool save_holdover(const std::string& path, const HoldoverState& state) {
    const std::string partial = path + ".part";
    {
        std::ofstream file(partial, std::ios::trunc);
        file << holdover_record(state);
        file.flush();
        if (!file) {
            return false;
        }
    }
    return std::rename(partial.c_str(), path.c_str()) == 0;
}

class HoldoverAccount {
public:
    explicit HoldoverAccount(const ReferenceLimits& limits = {}, HoldoverState state = {}) : limits_(limits), state_(state) {}

    const ReferenceLimits& limits() const { return limits_; }

    const HoldoverState& state() const { return state_; }
    bool reference_valid() const { return valid_; }

    // `seconds` have passed with the reference as given. `error_hz` is the estimated frequency error while without it.
    // A valid reference held for `recover_s` clears the count.
    void advance(std::int64_t seconds, bool reference_valid, double error_hz = 0.0) {
        if (seconds < 0) {
            return;
        }
        valid_ = reference_valid;
        if (valid_) {
            state_.had_reference = true;
            good_s_ = seconds >= kHoldoverExhausted - good_s_ ? kHoldoverExhausted : good_s_ + seconds;
            if (limits_.loaded && good_s_ >= limits_.recover_s) {
                state_.spent_s = 0;
                state_.worst_error_hz = 0.0;
            }
            return;
        }
        good_s_ = 0;
        if (!state_.had_reference) {
            return;
        }
        state_.spent_s = seconds >= kHoldoverExhausted - state_.spent_s ? kHoldoverExhausted : state_.spent_s + seconds;
        const double error = std::fabs(error_hz);
        if (std::isfinite(error) && error > state_.worst_error_hz) {
            state_.worst_error_hz = error;
        } else if (!std::isfinite(error)) {
            state_.spent_s = kHoldoverExhausted;  // an error that cannot be estimated is not inside any limit
        }
    }

    std::int64_t limit_s(const Profile& profile) const {
        return static_cast<std::int64_t>(profile.dab ? limits_.holdover_dab_days : limits_.holdover_fm_days) * 86400;
    }

    std::int64_t remaining_s(const Profile& profile) const {
        return state_.spent_s >= limit_s(profile) ? 0 : limit_s(profile) - state_.spent_s;
    }

    bool expired(const Profile& profile) const {
        const double limit_hz = profile.dab ? limits_.freq_limit_dab_hz : limits_.freq_limit_fm_hz;
        return !limits_.loaded || remaining_s(profile) == 0 || state_.worst_error_hz > limit_hz;
    }

    // Whether a new order to transmit may be taken, and whether a transmission under way has to stop.
    bool may_arm(const Profile& profile) const {
        if (never_referenced()) {
            return limits_.loaded && !limits_.require_first_reference;
        }
        return limits_.loaded && (valid_ || (!profile.needs_reference() && !expired(profile)));
    }
    bool must_stop(const Profile& profile) const {
        if (never_referenced() && limits_.loaded) {
            return limits_.require_first_reference;
        }
        return !valid_ && expired(profile);
    }
    // No reference was ever seen: something to show as an alarm.
    bool never_referenced() const { return !valid_ && !state_.had_reference; }

    // A person orders an FM transmission to go on without reference: a new period, once the time ran out or when no more
    // than `window_s` of it is left. Never for a profile that needs a reference, and it gives no RF by itself.
    bool renew_by_order(const Profile& profile, std::int64_t window_s = 0) {
        if (!limits_.loaded || profile.needs_reference() || !state_.had_reference ||
            (!expired(profile) && remaining_s(profile) > window_s)) {
            return false;
        }
        state_.spent_s = 0;
        state_.worst_error_hz = 0.0;
        return true;
    }

private:
    ReferenceLimits limits_;
    HoldoverState state_;
    std::int64_t good_s_ = 0;
    bool valid_ = false;
};

}  // namespace synwave::control
