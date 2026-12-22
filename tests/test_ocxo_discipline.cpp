// =============================================================================
// SYNWAVE - tests/test_ocxo_discipline.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#include <cmath>
#include <string>

#include "synwave/ocxo_discipline.hpp"
#include "synwave/reference_telemetry.hpp"
#include "synwave/reference_twin.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

DisciplineConfig bench() {
    DisciplineConfig config;
    std::string error;
    if (!load_discipline_file(SYNWAVE_BENCH_CFG, config, error)) {
        std::printf("FAIL %s\n", error.c_str());
    }
    return config;
}

ReferenceTwin twin_for(const DisciplineConfig& config) { return ReferenceTwin(2048, 2048, config.ppb_per_code, 10.0); }

// Runs the world in one second ticks.
void run(ReferenceTwin& twin, OcxoDiscipline& loop, double& now, int seconds) {
    for (int i = 0; i < seconds; ++i) {
        now += 1.0;
        twin.advance(1.0);
        loop.step(now);
    }
}

bool shipped_file_is_off_and_writes_nothing() {
    DisciplineConfig config;
    std::string error;
    CHECK(load_discipline_file(SYNWAVE_SHIPPED_CFG, config, error));
    CHECK(!config.enabled);
    CHECK(!config.has_range());
    CHECK(config.ppb_per_code == 0.0);
    ReferenceTwin twin(2048, 2048, 0.5, 10.0);
    twin.ocxo_offset_ppb = 300.0;
    OcxoDiscipline loop(config, twin, twin);
    double now = 0.0;
    run(twin, loop, now, 600);
    CHECK(loop.step(now) == DisciplineAction::Disabled);
    CHECK(twin.writes() == 0);
    return true;
}

bool enabling_needs_every_value_and_refusals_change_nothing() {
    DisciplineConfig config;
    std::string error;
    CHECK(!parse_discipline_config("enabled = true\n", config, error));
    CHECK(!config.enabled);
    CHECK(!parse_discipline_config("code_min = 10\ncode_max = 5\n", config, error));
    CHECK(!parse_discipline_config("ppb_per_code = 1.5\n", config, error));
    CHECK(!parse_discipline_config("filter_weight = 2\n", config, error));
    CHECK(!parse_discipline_config("ppb_per_code = nan\n", config, error));
    CHECK(!parse_discipline_config("enabled = yes\n", config, error));
    CHECK(!parse_discipline_config("gain = 1\n", config, error));
    CHECK(!config.has_range());
    CHECK(bench().enabled);
    return true;
}

bool start_up_converges_with_limited_steps() {
    const DisciplineConfig config = bench();
    ReferenceTwin twin = twin_for(config);
    twin.ocxo_offset_ppb = -45.0;
    OcxoDiscipline loop(config, twin, twin);
    double now = 0.0;
    int previous = twin.code();
    for (int i = 0; i < 900; ++i) {
        run(twin, loop, now, 1);
        CHECK(std::abs(twin.code() - previous) <= config.max_step_codes);
        previous = twin.code();
    }
    CHECK(std::fabs(twin.error_ppb()) < 1.0);
    return true;
}

bool slow_drift_is_followed() {
    const DisciplineConfig config = bench();
    ReferenceTwin twin = twin_for(config);
    twin.ocxo_drift_ppb_per_s = 0.01;
    OcxoDiscipline loop(config, twin, twin);
    double now = 0.0;
    run(twin, loop, now, 3000);
    CHECK(std::fabs(twin.error_ppb()) < 2.0);
    return true;
}

bool loss_leaves_the_trim_and_return_acquires_again() {
    const DisciplineConfig config = bench();
    ReferenceTwin twin = twin_for(config);
    twin.ocxo_offset_ppb = 20.0;
    OcxoDiscipline loop(config, twin, twin);
    double now = 0.0;
    run(twin, loop, now, 600);
    const int code = twin.code();
    const int writes = twin.writes();
    twin.reference_present = false;
    run(twin, loop, now, 1);
    CHECK(loop.step(now) == DisciplineAction::NoReference);
    twin.ocxo_offset_ppb += 15.0;
    run(twin, loop, now, 600);
    CHECK(twin.code() == code);
    CHECK(twin.writes() == writes);
    twin.reference_present = true;
    run(twin, loop, now, 40);  // fewer samples than acquisition needs
    CHECK(twin.writes() == writes);
    run(twin, loop, now, 600);
    CHECK(std::fabs(twin.error_ppb()) < 1.0);
    return true;
}

bool a_jump_is_set_aside_until_it_holds() {
    const DisciplineConfig config = bench();
    ReferenceTwin twin = twin_for(config);
    OcxoDiscipline loop(config, twin, twin);
    double now = 0.0;
    run(twin, loop, now, 300);
    const int code = twin.code();
    twin.external_offset_ppb = 500.0;
    run(twin, loop, now, 25);  // one sample of the jumped value
    twin.external_offset_ppb = 0.0;
    run(twin, loop, now, 300);
    CHECK(loop.rejected_total() > 0);
    CHECK(twin.code() == code);
    twin.external_offset_ppb = 100.0;
    run(twin, loop, now, 1500);
    CHECK(std::fabs(twin.error_ppb()) < 1.0);
    return true;
}

