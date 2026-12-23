// =============================================================================
// SYNWAVE - tests/test_protection.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The protections of the power amplifier, its supply and the RF measurement in the supervisor: each fault is injected
// into the host twin. Every run is repeatable from its seed.
#include "synwave/supervisor.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

#include "protection_support.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

Config base_config() {
    Config config;
    std::string error;
    // The exciter sensor of the transmitter twin is held still: these cases are about the amplifier.
    if (!load_config_file(SYNWAVE_DEFAULTS_CFG, config, error) || !parse_config("heat_per_tick = 0\n", config, error)) {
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
    PaPlantTwin& plant;

    Bench() : config(base_config()), twin(config), supervisor(config, twin), plant(protection.plant) {}

    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) {
            twin.advance();
            supervisor.step();
        }
    }
    bool until(State wanted, int limit = 100) {
        for (int i = 0; i < limit && supervisor.state() != wanted; ++i) {
            run(1);
        }
        return supervisor.state() == wanted;
    }
    bool go_on_air() {
        return supervisor.request_start() && until(State::Ready) && supervisor.request_on_air();
    }
    bool every_stage_off() const {
        return !twin.stage_on(Stage::Psu) && !twin.stage_on(Stage::Exciter) && !twin.stage_on(Stage::Pa);
    }
    bool logged(const std::string& what) const {
        return std::any_of(supervisor.log().begin(), supervisor.log().end(),
                           [&](const Event& e) { return e.what == what; });
    }
};

bool refused_without_protection() {
    const Config config = base_config();
    TransmitterTwin twin(config);
    Supervisor supervisor(config, twin);
    CHECK(!supervisor.request_start());
    PaPlantTwin plant(twin);
    CHECK(supervisor.attach_protection(plant, ProtectionLimits{}));
    CHECK(!supervisor.request_start());
    for (int i = 0; i < 20; ++i) {
        twin.advance();
        supervisor.step();
    }
    CHECK(supervisor.state() == State::Off && !twin.stage_on(Stage::Psu) && twin.muted());
    CHECK(supervisor.attach_protection(plant, example_limits()));
    CHECK(supervisor.request_start());
    CHECK(!supervisor.attach_protection(plant, ProtectionLimits{}));
    return true;
}

bool limits_are_strict() {
    ProtectionLimits limits;
    std::string good;
    CHECK(detail::read_text_file(std::string(SYNWAVE_TEST_DIR) + "/protection_limits_example.cfg", good));
    CHECK(parse_protection_limits(good, limits) && limits.loaded && limits.foldback_min_percent == 20);
    const std::vector<std::string> bad = {
        "", good + "unknown = 1\n", good + "forward_trip_w = 120\n", good + "noise\n"};
    for (const std::string& text : bad) {
        ProtectionLimits out;
        CHECK(!parse_protection_limits(text, out) && !out.loaded);
    }
    const std::vector<std::pair<std::string, std::string>> changes = {
        {"reflected_release_w = 3", "reflected_release_w = 5"}, {"reflected_trip_w = 10", "reflected_trip_w = 5"},
        {"pa_temp_trip_c = 80", "pa_temp_trip_c = 200"},        {"pa_rail_min_v = 10", "pa_rail_min_v = 14"},
        {"reading_stale_ticks = 3", "reading_stale_ticks = 0"}, {"foldback_step_percent = 10", "foldback_step_percent = 0.5"},
        {"foldback_min_percent = 20", "foldback_min_percent = 101"}, {"forward_trip_w = 120", "forward_trip_w = nan"},
        {"forward_trip_w = 120", "# gone"}};
    for (const auto& [from, to] : changes) {
        std::string text = good;
        const std::size_t at = text.find(from);
        CHECK(at != std::string::npos);
        text.replace(at, from.size(), to);
        ProtectionLimits out;
        CHECK(!parse_protection_limits(text, out) && !out.loaded);
    }
    ProtectionLimits missing;
    CHECK(!load_protection_limits("no-such-file.cfg", missing) && !missing.loaded);
    return true;
}

bool ordered_up_and_down() {
    Bench bench;
    CHECK(bench.go_on_air());
    const int psu = bench.twin.first_tick_of("stage psu on");
    const int exciter = bench.twin.first_tick_of("stage exciter on");
    const int pa = bench.twin.first_tick_of("stage pa on");
    CHECK(psu >= 0 && psu < exciter && exciter < pa);
    CHECK(bench.supervisor.drive_percent() == 20);  // the RF starts at the minimum drive
    bench.run(20);
    CHECK(bench.supervisor.drive_percent() == 100 && bench.twin.rf_active());
    bench.supervisor.request_stop();
    CHECK(bench.twin.muted() && bench.supervisor.drive_percent() == 0);
    CHECK(bench.until(State::Off) && bench.every_stage_off() && bench.twin.ordering_violations() == 0);
    CHECK(bench.twin.first_tick_of("stage pa off") < bench.twin.first_tick_of("stage exciter off"));
    CHECK(bench.twin.first_tick_of("stage exciter off") < bench.twin.first_tick_of("stage psu off"));
    return true;
}

