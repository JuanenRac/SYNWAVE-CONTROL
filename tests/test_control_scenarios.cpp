// =============================================================================
// SYNWAVE - tests/test_control_scenarios.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Host scenarios of the supervisor on the transmitter twin: start, RF inhibit, interlocks, lost telemetry, sensor
// faults, retries and the order of the stop. Every run is repeatable: the noise comes from the seed in the config file.
#include "synwave/supervisor.hpp"

#include <algorithm>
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

// One transmitter twin and its supervisor; time moves only when the test says so.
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

    // Ticks spent until the predicate holds, or -1 when it does not within `limit`.
    template <class Predicate>
    int run_until(Predicate holds, int limit) {
        for (int i = 0; i <= limit; ++i) {
            if (holds()) {
                return i;
            }
            run(1);
        }
        return -1;
    }

    int until_state(State wanted, int limit = 100) {
        return run_until([&] { return supervisor.state() == wanted; }, limit);
    }

    bool bring_up() { return supervisor.request_start() && until_state(State::Ready) >= 0; }
    bool go_on_air() { return bring_up() && supervisor.request_on_air(); }

    bool every_stage_off() const {
        return !twin.stage_on(Stage::Psu) && !twin.stage_on(Stage::Exciter) && !twin.stage_on(Stage::Pa);
    }
    bool every_stage_on() const {
        return twin.stage_on(Stage::Psu) && twin.stage_on(Stage::Exciter) && twin.stage_on(Stage::Pa);
    }
    // The stop went pa, exciter, psu, each after the one before.
    bool stopped_in_order() const {
        const int pa = twin.first_tick_of("stage pa off");
        const int exciter = twin.first_tick_of("stage exciter off");
        const int psu = twin.first_tick_of("stage psu off");
        return pa >= 0 && pa < exciter && exciter < psu;
    }
    // The RF went silent no later than the first power stage went off.
    bool muted_before_power_loss() const {
        const int muted = twin.first_tick_of("rf muted");
        return muted >= 0 && muted <= twin.first_tick_of("stage pa off");
    }
    int count(const std::string& what) const {
        int found = 0;
        for (const Event& event : twin.events()) {
            found += event.what == what ? 1 : 0;
        }
        return found;
    }
};

std::uint64_t fingerprint(const Bench& bench, std::uint64_t hash) {
    const auto mix = [&hash](const std::string& text) {
        for (const char c : text) {
            hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
        }
    };
    for (const Event& event : bench.twin.events()) {
        mix(std::to_string(event.tick) + event.what);
    }
    return hash;
}

std::uint64_t trace_of(const std::string& overrides) {
    Bench bench(overrides);
    std::uint64_t hash = 1469598103934665603ull;
    if (!bench.go_on_air()) {
        return 0;
    }
    for (int i = 0; i < 160; ++i) {
        if (i == 90) {
            bench.twin.set_cooling_failure(true);
        }
        bench.run(1);
        hash = (hash ^ static_cast<std::uint64_t>(bench.twin.temperature().celsius * 100.0 + 100000.0)) * 1099511628211ull;
    }
    return fingerprint(bench, hash);
}

}  // namespace

static bool start_brings_the_stages_up_in_order_with_the_rf_muted() {
    Bench bench;
    CHECK(bench.supervisor.state() == State::Off);
    CHECK(bench.supervisor.request_start());
    CHECK(!bench.supervisor.request_start());
    CHECK(bench.until_state(State::Ready) >= 0);
    const int psu = bench.twin.first_tick_of("stage psu on");
    const int exciter = bench.twin.first_tick_of("stage exciter on");
    const int pa = bench.twin.first_tick_of("stage pa on");
    CHECK(psu >= 0 && psu < exciter && exciter < pa);
    CHECK(bench.every_stage_on());
    CHECK(bench.twin.muted());
    CHECK(!bench.twin.rf_active());
    CHECK(bench.twin.first_tick_of("rf unmuted") == -1);
    CHECK(bench.twin.ordering_violations() == 0);
    CHECK(bench.supervisor.retries_used() == 0);
    return true;
}