bool a_wildly_wrong_reference_is_never_followed() {
    const DisciplineConfig config = bench();
    ReferenceTwin twin = twin_for(config);
    twin.external_offset_ppb = 200000.0;
    OcxoDiscipline loop(config, twin, twin);
    double now = 0.0;
    run(twin, loop, now, 600);
    CHECK(twin.writes() == 0);
    return true;
}

bool travel_ends_are_respected_and_reported() {
    const DisciplineConfig config = bench();
    ReferenceTwin twin = twin_for(config);
    twin.ocxo_offset_ppb = -5000.0;
    OcxoDiscipline loop(config, twin, twin);
    double now = 0.0;
    run(twin, loop, now, 3000);
    CHECK(twin.code() == config.code_max);
    const auto readings = read_reference_telemetry(twin, twin, config);
    CHECK(readings[3].quality == Quality::Valid);
    CHECK(readings[3].value == 100.0);
    CHECK(readings[3].sensor_state == "at_limit");
    return true;
}

bool failures_and_restarts_do_not_move_the_converter() {
    const DisciplineConfig config = bench();
    ReferenceTwin twin = twin_for(config);
    twin.ocxo_offset_ppb = 30.0;
    OcxoDiscipline loop(config, twin, twin);
    double now = 0.0;
    twin.converter_fail = true;
    run(twin, loop, now, 300);
    CHECK(twin.writes() == 0);
    twin.converter_fail = false;
    twin.registers_fail = true;
    run(twin, loop, now, 300);
    CHECK(twin.writes() == 0);
    twin.registers_fail = false;
    run(twin, loop, now, 600);
    const int code = twin.code();
    const int writes = twin.writes();
    OcxoDiscipline restarted(config, twin, twin);
    CHECK(restarted.step(now) == DisciplineAction::Acquiring);
    CHECK(twin.code() == code);
    CHECK(twin.writes() == writes);
    return true;
}

bool telemetry_never_shows_a_missing_value_as_zero() {
    const DisciplineConfig config = bench();
    ReferenceTwin twin = twin_for(config);
    twin.registers_fail = true;
    twin.converter_fail = true;
    for (const TelemetryReading& reading : read_reference_telemetry(twin, twin, config)) {
        CHECK(reading.quality == Quality::Unavailable);
        CHECK(telemetry_json(reading, "simulator").find("\"value\":null") != std::string::npos);
    }
    twin.registers_fail = false;
    twin.converter_fail = false;
    twin.reference_present = false;
    auto readings = read_reference_telemetry(twin, twin, config);
    CHECK(readings[0].quality == Quality::Unavailable);
    CHECK(readings[1].quality == Quality::Invalid);
    twin.reference_present = true;
    CHECK(read_reference_telemetry(twin, twin, config)[0].quality == Quality::Invalid);  // no gate finished yet
    CHECK(read_reference_telemetry(twin, twin, DisciplineConfig{})[3].quality == Quality::Unavailable);
    return true;
}

bool telemetry_reports_the_registers() {
    const DisciplineConfig config = bench();
    ReferenceTwin twin = twin_for(config);
    twin.ocxo_offset_ppb = 12.3;
    twin.advance(10.0);
    twin.mute_feedback = kMuteRequested | kMuteReadBack | kMuteReadingValid | kMuteLoopClosed | kMutePermission;
    const auto readings = read_reference_telemetry(twin, twin, config);
    CHECK(std::fabs(readings[0].value + 12.3) < 1e-9);
    CHECK(readings[1].quality == Quality::Valid);
    CHECK(readings[1].value == 1.0);
    CHECK(readings[2].value == 5.0);
    CHECK(readings[2].sensor_state == "loop_closed=1 cut_latched=0 permission=1");
    CHECK(telemetry_json(readings[0], "simulator") ==
          "{\"schema_version\":\"0.1\",\"metric_id\":\"CLOCK_REF_ERROR\",\"source_id\":\"simulator\",\"value\":-12.3,"
          "\"unit\":\"ppb\",\"quality\":\"VALID\"}");
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"shipped file is off and writes nothing", shipped_file_is_off_and_writes_nothing},
        {"enabling needs every value", enabling_needs_every_value_and_refusals_change_nothing},
        {"start up converges with limited steps", start_up_converges_with_limited_steps},
        {"slow drift is followed", slow_drift_is_followed},
        {"loss holds the trim, return acquires again", loss_leaves_the_trim_and_return_acquires_again},
        {"a jump is set aside until it holds", a_jump_is_set_aside_until_it_holds},
        {"a wildly wrong reference is never followed", a_wildly_wrong_reference_is_never_followed},
        {"travel ends are respected and reported", travel_ends_are_respected_and_reported},
        {"failures and restarts do not move the converter", failures_and_restarts_do_not_move_the_converter},
        {"telemetry never shows a missing value as zero", telemetry_never_shows_a_missing_value_as_zero},
        {"telemetry reports the registers", telemetry_reports_the_registers},
    });
}
