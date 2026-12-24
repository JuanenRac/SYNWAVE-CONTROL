// =============================================================================
// SYNWAVE - tests/test_load_shed.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The order in which loads are switched off and come back, on invented example values, also in the simulated supervisor.
#include <cstdlib>
#include <string>

#include "synwave/supervisor_console.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

ShedLimits shed_limits() {
    ShedLimits out;
    if (!load_shed_limits(std::string(SYNWAVE_TEST_DIR) + "/load_shed_limits_example.cfg", out)) {
        std::exit(2);
    }
    return out;
}

TxLimits tx_limits() {
    TxLimits out;
    if (!load_tx_limits(std::string(SYNWAVE_TEST_DIR) + "/transmitter_limits_example.cfg", out)) {
        std::exit(2);
    }
    return out;
}

bool usb_goes_first_and_the_leds_later() {
    LoadShedder shedder(shed_limits());
    SimulatedShedSwitches switches;
    CHECK(switches.set(ShedLoad::ServiceUsb, true));
    shedder.sample(switches, 0, 18000, 50, false);
    shedder.sample(switches, 299, 18000, 50, false);
    CHECK(shedder.level() == 0);
    shedder.sample(switches, 300, 18000, 50, false);
    CHECK(shedder.level() == 1 && !switches.on(ShedLoad::ServiceUsb) && switches.on(ShedLoad::FrontLeds));
    shedder.sample(switches, 1199, 18000, 50, false);
    CHECK(shedder.level() == 1);
    shedder.sample(switches, 1200, 18000, 50, false);
    CHECK(shedder.level() == 2 && !switches.on(ShedLoad::FrontLeds));
    // Back in the reverse order, one at a time, after a good while.
    shedder.sample(switches, 2000, 24000, 30, false);
    shedder.sample(switches, 4499, 24000, 30, false);
    CHECK(shedder.level() == 2);
    shedder.sample(switches, 4500, 24000, 30, false);
    CHECK(shedder.level() == 1 && switches.on(ShedLoad::FrontLeds) && !switches.on(ShedLoad::ServiceUsb));
    shedder.sample(switches, 7000, 24000, 30, false);
    CHECK(shedder.level() == 0 && switches.on(ShedLoad::ServiceUsb));
    return true;
}

bool a_usb_that_was_off_stays_off_and_a_copy_gets_a_limited_time() {
    LoadShedder shedder(shed_limits());
    SimulatedShedSwitches switches;
    shedder.sample(switches, 0, 24000, 95, true);
    shedder.sample(switches, 1200, 24000, 95, true);
    shedder.sample(switches, 1899, 24000, 95, true);
    CHECK(shedder.level() == 0);
    shedder.sample(switches, 1900, 24000, 95, true);
    CHECK(shedder.level() == 1);
    shedder.sample(switches, 2000, 24000, 30, false);
    shedder.sample(switches, 4500, 24000, 30, false);
    CHECK(shedder.level() == 0 && !switches.on(ShedLoad::ServiceUsb));
    return true;
}

bool a_missing_reading_a_failed_write_or_no_file_switch_nothing() {
    SimulatedShedSwitches switches;
    LoadShedder blind(shed_limits());
    blind.sample(switches, 0, std::nullopt, std::nullopt, false);
    blind.sample(switches, 60000, std::nullopt, std::nullopt, false);
    CHECK(blind.level() == 0);
    LoadShedder stuck(shed_limits());
    switches.fail = true;
    stuck.sample(switches, 0, 18000, 50, false);
    stuck.sample(switches, 5000, 18000, 50, false);
    CHECK(stuck.level() == 0);
    switches.fail = false;
    LoadShedder none;
    none.sample(switches, 0, 1000, 200, false);
    none.sample(switches, 60000, 1000, 200, false);
    CHECK(none.level() == 0 && switches.on(ShedLoad::FrontLeds));
    ShedLimits refused;
    CHECK(!parse_shed_limits("start_below_mv = 19000\n", refused) && !refused.loaded);
    return true;
}

bool the_simulated_supervisor_sheds_and_the_rf_is_not_touched() {
    SimulatedSupervisor supervisor(tx_limits(), {}, "", {{}, shed_limits()});
    supervisor.require_ceiling(false);
    supervisor.step(0);
    CHECK(supervisor.command("usb on").find("refused") == std::string::npos);
    CHECK(supervisor.command("arm").find("ARMED_MUTED") != std::string::npos);
    CHECK(supervisor.command("activate").find("TX_ACTIVE") != std::string::npos);
    CHECK(supervisor.command("supply 18000 50").find("refused") == std::string::npos);
    for (std::uint64_t now = 100; now <= 1500; now += 100) {
        supervisor.step(now);
    }
    const std::string line = supervisor.state_line();
    CHECK(line.find("\"load_shed\":\"USB_SERVICE_AND_LEDS\"") != std::string::npos);
    CHECK(line.find("\"service_usb\":false,\"front_leds\":false") != std::string::npos);
    CHECK(line.find("PWR_LOAD_SHED") != std::string::npos);
    CHECK(supervisor.transmitter().on_air());
    CHECK(supervisor.command("usb on").rfind("refused", 0) == 0);
    return true;
}

}  // namespace

int main() {
    return run_cases({{"usb goes first and the leds later", usb_goes_first_and_the_leds_later},
                      {"a usb that was off stays off and a copy waits", a_usb_that_was_off_stays_off_and_a_copy_gets_a_limited_time},
                      {"no reading, no write or no file switch nothing", a_missing_reading_a_failed_write_or_no_file_switch_nothing},
                      {"the simulated supervisor sheds, the RF stays", the_simulated_supervisor_sheds_and_the_rf_is_not_touched}});
}
