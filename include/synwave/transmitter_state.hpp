// =============================================================================
// SYNWAVE - include/synwave/transmitter_state.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The state of the transmitter: thirteen states, the conditions the RF depends on (each with its age) and the two orders
// it takes to be on air, arm and then activate. A condition counts only while it reads true and fresh: what is missing,
// old or false is not met. Going down is always allowed; nothing here gives the RF back on its own. Time comes from the
// caller. The ages and the time limits are read from a private file; until one is loaded nothing arms. Simulation only:
// nothing here drives a pin, and the hardware cut acts without any of this.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "synwave/private_file.hpp"

namespace synwave::control {

enum class TxState {
    BootSafe, Discovery, SelfTest, DisarmedReady, ConfigStaging, ConfigValidating, ConfigPreparing, ConfigCommitting,
    ArmPending, ArmedMuted, TxActive, FaultLatched, RecoveryCheck
};

inline const char* tx_state_name(TxState state) {
    switch (state) {
        case TxState::BootSafe: return "BOOT_SAFE";
        case TxState::Discovery: return "DISCOVERY";
        case TxState::SelfTest: return "SELF_TEST";
        case TxState::DisarmedReady: return "DISARMED_READY";
        case TxState::ConfigStaging: return "CONFIG_STAGING";
        case TxState::ConfigValidating: return "CONFIG_VALIDATING";
        case TxState::ConfigPreparing: return "CONFIG_PREPARING";
        case TxState::ConfigCommitting: return "CONFIG_COMMITTING";
        case TxState::ArmPending: return "ARM_PENDING";
        case TxState::ArmedMuted: return "ARMED_MUTED";
        case TxState::TxActive: return "TX_ACTIVE";
        case TxState::FaultLatched: return "FAULT_LATCHED";
        case TxState::RecoveryCheck: return "RECOVERY_CHECK";
    }
    return "?";
}

enum class Condition : std::size_t {
    SystemReady, ConfigValid, SignalReady, FpgaReady, DacReady, ClocksValid, ReferenceOk, PaReady, CoolingOk,
    RfPathValid, WatchdogOk, InterlockOk
};
inline constexpr std::size_t kConditionCount = 12;

inline const char* condition_name(Condition condition) {
    constexpr const char* names[kConditionCount] = {"SYSTEM_READY", "CONFIG_VALID", "SIGNAL_READY", "FPGA_READY",
                                                    "DAC_READY",    "CLOCKS_VALID", "REFERENCE_OK", "PA_READY",
                                                    "COOLING_OK",   "RF_PATH_VALID", "WATCHDOG_OK", "INTERLOCK_OK"};
    const auto index = static_cast<std::size_t>(condition);
    return index < kConditionCount ? names[index] : "?";
}

// What the profile does not use is not applicable; only the profile says so, never a reading.
struct TxProfile {
    bool uses_pa = true;
    bool uses_reference = true;

    bool applies(Condition condition) const {
        if (condition == Condition::PaReady || condition == Condition::CoolingOk) {
            return uses_pa;
        }
        return condition != Condition::ReferenceOk || uses_reference;
    }
};

struct TxLimits {
    bool loaded = false;
    std::uint32_t slow_age_ms = 0;       // system, configuration, signal, amplifier, cooling, reference, interlock
    std::uint32_t fast_age_ms = 0;       // FPGA, DAC, clocks, RF path, watchdog
    std::uint32_t arm_timeout_ms = 0;    // to finish arming
    std::uint32_t arm_validity_ms = 0;   // armed without an order to activate
    std::uint32_t recovery_clear_ms = 0; // the cause has to stay away this long
    std::uint32_t recovery_timeout_ms = 0;

    std::uint32_t age_of(Condition condition) const {
        switch (condition) {
            case Condition::FpgaReady:
            case Condition::DacReady:
            case Condition::ClocksValid:
            case Condition::RfPathValid:
            case Condition::WatchdogOk: return fast_age_ms;
            default: return slow_age_ms;
        }
    }
};

inline bool parse_tx_limits(const std::string& text, TxLimits& limits) {
    std::vector<std::uint32_t> v;
    if (!detail::parse_named_numbers(text,
                                     {"slow_age_ms", "fast_age_ms", "arm_timeout_ms", "arm_validity_ms",
                                      "recovery_clear_ms", "recovery_timeout_ms"},
                                     v)) {
        return false;
    }
    for (const std::uint32_t one : v) {
        if (one == 0) {
            return false;
        }
    }
    if (v[4] >= v[5]) {
        return false;
    }
    limits = {true, v[0], v[1], v[2], v[3], v[4], v[5]};
    return true;
}

inline bool load_tx_limits(const std::string& path, TxLimits& limits) {
    std::string text;
    return detail::read_text_file(path, text) && parse_tx_limits(text, limits);
}

class Transmitter {
public:
    explicit Transmitter(const TxLimits& limits = {}, const TxProfile& profile = {})
        : limits_(limits), profile_(profile) {}

