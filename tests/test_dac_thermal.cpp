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
    CHECK(guard.sample(kDacMuteAboveC));
    CHECK(!guard.sample(kDacMuteAboveC + 0.1));
    CHECK(guard.hot());
    CHECK(!guard.sample(kDacReleaseC + 0.1));
    CHECK(!guard.sample(std::nullopt));
    CHECK(!guard.sample(kDacReleaseC + 0.1));
    CHECK(guard.sample(kDacReleaseC));
    return true;
}

TxLimits limits() {
    TxLimits out;
    if (!load_tx_limits(SYNWAVE_TEST_DIR "/transmitter_limits_example.cfg", out)) {
        out = {};
    }
    return out;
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
    return run_cases({{"nothing_is_usable_without_a_reading", nothing_is_usable_without_a_reading},
                      {"above_the_limit_it_stays_out_until_released", above_the_limit_it_stays_out_until_released},
                      {"a_hot_module_takes_the_unit_off_air_and_cooling_gives_nothing_back",
                       a_hot_module_takes_the_unit_off_air_and_cooling_gives_nothing_back},
                      {"a_module_that_is_not_read_does_not_arm", a_module_that_is_not_read_does_not_arm}}) == 0
               ? 0
               : 1;
}
