// =============================================================================
// SYNWAVE - include/synwave/resume_gate.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Whether a resume after a mains cut would be allowed. It only answers: nothing here, and nothing in this repository,
// gives the RF back without a new order. The option is off unless set, and the "local only" lock stops it; a lock that
// cannot be read counts as set.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "synwave/holdover.hpp"

namespace synwave::control {

enum class LocalOnlyLock { Unreadable, Set, Clear };

// Every default forbids.
struct ResumeInputs {
    bool option_enabled = false;
    bool boot_after_mains_cut = false;  // not a restart, a watchdog, an update or a fault
    bool was_on_air = false;
    bool no_fault = false;
    bool interlock_closed = false;
    LocalOnlyLock lock = LocalOnlyLock::Unreadable;
    bool reference_warmed_up = false;  // only asked of a profile that needs a reference
    bool peer_silent = false;          // true when there is no peer, or the peer is confirmed silent
};

// Wait: a profile that needs a reference stays silent until it has one, without spending an attempt.
enum class ResumeVerdict { Refused, Wait, Allowed };

// `attempts_s` are the times, in seconds, of the resumes already made.
inline ResumeVerdict may_resume(const ResumeInputs& in, const Profile& profile, const HoldoverAccount& holdover,
                                const std::vector<std::int64_t>& attempts_s, std::int64_t now_s) {
    const ReferenceLimits& limits = holdover.limits();
    if (!limits.loaded || !in.option_enabled || !in.boot_after_mains_cut || !in.was_on_air || !in.no_fault || !in.interlock_closed ||
        in.lock != LocalOnlyLock::Clear || !in.peer_silent) {
        return ResumeVerdict::Refused;
    }
    std::size_t recent = 0;
    for (const std::int64_t at : attempts_s) {
        // A time ahead of now means the clock cannot be trusted: it counts.
        if (at > now_s || now_s - at < static_cast<std::int64_t>(limits.resume_window_s)) {
            ++recent;
        }
    }
    if (recent >= static_cast<std::size_t>(limits.resume_max)) {
        return ResumeVerdict::Refused;
    }
    if (profile.needs_reference()) {
        return holdover.reference_valid() && in.reference_warmed_up ? ResumeVerdict::Allowed : ResumeVerdict::Wait;
    }
    return !holdover.reference_valid() && holdover.expired(profile) ? ResumeVerdict::Refused : ResumeVerdict::Allowed;
}

}  // namespace synwave::control