static bool on_air_is_refused_until_ready_and_then_heats_the_pa() {
    Bench bench;
    CHECK(!bench.supervisor.request_on_air());
    CHECK(bench.bring_up());
    CHECK(bench.supervisor.request_on_air());
    CHECK(bench.supervisor.state() == State::OnAir);
    CHECK(bench.twin.rf_active());
    bench.run(10);
    CHECK(bench.twin.true_temperature() > bench.config.ambient_c + 5.0);
    CHECK(bench.supervisor.fault() == Fault::None);
    return true;
}

static bool a_stop_and_a_new_start_do_not_forget_a_thermal_mute() {
    // Hardly any cooling: the PA is still above the release limit after the restart.
    Bench bench("cool_per_tick = 0.01\n");
    CHECK(bench.go_on_air());
    CHECK(bench.run_until([&] { return bench.supervisor.rf_inhibited(); }, 200) >= 0);
    bench.supervisor.request_stop();
    CHECK(bench.until_state(State::Off) >= 0);
    CHECK(bench.bring_up());
    CHECK(bench.twin.temperature().celsius > bench.config.temp_release_c);
    CHECK(bench.twin.temperature().celsius < bench.config.temp_inhibit_c);
    CHECK(!bench.supervisor.request_on_air());
    CHECK(!bench.twin.rf_active());
    return true;
}

static bool high_temperature_mutes_and_the_rf_stays_off_until_asked_again() {
    Bench bench;
    CHECK(bench.go_on_air());
    CHECK(bench.run_until([&] { return bench.supervisor.rf_inhibited(); }, 200) >= 0);
    CHECK(!bench.twin.rf_active());
    CHECK(bench.twin.muted());
    CHECK(bench.supervisor.state() == State::Ready);
    // Still above the release limit: asking is refused (hysteresis).
    CHECK(bench.run_until([&] { return bench.twin.temperature().celsius < bench.config.temp_inhibit_c - 1.0; }, 100) >= 0);
    CHECK(!bench.supervisor.request_on_air());
    // Cold again, and for as long as nobody asks, the RF stays off.
    for (int i = 0; i < 400; ++i) {
        bench.run(1);
        CHECK(!bench.twin.rf_active());
    }
    CHECK(bench.twin.temperature().celsius <= bench.config.temp_release_c);
    CHECK(bench.supervisor.rf_inhibited());
    CHECK(bench.supervisor.inhibit_count() == 1);
    CHECK(bench.supervisor.fault() == Fault::None);
    CHECK(bench.supervisor.request_on_air());
    CHECK(!bench.supervisor.rf_inhibited());
    CHECK(bench.twin.rf_active());
    // It mutes again the next time, and the temperature never reaches the trip.
    CHECK(bench.run_until([&] { return bench.supervisor.rf_inhibited(); }, 200) >= 0);
    CHECK(bench.supervisor.inhibit_count() == 2);
    CHECK(bench.twin.true_temperature() < bench.config.temp_trip_c);
    return true;
}

static bool an_open_interlock_mutes_at_once_and_stops_in_order() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.run(5);
    bench.twin.set_interlock(false);
    CHECK(!bench.twin.rf_active());
    CHECK(bench.until_state(State::Faulted, 50) >= 0);
    CHECK(bench.supervisor.fault() == Fault::Interlock);
    CHECK(bench.every_stage_off());
    CHECK(bench.stopped_in_order());
    CHECK(bench.muted_before_power_loss());
    CHECK(bench.twin.ordering_violations() == 0);
    CHECK(!bench.supervisor.clear_fault());
    bench.twin.set_interlock(true);
    bench.run(1);
    CHECK(bench.supervisor.clear_fault());
    CHECK(bench.supervisor.state() == State::Off);
    CHECK(bench.bring_up());
    return true;
}

static bool an_interlock_opening_while_starting_stops_without_the_pa() {
    Bench bench;
    CHECK(bench.supervisor.request_start());
    bench.run(3);
    bench.twin.set_interlock(false);
    CHECK(bench.until_state(State::Faulted, 50) >= 0);
    CHECK(bench.supervisor.fault() == Fault::Interlock);
    CHECK(bench.every_stage_off());
    CHECK(bench.twin.first_tick_of("stage pa on") == -1);
    CHECK(bench.twin.ordering_violations() == 0);
    return true;
}

