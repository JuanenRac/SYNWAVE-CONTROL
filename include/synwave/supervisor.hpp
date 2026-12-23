// =============================================================================
// SYNWAVE - include/synwave/supervisor.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "synwave/control_config.hpp"
#include "synwave/holdover.hpp"
#include "synwave/mute_feedback.hpp"
#include "synwave/protection.hpp"
#include "synwave/transmitter_state.hpp"
#include "synwave/transmitter_twin.hpp"

namespace synwave::control {

// The power stages as a whole. It is not the state of the transmitter: that is TxState (transmitter_state.hpp).
enum class PaStages { Off, Starting, Up, ShuttingDown };

enum class Fault {
    None, Interlock, TelemetryLost, SensorFault, OverTemperature, StageFailure, MuteFeedbackMismatch,
    PaSensor, ReflectedPower, ForwardPower, PaOverTemperature, SupplyVoltage, SupplyCurrent
};

inline const char* fault_name(Fault fault) {
    switch (fault) {
        case Fault::None: return "none";
        case Fault::Interlock: return "interlock";
        case Fault::TelemetryLost: return "telemetry_lost";
        case Fault::SensorFault: return "sensor_fault";
        case Fault::OverTemperature: return "over_temperature";
        case Fault::StageFailure: return "stage_failure";
        case Fault::MuteFeedbackMismatch: return "mute_feedback_mismatch";
        case Fault::PaSensor: return "pa_sensor";
        case Fault::ReflectedPower: return "reflected_power";
        case Fault::ForwardPower: return "forward_power";
        case Fault::PaOverTemperature: return "pa_over_temperature";
        case Fault::SupplyVoltage: return "supply_voltage";
        case Fault::SupplyCurrent: return "supply_current";
    }
    return "?";
}

// What a mute order achieved: the silence is confirmed (the link reads muted and, when the mute feedback is attached, so
// do the permission chain and the RF detector), the link reads muted but that cannot be trusted or is not confirmed yet, or
// it does not read muted.
enum class MuteResult { Confirmed, Unconfirmed, NotMuted };

// Brings the stages up and down in the configured order and keeps the RF muted whenever something it relies on is in
// doubt: an open interlock, a silent heartbeat, a sensor that is missing, stuck or out of range, a temperature that
// is too high, or a protection of the power amplifier, its supply or the RF measurement (protection.hpp). It never gives the RF on its own: that takes two orders,
// request_arm() and then activate() with the id of that arming. Every limit comes from the Config. It talks to the
// hardware only through the twin's interface.
//
// state() is one of the canonical states. This supervisor uses DISARMED_READY, ARMED_MUTED, TX_ACTIVE and
// FAULT_LATCHED; start up, configuration, ARM_PENDING and RECOVERY_CHECK (both checked inside the call here) belong
// to Transmitter. Switching the amplifier stages on and off is not a transmitter state: see pa_stages().
class Supervisor {
public:
    Supervisor(const Config& config, TransmitterTwin& twin)
        : config_(config), twin_(twin), last_heartbeat_(twin.heartbeat_counter()) {}

    // With the feedback attached, silence needs the three readings of mute_feedback.hpp. A mute order in force that they do
    // not confirm within `mute_confirm_ticks` latches Fault::MuteFeedbackMismatch and stops the transmitter, and the RF is
    // only given while they confirm the silence that precedes it. The registers must outlive the supervisor.
    void attach_mute_feedback(StatusRegisters& registers) { feedback_ = &registers; }

    // With an account attached, a new order needs what it allows for the profile, and a transmission past its holdover
    // limit is disarmed, muted, without a latched fault. Without one, a profile that needs a reference is never
    // given the RF. The account must outlive the supervisor.
    void attach_holdover(const HoldoverAccount& account) { holdover_ = &account; }

