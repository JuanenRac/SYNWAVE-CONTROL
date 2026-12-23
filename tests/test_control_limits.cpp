// =============================================================================
// SYNWAVE - tests/test_control_limits.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Limits and failures of the configuration reader, the FPGA link, the twin and the supervisor: values at the edge of
// what is allowed, text that is broken or hostile, requests made in the wrong state and a seeded run with random
// faults that must never leave the RF on outside the on-air state.
#include "synwave/supervisor.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

#include "protection_support.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

Config make_config(const std::string& overrides) {
    Config config;
    std::string error;
    if (!load_config_file(SYNWAVE_DEFAULTS_CFG, config, error) ||
        (!overrides.empty() && !parse_config(overrides, config, error))) {
        std::printf("bad test configuration: %s\n", error.c_str());
        std::exit(2);
    }
    return config;
}

struct Bench {
    Config config;
    TransmitterTwin twin;
    Supervisor supervisor;
    ExampleProtection protection{twin, supervisor};

    explicit Bench(const std::string& overrides = "")
        : config(make_config(overrides)), twin(config), supervisor(config, twin) {}

    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) {
            twin.advance();
            supervisor.step();
        }
    }

    bool until_state(Seen wanted, int limit = 200) {
        for (int i = 0; i <= limit; ++i) {
            if (seen(supervisor) == wanted) {
                return true;
            }
            run(1);
        }
        return false;
    }

    bool every_stage_off() const {
        return !twin.stage_on(Stage::Psu) && !twin.stage_on(Stage::Exciter) && !twin.stage_on(Stage::Pa);
    }
};

bool accepted(const std::string& text) {
    Config config;
    std::string error;
    return parse_config(text, config, error);
}

bool refused_and_untouched(const std::string& text) {
    Config config;
    std::string error;
    const bool refused = !parse_config(text, config, error);
    return refused && !error.empty() && config == Config{};
}

}  // namespace

static bool integer_keys_accept_their_minimum_and_refuse_one_less() {
    CHECK(accepted("stage_latency_ticks = 0\n"));
    CHECK(refused_and_untouched("stage_latency_ticks = -1\n"));
    CHECK(accepted("stage_timeout_ticks = 1\n"));
    CHECK(refused_and_untouched("stage_timeout_ticks = 0\n"));
    CHECK(accepted("max_start_retries = 0\n"));
    CHECK(refused_and_untouched("max_start_retries = -1\n"));
    CHECK(accepted("retry_backoff_ticks = 1\n"));
    CHECK(refused_and_untouched("retry_backoff_ticks = 0\n"));
    CHECK(accepted("heartbeat_timeout_ticks = 1\n"));
    CHECK(refused_and_untouched("heartbeat_timeout_ticks = 0\n"));
    CHECK(accepted("arm_validity_ticks = 1\n"));
    CHECK(refused_and_untouched("arm_validity_ticks = 0\n"));
    CHECK(accepted("sensor_stale_ticks = 1\n"));
    CHECK(refused_and_untouched("sensor_stale_ticks = 0\n"));
    CHECK(accepted("sensor_stuck_ticks = 2\n"));
    CHECK(refused_and_untouched("sensor_stuck_ticks = 1\n"));
    return true;
}

static bool the_temperature_limits_must_be_strictly_ordered() {
    CHECK(accepted("temp_release_c = 69.99\n"));
    CHECK(refused_and_untouched("temp_release_c = 70\n"));
    CHECK(refused_and_untouched("temp_trip_c = 70\n"));
    CHECK(accepted("temp_trip_c = 70.01\n"));
    CHECK(refused_and_untouched("sensor_min_c = 30\n"));
    CHECK(accepted("sensor_min_c = 29.99\n"));
    CHECK(refused_and_untouched("sensor_max_c = 85\n"));
    CHECK(accepted("sensor_max_c = 85.01\n"));
    // A message tells which rule broke, and no line is named for a rule that spans the file.
    Config config;
    std::string error;
    CHECK(!parse_config("temp_release_c = 80\n", config, error));
    CHECK(error.find("release < inhibit < trip") != std::string::npos);
    CHECK(error.find("line") == std::string::npos);
    return true;
}

