// =============================================================================
// SYNWAVE - include/synwave/decision_loop.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// One turn of the decision: the order to mute first, then the state machine. A turn has a deadline: when it comes later
// than that (or time goes backwards) the readings were not watched, so the heartbeat counts as lost: armed or on air the
// fault latches, while arming it is cancelled, and no heartbeat is given for that turn. Time comes from the caller.
// Simulation only: nothing here drives a pin, and the hardware watchdogs act without any of this.
#pragma once

#include <atomic>
#include <cstdint>

#include "synwave/transmitter_state.hpp"

namespace synwave::control {

class DecisionLoop {
public:
    // Without a deadline (0) every turn after the first is late.
    DecisionLoop(Transmitter& transmitter, std::uint32_t deadline_ms) : tx_(transmitter), deadline_ms_(deadline_ms) {}

    // May be called from another thread: it only leaves a mark that the next turn takes first.
    void request_mute() { mute_requested_.store(true); }

    // True when the heartbeats may be given: the turn came in time and the state machine was evaluated.
    bool turn(std::uint64_t now_ms) {
        const bool late = turned_ && (now_ms < last_ms_ || now_ms - last_ms_ > deadline_ms_);
        turned_ = true;
        last_ms_ = now_ms;
        if (late) {
            ++late_turns_;
            tx_.heartbeat_lost();
        }
        if (mute_requested_.exchange(false)) {
            tx_.mute();
        }
        tx_.step(now_ms);
        return !late;
    }

    std::uint32_t late_turns() const { return late_turns_; }

private:
    Transmitter& tx_;
    std::uint32_t deadline_ms_;
    std::atomic<bool> mute_requested_{false};
    bool turned_ = false;
    std::uint64_t last_ms_ = 0;
    std::uint32_t late_turns_ = 0;
};

}  // namespace synwave::control