    TxState state() const { return state_; }
    // The RF permission is asked of the hardware only while armed or on air.
    bool rf_requested() const { return state_ == TxState::ArmedMuted || state_ == TxState::TxActive; }
    bool on_air() const { return state_ == TxState::TxActive; }
    // The first cause of the latched fault; empty without one.
    const std::string& fault() const { return fault_; }
    // Why the last change happened.
    const std::string& reason() const { return reason_; }
    std::uint32_t config_generation() const { return generation_; }

    // A reading of one condition at `now_ms`.
    void set(Condition condition, bool value, std::uint64_t now_ms) {
        const auto index = static_cast<std::size_t>(condition);
        if (index < kConditionCount) {
            readings_[index] = {true, value, now_ms};
        }
    }

    bool met(Condition condition, std::uint64_t now_ms) const {
        if (!profile_.applies(condition)) {
            return true;
        }
        const Reading& r = readings_[static_cast<std::size_t>(condition)];
        return limits_.loaded && r.seen && r.value && r.at <= now_ms && now_ms - r.at <= limits_.age_of(condition);
    }

    // Every condition that is not met, in the order of the list. `signal` is only asked to arm and to activate.
    std::vector<Condition> blockers(std::uint64_t now_ms, bool signal = true) const {
        std::vector<Condition> out;
        for (std::size_t i = 0; i < kConditionCount; ++i) {
            const auto condition = static_cast<Condition>(i);
            if ((signal || condition != Condition::SignalReady) && !met(condition, now_ms)) {
                out.push_back(condition);
            }
        }
        return out;
    }

    // Start up: BOOT_SAFE, DISCOVERY, SELF_TEST, DISARMED_READY. A failed self test latches.
    bool begin_discovery() { return move(TxState::BootSafe, TxState::Discovery, "outputs safe"); }
    bool discovery_done() { return move(TxState::Discovery, TxState::SelfTest, "inventory read"); }
    bool self_test_done(bool passed) {
        if (state_ != TxState::SelfTest) {
            return false;
        }
        if (!passed) {
            latch("SELF_TEST");
        } else if (!fault_.empty()) {
            enter(TxState::FaultLatched, "a fault was latched before the restart");
        } else {
            enter(TxState::DisarmedReady, "self test passed");
        }
        return true;
    }

    // A restart: back to BOOT_SAFE with nothing prepared or armed. A latched fault stays.
    void restart() {
        arm_id_ = 0;
        readings_ = {};
        enter(TxState::BootSafe, "restart");
    }

    // The first order. Accepted only from DISARMED_READY with every condition met.
    bool request_arm(std::uint64_t now_ms) {
        if (state_ != TxState::DisarmedReady || !blockers(now_ms).empty()) {
            return false;
        }
        since_ = now_ms;
        enter(TxState::ArmPending, "arm ordered");
        return true;
    }

    // The result of the test of the safety loop made while arming. Returns the id of this arming, or 0.
    std::uint32_t arm_tested(bool loop_dropped_and_returned, std::uint64_t now_ms) {
        step(now_ms);
        if (state_ != TxState::ArmPending) {
            return 0;
        }
        if (!loop_dropped_and_returned) {
            enter(TxState::DisarmedReady, "the safety loop does not drop");
            return 0;
        }
        since_ = now_ms;
        arm_id_ = ++arms_ == 0 ? ++arms_ : arms_;
        enter(TxState::ArmedMuted, "armed");
        return arm_id_;
    }

    // The second order, with the id of the arming it refers to. An id is used once.
    bool activate(std::uint32_t arm_id, std::uint64_t now_ms) {
        step(now_ms);
        if (state_ != TxState::ArmedMuted || arm_id == 0 || arm_id != arm_id_ || !blockers(now_ms).empty()) {
            return false;
        }
        arm_id_ = 0;
        enter(TxState::TxActive, "activate ordered");
        return true;
    }

    // "Now": takes the RF off from any state, never refused. A latched fault stays latched.
    void mute(const std::string& why = "mute ordered") {
        if (state_ == TxState::ArmPending || state_ == TxState::ArmedMuted || state_ == TxState::TxActive) {
            arm_id_ = 0;
            enter(TxState::DisarmedReady, why);
        }
    }

    void stop() { mute("stop ordered"); }

    // The heartbeat of the control computer. Armed or on air it latches; while arming it only cancels.
    void heartbeat_lost() {
        if (rf_requested()) {
            latch("HEARTBEAT");
        } else if (state_ == TxState::ArmPending) {
            enter(TxState::DisarmedReady, "heartbeat lost while arming");
        }
    }

    // A fault found by anyone: RF off and latched, from any state. The first cause is kept.
    void latch(const std::string& cause) {
        arm_id_ = 0;
        if (fault_.empty()) {
            fault_ = cause.empty() ? "UNKNOWN" : cause;
        }
        enter(TxState::FaultLatched, "fault");
    }