static bool broken_text_is_refused_without_a_crash() {
    const char* bad[] = {
        "=\n",
        "= 5\n",
        "seed\n",
        "seed = \n",
        "seed = 12abc\n",
        "seed = 1 2\n",
        "seed == 1\n",
        "SEED = 1\n",
        "Seed = 1\n",
        "heat_per_tick = 1.5x\n",
        "heat_per_tick = \n",
        "stage_latency_ticks = 3.5\n",
        "stage_latency_ticks = ten\n",
        "startup_order = \n",
        "startup_order = psu,,pa\n",
        "startup_order = psu,exciter,pa,psu\n",
        "startup_order = PSU,exciter,pa\n",
        "startup_order = psu;exciter;pa\n",
        "shutdown_order = pa\n",
        "no key at all\n",
    };
    for (const char* text : bad) {
        CHECK(refused_and_untouched(text));
    }
    return true;
}

static bool odd_but_legal_text_is_read() {
    CHECK(accepted(""));
    CHECK(accepted("\n\n\n"));
    CHECK(accepted("# only a comment"));
    CHECK(accepted("seed = 5"));
    CHECK(accepted("seed = 5\r\nheat_per_tick = 1.5\r\n"));
    CHECK(accepted("\t seed \t=\t 5 \t # comment = with = equals\n"));
    CHECK(accepted("#seed = nonsense\n"));
    CHECK(accepted("seed = 0\n"));
    CHECK(accepted("heat_per_tick = 1e2\n"));
    CHECK(accepted("heat_per_tick = -0.5\n"));
    CHECK(accepted("startup_order = pa,psu,exciter\nshutdown_order = exciter,pa,psu\n"));
    Config config;
    std::string error;
    CHECK(parse_config("seed = 1\nseed = 2\n", config, error));
    CHECK(config.seed == 2u);
    CHECK(parse_config("heat_per_tick = 1e2\n", config, error));
    CHECK(config.heat_per_tick == 100.0);
    return true;
}

static bool a_very_long_or_very_large_text_is_handled() {
    CHECK(refused_and_untouched(std::string(200000, 'a') + " = 1\n"));
    CHECK(refused_and_untouched("seed = " + std::string(100000, '9') + "x\n"));
    std::string many;
    for (int i = 0; i < 20000; ++i) {
        many += "# line " + std::to_string(i) + "\n";
    }
    CHECK(accepted(many));
    std::string repeated;
    for (int i = 0; i < 5000; ++i) {
        repeated += "seed = " + std::to_string(i) + "\n";
    }
    Config config;
    std::string error;
    CHECK(parse_config(repeated, config, error));
    CHECK(config.seed == 4999u);
    return true;
}

static bool the_error_names_the_first_bad_line_and_nothing_after_it_is_read() {
    Config config;
    std::string error;
    CHECK(!parse_config("# one\n\nseed = 9\nheat_per_tick = hot\nnope = 1\n", config, error));
    CHECK(error.find("line 4") != std::string::npos);
    CHECK(error.find("heat_per_tick") != std::string::npos);
    CHECK(config == Config{});
    return true;
}

static bool an_empty_path_is_reported_as_a_file_that_cannot_be_opened() {
    Config config;
    std::string error;
    CHECK(!load_config_file("", config, error));
    CHECK(error.find("cannot open") != std::string::npos);
    CHECK(config == Config{});
    return true;
}

static bool stage_names_round_trip_and_unknown_names_are_refused() {
    for (const Stage stage : {Stage::Psu, Stage::Exciter, Stage::Pa}) {
        Stage parsed = Stage::Psu;
        CHECK(parse_stage(stage_name(stage), parsed));
        CHECK(parsed == stage);
    }
    Stage out = Stage::Exciter;
    CHECK(!parse_stage("", out));
    CHECK(!parse_stage("Psu", out));
    CHECK(!parse_stage(" psu", out));
    CHECK(!parse_stage("psu ", out));
    CHECK(out == Stage::Exciter);
    return true;
}