    // Power amplifier, supply and RF protections (protection.hpp). Only while off. Without them, or with limits that
    // were not loaded from a file, no power stage is started. The plant must outlive the supervisor.
    bool attach_protection(PaPlant& plant, const ProtectionLimits& limits) {
        if (fault_ != Fault::None || pa_stages_ != PaStages::Off) {
            return false;
        }
        plant_ = &plant;
        limits_ = limits;
        have_sequence_ = false;
        pa_bad_ = 0;
        plant_->set_drive_percent(0);
        return true;
    }

    // Drive given to the power amplifier: zero unless in TX_ACTIVE.
    int drive_percent() const { return drive_; }

    // What happened, oldest first, stamped with the supervision step. Only the latest kLogCapacity entries are kept.
    static constexpr std::size_t kLogCapacity = 256;
    const std::vector<Event>& log() const { return log_; }

    // Only disarmed, with the stages off or up: changing the profile means arming and activating again.
    bool set_profile(const Profile& profile) {
        if (state() != TxState::DisarmedReady || (pa_stages_ != PaStages::Off && pa_stages_ != PaStages::Up)) {
            return false;
        }
        profile_ = profile;
        return true;
    }

    // True from a stop by the holdover limit until a new activation is accepted.
    bool stopped_by_holdover() const { return holdover_stop_; }

    // A latched fault reads FAULT_LATCHED, also while the stages are still going down.
    TxState state() const { return fault_ != Fault::None ? TxState::FaultLatched : tx_; }
    PaStages pa_stages() const { return pa_stages_; }
    // The id of the arming in force, or 0.
    std::uint32_t arm_id() const { return tx_ == TxState::ArmedMuted ? arm_id_ : 0; }
    Fault fault() const { return fault_; }
    // True from an automatic inhibit until a new activation is accepted, a stop or a fault.
    bool rf_inhibited() const { return inhibited_; }
    int retries_used() const { return retries_; }
    int inhibit_count() const { return inhibit_count_; }

    // Refused unless the transmitter is off, free of a latched fault, the interlock is closed and the telemetry alive.
    bool request_start() {
        if (fault_ != Fault::None || pa_stages_ != PaStages::Off || !twin_.interlock_closed() || silent_ > 0 || !protection_allows_power()) {
            note("start refused");
            return false;
        }
        note("start accepted");
        rail_good_ = false;
        pa_stages_ = PaStages::Starting;
        index_ = 0;
        attempts_ = 0;
        retries_ = 0;
        phase_ = Phase::Command;
        return true;
    }

    // The first order, only from DISARMED_READY with the stages up, the heartbeat alive, a usable reading below the
    // inhibit limit and a link that agrees. After an automatic inhibit the reading also has to be back at the release
    // limit (hysteresis); after a mute or a trip for temperature that limit holds even across a stop, a new start or a
    // cleared fault. It gives no RF. Returns the id of the arming, or 0 when refused. The arming lasts
    // `arm_validity_ticks` and is cancelled by anything that would have refused it.
    std::uint32_t request_arm() {
        if (state() != TxState::DisarmedReady || pa_stages_ != PaStages::Up || !rf_conditions_met()) {
            note("arm refused");
            return 0;
        }
        arm_id_ = ++arms_ == 0 ? ++arms_ : arms_;
        armed_steps_ = 0;
        tx_ = TxState::ArmedMuted;
        note("armed");
        return arm_id_;
    }

    // The second order, with the id of the arming it refers to. An id is used once. The conditions are asked again; if
    // one is not met the arming is cancelled.
    bool activate(std::uint32_t arm_id) {
        if (state() != TxState::ArmedMuted || arm_id == 0 || arm_id != arm_id_) {
            note("activate refused");
            return false;
        }
        if (!rf_conditions_met() || !twin_.request_unmute()) {
            note("activate refused");
            disarm();
            return false;
        }
        note("on air");
        set_drive(limits_.foldback_min_percent);
        inhibited_ = false;
        overheated_ = false;
        holdover_stop_ = false;
        arm_id_ = 0;
        tx_ = TxState::TxActive;
        return true;
    }

