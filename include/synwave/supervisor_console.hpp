// =============================================================================
// SYNWAVE - include/synwave/supervisor_console.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The simulated supervisor behind the program: a Transmitter whose conditions come from a simulated bench, all healthy
// unless a bench command breaks one. It starts disarmed; the RF is only given by "arm" followed by "activate", typed at
// its console. The socket can read the state and mute; it takes "arm" and "activate" only when the program is started for it. With a state directory the latched fault and the
// last configuration outlive a restart; arming and transmission never do. SIMULATED: no pin and no device is touched.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <sstream>
#include <string>

#include "synwave/blackbox.hpp"
#include "synwave/config_coordinator.hpp"
#include "synwave/continuity.hpp"
#include "synwave/dac_thermal.hpp"
#include "synwave/decision_loop.hpp"
#include "synwave/fan_service.hpp"
#include "synwave/level_ceiling.hpp"
#include "synwave/load_shed.hpp"
#include "synwave/state_store.hpp"
#include "synwave/supervisor_protocol.hpp"
#include "synwave/transmitter_state.hpp"

namespace synwave::control {

// The fans of the simulated bench.
inline constexpr std::size_t kSimulatedFans = 4;

// The limits of the services beside the transmitter. Not loaded: hours are counted and nothing else happens.
struct ServiceLimits {
    FanLimits fans;
    ShedLimits shed;
    ContinuityOptions continuity{};  // everything off
    BootCause boot_cause = BootCause::Unknown;
    BlackBoxLimits blackbox{};
    DacThermalLimits dac{};  // factory: cut above 85, release at 80
};

class SimulatedSupervisor {
public:
    // `state_dir` has to exist; empty: nothing is kept.
    explicit SimulatedSupervisor(const TxLimits& limits, const TxProfile& profile = {}, const std::string& state_dir = {},
                                 const ServiceLimits& services = {})
        : tx_(limits, profile),
          loop_(tx_, limits.fast_age_ms),
          config_(tx_, {simulated_part()}),
          arm_validity_ms_(limits.arm_validity_ms),
          fans_(kSimulatedFans, services.fans),
          shed_(services.shed),
          dac_thermal_(services.dac),
          continuity_(services.continuity),
          peer_(services.continuity, 0),
          uses_reference_(profile.uses_reference) {
        healthy_.fill(true);
        if (!state_dir.empty()) {
            store_ = std::make_unique<StateStore>(state_dir);
            StoredState stored;
            const LoadStatus status = store_->load(stored);
            if (status == LoadStatus::Loaded) {
                config_.restore(stored);
                applied_ = stored.document;
                kept_fault_ = stored.fault;
                kept_revision_ = stored.revision;
            }
            restore_after_restart(tx_, status, stored);
            ceiling_store_ = std::make_unique<StateStore>(state_dir, "ceiling");
            load_ceiling();
            fan_store_ = std::make_unique<StateStore>(state_dir, "fans");
            StoredState hours;
            const LoadStatus fans_status = fan_store_->load(hours);
            if (fans_status == LoadStatus::Loaded) {
                fans_.restore(hours.document);
            } else if (fans_status == LoadStatus::Damaged) {
                fans_.forget();
            }
            resume_ = std::make_unique<ResumeAdvisor>(state_dir, continuity_);
            resume_->boot(services.boot_cause);
            blackbox_ = std::make_unique<BlackBox>(state_dir + "/blackbox", services.blackbox);
        }
        seen_fault_ = tx_.fault();
    }

    const Transmitter& transmitter() const { return tx_; }

    // Nothing may be armed while no ceiling of the output level is stored. On unless switched off; a damaged record
    // blocks arming in any case.
    void require_ceiling(bool required) { ceiling_required_ = required; }

    // Writes what is pending of the fan hours and of the black box; for a clean end of the program.
    void flush() {
        keep_fans(true);
        if (blackbox_ != nullptr) {
            blackbox_->flush();
        }
        if (resume_ != nullptr) {
            resume_->clean_shutdown();
        }
    }

    // The time of day in seconds, for what has to be counted across restarts. Without it the time of the run is used.
    void set_wall_clock(std::int64_t seconds) { wall_s_ = seconds; }

    // Sets or clears the keep mark of a black box capture.
    bool keep_capture(const std::string& id, bool kept) { return blackbox_ != nullptr && blackbox_->mark(id, kept); }