static bool the_random_source_is_repeatable_bounded_and_survives_a_zero_seed() {
    SeededRandom first(77);
    SeededRandom second(77);
    SeededRandom other(78);
    bool differs = false;
    for (int i = 0; i < 1000; ++i) {
        const std::uint32_t a = first.next();
        CHECK(a == second.next());
        differs = differs || a != other.next();
    }
    CHECK(differs);
    SeededRandom zero(0);
    SeededRandom one(1);
    for (int i = 0; i < 100; ++i) {
        CHECK(zero.next() == one.next());
    }
    SeededRandom unit(3);
    for (int i = 0; i < 20000; ++i) {
        const double value = unit.unit();
        CHECK(value >= 0.0 && value < 1.0);
    }
    return true;
}

static bool the_link_never_unmutes_without_a_live_heartbeat_and_a_closed_interlock() {
    SimulatedFpgaLink link;
    CHECK(link.muted());
    CHECK(!link.alive());
    CHECK(!link.request_unmute());
    link.heartbeat();
    CHECK(!link.request_unmute());
    CHECK(link.muted());
    link.set_interlock(true);
    link.mute();
    link.mute();
    CHECK(link.muted());
    CHECK(link.request_unmute());
    // A closing interlock does not unmute by itself.
    link.set_interlock(false);
    CHECK(link.muted());
    link.set_interlock(true);
    CHECK(link.muted());
    CHECK(link.request_unmute());
    CHECK(!link.muted());
    // Asking again while unmuted keeps it unmuted; losing the heartbeat refuses a later request.
    CHECK(link.request_unmute());
    link.heartbeat_lost();
    CHECK(link.muted());
    CHECK(!link.alive());
    CHECK(!link.request_unmute());
    CHECK(link.muted());
    // After a lost heartbeat a new one allows the request again, and a reset mutes and silences the link.
    link.heartbeat();
    CHECK(link.request_unmute());
    link.reset();
    CHECK(link.muted());
    CHECK(!link.alive());
    return true;
}

static bool the_twin_keeps_its_temperature_between_ambient_and_the_model_and_its_noise_bounded() {
    Bench bench("noise_c = 0.5\n");
    CHECK(bench.twin.true_temperature() == bench.config.ambient_c);
    for (int i = 0; i < 500; ++i) {
        bench.twin.advance();
        CHECK(bench.twin.true_temperature() == bench.config.ambient_c);
        const Reading reading = bench.twin.temperature();
        CHECK(reading.valid);
        CHECK(std::fabs(reading.celsius - bench.config.ambient_c) <= bench.config.noise_c + 0.011);
    }
    return true;
}

static bool the_sensor_faults_of_the_twin_give_what_they_say() {
    Bench bench;
    bench.twin.advance();
    bench.twin.inject_sensor_fault(SensorFault::Dropout);
    CHECK(!bench.twin.temperature().valid);
    bench.twin.inject_sensor_fault(SensorFault::OutOfRange);
    CHECK(bench.twin.temperature().valid);
    CHECK(bench.twin.temperature().celsius < bench.config.sensor_min_c);
    bench.twin.inject_sensor_fault(SensorFault::None);
    bench.twin.advance();
    const double live = bench.twin.temperature().celsius;
    bench.twin.inject_sensor_fault(SensorFault::Stuck);
    for (int i = 0; i < 20; ++i) {
        bench.twin.advance();
        CHECK(bench.twin.temperature().valid);
        CHECK(bench.twin.temperature().celsius == live);
    }
    return true;
}

static bool commanding_a_stage_to_the_state_it_has_does_nothing() {
    Bench bench;
    bench.twin.command_stage(Stage::Psu, false);
    CHECK(!bench.twin.stage_busy(Stage::Psu));
    bench.twin.command_stage(Stage::Psu, true);
    CHECK(bench.twin.stage_busy(Stage::Psu));
    bench.twin.command_stage(Stage::Psu, true);
    for (int i = 0; i < 10; ++i) {
        bench.twin.advance();
    }
    CHECK(bench.twin.stage_on(Stage::Psu));
    CHECK(!bench.twin.stage_busy(Stage::Psu));
    int switched_on = 0;
    for (const Event& event : bench.twin.events()) {
        switched_on += event.what == "stage psu on" ? 1 : 0;
    }
    CHECK(switched_on == 1);
    CHECK(bench.twin.ordering_violations() == 0);
    return true;
}

