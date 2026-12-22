// =============================================================================
// SYNWAVE - include/synwave/supervisor.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "synwave/control_config.hpp"
#include "synwave/holdover.hpp"
#include "synwave/mute_feedback.hpp"
#include "synwave/transmitter_twin.hpp"

namespace synwave::control {

enum class State { Off, Starting, Ready, OnAir, ShuttingDown, Faulted };

enum class Fault { None, Interlock, TelemetryLost, SensorFault, OverTemperature, StageFailure, MuteFeedbackMismatch };

// What a mute order achieved: the silence is confirmed (the link reads muted and, when the mute feedback is attached, so
// do the permission chain and the RF detector), the link reads muted but that cannot be trusted or is not confirmed yet, or
// it does not read muted.
enum class MuteResult { Confirmed, Unconfirmed, NotMuted };

// Brings the stages up and down in the configured order and keeps the RF muted whenever something it relies on is in
// doubt: an open interlock, a silent heartbeat, a sensor that is missing, stuck or out of range, or a temperature that
// is too high. It never asks for the RF on its own: only request_on_air() does. Every limit comes from the Config. It talks to the hardware only through the twin's interface.
class Supervisor {
public:
    Supervisor(const Config& config, TransmitterTwin& twin)
        : config_(config), twin_(twin), last_heartbeat_(twin.heartbeat_counter()) {}

    // With the feedback attached, silence needs the three readings of mute_feedback.hpp. A mute order in force that they do
    // not confirm within `mute_confirm_ticks` latches Fault::MuteFeedbackMismatch and stops the transmitter, and the RF is
    // only given while they confirm the silence that precedes it. The registers must outlive the supervisor.
    void attach_mute_feedback(StatusRegisters& registers) { feedback_ = &registers; }

    // With an account attached, a new order needs what it allows for the profile, and a transmission past its holdover
    // limit goes back to Ready, muted, without a latched fault. Without one, a profile that needs a reference is never
    // given the RF. The account must outlive the supervisor.
    void attach_holdover(const HoldoverAccount& account) { holdover_ = &account; }

    // Only while off or ready: changing the profile on air means stopping and ordering the RF again.
    bool set_profile(const Profile& profile) {
        if (state_ != State::Off && state_ != State::Ready) {
            return false;
        }
        profile_ = profile;
        return true;
    }

    // True from a stop by the holdover limit until a new order is accepted.
    bool stopped_by_holdover() const { return holdover_stop_; }

    State state() const { return state_; }
    Fault fault() const { return fault_; }
    // True from an automatic inhibit until a new request for the RF is accepted, a stop or a fault.
    bool rf_inhibited() const { return inhibited_; }
    int retries_used() const { return retries_; }
    int inhibit_count() const { return inhibit_count_; }

    // Refused unless the transmitter is off, free of a latched fault, the interlock is closed and the telemetry alive.
    bool request_start() {
        if (state_ != State::Off || !twin_.interlock_closed() || silent_ > 0) {
            return false;
        }
        state_ = State::Starting;
        index_ = 0;
        attempts_ = 0;
        retries_ = 0;
        phase_ = Phase::Command;
        return true;
    }

    // Only from Ready, with the heartbeat alive, a usable reading below the inhibit limit and a link that agrees. After
    // an automatic inhibit the reading also has to be back at the release limit (hysteresis). After a mute or a trip for
    // temperature that limit holds even across a stop, a new start or a cleared fault.
    bool request_on_air() {
        if (state_ != State::Ready || silent_ > 0 || !usable_ || !silence_confirmed_by_feedback() ||
            !reference_allows_an_order() ||
            reading_.celsius >= config_.temp_inhibit_c ||
            ((inhibited_ || overheated_) && reading_.celsius > config_.temp_release_c)) {
            return false;
        }
        if (!twin_.request_unmute()) {
            return false;
        }
        inhibited_ = false;
        overheated_ = false;
        holdover_stop_ = false;
        state_ = State::OnAir;
        return true;
    }

    // Mute first, then switch the stages off in the configured order.
    void request_stop() {
        if (state_ == State::Starting || state_ == State::Ready || state_ == State::OnAir) {
            twin_.mute();
            inhibited_ = false;
            begin_shutdown();
        }
    }