bool a_rail_that_does_not_come_up_stops_the_start() {
    Bench bench;
    bench.plant.set_rail_volts(2.0);
    CHECK(bench.supervisor.request_start());
    CHECK(bench.until(State::Faulted));
    CHECK(bench.supervisor.fault() == Fault::SupplyVoltage);
    CHECK(bench.twin.first_tick_of("stage exciter on") < 0 && bench.every_stage_off());
    return true;
}

struct Injection {
    const char* name;
    Fault expected;
    void (*inject)(PaPlantTwin&);
    void (*remove)(PaPlantTwin&);
    bool visible_when_off;  // whether the cause can still be read with the stages off
};

const Injection kInjections[] = {
    {"reflected", Fault::ReflectedPower, [](PaPlantTwin& p) { p.set_reflection(0.5); },
     [](PaPlantTwin& p) { p.set_reflection(0.01); }, false},
    {"forward", Fault::ForwardPower, [](PaPlantTwin& p) { p.set_full_power(200.0); },
     [](PaPlantTwin& p) { p.set_full_power(100.0); }, false},
    {"temperature", Fault::PaOverTemperature, [](PaPlantTwin& p) { p.set_temperature(90.0); p.set_ambient(90.0); },
     [](PaPlantTwin& p) { p.set_temperature(30.0); p.set_ambient(30.0); }, true},
    {"over-voltage", Fault::SupplyVoltage, [](PaPlantTwin& p) { p.set_rail_volts(20.0); },
     [](PaPlantTwin& p) { p.set_rail_volts(std::nullopt); }, true},
    {"under-voltage", Fault::SupplyVoltage, [](PaPlantTwin& p) { p.set_rail_volts(5.0); },
     [](PaPlantTwin& p) { p.set_rail_volts(std::nullopt); }, false},
    {"over-current", Fault::SupplyCurrent, [](PaPlantTwin& p) { p.set_current(40.0); },
     [](PaPlantTwin& p) { p.set_current(std::nullopt); }, false},
    {"dropout", Fault::PaSensor, [](PaPlantTwin& p) { p.set_dropout(true); },
     [](PaPlantTwin& p) { p.set_dropout(false); }, true},
    {"overload", Fault::PaSensor, [](PaPlantTwin& p) { p.set_overload(true); },
     [](PaPlantTwin& p) { p.set_overload(false); }, true},
    {"frozen", Fault::PaSensor, [](PaPlantTwin& p) { p.set_frozen(true); },
     [](PaPlantTwin& p) { p.set_frozen(false); }, true},
    {"impossible", Fault::PaSensor, [](PaPlantTwin& p) { p.set_reflection(2.0); },
     [](PaPlantTwin& p) { p.set_reflection(0.01); }, false},
};

bool every_fault_trips_latches_and_resets() {
    for (const Injection& injection : kInjections) {
        std::printf("  injecting %s\n", injection.name);
        Bench bench;
        CHECK(bench.go_on_air());
        bench.run(20);
        CHECK(bench.twin.rf_active());
        injection.inject(bench.plant);
        bench.run(1);
        CHECK(bench.twin.muted() && bench.supervisor.drive_percent() == 0);  // silent in the same step
        CHECK(bench.until(State::Faulted));
        CHECK(bench.supervisor.fault() == injection.expected);
        CHECK(bench.every_stage_off() && bench.twin.ordering_violations() == 0);
        CHECK(bench.logged(std::string("fault ") + fault_name(injection.expected)));
        CHECK(!bench.supervisor.request_start() && !bench.supervisor.request_on_air());
        bench.run(5);
        CHECK(bench.supervisor.state() == State::Faulted && bench.twin.muted());
        if (injection.visible_when_off) {
            CHECK(!bench.supervisor.clear_fault());
            CHECK(bench.logged("fault clear refused"));
        }
        injection.remove(bench.plant);
        bench.run(40);
        CHECK(bench.supervisor.clear_fault());
        CHECK(bench.supervisor.state() == State::Off && bench.twin.muted() && bench.every_stage_off());
        bench.run(10);
        CHECK(bench.supervisor.state() == State::Off && bench.every_stage_off());  // nothing comes back by itself
        CHECK(bench.go_on_air());
    }
    return true;
}

bool a_bad_antenna_trips_again_after_a_reset() {
    Bench bench;
    bench.plant.set_reflection(1.0);
    CHECK(bench.go_on_air());
    CHECK(bench.until(State::Faulted) && bench.supervisor.fault() == Fault::ReflectedPower);
    CHECK(bench.supervisor.clear_fault());
    CHECK(bench.go_on_air());
    CHECK(bench.until(State::Faulted) && bench.supervisor.fault() == Fault::ReflectedPower);
    return true;
}