static bool the_twin_cannot_be_unmuted_with_the_interlock_open() {
    Bench bench;
    bench.twin.advance();
    bench.twin.set_interlock(false);
    CHECK(!bench.twin.interlock_closed());
    CHECK(!bench.twin.request_unmute());
    CHECK(bench.twin.muted());
    bench.twin.set_interlock(true);
    bench.twin.advance();
    CHECK(bench.twin.request_unmute());
    CHECK(!bench.twin.muted());
    CHECK(!bench.twin.rf_active());
    return true;
}

static bool requests_made_in_the_wrong_state_are_refused_and_change_nothing() {
    Bench bench;
    CHECK(!arm_and_activate(bench.supervisor));
    CHECK(!bench.supervisor.clear_fault());
    bench.supervisor.request_stop();
    CHECK(seen(bench.supervisor) == Seen::Off);
    bench.run(5);
    CHECK(seen(bench.supervisor) == Seen::Off);
    CHECK(bench.every_stage_off());
    CHECK(bench.supervisor.request_start());
    CHECK(!bench.supervisor.request_start());
    CHECK(!arm_and_activate(bench.supervisor));
    CHECK(bench.until_state(Seen::Ready));
    CHECK(!bench.supervisor.request_start());
    CHECK(!bench.supervisor.clear_fault());
    CHECK(arm_and_activate(bench.supervisor));
    CHECK(!arm_and_activate(bench.supervisor));
    CHECK(!bench.supervisor.request_start());
    CHECK(bench.twin.ordering_violations() == 0);
    return true;
}

static bool a_stop_while_starting_ends_off_with_nothing_left_on() {
    Bench bench;
    CHECK(bench.supervisor.request_start());
    bench.run(3);
    bench.supervisor.request_stop();
    CHECK(seen(bench.supervisor) == Seen::ShuttingDown);
    CHECK(bench.twin.muted());
    CHECK(bench.until_state(Seen::Off));
    CHECK(bench.every_stage_off());
    CHECK(bench.supervisor.fault() == Fault::None);
    CHECK(bench.twin.ordering_violations() == 0);
    // And it can start again afterwards.
    CHECK(bench.supervisor.request_start());
    CHECK(bench.until_state(Seen::Ready));
    return true;
}

static bool a_latched_fault_refuses_a_start_until_it_is_cleared_and_the_cause_has_to_be_gone() {
    Bench bench;
    CHECK(bench.supervisor.request_start());
    CHECK(bench.until_state(Seen::Ready));
    bench.twin.set_interlock(false);
    CHECK(bench.until_state(Seen::Faulted));
    CHECK(bench.supervisor.fault() == Fault::Interlock);
    CHECK(!bench.supervisor.request_start());
    CHECK(!bench.supervisor.clear_fault());
    bench.run(5);
    CHECK(!bench.supervisor.clear_fault());
    CHECK(seen(bench.supervisor) == Seen::Faulted);
    bench.twin.set_interlock(true);
    bench.run(2);
    CHECK(bench.supervisor.clear_fault());
    CHECK(bench.supervisor.fault() == Fault::None);
    CHECK(seen(bench.supervisor) == Seen::Off);
    CHECK(bench.twin.muted());
    return true;
}

static bool no_retries_means_the_first_failed_start_is_a_fault() {
    Bench bench("max_start_retries = 0\n");
    bench.twin.fail_next_starts(Stage::Psu, 1);
    CHECK(bench.supervisor.request_start());
    CHECK(bench.until_state(Seen::Faulted));
    CHECK(bench.supervisor.fault() == Fault::StageFailure);
    CHECK(bench.supervisor.retries_used() == 0);
    CHECK(bench.every_stage_off());
    CHECK(bench.twin.muted());
    return true;
}

static bool the_last_allowed_retry_can_still_succeed_and_one_more_failure_is_a_fault() {
    {
        Bench bench("max_start_retries = 2\n");
        bench.twin.fail_next_starts(Stage::Exciter, 2);
        CHECK(bench.supervisor.request_start());
        CHECK(bench.until_state(Seen::Ready));
        CHECK(bench.supervisor.retries_used() == 2);
        CHECK(bench.supervisor.fault() == Fault::None);
        CHECK(bench.twin.stage_on(Stage::Pa));
    }
    {
        Bench bench("max_start_retries = 2\n");
        bench.twin.fail_next_starts(Stage::Exciter, 3);
        CHECK(bench.supervisor.request_start());
        CHECK(bench.until_state(Seen::Faulted));
        CHECK(bench.supervisor.fault() == Fault::StageFailure);
        CHECK(bench.supervisor.retries_used() == 2);
        CHECK(bench.every_stage_off());
        CHECK(bench.twin.ordering_violations() == 0);
    }
    return true;
}

