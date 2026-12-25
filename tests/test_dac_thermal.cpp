// =============================================================================
// SYNWAVE - tests/test_dac_thermal.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The converter module over its temperature: the guard and the simulated supervisor on air. Simulation only.
#include <limits>
#include <optional>
#include <string>

#include "synwave/supervisor_console.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

TxLimits limits() {
    TxLimits out;
    if (!load_tx_limits(SYNWAVE_TEST_DIR "/transmitter_limits_example.cfg", out)) {
        out = {};
    }
    return out;
}

bool a_unit_may_only_lower_the_limits() {
    DacThermalLimits set;
    CHECK(set.mute_above_c == 85 && set.release_c == 80);
    CHECK(parse_dac_thermal_limits("dac_mute_above_c = 85\ndac_release_c = 80\n", set));
    for (const char* bad : {"dac_mute_above_c = 86\ndac_release_c = 70\n", "dac_mute_above_c = 85\ndac_release_c = 81\n",
                            "dac_mute_above_c = 70\ndac_release_c = 66\n", "dac_mute_above_c = 4\ndac_release_c = 0\n",
                            "dac_mute_above_c = 200\ndac_release_c = 100\n", "dac_mute_above_c = -1\ndac_release_c = 0\n",
                            "dac_mute_above_c = 70\n", "dac_release_c = 60\n", ""}) {
        DacThermalLimits kept;
        CHECK(!parse_dac_thermal_limits(bad, kept));
        CHECK(kept.mute_above_c == 85 && kept.release_c == 80);
    }
    CHECK(parse_dac_thermal_limits("dac_mute_above_c = 70\ndac_release_c = 65\n", set));
    CHECK(set.mute_above_c == 70 && set.release_c == 65);
    DacThermalGuard guard(set);
    CHECK(guard.sample(70.0));
    CHECK(!guard.sample(70.5));
    CHECK(!guard.sample(66.0));
    CHECK(guard.sample(65.0));
    // A figure above the factory one given in code is not taken either.
    DacThermalGuard raised(DacThermalLimits{120, 100});
    CHECK(raised.limits().mute_above_c == 85 && raised.limits().release_c == 80);
    return true;
}

bool the_supervisor_takes_the_lower_limit() {
    ServiceLimits services;
    std::string text;
    CHECK(detail::read_text_file(SYNWAVE_TEST_DIR "/dac_thermal_example.cfg", text));
    CHECK(parse_dac_thermal_limits(text, services.dac));
    SimulatedSupervisor supervisor(limits(), {}, {}, services);
    supervisor.require_ceiling(false);
    supervisor.step(0);
    supervisor.command("arm");
    supervisor.command("activate");
    CHECK(supervisor.transmitter().on_air());
    supervisor.command("dac-temp 71");
    CHECK(!supervisor.transmitter().on_air() && !supervisor.transmitter().fault().empty());
    return true;
}

bool nothing_is_usable_without_a_reading() {
    DacThermalGuard guard;
    CHECK(!guard.usable());
    CHECK(!guard.sample(std::nullopt));
    CHECK(!guard.sample(std::numeric_limits<double>::quiet_NaN()));
    CHECK(!guard.sample(-100.0));
    CHECK(!guard.sample(1000.0));
    CHECK(guard.sample(40.0));
    CHECK(!guard.sample(std::nullopt));
    return true;
}

bool above_the_limit_it_stays_out_until_released() {
    DacThermalGuard guard;
    CHECK(guard.sample(1.0 * kDacMuteAboveC));
    CHECK(!guard.sample(kDacMuteAboveC + 0.1));
    CHECK(guard.hot());
    CHECK(!guard.sample(kDacReleaseC + 0.1));
    CHECK(!guard.sample(std::nullopt));
    CHECK(!guard.sample(kDacReleaseC + 0.1));
    CHECK(guard.sample(kDacReleaseC));
    return true;
}

bool a_hot_module_takes_the_unit_off_air_and_cooling_gives_nothing_back() {
    SimulatedSupervisor supervisor(limits());
    supervisor.require_ceiling(false);
    supervisor.step(0);
    supervisor.command("arm");
    supervisor.command("activate");
    CHECK(supervisor.transmitter().on_air());
    supervisor.command("dac-temp 85");
    CHECK(supervisor.transmitter().on_air());
    supervisor.command("dac-temp 86");
    CHECK(!supervisor.transmitter().on_air() && !supervisor.transmitter().rf_requested());
    CHECK(!supervisor.transmitter().fault().empty());
    supervisor.command("dac-temp 40");
    CHECK(!supervisor.transmitter().on_air() && !supervisor.transmitter().fault().empty());
    supervisor.command("activate");
    CHECK(!supervisor.transmitter().on_air());
    return true;
}

bool a_module_that_is_not_read_does_not_arm() {
    SimulatedSupervisor supervisor(limits());
    supervisor.require_ceiling(false);
    supervisor.step(0);
    supervisor.command("dac-temp unread");
    supervisor.command("arm");
    CHECK(!supervisor.transmitter().rf_requested());
    CHECK(supervisor.command("dac-temp hot").rfind("refused:", 0) == 0);
    return true;
}

}  // namespace

int main() {
    return run_cases({{"a_unit_may_only_lower_the_limits", a_unit_may_only_lower_the_limits},
                      {"the_supervisor_takes_the_lower_limit", the_supervisor_takes_the_lower_limit},
                      {"nothing_is_usable_without_a_reading", nothing_is_usable_without_a_reading},
                      {"above_the_limit_it_stays_out_until_released", above_the_limit_it_stays_out_until_released},
                      {"a_hot_module_takes_the_unit_off_air_and_cooling_gives_nothing_back",
                       a_hot_module_takes_the_unit_off_air_and_cooling_gives_nothing_back},
                      {"a_module_that_is_not_read_does_not_arm", a_module_that_is_not_read_does_not_arm}}) == 0
               ? 0
               : 1;
}