    // What the other unit says of itself. It only changes what is offered and shown.
    std::string peer_order(const PeerReport& report) {
        peer_.report(report, seconds());
        peer_seen_ = true;
        return detail::supervisor_answer("completed", "noted");
    }

    // What is offered after a mains cut and as the reserve, and the black box. An offer is only information.
    std::string continuity_line() {
        read_bench();
        const Offer resume = resume_offer();
        const Offer standby = standby_offer();
        const auto word = [](bool value) { return std::string(value ? "true" : "false"); };
        return "{\"v\":1,\"status\":\"completed\",\"resume\":\"" + std::string(offer_name(resume.state)) +
               "\",\"resume_reason\":\"" + resume.reason +
               "\",\"was_on_air_at_cut\":" + word(resume_ != nullptr && resume_->was_on_air_at_cut()) +
               ",\"standby\":\"" + offer_name(standby.state) + "\",\"standby_reason\":\"" + standby.reason +
               "\",\"peer_alarm\":\"" + (peer_watched() ? peer_.alarm(seconds()) : std::string()) +
               "\",\"blackbox_last\":\"" + (blackbox_ != nullptr ? blackbox_->last_id() : std::string()) +
               "\",\"blackbox_capturing\":" + word(blackbox_ != nullptr && blackbox_->capturing()) +
               ",\"blackbox_write_errors\":" + std::to_string(blackbox_ != nullptr ? blackbox_->write_errors() : 0) +
               ",\"simulated\":true}\n";
    }

    // Start up on the first call; then one pass: fresh readings of the bench and the rules of the state machine.
    void step(std::uint64_t now_ms) {
        // A clock that goes back adds no time.
        const std::uint64_t elapsed = stepped_ && now_ms > now_ ? now_ms - now_ : 0;
        stepped_ = true;
        now_ = now_ms;
        read_bench();
        if (tx_.state() == TxState::BootSafe) {
            tx_.begin_discovery();
            tx_.discovery_done();
            tx_.self_test_done(true);
        }
        loop_.turn(now_);
        if (resume_ != nullptr) {
            resume_offer();  // the settling time runs although nobody asks
            resume_->observe(tx_.on_air(), seconds());
        }
        if (tx_.state() == TxState::ArmPending) {
            arm_id_ = tx_.arm_tested(healthy_[static_cast<std::size_t>(Condition::InterlockOk)], now_);
        }
        shed_.sample(switches_, now_, input_mv_, load_pct_, copying_);
        fans_.advance(elapsed, fan_rpm_, alarm_active());
        keep();
        keep_fans(false);
        record_blackbox();
    }