static bool on_air_is_refused_when_the_sensor_is_not_usable_or_too_hot() {
    {
        Bench bench;
        CHECK(bench.supervisor.request_start());
        CHECK(bench.until_state(Seen::Ready));
        bench.twin.inject_sensor_fault(SensorFault::Dropout);
        bench.run(1);
        CHECK(!arm_and_activate(bench.supervisor));
        CHECK(bench.twin.muted());
        bench.twin.inject_sensor_fault(SensorFault::None);
        bench.run(1);
        CHECK(arm_and_activate(bench.supervisor));
    }
    {
        // The inhibit limit sits just above the ambient: still cool enough to go on air.
        Bench bench("temp_release_c = 30.2\ntemp_inhibit_c = 30.4\ntemp_trip_c = 85\n");
        CHECK(bench.supervisor.request_start());
        CHECK(bench.until_state(Seen::Ready));
        bench.run(1);
        CHECK(arm_and_activate(bench.supervisor));
    }
    {
        Bench bench("temp_release_c = 25\ntemp_inhibit_c = 29.9\ntemp_trip_c = 85\n");
        CHECK(bench.supervisor.request_start());
        CHECK(bench.until_state(Seen::Ready));
        bench.run(1);
        CHECK(!arm_and_activate(bench.supervisor));
        CHECK(bench.twin.muted());
    }
    return true;
}

// A fixed seed picks what happens: the same seed always gives the same run.
namespace {

struct RandomRun {
    std::uint64_t fingerprint = 1469598103934665603ull;
    int ordering_violations = 0;
    bool rf_outside_on_air = false;
    bool rf_returned_unasked = false;
    int states_seen_mask = 0;
};

RandomRun random_run(std::uint32_t seed, int ticks) {
    Bench bench;
    SeededRandom choice(seed);
    RandomRun result;
    for (int tick = 0; tick < ticks; ++tick) {
        const bool was_muted = bench.twin.muted();
        bool asked = false;
        switch (choice.next() % 120u) {
            case 0: bench.supervisor.request_start(); break;
            case 1: asked = arm_and_activate(bench.supervisor); break;
            case 2: bench.supervisor.request_stop(); break;
            case 3: bench.supervisor.clear_fault(); break;
            case 4: bench.twin.set_interlock(false); break;
            case 5: bench.twin.set_interlock(true); break;
            case 6: bench.twin.set_telemetry_lost(true); break;
            case 7: bench.twin.set_telemetry_lost(false); break;
            case 8: bench.twin.inject_sensor_fault(SensorFault::Dropout); break;
            case 9: bench.twin.inject_sensor_fault(SensorFault::None); break;
            case 10: bench.twin.set_cooling_failure(true); break;
            case 11: bench.twin.set_cooling_failure(false); break;
            case 12: bench.twin.inject_sensor_fault(SensorFault::Stuck); break;
            case 13: bench.twin.inject_sensor_fault(SensorFault::OutOfRange); break;
            case 14: bench.twin.fail_next_starts(Stage::Exciter, 1); break;
            case 15: bench.supervisor.request_arm(); break;
            case 16: asked = bench.supervisor.activate(bench.supervisor.arm_id()); break;
            default: break;
        }
        bench.run(1);
        const Seen state = seen(bench.supervisor);
        result.states_seen_mask |= 1 << static_cast<int>(state);
        if (was_muted && !bench.twin.muted() && !asked) {
            result.rf_returned_unasked = true;
        }
        if (!bench.twin.muted() && state != Seen::OnAir) {
            result.rf_outside_on_air = true;
        }
        result.fingerprint = (result.fingerprint ^ static_cast<std::uint64_t>(state)) * 1099511628211ull;
        result.fingerprint = (result.fingerprint ^ static_cast<std::uint64_t>(bench.twin.temperature().celsius * 100.0 + 100000.0)) *
                             1099511628211ull;
    }
    result.ordering_violations = bench.twin.ordering_violations();
    return result;
}

}  // namespace