    // Disarm and mute first, then switch the stages off in the configured order.
    void request_stop() {
        if (fault_ == Fault::None && (pa_stages_ == PaStages::Starting || pa_stages_ == PaStages::Up)) {
            twin_.mute();
            set_drive(0);
            disarm();
            inhibited_ = false;
            note("stop ordered");
            begin_shutdown();
        }
    }

    // Takes the RF off, in any state, and never puts it back: armed or on air it returns to DISARMED_READY, muted, until
    // a new request_arm() and activate(). The stages stay as they are (request_stop() switches them off). Asking twice is
    // harmless.
    MuteResult request_mute() {
        twin_.mute();
        set_drive(0);
        note("mute ordered");
        if (tx_ == TxState::TxActive) {
            inhibited_ = false;
        }
        disarm();
        if (!twin_.muted()) {
            return MuteResult::NotMuted;
        }
        return silent_ > 0 || !silence_confirmed_by_feedback() ? MuteResult::Unconfirmed : MuteResult::Confirmed;
    }

    // A latched fault is cleared only when its cause is gone: interlock closed, heartbeat alive, sensor usable and cool,
    // and the power amplifier readable, cool and within its release limits. It ends disarmed at most: it never arms,
    // gives the RF or starts a stage.
    bool clear_fault() {
        if (fault_ == Fault::None || pa_stages_ == PaStages::ShuttingDown) {
            return false;
        }
        if (!twin_.interlock_closed() || silent_ > 0 || !usable_ || same_ >= config_.sensor_stuck_ticks ||
            reading_.celsius > config_.temp_release_c || !silence_confirmed_by_feedback() ||
            (plant_ != nullptr && !protection_allows_power())) {
            note("fault clear refused");
            return false;
        }
        note("fault cleared");
        unconfirmed_ = 0;
        const bool up = twin_.stage_on(Stage::Psu) && twin_.stage_on(Stage::Exciter) && twin_.stage_on(Stage::Pa);
        fault_ = Fault::None;
        disarm();
        pa_stages_ = up ? PaStages::Up : PaStages::Off;
        return true;
    }