    // One console line; the answer says what happened.
    std::string command(const std::string& line) {
        std::istringstream in(line);
        std::string word;
        std::string target;
        in >> word >> target;
        read_bench();
        if (word == "ceiling") {
            std::string third;
            in >> third;
            return set_ceiling(target, third == "raise");
        }
        if (word == "arm") {
            if (ceiling_blocks()) {
                return "refused: no level ceiling";
            }
            if (!tx_.request_arm(now_)) {
                return "refused: " + why_not();
            }
            step(now_);
            return describe();
        }
        if (word == "activate") {
            if (!tx_.activate(arm_id_, now_)) {
                return "refused: " + why_not();
            }
            note_on_air();
            return describe();
        }
        if (word == "continuity") {
            return continuity_line();
        }
        if (word == "local-only" && (target == "on" || target == "off")) {
            local_only_ = target == "on";
            return describe();
        }
        if (word == "peer") {
            PeerReport report;
            std::uint32_t values[4] = {};
            std::string rest[4];
            rest[0] = target;
            in >> rest[1] >> rest[2] >> rest[3];
            std::string revision;
            in >> revision;
            for (int i = 0; i < 4; ++i) {
                if (!number(rest[i], values[i]) || values[i] > 1) {
                    return "refused: peer ON_AIR FAILED MUTED LOCAL_ONLY REVISION";
                }
            }
            if (!number(revision, report.config_revision)) {
                return "refused: peer ON_AIR FAILED MUTED LOCAL_ONLY REVISION";
            }
            report.on_air = values[0] == 1;
            report.failed = values[1] == 1;
            report.muted_confirmed = values[2] == 1;
            report.local_only = values[3] == 1;
            peer_order(report);
            return describe();
        }
        if (word == "blackbox-keep" || word == "blackbox-free") {
            return keep_capture(target, word == "blackbox-keep") ? describe() : "refused: unknown capture";
        }
        if (word == "stop") {
            cancel_resume();
            tx_.stop();
            return describe();
        }
        if (word == "mute") {
            cancel_resume();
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
        if (word == "config") {
            const ConfigResult result = config_.apply(target);
            keep();
            return result == ConfigResult::Applied ? describe() : "refused: state " + std::string(tx_state_name(tx_.state()));
        }
        if (word == "state") {
            return describe();
        }
        if (word == "dac-temp") {
            std::uint32_t celsius = 0;
            if (target == "unread") {
                dac_celsius_.reset();
            } else if (number(target, celsius)) {
                dac_celsius_ = celsius;
            } else {
                return "refused: dac-temp CELSIUS, or dac-temp unread";
            }
            step(now_);
            return describe();
        }
        if (word == "supply") {
            std::string load;
            in >> load;
            if (target == "unread") {
                input_mv_.reset();
                load_pct_.reset();
                return describe();
            }
            std::uint32_t mv = 0;
            std::uint32_t pct = 0;
            if (!number(target, mv) || !number(load, pct)) {
                return "refused: supply MILLIVOLTS LOAD_PERCENT, or supply unread";
            }
            input_mv_ = mv;
            load_pct_ = pct;
            return describe();
        }
        if (word == "usb" || word == "copy") {
            if (target != "on" && target != "off") {
                return "refused: on or off";
            }
            if (word == "copy") {
                copying_ = target == "on";
            } else if (shed_.level() > 0) {
                return "refused: loads are switched off to save power";
            } else if (!switches_.set(ShedLoad::ServiceUsb, target == "on")) {
                return "refused: not written";
            }
            return describe();
        }
        if (word == "fan" || word == "fan-reset") {
            std::uint32_t fan = 0;
            std::string rest;
            std::getline(in, rest);
            if (!number(target, fan) || fan == 0 || fan > fans_.count()) {
                return "refused: unknown fan";
            }
            if (word == "fan-reset") {
                if (!fans_.reset(fan - 1, rest)) {
                    return "refused: a reason is needed";
                }
                keep_fans(false);
                return describe();
            }
            const std::string value = detail::trim(rest);
            std::uint32_t rpm = 0;
            if (value == "unread") {
                fan_rpm_[fan - 1].reset();
            } else if (number(value, rpm)) {
                fan_rpm_[fan - 1] = rpm;
            } else {
                return "refused: fan NUMBER RPM, or fan NUMBER unread";
            }
            return describe();
        }
        if (word == "fan-test") {
            const bool started = fans_.order_test(alarm_active());
            keep_fans(false);
            return started ? describe() : "refused: fan test " + std::string(fan_test_name(fans_.test()));
        }
        return "commands: arm, activate, stop, mute, recover, break NAME, restore NAME, config TEXT, state, "
               "dac-temp CELSIUS, supply MV PERCENT, usb on|off, copy on|off, fan N RPM, fan-test, fan-reset N REASON, "
               "ceiling DBM [raise], continuity, local-only on|off, peer ON_AIR FAILED MUTED LOCAL_ONLY REVISION, "
               "blackbox-keep ID, blackbox-free ID, quit";
    }

    // The mute of the socket. The simulated RF follows the state, so it is confirmed when the state holds no RF.
    MuteResult mute() {
        cancel_resume();
        loop_.request_mute();
        loop_.turn(now_);
        keep();
        return tx_.on_air() ? MuteResult::NotMuted : MuteResult::Confirmed;
    }

    // The first order over the socket: the same as "arm" at the console. A refusal names the state and what is missing.
    std::string arm_order() {
        read_bench();
        if (ceiling_blocks()) {
            return detail::supervisor_answer("rejected", "no level ceiling");
        }
        if (!tx_.request_arm(now_)) {
            return detail::supervisor_answer("rejected", why_not());
        }
        step(now_);
        if (tx_.state() != TxState::ArmedMuted) {
            return detail::supervisor_answer("rejected", why_not());
        }
        return "{\"v\":1,\"status\":\"completed\",\"reason\":\"armed\",\"arm_id\":" + std::to_string(arm_id_) +
               ",\"expires_in_ms\":" + std::to_string(arm_validity_ms_) + "}\n";
    }

    // The second order, only with the number of the arming that is in force.
    std::string activate_order(std::uint32_t arm_id) {
        read_bench();
        if (!tx_.activate(arm_id, now_)) {
            return detail::supervisor_answer("rejected", why_not());
        }
        keep();
        note_on_air();
        return detail::supervisor_answer("completed", "on air");
    }

    // The ceiling over the socket: the same rules as "ceiling" at the console. A program that does not take the orders
    // of a person towards the air over its socket (`raise_taken` false) only lets it go down from there.
    std::string ceiling_order(int tenths, bool raise, bool raise_taken) {
        read_bench();
        if (raise && !raise_taken) {
            return detail::supervisor_answer("rejected", "raising the ceiling is not taken over this socket");
        }
        const std::string said = set_ceiling(level_text(tenths), raise);
        const std::string refused = "refused: ";
        if (said.rfind(refused, 0) == 0) {
            return detail::supervisor_answer("rejected", said.substr(refused.size()));
        }
        return detail::supervisor_answer("completed", said.find("(not saved)") == std::string::npos ? "ceiling stored"
                                                                                                    : "ceiling taken, not saved");
    }

    // The three readings of a mute are simulated from the state: the permission is there while the RF is asked for.
    std::string state_line() const {
        const auto word = [](bool value) { return std::string(value ? "true" : "false"); };
        return "{\"v\":1,\"status\":\"completed\",\"state\":\"" + std::string(tx_state_name(tx_.state())) +
               "\",\"rf_requested\":" + word(tx_.rf_requested()) + ",\"fault\":\"" + tx_.fault() +
               "\",\"command_mute\":" + word(!tx_.on_air()) + ",\"rf_permit\":" + word(tx_.rf_requested()) +
               ",\"rf_silent\":" + word(!tx_.on_air()) + ",\"config_revision\":" + std::to_string(config_.revision()) +
               ",\"state_saved\":" + word(!save_failed_) + ",\"level_ceiling_dbm\":" +
               (ceiling_tenths_ ? level_text(*ceiling_tenths_) : std::string("null")) + ",\"blockers\":\"" + blocker_names() + "\"," + service_fields() + ",\"simulated\":true}\n";
    }

    std::string describe() const {
        std::string text = "SIMULATED state=" + std::string(tx_state_name(tx_.state())) + " (" + tx_.reason() + ")";
        if (!tx_.fault().empty()) {
            text += " fault=" + tx_.fault();
        }
        return text;
    }

private:
    std::int64_t seconds() const { return wall_s_ ? *wall_s_ : static_cast<std::int64_t>(now_ / 1000); }

    bool peer_watched() const { return peer_seen_ || continuity_.standby_unit; }

    Offer resume_offer() {
        if (resume_ == nullptr) {
            return {OfferState::Off, "no state directory"};
        }
        const TxState state = tx_.state();
        ResumeConditions conditions;
        conditions.no_fault = tx_.fault().empty();
        conditions.interlock_closed = healthy_[static_cast<std::size_t>(Condition::InterlockOk)];
        conditions.lock = local_only_ ? LocalOnlyLock::Set : LocalOnlyLock::Clear;
        conditions.reference_ok = healthy_[static_cast<std::size_t>(Condition::ReferenceOk)];
        conditions.needs_reference = uses_reference_;
        conditions.peer_silent = !peer_watched() || peer_.peer_silent(seconds());
        conditions.ready = (state == TxState::DisarmedReady || state == TxState::ArmPending || state == TxState::ArmedMuted) &&
                           tx_.blockers(now_).empty() && !ceiling_blocks();
        return resume_->advise(conditions, seconds());
    }

    Offer standby_offer() {
        StandbyConditions own;
        own.ready = tx_.state() == TxState::DisarmedReady && tx_.blockers(now_).empty() && !ceiling_blocks();
        own.lock = local_only_ ? LocalOnlyLock::Set : LocalOnlyLock::Clear;
        own.config_revision = config_.revision();
        // The simulated bench: the changeover switch is on this side and the other unit is not heard on air.
        own.switch_on_own_side = true;
        own.peer_signal_absent = true;
        own.reference_ok = healthy_[static_cast<std::size_t>(Condition::ReferenceOk)];
        own.needs_reference = uses_reference_;
        return peer_.advise(own, seconds());
    }

    // An activation takes the standing offer at once, so that a cut right after it still finds the unit on air.
    void note_on_air() {
        if (resume_ != nullptr) {
            resume_->observe(true, seconds());
        }
    }

    void cancel_resume() {
        if (resume_ != nullptr) {
            resume_->cancel();
        }
    }

    void record_blackbox() {
        if (blackbox_ == nullptr) {
            return;
        }
        std::string line = state_line();
        line.pop_back();
        blackbox_->sample(now_, line);
        if (!tx_.fault().empty() && seen_fault_.empty()) {
            blackbox_->trigger(now_, tx_.fault());
        }
        seen_fault_ = tx_.fault();
    }

    static bool number(const std::string& text, std::uint32_t& out) {
        if (text.empty() || text.size() > 9 || text.find_first_not_of("0123456789") != std::string::npos) {
            return false;
        }
        out = static_cast<std::uint32_t>(std::stoul(text));
        return true;
    }

    bool ceiling_blocks() const { return ceiling_damaged_ || (ceiling_required_ && !ceiling_tenths_); }

    void load_ceiling() {
        StoredState stored;
        const LoadStatus status = ceiling_store_->load(stored);
        int tenths = 0;
        if (status == LoadStatus::Loaded && parse_level_tenths(stored.document, tenths)) {
            send_ceiling(tenths);
        } else {
            ceiling_damaged_ = status != LoadStatus::Fresh;
        }
    }

    // To the simulated FPGA; kept here only when it answers that it holds it.
    bool send_ceiling(int tenths) {
        const bool idle = tx_.state() == TxState::DisarmedReady || tx_.state() == TxState::BootSafe ||
                          tx_.state() == TxState::FaultLatched;
        const CeilingReply reply =
            ceiling_block_.set(encode_ceiling_request(simulated_ceiling_gain(tenths)), ++sequence_, idle, !tx_.on_air());
        if (decode_ceiling_reply(reply).result != kFrameOk) {
            return false;
        }
        ceiling_tenths_ = tenths;
        return true;
    }

    // Lowering is taken as it comes; raising, or the first one, has to be said. Only while disarmed.
    std::string set_ceiling(const std::string& text, bool raise) {
        int tenths = 0;
        if (!parse_level_tenths(text, tenths)) {
            return "refused: ceiling DBM [raise], from -100.0 to 40.0";
        }
        if (tx_.state() != TxState::DisarmedReady) {
            return "refused: state " + std::string(tx_state_name(tx_.state()));
        }
        const bool higher = !ceiling_tenths_ || tenths > *ceiling_tenths_;
        if (higher && !raise) {
            return "refused: raising the ceiling needs the word raise";
        }
        // Written twice, so that neither copy keeps an older and higher one.
        bool saved = true;
        if (ceiling_store_ != nullptr) {
            const StoredState record{0, "", 0, level_text(tenths)};
            saved = ceiling_store_->save(record) && ceiling_store_->save(record);
        }
        // A higher one that cannot be kept is not taken; a lower one is, and the failure is said.
        if (!saved && higher) {
            return "refused: the ceiling cannot be saved";
        }
        if (!send_ceiling(tenths)) {
            return "refused: the FPGA did not take it";
        }
        ceiling_damaged_ = false;
        return describe() + " ceiling=" + level_text(tenths) + " dBm" + (saved ? "" : " (not saved)");
    }

    // Anything that is already wrong: the periodic fan test waits.
    bool alarm_active() const {
        for (const bool one : healthy_) {
            if (!one) {
                return true;
            }
        }
        return !tx_.fault().empty() || shed_.level() > 0;
    }

    // The loads, the fans and their alarms, as members of the state line.
    std::string service_fields() const {
        const auto word = [](bool value) { return std::string(value ? "true" : "false"); };
        const char* const levels[] = {"NONE", "USB_SERVICE", "USB_SERVICE_AND_LEDS"};
        std::string hours;
        for (std::size_t i = 0; i < fans_.count(); ++i) {
            const auto ran = fans_.hours(i);
            hours += (i == 0 ? "" : ",") + (ran ? std::to_string(*ran) : std::string("null"));
        }
        std::string alarms = shed_.level() > 0 ? "PWR_LOAD_SHED" : "";
        if (fans_.change_due()) {
            alarms += alarms.empty() ? "FAN_CHANGE_DUE" : " FAN_CHANGE_DUE";
        }
        return "\"load_shed\":\"" + std::string(levels[shed_.level()]) +
               "\",\"service_usb\":" + word(switches_.on(ShedLoad::ServiceUsb)) +
               ",\"front_leds\":" + word(switches_.on(ShedLoad::FrontLeds)) + ",\"fan_hours\":[" + hours +
               "],\"fan_test\":\"" + fan_test_name(fans_.test()) + "\",\"fans_saved\":" +
               word(fan_store_ != nullptr && !fan_save_failed_) + ",\"alarms\":\"" + alarms + "\"";
    }

    // Writes the fan record when it is due, or when asked to; a failed save is shown and tried again.
    void keep_fans(bool now) {
        if (fan_store_ == nullptr || (!now && !fans_.save_due())) {
            return;
        }
        fan_save_failed_ = !fan_store_->save({0, "", 0, fans_.record()});
        if (!fan_save_failed_) {
            fans_.saved();
        }
    }

    // The one simulated part of a configuration: it holds what it was last given.
    ConfigPart simulated_part() {
        return {"simulated",
                [](const std::string&) { return true; },
                [this](const std::string& document) {
                    applied_ = document;
                    return true;
                },
                [] {},
                [this] { return applied_; }};
    }

    // Saves when the latched fault or the configuration changed; a failed save is shown and tried again.
    void keep() {
        if (store_ == nullptr || (!save_failed_ && kept_fault_ == tx_.fault() && kept_revision_ == config_.revision())) {
            return;
        }
        save_failed_ = !store_->save({0, tx_.fault(), config_.revision(), config_.active()});
        if (!save_failed_) {
            kept_fault_ = tx_.fault();
            kept_revision_ = config_.revision();
        }
    }

    void read_bench() {
        dac_thermal_.sample(dac_celsius_);
        for (std::size_t i = 0; i < kConditionCount; ++i) {
            const auto condition = static_cast<Condition>(i);
            const bool cool = condition != Condition::DacReady || dac_thermal_.usable();
            tx_.set(condition, healthy_[i] && cool, now_);
        }
    }

    std::string why_not() const {
        std::string text = "state " + std::string(tx_state_name(tx_.state()));
        const std::string missing = blocker_names();
        return missing.empty() ? text : text + " " + missing;
    }

    // The conditions that are not met, separated by a blank.
    std::string blocker_names() const {
        std::string text;
        for (const Condition condition : tx_.blockers(now_)) {
            text += text.empty() ? "" : " ";
            text += condition_name(condition);
        }
        return text;
    }

    Transmitter tx_;
    DecisionLoop loop_;
    std::string applied_;
    ConfigCoordinator config_;
    std::unique_ptr<StateStore> store_;
    std::unique_ptr<StateStore> ceiling_store_;
    SimulatedCeilingBlock ceiling_block_;
    std::optional<int> ceiling_tenths_;
    std::uint32_t sequence_ = 0;
    bool ceiling_required_ = true;
    bool ceiling_damaged_ = false;
    std::string kept_fault_;
    std::uint32_t kept_revision_ = 0;
    bool save_failed_ = false;
    std::array<bool, kConditionCount> healthy_{};
    std::uint64_t now_ = 0;
    std::uint32_t arm_id_ = 0;
    std::uint32_t arm_validity_ms_ = 0;
    bool stepped_ = false;
    FanService fans_;
    std::unique_ptr<StateStore> fan_store_;
    bool fan_save_failed_ = false;
    FanReadings fan_rpm_ = FanReadings(kSimulatedFans, 3000u);
    LoadShedder shed_;
    SimulatedShedSwitches switches_;
    std::optional<std::uint32_t> input_mv_ = 24000;
    std::optional<std::uint32_t> load_pct_ = 40;
    std::optional<double> dac_celsius_ = 40.0;  // simulated sensor of the converter module
    DacThermalGuard dac_thermal_;
    bool copying_ = false;
    ContinuityOptions continuity_;
    StandbyWatch peer_;
    std::unique_ptr<ResumeAdvisor> resume_;
    std::unique_ptr<BlackBox> blackbox_;
    std::optional<std::int64_t> wall_s_;
    std::string seen_fault_;
    bool uses_reference_ = true;
    bool local_only_ = false;
    bool peer_seen_ = false;
};

}  // namespace synwave::control