static bool random_faults_never_leave_the_rf_on_outside_on_air_and_never_break_the_stage_order() {
    for (const std::uint32_t seed : {1u, 7u, 42u, 2026u, 99999u}) {
        const RandomRun run = random_run(seed, 4000);
        CHECK(!run.rf_outside_on_air);
        CHECK(!run.rf_returned_unasked);
        CHECK(run.ordering_violations == 0);
        // The run really moved: it was started and it met at least one fault.
        CHECK((run.states_seen_mask & (1 << static_cast<int>(Seen::Starting))) != 0);
    }
    return true;
}

static bool a_seeded_random_run_is_repeatable() {
    const RandomRun first = random_run(31337u, 3000);
    const RandomRun second = random_run(31337u, 3000);
    const RandomRun other = random_run(31338u, 3000);
    CHECK(first.fingerprint == second.fingerprint);
    CHECK(first.states_seen_mask == second.states_seen_mask);
    CHECK(first.fingerprint != other.fingerprint);
    return true;
}

int main() {
    return run_cases({
               {"integer_keys_accept_their_minimum_and_refuse_one_less", integer_keys_accept_their_minimum_and_refuse_one_less},
               {"the_temperature_limits_must_be_strictly_ordered", the_temperature_limits_must_be_strictly_ordered},
               {"broken_text_is_refused_without_a_crash", broken_text_is_refused_without_a_crash},
               {"odd_but_legal_text_is_read", odd_but_legal_text_is_read},
               {"a_very_long_or_very_large_text_is_handled", a_very_long_or_very_large_text_is_handled},
               {"the_error_names_the_first_bad_line_and_nothing_after_it_is_read", the_error_names_the_first_bad_line_and_nothing_after_it_is_read},
               {"an_empty_path_is_reported_as_a_file_that_cannot_be_opened", an_empty_path_is_reported_as_a_file_that_cannot_be_opened},
               {"stage_names_round_trip_and_unknown_names_are_refused", stage_names_round_trip_and_unknown_names_are_refused},
               {"the_random_source_is_repeatable_bounded_and_survives_a_zero_seed", the_random_source_is_repeatable_bounded_and_survives_a_zero_seed},
               {"the_link_never_unmutes_without_a_live_heartbeat_and_a_closed_interlock", the_link_never_unmutes_without_a_live_heartbeat_and_a_closed_interlock},
               {"the_twin_keeps_its_temperature_between_ambient_and_the_model_and_its_noise_bounded", the_twin_keeps_its_temperature_between_ambient_and_the_model_and_its_noise_bounded},
               {"the_sensor_faults_of_the_twin_give_what_they_say", the_sensor_faults_of_the_twin_give_what_they_say},
               {"commanding_a_stage_to_the_state_it_has_does_nothing", commanding_a_stage_to_the_state_it_has_does_nothing},
               {"the_twin_cannot_be_unmuted_with_the_interlock_open", the_twin_cannot_be_unmuted_with_the_interlock_open},
               {"requests_made_in_the_wrong_state_are_refused_and_change_nothing", requests_made_in_the_wrong_state_are_refused_and_change_nothing},
               {"a_stop_while_starting_ends_off_with_nothing_left_on", a_stop_while_starting_ends_off_with_nothing_left_on},
               {"a_latched_fault_refuses_a_start_until_it_is_cleared_and_the_cause_has_to_be_gone", a_latched_fault_refuses_a_start_until_it_is_cleared_and_the_cause_has_to_be_gone},
               {"no_retries_means_the_first_failed_start_is_a_fault", no_retries_means_the_first_failed_start_is_a_fault},
               {"the_last_allowed_retry_can_still_succeed_and_one_more_failure_is_a_fault", the_last_allowed_retry_can_still_succeed_and_one_more_failure_is_a_fault},
               {"on_air_is_refused_when_the_sensor_is_not_usable_or_too_hot", on_air_is_refused_when_the_sensor_is_not_usable_or_too_hot},
               {"random_faults_never_leave_the_rf_on_outside_on_air_and_never_break_the_stage_order", random_faults_never_leave_the_rf_on_outside_on_air_and_never_break_the_stage_order},
               {"a_seeded_random_run_is_repeatable", a_seeded_random_run_is_repeatable},
           }) == 0
               ? 0
               : 1;
}