bool reflected_power_folds_back() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.run(20);
    bench.plant.set_reflection(0.07);  // above the foldback start at full drive, below the trip
    bench.run(20);
    CHECK(bench.supervisor.state() == State::OnAir && bench.twin.rf_active());
    CHECK(bench.supervisor.drive_percent() < 100 && bench.supervisor.drive_percent() >= 20);
    CHECK(bench.plant.read().reflected_w < example_limits().reflected_foldback_w);
    CHECK(bench.logged("foldback drive 90"));
    bench.plant.set_reflection(0.01);
    bench.run(20);
    CHECK(bench.supervisor.drive_percent() == 100);
    return true;
}

bool temperature_folds_back_and_holds_between_the_limits() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.run(20);
    bench.plant.set_ambient(50.0);
    bench.run(100);
    CHECK(bench.supervisor.state() == State::OnAir);
    CHECK(bench.supervisor.drive_percent() < 100);
    CHECK(bench.plant.read().temp_c < example_limits().pa_temp_trip_c);
    bench.plant.set_ambient(30.0);
    bench.run(100);
    CHECK(bench.supervisor.drive_percent() == 100);
    return true;
}

bool a_short_gap_mutes_and_waits_for_a_new_order() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.run(5);
    bench.plant.set_dropout(true);
    bench.run(1);
    bench.plant.set_dropout(false);
    bench.run(10);
    CHECK(bench.supervisor.state() == State::Ready && bench.supervisor.fault() == Fault::None);
    CHECK(bench.twin.muted() && bench.supervisor.drive_percent() == 0);
    CHECK(bench.supervisor.request_on_air());
    return true;
}

bool the_log_is_bounded() {
    Bench bench;
    for (int i = 0; i < 1000; ++i) {
        bench.supervisor.request_mute();
    }
    CHECK(bench.supervisor.log().size() == Supervisor::kLogCapacity);
    return true;
}

// What a set of campaigns reached, so that a run that never gets on air cannot pass for a good one.
struct Coverage {
    int on_air_steps = 0;
    std::uint32_t faults = 0;  // one bit per Fault
};

// Random injections and orders; the invariants have to hold at every step. Returns the log for the repeat check.
bool campaign(std::uint32_t seed, std::vector<std::string>& trace, Coverage& coverage) {
    Bench bench;
    SeededRandom random(seed);
    Fault latched = Fault::None;
    for (int i = 0; i < 4000; ++i) {
        const std::uint32_t pick = random.next() % 200;
        if (pick < 10) {
            kInjections[pick].inject(bench.plant);
        } else if (pick < 110) {
            kInjections[pick % 10].remove(bench.plant);
        } else if (pick < 120) {
            bench.supervisor.request_start();
        } else if (pick < 140) {
            bench.supervisor.request_on_air();
        } else if (pick < 150) {
            if (bench.supervisor.clear_fault()) {
                latched = Fault::None;
            }
        } else if (pick == 150 && random.next() % 4 == 0) {
            bench.supervisor.request_stop();
        }
        bench.run(1);
        CHECK(!bench.twin.rf_active() || bench.supervisor.state() == State::OnAir);
        CHECK(bench.supervisor.state() == State::OnAir || bench.supervisor.drive_percent() == 0);
        CHECK(bench.twin.ordering_violations() == 0);
        if (latched != Fault::None) {
            CHECK(bench.supervisor.fault() == latched);
        }
        latched = bench.supervisor.fault();
        coverage.on_air_steps += bench.supervisor.state() == State::OnAir ? 1 : 0;
        coverage.faults |= 1u << static_cast<unsigned>(latched);
    }
    for (const Event& event : bench.supervisor.log()) {
        trace.push_back(std::to_string(event.tick) + " " + event.what);
    }
    return true;
}

bool seeded_campaigns_keep_the_invariants_and_repeat() {
    Coverage coverage;
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        std::vector<std::string> first;
        std::vector<std::string> second;
        CHECK(campaign(seed, first, coverage));
        CHECK(campaign(seed, second, coverage));
        CHECK(!first.empty() && first == second);
    }
    CHECK(coverage.on_air_steps > 1000);
    for (const Fault fault : {Fault::PaSensor, Fault::ReflectedPower, Fault::ForwardPower, Fault::PaOverTemperature,
                              Fault::SupplyVoltage, Fault::SupplyCurrent}) {
        CHECK((coverage.faults & (1u << static_cast<unsigned>(fault))) != 0);
    }
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"refused without protection", refused_without_protection},
        {"limits are strict", limits_are_strict},
        {"ordered up and down", ordered_up_and_down},
        {"rail that does not come up", a_rail_that_does_not_come_up_stops_the_start},
        {"every fault trips, latches and resets", every_fault_trips_latches_and_resets},
        {"bad antenna trips again", a_bad_antenna_trips_again_after_a_reset},
        {"reflected power foldback", reflected_power_folds_back},
        {"temperature foldback", temperature_folds_back_and_holds_between_the_limits},
        {"short gap mutes and waits", a_short_gap_mutes_and_waits_for_a_new_order},
        {"log is bounded", the_log_is_bounded},
        {"seeded campaigns", seeded_campaigns_keep_the_invariants_and_repeat},
    });
}