static bool lost_telemetry_mutes_at_once_and_latches_until_it_returns() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.run(5);
    bench.twin.set_telemetry_lost(true);
    CHECK(!bench.twin.rf_active());
    const int waited = bench.until_state(State::Faulted, 20);
    CHECK(waited >= 0 && waited <= bench.config.heartbeat_timeout_ticks + 1);
    CHECK(bench.supervisor.fault() == Fault::TelemetryLost);
    CHECK(bench.every_stage_on());
    CHECK(!bench.supervisor.clear_fault());
    bench.twin.set_telemetry_lost(false);
    bench.run(1);
    CHECK(bench.supervisor.clear_fault());
    CHECK(bench.supervisor.state() == State::Ready);
    CHECK(!bench.twin.rf_active());
    CHECK(bench.supervisor.request_on_air());
    CHECK(bench.twin.rf_active());
    return true;
}

static bool a_short_heartbeat_gap_mutes_but_is_not_a_fault() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.run(5);
    bench.twin.set_telemetry_lost(true);
    bench.run(bench.config.heartbeat_timeout_ticks - 1);
    CHECK(bench.supervisor.state() == State::Ready);
    CHECK(!bench.twin.rf_active());
    bench.twin.set_telemetry_lost(false);
    bench.run(20);
    CHECK(!bench.twin.rf_active());
    CHECK(bench.supervisor.fault() == Fault::None);
    CHECK(bench.supervisor.state() == State::Ready);
    CHECK(bench.supervisor.request_on_air());
    CHECK(bench.twin.rf_active());
    return true;
}

static bool telemetry_lost_while_starting_stops_everything() {
    Bench bench;
    CHECK(bench.supervisor.request_start());
    bench.run(2);
    bench.twin.set_telemetry_lost(true);
    CHECK(bench.until_state(State::Faulted, 50) >= 0);
    CHECK(bench.supervisor.fault() == Fault::TelemetryLost);
    CHECK(bench.every_stage_off());
    CHECK(bench.twin.ordering_violations() == 0);
    return true;
}

static bool a_short_sensor_dropout_inhibits_without_a_fault() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.run(10);
    bench.twin.inject_sensor_fault(SensorFault::Dropout);
    bench.run(bench.config.sensor_stale_ticks - 1);
    CHECK(bench.supervisor.rf_inhibited());
    CHECK(!bench.twin.rf_active());
    CHECK(bench.supervisor.fault() == Fault::None);
    bench.twin.inject_sensor_fault(SensorFault::None);
    bench.run(10);
    CHECK(!bench.twin.rf_active());
    CHECK(bench.supervisor.rf_inhibited());
    CHECK(bench.supervisor.state() == State::Ready);
    CHECK(bench.supervisor.request_on_air());
    CHECK(bench.twin.rf_active());
    return true;
}

static bool a_long_sensor_dropout_is_a_fault_and_stops_in_order() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.run(10);
    bench.twin.inject_sensor_fault(SensorFault::Dropout);
    CHECK(bench.until_state(State::Faulted, 50) >= 0);
    CHECK(bench.supervisor.fault() == Fault::SensorFault);
    CHECK(bench.every_stage_off());
    CHECK(bench.stopped_in_order());
    CHECK(bench.muted_before_power_loss());
    CHECK(!bench.supervisor.clear_fault());
    bench.twin.inject_sensor_fault(SensorFault::None);
    bench.run(1);
    CHECK(bench.supervisor.clear_fault());
    CHECK(bench.supervisor.state() == State::Off);
    return true;
}

static bool a_stuck_sensor_is_caught_while_the_pa_keeps_heating() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.run(10);
    bench.twin.inject_sensor_fault(SensorFault::Stuck);
    const int taken = bench.until_state(State::Faulted, 60);
    CHECK(taken >= bench.config.sensor_stuck_ticks - 1);
    CHECK(taken <= bench.config.sensor_stuck_ticks + bench.config.stage_latency_ticks * 3 + 6);
    CHECK(bench.supervisor.fault() == Fault::SensorFault);
    CHECK(bench.every_stage_off());
    CHECK(!bench.supervisor.clear_fault());
    return true;
}

