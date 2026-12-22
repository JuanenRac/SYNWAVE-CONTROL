// =============================================================================
// SYNWAVE - include/synwave/transmitter_twin.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "synwave/control_config.hpp"
#include "synwave/simulated_fpga_link.hpp"

namespace synwave::control {

// Faults a bench can put on the temperature sensor.
enum class SensorFault { None, Dropout, Stuck, OutOfRange };

// A reading is either available or not; an unavailable reading is never a zero.
struct Reading {
    bool valid = false;
    double celsius = 0.0;
};

struct Event {
    int tick = 0;
    std::string what;
};

// Small repeatable generator (xorshift32); the standard distributions are not the same on every platform.
class SeededRandom {
public:
    explicit SeededRandom(std::uint32_t seed) : state_(seed == 0 ? 1u : seed) {}

    std::uint32_t next() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        state_ ^= state_ << 5;
        return state_;
    }

    // In [0, 1).
    double unit() { return static_cast<double>(next() >> 8) / 16777216.0; }

private:
    std::uint32_t state_;
};

// A host twin of the transmitter: three power stages with latency, the FPGA link that mutes the RF, a heartbeat, an
// interlock and one temperature sensor. Faults are injected by the bench. Nothing here is a model of real hardware.
class TransmitterTwin {
public:
    explicit TransmitterTwin(const Config& config)
        : config_(config), random_(config.seed), temperature_(config.ambient_c) {
        link_.reset();
        link_.heartbeat();
        link_.set_interlock(true);
    }

    // One tick of the simulated world. The supervisor looks at the result afterwards.
    void advance() {
        ++tick_;
        if (telemetry_lost_) {
            link_.heartbeat_lost();
        } else {
            link_.heartbeat();
            ++heartbeat_;
        }
        for (std::size_t index = 0; index < kStageCount; ++index) {
            step_stage(static_cast<Stage>(index));
        }
        if (cooling_failure_ && stage_on(Stage::Pa)) {
            temperature_ += config_.runaway_per_tick;
        } else if (rf_active()) {
            temperature_ += config_.heat_per_tick;
        } else {
            temperature_ = std::max(config_.ambient_c, temperature_ - config_.cool_per_tick);
        }
        noise_ = (random_.unit() * 2.0 - 1.0) * config_.noise_c;
        note_mute_edge();
    }

    // --- actuators, used by the supervisor ---

    void command_stage(Stage stage, bool on) {
        StageState& state = stages_[static_cast<std::size_t>(stage)];
        const bool already = state.busy ? (state.target == on) : (state.on == on && !state.failed);
        if (already) {
            return;
        }
        state.failed = false;
        state.target = on;
        state.busy = true;
        state.remaining = config_.stage_latency_ticks;
        state.will_fail = false;
        if (on && state.fail_budget > 0) {
            --state.fail_budget;
            state.will_fail = true;
        }
    }

    void mute() {
        link_.mute();
        note_mute_edge();
    }

    bool request_unmute() {
        const bool ok = link_.request_unmute();
        note_mute_edge();
        return ok;
    }

    // --- sensors ---

    Reading temperature() const {
        const double measured = std::round((temperature_ + noise_) * 100.0) / 100.0;
        switch (sensor_fault_) {
            case SensorFault::None: return {true, measured};
            case SensorFault::Dropout: return {false, 0.0};
            case SensorFault::Stuck: return {true, stuck_value_};
            case SensorFault::OutOfRange: return {true, -999.0};
        }
        return {};
    }

    std::uint32_t heartbeat_counter() const { return heartbeat_; }
    bool interlock_closed() const { return interlock_closed_; }
    bool stage_on(Stage stage) const { return stages_[static_cast<std::size_t>(stage)].on; }
    bool stage_busy(Stage stage) const { return stages_[static_cast<std::size_t>(stage)].busy; }
    bool stage_failed(Stage stage) const { return stages_[static_cast<std::size_t>(stage)].failed; }

    // --- ground truth, for the checks of a test ---

    bool rf_active() const { return stage_on(Stage::Psu) && stage_on(Stage::Exciter) && stage_on(Stage::Pa) && !link_.muted(); }
    bool muted() const { return link_.muted(); }
    double true_temperature() const { return temperature_; }
    int tick() const { return tick_; }
    int ordering_violations() const { return violations_; }
    const std::vector<Event>& events() const { return events_; }

    // First tick that carries this event, or -1.
    int first_tick_of(std::string_view what) const {
        for (const Event& event : events_) {
            if (event.what == what) {
                return event.tick;
            }
        }
        return -1;
    }

    // --- fault injection ---

    void inject_sensor_fault(SensorFault fault) {
        if (fault == SensorFault::Stuck) {
            stuck_value_ = temperature().celsius;
        }
        sensor_fault_ = fault;
    }
    void set_telemetry_lost(bool lost) {
        telemetry_lost_ = lost;
        if (lost) {
            link_.heartbeat_lost();
            note_mute_edge();
        }
    }
    void set_interlock(bool closed) {
        interlock_closed_ = closed;
        link_.set_interlock(closed);
        note_mute_edge();
    }
    void set_cooling_failure(bool failed) { cooling_failure_ = failed; }
    // The next `count` attempts to switch this stage on fail after the usual latency.
    void fail_next_starts(Stage stage, int count) { stages_[static_cast<std::size_t>(stage)].fail_budget = count; }

private:
    struct StageState {
        bool on = false;
        bool busy = false;
        bool target = false;
        bool failed = false;
        bool will_fail = false;
        int remaining = 0;
        int fail_budget = 0;
    };

    void log(const std::string& what) { events_.push_back({tick_, what}); }

    void note_mute_edge() {
        const bool now = link_.muted();
        if (now != previous_muted_) {
            log(now ? "rf muted" : "rf unmuted");
            previous_muted_ = now;
        }
    }

    void step_stage(Stage stage) {
        StageState& state = stages_[static_cast<std::size_t>(stage)];
        if (!state.busy || --state.remaining > 0) {
            return;
        }
        state.busy = false;
        const std::string name = stage_name(stage);
        if (state.will_fail) {
            state.failed = true;
            log("stage " + name + " failed");
            return;
        }
        // A stage may only be on while every lower stage is on; breaking that is counted, not hidden.
        const std::size_t index = static_cast<std::size_t>(stage);
        for (std::size_t other = 0; other < kStageCount; ++other) {
            const bool lower_off = other < index && !stages_[other].on;
            const bool higher_on = other > index && stages_[other].on;
            if ((state.target && lower_off) || (!state.target && higher_on)) {
                ++violations_;
                log("order violation at " + name);
                break;
            }
        }
        state.on = state.target;
        log("stage " + name + (state.on ? " on" : " off"));
    }

    Config config_;
    SeededRandom random_;
    SimulatedFpgaLink link_;
    std::array<StageState, kStageCount> stages_{};
    double temperature_;
    double noise_ = 0.0;
    double stuck_value_ = 0.0;
    SensorFault sensor_fault_ = SensorFault::None;
    bool interlock_closed_ = true;
    bool telemetry_lost_ = false;
    bool cooling_failure_ = false;
    bool previous_muted_ = true;
    std::uint32_t heartbeat_ = 0;
    int tick_ = 0;
    int violations_ = 0;
    std::vector<Event> events_;
};

}  // namespace synwave::control