    // Takes the RF off, in any state, and never puts it back: from OnAir it returns to Ready, muted, until a new
    // request_on_air(). The stages stay as they are (request_stop() switches them off). Asking twice is harmless.
    MuteResult request_mute() {
        twin_.mute();
        if (state_ == State::OnAir) {
            state_ = State::Ready;
            inhibited_ = false;
        }
        if (!twin_.muted()) {
            return MuteResult::NotMuted;
        }
        return silent_ > 0 || !silence_confirmed_by_feedback() ? MuteResult::Unconfirmed : MuteResult::Confirmed;
    }

    // A latched fault is cleared only when its cause is gone: interlock closed, heartbeat alive, sensor usable and cool.
    bool clear_fault() {
        if (state_ != State::Faulted) {
            return false;
        }
        if (!twin_.interlock_closed() || silent_ > 0 || !usable_ || same_ >= config_.sensor_stuck_ticks ||
            reading_.celsius > config_.temp_release_c || !silence_confirmed_by_feedback()) {
            return false;
        }
        unconfirmed_ = 0;
        const bool up = twin_.stage_on(Stage::Psu) && twin_.stage_on(Stage::Exciter) && twin_.stage_on(Stage::Pa);
        fault_ = Fault::None;
        state_ = up ? State::Ready : State::Off;
        return true;
    }

    // One supervision step, after the twin advanced.
    void step() {
        observe();
        switch (state_) {
            case State::Starting:
            case State::Ready:
            case State::OnAir:
                if (supervise()) {
                    break;
                }
                if (state_ == State::Starting) {
                    advance_start();
                } else if (state_ == State::OnAir) {
                    manage_inhibit();
                    manage_holdover();
                }
                break;
            case State::ShuttingDown:
                advance_shutdown();
                break;
            case State::Off:
            case State::Faulted:
                break;
        }
        check_mute_feedback();
    }

private:
    enum class Phase { Command, Wait, Backoff };

    bool reference_allows_an_order() const {
        return holdover_ == nullptr ? !profile_.needs_reference() : holdover_->may_arm(profile_);
    }

    void manage_holdover() {
        if (holdover_ != nullptr && holdover_->must_stop(profile_)) {
            twin_.mute();
            holdover_stop_ = true;
            state_ = State::Ready;
        }
    }

    // True without attached feedback: the link is then the only reading there is.
    bool silence_confirmed_by_feedback() const {
        return feedback_ == nullptr || read_silence(*feedback_, twin_.muted()) == Silence::Confirmed;
    }

    // A mute order in force has `mute_confirm_ticks` to be confirmed. A mismatch outranks any other latched fault.
    void check_mute_feedback() {
        if (!twin_.muted() || silence_confirmed_by_feedback()) {
            unconfirmed_ = 0;
            return;
        }
        if (fault_ == Fault::MuteFeedbackMismatch || ++unconfirmed_ <= config_.mute_confirm_ticks) {
            return;
        }
        fault_ = Fault::MuteFeedbackMismatch;
        inhibited_ = false;
        twin_.mute();
        if (state_ == State::Starting || state_ == State::Ready || state_ == State::OnAir) {
            begin_shutdown();
        } else if (state_ == State::Off) {
            state_ = State::Faulted;
        }
    }

    void observe() {
        const std::uint32_t heartbeat = twin_.heartbeat_counter();
        if (heartbeat != last_heartbeat_) {
            last_heartbeat_ = heartbeat;
            silent_ = 0;
        } else {
            ++silent_;
        }
        reading_ = twin_.temperature();
        usable_ = reading_.valid && reading_.celsius >= config_.sensor_min_c && reading_.celsius <= config_.sensor_max_c;
        bad_ = usable_ ? 0 : bad_ + 1;
        same_ = (reading_.valid && have_last_ && reading_.celsius == last_value_) ? same_ + 1 : 0;
        have_last_ = reading_.valid;
        last_value_ = reading_.celsius;
    }

