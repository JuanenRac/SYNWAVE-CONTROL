// =============================================================================
// SYNWAVE - tests/test_supervisor_arming.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The two orders of the stage supervisor, and that no condition clearing gives the RF back. Simulation only.
#include <cstdlib>
#include <string>

#include "protection_support.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

struct Bench {
    Config config;
    TransmitterTwin twin;
    Supervisor supervisor;
    ExampleProtection protection{twin, supervisor};

    static Config with(const char* extra) {
        Config config;
        std::string error;
        if (!load_config_file(SYNWAVE_DEFAULTS_CFG, config, error) || !parse_config(extra, config, error)) {
            std::printf("bad test configuration: %s\n", error.c_str());
            std::exit(2);
        }
        return config;
    }

    explicit Bench(const char* extra = "") : config(with(extra)), twin(config), supervisor(config, twin) {}

    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) {
            twin.advance();
            supervisor.step();
        }
    }

    bool bring_up() {
        if (!supervisor.request_start()) {
            return false;
        }
        for (int i = 0; i < 200 && supervisor.pa_stages() != PaStages::Up; ++i) {
            run(1);
        }
        return supervisor.pa_stages() == PaStages::Up;
    }

    // Muted on every step, and neither the old arming nor no arming gets the RF.
    bool stays_off(std::uint32_t old_id, int ticks) {
        for (int i = 0; i < ticks; ++i) {
            run(1);
            if (!twin.muted() || twin.rf_active() || supervisor.state() == TxState::TxActive) {
                return false;
            }
        }
        return !supervisor.activate(old_id) && !supervisor.activate(0) && twin.muted();
    }
};

bool being_on_air_takes_two_orders_and_an_id_is_used_once() {
    Bench bench;
    CHECK(bench.supervisor.state() == TxState::DisarmedReady);
    CHECK(bench.supervisor.request_arm() == 0);  // the stages are off
    CHECK(bench.bring_up());
    CHECK(!bench.supervisor.activate(1));  // nothing armed
    const std::uint32_t id = bench.supervisor.request_arm();
    CHECK(id != 0 && bench.supervisor.arm_id() == id);
    CHECK(bench.supervisor.state() == TxState::ArmedMuted);
    CHECK(bench.supervisor.request_arm() == 0);
    bench.run(5);
    CHECK(bench.twin.muted() && bench.supervisor.drive_percent() == 0);
    CHECK(!bench.supervisor.activate(id + 1));
    CHECK(bench.supervisor.activate(id));
    CHECK(bench.supervisor.state() == TxState::TxActive && bench.twin.rf_active());
    CHECK(bench.supervisor.request_mute() == MuteResult::Confirmed);
    CHECK(bench.supervisor.state() == TxState::DisarmedReady);
    CHECK(!bench.supervisor.activate(id));
    const std::uint32_t next = bench.supervisor.request_arm();
    CHECK(next != 0 && next != id);
    CHECK(!bench.supervisor.activate(id));
    CHECK(bench.twin.muted());
    return true;
}

bool an_arming_expires() {
    Bench bench("arm_validity_ticks = 3\n");
    CHECK(bench.bring_up());
    const std::uint32_t id = bench.supervisor.request_arm();
    bench.run(3);
    CHECK(bench.supervisor.state() == TxState::ArmedMuted);
    bench.run(1);
    CHECK(bench.supervisor.state() == TxState::DisarmedReady);
    CHECK(bench.stays_off(id, 20));
    return true;
}

bool a_thermal_mute_never_returns_the_rf_when_it_cools() {
    Bench bench;
    CHECK(bench.bring_up());
    const std::uint32_t id = bench.supervisor.request_arm();
    CHECK(bench.supervisor.activate(id));
    for (int i = 0; i < 200 && !bench.supervisor.rf_inhibited(); ++i) {
        bench.run(1);
    }
    CHECK(bench.supervisor.state() == TxState::DisarmedReady && bench.twin.muted());
    CHECK(bench.supervisor.request_arm() == 0);  // still above the release limit
    CHECK(bench.stays_off(id, 400));
    CHECK(bench.twin.temperature().celsius <= bench.config.temp_release_c);
    CHECK(bench.supervisor.state() == TxState::DisarmedReady && bench.supervisor.inhibit_count() == 1);
    CHECK(bench.supervisor.activate(bench.supervisor.request_arm()));
    CHECK(bench.twin.rf_active());
    return true;
}