static bool an_out_of_range_sensor_is_never_trusted() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.run(10);
    bench.twin.inject_sensor_fault(SensorFault::OutOfRange);
    bench.run(1);
    CHECK(bench.supervisor.rf_inhibited());
    CHECK(!bench.twin.rf_active());
    CHECK(bench.until_state(State::Faulted, 50) >= 0);
    CHECK(bench.supervisor.fault() == Fault::SensorFault);
    CHECK(bench.every_stage_off());
    return true;
}

static bool a_cooling_failure_inhibits_then_trips_and_stops_in_order() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.run(10);
    bench.twin.set_cooling_failure(true);
    CHECK(bench.run_until([&] { return bench.supervisor.rf_inhibited(); }, 100) >= 0);
    CHECK(!bench.twin.rf_active());
    CHECK(bench.supervisor.fault() == Fault::None);
    CHECK(bench.until_state(State::Faulted, 100) >= 0);
    CHECK(bench.supervisor.fault() == Fault::OverTemperature);
    CHECK(bench.every_stage_off());
    CHECK(bench.stopped_in_order());
    CHECK(bench.muted_before_power_loss());
    CHECK(bench.twin.ordering_violations() == 0);
    // Still hot: the fault stays latched.
    CHECK(!bench.supervisor.clear_fault());
    return true;
}

static bool a_stage_that_fails_to_start_is_retried() {
    Bench bench;
    bench.twin.fail_next_starts(Stage::Pa, 2);
    CHECK(bench.bring_up());
    CHECK(bench.supervisor.retries_used() == 2);
    CHECK(bench.count("stage pa failed") == 2);
    CHECK(bench.twin.first_tick_of("stage pa on") >= 0);
    CHECK(bench.twin.ordering_violations() == 0);
    return true;
}

static bool a_stage_that_keeps_failing_ends_in_a_fault_with_nothing_left_on() {
    Bench bench;
    bench.twin.fail_next_starts(Stage::Pa, 3);
    CHECK(bench.supervisor.request_start());
    CHECK(bench.until_state(State::Faulted, 200) >= 0);
    CHECK(bench.supervisor.fault() == Fault::StageFailure);
    CHECK(bench.supervisor.retries_used() == bench.config.max_start_retries);
    CHECK(bench.every_stage_off());
    CHECK(bench.twin.first_tick_of("stage exciter off") < bench.twin.first_tick_of("stage psu off"));
    CHECK(bench.twin.ordering_violations() == 0);
    CHECK(bench.supervisor.clear_fault());
    CHECK(bench.supervisor.state() == State::Off);
    CHECK(bench.bring_up());
    return true;
}

static bool a_stage_slower_than_the_timeout_is_a_fault_after_the_retries() {
    Bench bench("stage_latency_ticks = 20\nstage_timeout_ticks = 4\nmax_start_retries = 1\n");
    CHECK(bench.supervisor.request_start());
    CHECK(bench.until_state(State::Faulted, 200) >= 0);
    CHECK(bench.supervisor.fault() == Fault::StageFailure);
    CHECK(bench.supervisor.retries_used() == 1);
    CHECK(bench.every_stage_off());
    CHECK(bench.twin.ordering_violations() == 0);
    return true;
}

static bool a_requested_stop_mutes_first_and_follows_the_configured_order() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.run(3);
    bench.supervisor.request_stop();
    CHECK(bench.supervisor.state() == State::ShuttingDown);
    CHECK(bench.twin.muted());
    CHECK(bench.until_state(State::Off, 50) >= 0);
    CHECK(bench.supervisor.fault() == Fault::None);
    CHECK(bench.every_stage_off());
    CHECK(bench.stopped_in_order());
    CHECK(bench.muted_before_power_loss());
    CHECK(bench.twin.ordering_violations() == 0);
    return true;
}

static bool the_twin_counts_a_wrong_stage_order_instead_of_hiding_it() {
    Bench wrong_stop("shutdown_order = psu,exciter,pa\n");
    CHECK(wrong_stop.go_on_air());
    wrong_stop.supervisor.request_stop();
    CHECK(wrong_stop.until_state(State::Off, 50) >= 0);
    CHECK(wrong_stop.twin.ordering_violations() >= 1);

    Bench wrong_start("startup_order = pa,exciter,psu\n");
    CHECK(wrong_start.bring_up());
    CHECK(wrong_start.twin.ordering_violations() >= 1);
    return true;
}

