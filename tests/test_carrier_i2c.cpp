// =============================================================================
// SYNWAVE - tests/test_carrier_i2c.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// One channel at a time, the two limits of the level, what a failing bus leaves, and the record of the oscillator.
#include <filesystem>
#include <fstream>
#include <string>

#include "synwave/carrier_i2c.hpp"
#include "synwave/ocxo_memory.hpp"
#include "synwave/supervisor_console.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

bool one_channel_at_a_time_and_all_closed_after() {
    SimI2cBus bus;
    ChannelMux mux(bus);
    std::uint8_t mask = 0xFF;
    CHECK(mux.with_channel(1, [&] {
        CHECK(bus.read_mux(mask) && mask == 2);
        CHECK(!mux.with_channel(2, [] { return true; }));  // no second channel while one is open
        return true;
    }));
    CHECK(bus.read_mux(mask) && mask == 0 && !bus.two_open);
    CHECK(!mux.with_channel(8, [] { return true; }));
    CHECK(!mux.with_channel(1, [] { return false; }));
    CHECK(bus.read_mux(mask) && mask == 0);
    bus.mux_stuck = true;
    CHECK(!mux.with_channel(3, [] { return true; }));  // read back differs: nothing is run
    CHECK(mux.errors() == 2);
    return true;
}

bool the_two_limits_of_a_ceiling() {
    const LevelCalibration calibration{true, 100};  // invented: +10 dBm at full scale
    const LevelLimits at_zero = level_limits(calibration, 0);
    CHECK(at_zero.usable && at_zero.min_attenuation_steps == 20 && at_zero.max_gain_tenths == 0);
    const LevelLimits uneven = level_limits(calibration, -3);
    CHECK(uneven.min_attenuation_steps == 21 && uneven.max_gain_tenths == 0);
    CHECK(uneven.max_gain_tenths + 100 - uneven.min_attenuation_steps * 5 <= -3);
    CHECK(level_limits(calibration, 200).min_attenuation_steps == 0);
    CHECK(!level_limits(calibration, -300).usable);  // the attenuator cannot reach it
    CHECK(!level_limits({}, 0).usable);
    LevelCalibration read;
    CHECK(parse_level_calibration("full_scale_tenths_dbm = 100\n", read) && read.full_scale_tenths == 100);
    CHECK(!parse_level_calibration("", read));
    return true;
}

bool a_request_past_a_limit_is_refused_not_clipped() {
    SimI2cBus bus;
    ChannelMux mux(bus);
    AttenuatorStage stage(mux, bus);
    CHECK(!stage.set(63, -100));  // without limits nothing is taken
    CHECK(stage.start() && bus.latched == 63);
    stage.limits(level_limits({true, 100}, 0));
    CHECK(!stage.set(19, 0));
    CHECK(!stage.set(20, 1));
    CHECK(stage.steps() == 63 && bus.latched == 63);
    CHECK(stage.set(20, 0) && bus.latched == 20);
    stage.limits(level_limits({true, 100}, -100));  // a lower ceiling moves it at once
    CHECK(bus.latched == 40);
    return true;
}

bool a_failing_bus_leaves_nothing_louder() {
    SimI2cBus bus;
    ChannelMux mux(bus);
    AttenuatorStage stage(mux, bus);
    stage.limits(level_limits({true, 100}, 0));
    CHECK(stage.set(30, 0));
    bus.devices_dead = true;
    CHECK(!stage.set(20, 0));
    CHECK(!stage.ready() && bus.latched == 30);
    bus.devices_dead = false;
    CHECK(stage.set(25, 0) && bus.latched == 25);
    bus.mux_dead = true;
    CHECK(!stage.set(21, 0) && bus.latched == 25);
    return true;
}

bool the_supervisor_applies_the_limits_of_its_ceiling() {
    TxLimits limits;
    CHECK(load_tx_limits(SYNWAVE_TEST_DIR "/transmitter_limits_example.cfg", limits));
    ServiceLimits services;
    services.level = {true, 100};
    SimulatedSupervisor unit(limits, {}, {}, services);
    unit.step(0);
    CHECK(unit.command("attenuator 63 0").find("refused") == 0);  // no ceiling yet
    unit.command("ceiling 0 raise");
    unit.step(10);
    CHECK(unit.command("attenuator 19 0").find("refused") == 0);
    CHECK(unit.command("attenuator 24 5").find("refused") != 0);
    CHECK(unit.state_line().find("\"attenuator_steps\":24") != std::string::npos);
    unit.command("i2c fail");
    CHECK(unit.command("attenuator 30 0").find("refused") == 0);
    return true;
}

bool the_oscillator_is_saved_every_ten_minutes_while_locked() {
    const auto dir = std::filesystem::temp_directory_path() / "synwave_ocxo_memory";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    {
        OcxoMemory memory(dir.string(), 0, 1000);
        CHECK(!memory.last().stored && memory.last().code == 500);
        memory.step(0, true, 510, 0.5, 450, 100);
        memory.step(599'999, true, 511, 0.5, 450, 200);
        CHECK(!memory.last().stored);
        memory.step(600'000, true, 512, 0.5, 451, 300);
        CHECK(memory.last().stored && memory.last().code == 512 && !memory.write_failed());
        memory.step(700'000, false, 999, 0.5, 451, 400);  // no reference: nothing is learned
        memory.step(1'300'000, true, 700, 0.5, 451, 500);
        CHECK(memory.last().code == 512);
    }
    OcxoMemory again(dir.string(), 0, 1000);
    CHECK(again.last().stored && again.last().code == 512 && again.last().temperature_tenths == 451);
    OcxoMemory narrower(dir.string(), 0, 100);
    CHECK(!narrower.last().stored && narrower.last().code == 50);
    std::ofstream(dir / "ocxo.a") << "broken";
    std::ofstream(dir / "ocxo.b") << "broken";
    OcxoMemory damaged(dir.string(), 0, 1000);
    CHECK(!damaged.last().stored && damaged.last().code == 500);
    return true;
}

bool a_hot_or_swinging_oscillator_is_not_trusted() {
    OcxoMemory memory({}, 0, 10);
    memory.step(0, true, 5, 0.0, 450, 0);
    CHECK(!memory.drift_unreliable());
    memory.step(1000, true, 5, 0.0, 501, 0);
    CHECK(memory.drift_unreliable());
    memory.step(700'000, true, 5, 0.0, 501, 0);
    CHECK(!memory.drift_unreliable());
    memory.step(701'000, true, 5, 0.0, 681, 0);
    CHECK(memory.drift_unreliable());
    memory.step(2'000'000, true, 5, 0.0, std::nullopt, 0);
    CHECK(memory.drift_unreliable());
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"one channel at a time and all closed after", one_channel_at_a_time_and_all_closed_after},
        {"the two limits of a ceiling", the_two_limits_of_a_ceiling},
        {"a request past a limit is refused", a_request_past_a_limit_is_refused_not_clipped},
        {"a failing bus leaves nothing louder", a_failing_bus_leaves_nothing_louder},
        {"the supervisor applies the limits of its ceiling", the_supervisor_applies_the_limits_of_its_ceiling},
        {"the oscillator is saved every ten minutes", the_oscillator_is_saved_every_ten_minutes_while_locked},
        {"a hot or swinging oscillator is not trusted", a_hot_or_swinging_oscillator_is_not_trusted},
    });
}