    // Recovery needs the person to name the first cause seen; it ends in DISARMED_READY at most.
    bool request_recovery(const std::string& seen_cause, std::uint64_t now_ms) {
        if (state_ != TxState::FaultLatched || !limits_.loaded || seen_cause != fault_) {
            return false;
        }
        since_ = now_ms;
        clear_since_ = now_ms;
        enter(TxState::RecoveryCheck, "recovery ordered");
        return true;
    }

    // Configuration as one transaction, only with the RF off.
    bool config_begin(std::uint32_t transaction) {
        if (transaction == 0 || !move(TxState::DisarmedReady, TxState::ConfigStaging, "configuration staged")) {
            return false;
        }
        transaction_ = transaction;
        return true;
    }

    // STAGING to VALIDATING to PREPARING to COMMITTING.
    bool config_next(std::uint32_t transaction) {
        if (transaction != transaction_ || !config_open()) {
            return false;
        }
        const TxState next = state_ == TxState::ConfigStaging      ? TxState::ConfigValidating
                             : state_ == TxState::ConfigValidating ? TxState::ConfigPreparing
                                                                   : TxState::ConfigCommitting;
        enter(next, "configuration step");
        return true;
    }

    // Refused once committing: from there only the read back ends it.
    bool config_abort(std::uint32_t transaction) {
        if (transaction != transaction_ || !config_open()) {
            return false;
        }
        enter(TxState::DisarmedReady, "configuration aborted");
        return true;
    }

    bool config_read_back(std::uint32_t transaction, bool matches) {
        if (transaction != transaction_ || state_ != TxState::ConfigCommitting) {
            return false;
        }
        if (matches) {
            ++generation_;
            enter(TxState::DisarmedReady, "configuration applied");
        } else {
            latch("CONFIG_READBACK");
        }
        return true;
    }

    // Applies what the passing of time and the latest readings ask for.
    void step(std::uint64_t now_ms) {
        switch (state_) {
            case TxState::ArmPending:
                if (!blockers(now_ms).empty()) {
                    enter(TxState::DisarmedReady, "a condition was lost while arming");
                } else if (now_ms - since_ > limits_.arm_timeout_ms) {
                    enter(TxState::DisarmedReady, "arming took too long");
                }
                break;
            case TxState::ArmedMuted:
            case TxState::TxActive: supervise(now_ms); break;
            case TxState::RecoveryCheck: check_recovery(now_ms); break;
            default: break;
        }
    }

private:
    struct Reading {
        bool seen = false;
        bool value = false;
        std::uint64_t at = 0;
    };

    bool config_open() const {
        return state_ == TxState::ConfigStaging || state_ == TxState::ConfigValidating ||
               state_ == TxState::ConfigPreparing;
    }

    // Armed or on air. A lost reference is a normal stop (its time without reference is counted by holdover.hpp, which
    // is what feeds REFERENCE_OK); the signal is only asked to arm and to activate; anything else latches.
    void supervise(std::uint64_t now_ms) {
        const std::vector<Condition> lost = blockers(now_ms, false);
        for (const Condition condition : lost) {
            if (condition != Condition::ReferenceOk) {
                latch(condition_name(condition));
                return;
            }
        }
        if (!lost.empty()) {
            arm_id_ = 0;
            enter(TxState::DisarmedReady, "REFERENCE_OK");
        } else if (state_ == TxState::ArmedMuted && now_ms - since_ > limits_.arm_validity_ms) {
            arm_id_ = 0;
            enter(TxState::DisarmedReady, "the arming expired");
        }
    }

    // What has to be healthy to leave a fault; the signal, the amplifier and the reference are asked again to arm.
    void check_recovery(std::uint64_t now_ms) {
        constexpr Condition needed[] = {Condition::SystemReady, Condition::FpgaReady,   Condition::DacReady,
                                        Condition::ClocksValid, Condition::RfPathValid, Condition::WatchdogOk,
                                        Condition::InterlockOk};
        for (const Condition condition : needed) {
            if (!met(condition, now_ms)) {
                clear_since_ = now_ms;
            }
        }
        if (now_ms - clear_since_ >= limits_.recovery_clear_ms) {
            fault_.clear();
            enter(TxState::DisarmedReady, "recovered");
        } else if (now_ms - since_ > limits_.recovery_timeout_ms) {
            enter(TxState::FaultLatched, "the cause is still there");
        }
    }

    bool move(TxState from, TxState to, const char* why) {
        if (state_ != from) {
            return false;
        }
        enter(to, why);
        return true;
    }

    void enter(TxState to, const std::string& why) {
        state_ = to;
        reason_ = why;
    }

    TxLimits limits_;
    TxProfile profile_;
    TxState state_ = TxState::BootSafe;
    std::array<Reading, kConditionCount> readings_{};
    std::string fault_;
    std::string reason_ = "power on";
    std::uint64_t since_ = 0;
    std::uint64_t clear_since_ = 0;
    std::uint32_t arms_ = 0;
    std::uint32_t arm_id_ = 0;
    std::uint32_t transaction_ = 0;
    std::uint32_t generation_ = 0;
};

}  // namespace synwave::control
