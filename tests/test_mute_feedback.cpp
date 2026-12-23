// =============================================================================
// SYNWAVE - tests/test_mute_feedback.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The three-reading confirmation of silence and its latched mismatch, with a host stand-in for MUTE_FEEDBACK.
#include "synwave/mute_feedback.hpp"
#include "synwave/supervisor.hpp"

#include <cstdlib>
#include <string>

#include "protection_support.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

Config defaults() {
    Config config;
    std::string error;
    if (!load_config_file(SYNWAVE_DEFAULTS_CFG, config, error)) {
        std::printf("bad test configuration: %s\n", error.c_str());
        std::exit(2);
    }
    return config;
}

// What the FPGA would report: it follows the twin unless a fault is injected.
struct Feedback final : StatusRegisters {
    const TransmitterTwin& twin;
    bool read_fails = false;
    bool invalid = false;
    bool permission_stuck = false;  // the permission chain stays closed during a mute
    bool detector_stuck_low = false;  // RF seen, or a broken detector, during a mute

    explicit Feedback(const TransmitterTwin& source) : twin(source) {}

    bool read(std::uint32_t offset, std::uint32_t& value) override {
        if (read_fails || offset != kRegMuteFeedback) {
            return false;
        }
        const bool muted = twin.muted();
        value = muted ? kMuteRequested : 0u;
        value |= invalid ? 0u : kMuteReadingValid;
        value |= (muted && !detector_stuck_low) ? kMuteReadBack : 0u;
        value |= (!muted || permission_stuck) ? kMutePermission : 0u;
        return true;
    }
};

struct Bench {
    Config config = defaults();
    TransmitterTwin twin{config};
    Feedback feedback{twin};
    Supervisor supervisor{config, twin};
    ExampleProtection protection{twin, supervisor};

    Bench() { supervisor.attach_mute_feedback(feedback); }

    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) {
            twin.advance();
            supervisor.step();
        }
    }

    bool start() {
        if (!supervisor.request_start()) {
            return false;
        }
        for (int i = 0; i < 200 && supervisor.state() != State::Ready; ++i) {
            run(1);
        }
        return supervisor.state() == State::Ready;
    }
};

bool the_three_readings_must_agree() {
    Bench bench;
    CHECK(read_silence(bench.feedback, true) == Silence::Confirmed);
    CHECK(read_silence(bench.feedback, false) == Silence::Disagrees);
    bench.feedback.permission_stuck = true;
    CHECK(read_silence(bench.feedback, true) == Silence::Disagrees);
    bench.feedback.permission_stuck = false;
    bench.feedback.detector_stuck_low = true;
    CHECK(read_silence(bench.feedback, true) == Silence::Disagrees);
    bench.feedback.detector_stuck_low = false;
    bench.feedback.invalid = true;
    CHECK(read_silence(bench.feedback, true) == Silence::Unreadable);
    bench.feedback.invalid = false;
    bench.feedback.read_fails = true;
    CHECK(read_silence(bench.feedback, true) == Silence::Unreadable);
    return true;
}

bool a_healthy_run_latches_nothing() {
    Bench bench;
    CHECK(bench.start());
    CHECK(bench.supervisor.request_on_air());
    bench.run(20);
    CHECK(bench.supervisor.state() == State::OnAir);
    CHECK(bench.supervisor.request_mute() == MuteResult::Confirmed);
    bench.run(20);
    CHECK(bench.supervisor.fault() == Fault::None);
    CHECK(bench.supervisor.state() == State::Ready);
    CHECK(!bench.twin.rf_active());
    return true;
}

bool a_disagreement_is_latched_after_the_deadline_and_stops_the_transmitter() {
    for (int reading = 0; reading < 4; ++reading) {
        Bench bench;
        CHECK(bench.start());
        CHECK(bench.supervisor.request_on_air());
        bench.run(2);
        bench.feedback.permission_stuck = reading == 0;
        bench.feedback.detector_stuck_low = reading == 1;
        bench.feedback.invalid = reading == 2;
        bench.feedback.read_fails = reading == 3;
        CHECK(bench.supervisor.request_mute() == MuteResult::Unconfirmed);
        bench.run(bench.config.mute_confirm_ticks);
        CHECK(bench.supervisor.fault() == Fault::None);
        bench.run(1);
        CHECK(bench.supervisor.fault() == Fault::MuteFeedbackMismatch);
        bench.run(40);
        CHECK(bench.supervisor.state() == State::Faulted);
        CHECK(!bench.twin.stage_on(Stage::Pa));
        CHECK(bench.twin.ordering_violations() == 0);
        CHECK(!bench.supervisor.request_on_air());
        CHECK(!bench.supervisor.request_start());
    }
    return true;
}

bool the_latch_needs_the_cause_gone_and_a_clear_and_never_returns_the_rf() {
    Bench bench;
    bench.feedback.detector_stuck_low = true;
    bench.run(bench.config.mute_confirm_ticks + 1);
    CHECK(bench.supervisor.state() == State::Faulted);
    CHECK(bench.supervisor.fault() == Fault::MuteFeedbackMismatch);
    CHECK(!bench.supervisor.clear_fault());
    bench.feedback.detector_stuck_low = false;
    bench.run(20);
    CHECK(bench.supervisor.fault() == Fault::MuteFeedbackMismatch);
    CHECK(bench.supervisor.clear_fault());
    bench.run(5);
    CHECK(bench.supervisor.state() == State::Off);
    CHECK(!bench.twin.rf_active());
    return true;
}

bool the_rf_is_not_given_without_a_confirmed_silence() {
    Bench bench;
    CHECK(bench.start());
    bench.feedback.detector_stuck_low = true;
    CHECK(!bench.supervisor.request_on_air());
    CHECK(!bench.twin.rf_active());
    bench.feedback.detector_stuck_low = false;
    CHECK(bench.supervisor.request_on_air());
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"the_three_readings_must_agree", the_three_readings_must_agree},
        {"a_healthy_run_latches_nothing", a_healthy_run_latches_nothing},
        {"a_disagreement_is_latched_after_the_deadline_and_stops_the_transmitter",
         a_disagreement_is_latched_after_the_deadline_and_stops_the_transmitter},
        {"the_latch_needs_the_cause_gone_and_a_clear_and_never_returns_the_rf",
         the_latch_needs_the_cause_gone_and_a_clear_and_never_returns_the_rf},
        {"the_rf_is_not_given_without_a_confirmed_silence", the_rf_is_not_given_without_a_confirmed_silence},
    });
}
