// =============================================================================
// SYNWAVE - include/synwave/supervisor_console.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The simulated supervisor behind the program: a Transmitter whose conditions come from a simulated bench, all healthy
// unless a bench command breaks one. It starts disarmed; the RF is only given by "arm" followed by "activate", typed at
// its console. The socket can read the state and mute, nothing else. SIMULATED: no pin and no device is touched.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>

#include "synwave/supervisor_protocol.hpp"
#include "synwave/transmitter_state.hpp"

namespace synwave::control {

class SimulatedSupervisor {
public:
    explicit SimulatedSupervisor(const TxLimits& limits, const TxProfile& profile = {}) : tx_(limits, profile) {
        healthy_.fill(true);
    }

    const Transmitter& transmitter() const { return tx_; }

    // Start up on the first call; then one pass: fresh readings of the bench and the rules of the state machine.
    void step(std::uint64_t now_ms) {
        now_ = now_ms;
        read_bench();
        if (tx_.state() == TxState::BootSafe) {
            tx_.begin_discovery();
            tx_.discovery_done();
            tx_.self_test_done(true);
        }
        tx_.step(now_);
        if (tx_.state() == TxState::ArmPending) {
            arm_id_ = tx_.arm_tested(healthy_[static_cast<std::size_t>(Condition::InterlockOk)], now_);
        }
    }

    // One console line; the answer says what happened.
    std::string command(const std::string& line) {
        std::istringstream in(line);
        std::string word;
        std::string target;
        in >> word >> target;
        read_bench();
        if (word == "arm") {
            if (!tx_.request_arm(now_)) {
                return "refused: " + why_not();
            }
            step(now_);
            return describe();
        }
        if (word == "activate") {
            return tx_.activate(arm_id_, now_) ? describe() : "refused: " + why_not();
        }
        if (word == "stop") {
            tx_.stop();
            return describe();
        }
        if (word == "mute") {
            tx_.mute();
            return describe();
        }
        if (word == "recover") {
            return tx_.request_recovery(tx_.fault(), now_) ? describe() : "refused: no latched fault";
        }
        if (word == "break" || word == "restore") {
            for (std::size_t i = 0; i < kConditionCount; ++i) {
                if (target == condition_name(static_cast<Condition>(i))) {
                    healthy_[i] = word == "restore";
                    step(now_);
                    return describe();
                }
            }
            return "refused: unknown condition";
        }
        if (word == "state") {
            return describe();
        }
        return "commands: arm, activate, stop, mute, recover, break NAME, restore NAME, state, quit";
    }

    // The mute of the socket. The simulated RF follows the state, so it is confirmed when the state holds no RF.
    MuteResult mute() {
        tx_.mute();
        return tx_.on_air() ? MuteResult::NotMuted : MuteResult::Confirmed;
    }

    std::string state_line() const {
        return "{\"v\":1,\"status\":\"completed\",\"state\":\"" + std::string(tx_state_name(tx_.state())) +
               "\",\"rf_requested\":" + (tx_.rf_requested() ? "true" : "false") + ",\"fault\":\"" + tx_.fault() +
               "\",\"simulated\":true}\n";
    }

    std::string describe() const {
        std::string text = "SIMULATED state=" + std::string(tx_state_name(tx_.state())) + " (" + tx_.reason() + ")";
        if (!tx_.fault().empty()) {
            text += " fault=" + tx_.fault();
        }
        return text;
    }

private:
    void read_bench() {
        for (std::size_t i = 0; i < kConditionCount; ++i) {
            tx_.set(static_cast<Condition>(i), healthy_[i], now_);
        }
    }

    std::string why_not() const {
        std::string text = "state " + std::string(tx_state_name(tx_.state()));
        for (const Condition condition : tx_.blockers(now_)) {
            text += " ";
            text += condition_name(condition);
        }
        return text;
    }

    Transmitter tx_;
    std::array<bool, kConditionCount> healthy_{};
    std::uint64_t now_ = 0;
    std::uint32_t arm_id_ = 0;
};

}  // namespace synwave::control