    // True when a fault was raised.
    bool supervise() {
        const bool pa_up = twin_.stage_on(Stage::Pa);
        if (!twin_.interlock_closed()) {
            raise(Fault::Interlock, true);
            return true;
        }
        if (silent_ >= config_.heartbeat_timeout_ticks) {
            raise(Fault::TelemetryLost, state_ == State::Starting);
            return true;
        }
        if (pa_up && (bad_ >= config_.sensor_stale_ticks || same_ >= config_.sensor_stuck_ticks)) {
            raise(Fault::SensorFault, true);
            return true;
        }
        if (pa_up && usable_ && reading_.celsius >= config_.temp_trip_c) {
            overheated_ = true;
            raise(Fault::OverTemperature, true);
            return true;
        }
        return false;
    }

    void raise(Fault fault, bool shutdown) {
        fault_ = fault;
        inhibited_ = false;
        twin_.mute();
        if (shutdown) {
            begin_shutdown();
        } else {
            state_ = State::Faulted;
        }
    }

    void begin_shutdown() {
        state_ = State::ShuttingDown;
        shutdown_index_ = 0;
    }

    void advance_shutdown() {
        while (shutdown_index_ < config_.shutdown_order.size()) {
            const Stage stage = config_.shutdown_order[shutdown_index_];
            if (twin_.stage_busy(stage)) {
                return;
            }
            if (twin_.stage_on(stage)) {
                twin_.command_stage(stage, false);
                return;
            }
            ++shutdown_index_;
        }
        state_ = fault_ == Fault::None ? State::Off : State::Faulted;
    }

    void advance_start() {
        if (index_ >= config_.startup_order.size()) {
            state_ = State::Ready;
            return;
        }
        const Stage stage = config_.startup_order[index_];
        switch (phase_) {
            case Phase::Command:
                twin_.command_stage(stage, true);
                waited_ = 0;
                phase_ = Phase::Wait;
                break;
            case Phase::Wait:
                ++waited_;
                if (twin_.stage_on(stage)) {
                    ++index_;
                    attempts_ = 0;
                    phase_ = Phase::Command;
                    if (index_ >= config_.startup_order.size()) {
                        state_ = State::Ready;
                    }
                } else if (twin_.stage_failed(stage) || waited_ >= config_.stage_timeout_ticks) {
                    if (attempts_ < config_.max_start_retries) {
                        ++attempts_;
                        ++retries_;
                        backoff_ = config_.retry_backoff_ticks;
                        phase_ = Phase::Backoff;
                    } else {
                        raise(Fault::StageFailure, true);
                    }
                }
                break;
            case Phase::Backoff:
                if (--backoff_ <= 0) {
                    phase_ = Phase::Command;
                }
                break;
        }
    }

    // Mute when the temperature is high or the reading is in doubt, or when the link muted on its own (a short heartbeat
    // gap), and go back to Ready: the RF returns only through a new request_on_air().
    void manage_inhibit() {
        const bool hot = usable_ && reading_.celsius >= config_.temp_inhibit_c;
        if (!usable_ || hot || twin_.muted()) {
            inhibited_ = true;
            overheated_ = overheated_ || hot;
            ++inhibit_count_;
            twin_.mute();
            state_ = State::Ready;
        }
    }

    Config config_;
    TransmitterTwin& twin_;
    StatusRegisters* feedback_ = nullptr;
    int unconfirmed_ = 0;
    const HoldoverAccount* holdover_ = nullptr;
    Profile profile_{};
    bool holdover_stop_ = false;
    State state_ = State::Off;
    Fault fault_ = Fault::None;
    Phase phase_ = Phase::Command;
    Reading reading_{};
    std::uint32_t last_heartbeat_;
    double last_value_ = 0.0;
    bool have_last_ = false;
    bool usable_ = false;
    bool inhibited_ = false;
    bool overheated_ = false;  // only an accepted request_on_air() clears it
    std::size_t index_ = 0;
    std::size_t shutdown_index_ = 0;
    int silent_ = 0;
    int bad_ = 0;
    int same_ = 0;
    int attempts_ = 0;
    int waited_ = 0;
    int backoff_ = 0;
    int retries_ = 0;
    int inhibit_count_ = 0;
};

}  // namespace synwave::control