static bool a_start_is_refused_while_the_interlock_is_open_or_the_telemetry_silent() {
    Bench bench;
    bench.twin.set_interlock(false);
    CHECK(!bench.supervisor.request_start());
    CHECK(bench.supervisor.state() == State::Off);
    bench.twin.set_interlock(true);
    bench.twin.set_telemetry_lost(true);
    bench.run(2);
    CHECK(!bench.supervisor.request_start());
    bench.twin.set_telemetry_lost(false);
    bench.run(1);
    CHECK(bench.supervisor.request_start());
    return true;
}

static bool the_same_seed_gives_the_same_run_and_another_seed_a_different_one() {
    const std::uint64_t first = trace_of("seed = 1234567\n");
    CHECK(first != 0);
    CHECK(first == trace_of("seed = 1234567\n"));
    CHECK(first != trace_of("seed = 7654321\n"));
    return true;
}

int main() {
    return run_cases({
               {"start_brings_the_stages_up_in_order_with_the_rf_muted", start_brings_the_stages_up_in_order_with_the_rf_muted},
               {"on_air_is_refused_until_ready_and_then_heats_the_pa", on_air_is_refused_until_ready_and_then_heats_the_pa},
               {"high_temperature_mutes_and_the_rf_stays_off_until_asked_again", high_temperature_mutes_and_the_rf_stays_off_until_asked_again},
               {"a_stop_and_a_new_start_do_not_forget_a_thermal_mute", a_stop_and_a_new_start_do_not_forget_a_thermal_mute},
               {"an_open_interlock_mutes_at_once_and_stops_in_order", an_open_interlock_mutes_at_once_and_stops_in_order},
               {"an_interlock_opening_while_starting_stops_without_the_pa", an_interlock_opening_while_starting_stops_without_the_pa},
               {"lost_telemetry_mutes_at_once_and_latches_until_it_returns", lost_telemetry_mutes_at_once_and_latches_until_it_returns},
               {"a_short_heartbeat_gap_mutes_but_is_not_a_fault", a_short_heartbeat_gap_mutes_but_is_not_a_fault},
               {"telemetry_lost_while_starting_stops_everything", telemetry_lost_while_starting_stops_everything},
               {"a_short_sensor_dropout_inhibits_without_a_fault", a_short_sensor_dropout_inhibits_without_a_fault},
               {"a_long_sensor_dropout_is_a_fault_and_stops_in_order", a_long_sensor_dropout_is_a_fault_and_stops_in_order},
               {"a_stuck_sensor_is_caught_while_the_pa_keeps_heating", a_stuck_sensor_is_caught_while_the_pa_keeps_heating},
               {"an_out_of_range_sensor_is_never_trusted", an_out_of_range_sensor_is_never_trusted},
               {"a_cooling_failure_inhibits_then_trips_and_stops_in_order", a_cooling_failure_inhibits_then_trips_and_stops_in_order},
               {"a_stage_that_fails_to_start_is_retried", a_stage_that_fails_to_start_is_retried},
               {"a_stage_that_keeps_failing_ends_in_a_fault_with_nothing_left_on", a_stage_that_keeps_failing_ends_in_a_fault_with_nothing_left_on},
               {"a_stage_slower_than_the_timeout_is_a_fault_after_the_retries", a_stage_slower_than_the_timeout_is_a_fault_after_the_retries},
               {"a_requested_stop_mutes_first_and_follows_the_configured_order", a_requested_stop_mutes_first_and_follows_the_configured_order},
               {"the_twin_counts_a_wrong_stage_order_instead_of_hiding_it", the_twin_counts_a_wrong_stage_order_instead_of_hiding_it},
               {"a_start_is_refused_while_the_interlock_is_open_or_the_telemetry_silent", a_start_is_refused_while_the_interlock_is_open_or_the_telemetry_silent},
               {"the_same_seed_gives_the_same_run_and_another_seed_a_different_one", the_same_seed_gives_the_same_run_and_another_seed_a_different_one},
           }) == 0
               ? 0
               : 1;
}