bool heat_while_armed_disarms_and_a_cleared_trip_ends_disarmed() {
    Bench bench;
    CHECK(bench.bring_up());
    const std::uint32_t id = bench.supervisor.request_arm();
    bench.twin.set_cooling_failure(true);
    for (int i = 0; i < 100 && bench.supervisor.state() == TxState::ArmedMuted; ++i) {
        bench.run(1);
    }
    CHECK(bench.supervisor.state() == TxState::DisarmedReady && bench.supervisor.rf_inhibited());
    CHECK(!bench.supervisor.activate(id) && bench.twin.muted());
    for (int i = 0; i < 100 && bench.supervisor.fault() == Fault::None; ++i) {
        bench.run(1);
    }
    CHECK(bench.supervisor.fault() == Fault::OverTemperature);
    CHECK(bench.supervisor.state() == TxState::FaultLatched);
    bench.twin.set_cooling_failure(false);
    CHECK(bench.stays_off(id, 300));
    CHECK(bench.supervisor.state() == TxState::FaultLatched);  // cooling down clears nothing
    CHECK(bench.supervisor.clear_fault());
    CHECK(bench.supervisor.state() == TxState::DisarmedReady);
    CHECK(bench.stays_off(id, 50));
    return true;
}

struct Cause {
    const char* name;
    void (*apply)(Bench&);
    void (*remove)(Bench&);
};

const Cause kCauses[] = {
    {"sensor dropout", [](Bench& b) { b.twin.inject_sensor_fault(SensorFault::Dropout); },
     [](Bench& b) { b.twin.inject_sensor_fault(SensorFault::None); }},
    {"heartbeat gap", [](Bench& b) { b.twin.set_telemetry_lost(true); },
     [](Bench& b) { b.twin.set_telemetry_lost(false); }},
    {"amplifier reading", [](Bench& b) { b.protection.plant.set_dropout(true); },
     [](Bench& b) { b.protection.plant.set_dropout(false); }},
    {"interlock", [](Bench& b) { b.twin.set_interlock(false); }, [](Bench& b) { b.twin.set_interlock(true); }},
    {"mute order", [](Bench& b) { b.supervisor.request_mute(); }, [](Bench&) {}},
    {"stop order", [](Bench& b) { b.supervisor.request_stop(); }, [](Bench&) {}},
};

bool whatever_cancels_an_arming_needs_a_new_one() {
    for (const Cause& cause : kCauses) {
        std::printf("  %s\n", cause.name);
        Bench bench;
        CHECK(bench.bring_up());
        const std::uint32_t id = bench.supervisor.request_arm();
        CHECK(id != 0);
        cause.apply(bench);
        bench.run(1);
        CHECK(bench.supervisor.state() != TxState::ArmedMuted && bench.twin.muted());
        cause.remove(bench);
        CHECK(bench.stays_off(id, 40));
    }
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"being_on_air_takes_two_orders_and_an_id_is_used_once", being_on_air_takes_two_orders_and_an_id_is_used_once},
        {"an_arming_expires", an_arming_expires},
        {"a_thermal_mute_never_returns_the_rf_when_it_cools", a_thermal_mute_never_returns_the_rf_when_it_cools},
        {"heat_while_armed_disarms_and_a_cleared_trip_ends_disarmed",
         heat_while_armed_disarms_and_a_cleared_trip_ends_disarmed},
        {"whatever_cancels_an_arming_needs_a_new_one", whatever_cancels_an_arming_needs_a_new_one},
    });
}