    // One supervision step, after the twin advanced.
    void step() {
        ++steps_;
        observe();
        switch (pa_stages_) {
            case PaStages::Starting:
            case PaStages::Up:
                if (fault_ != Fault::None || supervise()) {
                    break;
                }
                if (pa_stages_ == PaStages::Starting) {
                    advance_start();
                } else if (tx_ == TxState::TxActive) {
                    manage_inhibit();
                    manage_holdover();
                    manage_foldback();
                } else if (tx_ == TxState::ArmedMuted) {
                    manage_armed();
                }
                break;
            case PaStages::ShuttingDown:
                advance_shutdown();
                break;
            case PaStages::Off:
                break;
        }
        check_mute_feedback();
        if (tx_ != TxState::TxActive) {
            set_drive(0);
        }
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
            note("holdover limit");
            disarm();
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
        const bool already_latched = fault_ != Fault::None;
        fault_ = Fault::MuteFeedbackMismatch;
        note(std::string("fault ") + fault_name(fault_));
        inhibited_ = false;
        twin_.mute();
        disarm();
        if (!already_latched && (pa_stages_ == PaStages::Starting || pa_stages_ == PaStages::Up)) {
            begin_shutdown();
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
        if (plant_ != nullptr) {
            pa_ = plant_->read();
            const bool fresh = !have_sequence_ || pa_.sequence != sequence_;
            have_sequence_ = true;
            sequence_ = pa_.sequence;
            pa_bad_ = fresh && reading_present(pa_) && !reading_impossible(pa_, limits_) ? 0 : pa_bad_ + 1;
        }
    }

    void note(const std::string& what) {
        if (log_.size() == kLogCapacity) {
            log_.erase(log_.begin());
        }
        log_.push_back({steps_, what});
    }

    void set_drive(int percent) {
        if (plant_ != nullptr && percent != drive_) {
            drive_ = percent;
            plant_->set_drive_percent(percent);
        }
    }

    // A sample, asked for now, that would not trip anything and is back within the release limits.
    bool protection_allows_power() {
        if (plant_ == nullptr || !limits_.loaded || pa_bad_ > 0) {
            return false;
        }
        const PaReading now = plant_->read();
        return reading_present(now) && !reading_impossible(now, limits_) && now.temp_c <= limits_.pa_temp_release_c &&
               now.reflected_w <= limits_.reflected_release_w && now.forward_w < limits_.forward_trip_w &&
               now.rail_v <= limits_.pa_rail_max_v && now.current_a <= limits_.pa_current_max_a;
    }

    bool protection_allows_rf() const {
        return plant_ != nullptr && limits_.loaded && pa_bad_ == 0 && pa_.temp_c < limits_.pa_temp_foldback_c &&
               pa_.reflected_w < limits_.reflected_foldback_w && pa_.rail_v >= limits_.pa_rail_min_v &&
               pa_.rail_v <= limits_.pa_rail_max_v;
    }

    // The trip that the latest sample asks for, or Fault::None.
    Fault protection_trip() const {
        if (reading_present(pa_)) {
            if (reading_impossible(pa_, limits_)) {
                return Fault::PaSensor;
            }
            if (pa_.reflected_w >= limits_.reflected_trip_w) {
                return Fault::ReflectedPower;
            }
            if (pa_.forward_w >= limits_.forward_trip_w) {
                return Fault::ForwardPower;
            }
            if (pa_.temp_c >= limits_.pa_temp_trip_c) {
                return Fault::PaOverTemperature;
            }
            if (pa_.rail_v > limits_.pa_rail_max_v || (rail_good_ && pa_.rail_v < limits_.pa_rail_min_v)) {
                return Fault::SupplyVoltage;
            }
            if (pa_.current_a > limits_.pa_current_max_a) {
                return Fault::SupplyCurrent;
            }
        }
        return pa_bad_ >= limits_.reading_stale_ticks ? Fault::PaSensor : Fault::None;
    }

    // Less drive while the reflected power or the temperature is high, more only once both are back at their release
    // limits. In between the drive holds.
    void manage_foldback() {
        if (plant_ == nullptr || tx_ != TxState::TxActive || pa_bad_ > 0) {
            return;
        }
        int next = drive_;
        if (pa_.reflected_w >= limits_.reflected_foldback_w || pa_.temp_c >= limits_.pa_temp_foldback_c) {
            next = std::max(limits_.foldback_min_percent, drive_ - limits_.foldback_step_percent);
        } else if (pa_.reflected_w <= limits_.reflected_release_w && pa_.temp_c <= limits_.pa_temp_release_c) {
            next = std::min(100, drive_ + limits_.foldback_step_percent);
        }
        if (next < drive_) {
            note("foldback drive " + std::to_string(next));
        }
        set_drive(next);
    }

    // True when a fault was raised.
    bool supervise() {
        const bool pa_up = twin_.stage_on(Stage::Pa);
        if (!twin_.interlock_closed()) {
            raise(Fault::Interlock, true);
            return true;
        }
        if (silent_ >= config_.heartbeat_timeout_ticks) {
            raise(Fault::TelemetryLost, pa_stages_ == PaStages::Starting);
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
        if (plant_ != nullptr && (pa_up || twin_.stage_on(Stage::Psu))) {
            const Fault trip = protection_trip();
            if (trip != Fault::None) {
                raise(trip, true);
                return true;
            }
        }
        return false;
    }

    void raise(Fault fault, bool shutdown) {
        fault_ = fault;
        note(std::string("fault ") + fault_name(fault));
        inhibited_ = false;
        twin_.mute();
        set_drive(0);
        disarm();
        if (shutdown) {
            begin_shutdown();
        }
    }

    void begin_shutdown() {
        rail_good_ = false;
        pa_stages_ = PaStages::ShuttingDown;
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
        pa_stages_ = PaStages::Off;
        note("stages off");
    }

    // The supply counts as up only once its rail reads inside the window; the next stage waits for it.
    bool stage_ready(Stage stage) {
        if (!twin_.stage_on(stage)) {
            return false;
        }
        if (stage != Stage::Psu || plant_ == nullptr) {
            return true;
        }
        rail_good_ = pa_bad_ == 0 && pa_.rail_v >= limits_.pa_rail_min_v && pa_.rail_v <= limits_.pa_rail_max_v;
        return rail_good_;
    }

    void advance_start() {
        if (index_ >= config_.startup_order.size()) {
            pa_stages_ = PaStages::Up;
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
                if (stage_ready(stage)) {
                    ++index_;
                    attempts_ = 0;
                    phase_ = Phase::Command;
                    if (index_ >= config_.startup_order.size()) {
                        pa_stages_ = PaStages::Up;
                        note("ready");
                    }
                } else if (twin_.stage_on(stage)) {
                    if (waited_ >= config_.stage_timeout_ticks) {
                        raise(Fault::SupplyVoltage, true);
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

    // Whether arming, or activating, would be accepted now.
    bool rf_conditions_met() {
        return silent_ == 0 && twin_.interlock_closed() && usable_ && silence_confirmed_by_feedback() &&
               protection_allows_rf() && reference_allows_an_order() && reading_.celsius < config_.temp_inhibit_c &&
               (!(inhibited_ || overheated_) || reading_.celsius <= config_.temp_release_c);
    }

    void disarm() {
        tx_ = TxState::DisarmedReady;
        arm_id_ = 0;
    }

    bool too_hot() const { return usable_ && reading_.celsius >= config_.temp_inhibit_c; }
    bool readings_in_doubt() const { return !usable_ || too_hot() || (plant_ != nullptr && pa_bad_ > 0); }

    // Mute and disarm: the RF returns only through a new request_arm() and activate().
    void inhibit() {
        inhibited_ = true;
        note("rf inhibited");
        overheated_ = overheated_ || too_hot();
        ++inhibit_count_;
        twin_.mute();
        disarm();
    }

    // On air: inhibit when the temperature is high or a reading is in doubt, or when the link muted on its own (a short
    // heartbeat gap).
    void manage_inhibit() {
        if (readings_in_doubt() || twin_.muted()) {
            inhibit();
        }
    }

    // Armed and muted: what would refuse the arming cancels it, and so does time.
    void manage_armed() {
        manage_holdover();
        if (tx_ != TxState::ArmedMuted) {
            return;
        }
        if (readings_in_doubt()) {
            inhibit();
        } else if (!rf_conditions_met()) {
            note("arm cancelled");
            disarm();
        } else if (++armed_steps_ > config_.arm_validity_ticks) {
            note("arm expired");
            disarm();
        }
    }

    Config config_;
    TransmitterTwin& twin_;
    PaPlant* plant_ = nullptr;
    ProtectionLimits limits_{};
    PaReading pa_{};
    std::uint32_t sequence_ = 0;
    bool have_sequence_ = false;
    bool rail_good_ = false;
    int pa_bad_ = 0;
    int drive_ = 0;
    int steps_ = 0;
    std::vector<Event> log_;
    StatusRegisters* feedback_ = nullptr;
    int unconfirmed_ = 0;
    const HoldoverAccount* holdover_ = nullptr;
    Profile profile_{};
    bool holdover_stop_ = false;
    TxState tx_ = TxState::DisarmedReady;  // DisarmedReady, ArmedMuted or TxActive; a fault is in fault_
    PaStages pa_stages_ = PaStages::Off;
    std::uint32_t arms_ = 0;
    std::uint32_t arm_id_ = 0;
    int armed_steps_ = 0;
    Fault fault_ = Fault::None;
    Phase phase_ = Phase::Command;
    Reading reading_{};
    std::uint32_t last_heartbeat_;
    double last_value_ = 0.0;
    bool have_last_ = false;
    bool usable_ = false;
    bool inhibited_ = false;
    bool overheated_ = false;  // only an accepted activate() clears it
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
