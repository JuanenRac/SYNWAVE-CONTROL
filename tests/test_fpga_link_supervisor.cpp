// =============================================================================
// SYNWAVE - tests/test_fpga_link_supervisor.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The simulated supervisor against the simulated FPGA through the line contract of the link, without sockets. The sizes
// and times are invented for the tests.
#include <cstdlib>
#include <filesystem>
#include <memory>

#include "synwave/link_service.hpp"
#include "synwave/sim_fpga_device.hpp"
#include "synwave/supervisor_console.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

constexpr std::uint64_t kBoot = 0x1122334455667788u;

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

SimProfile sim_profile() {
    std::string text;
    SimProfile out;
    detail::read_text_file(SYNWAVE_TEST_DIR "/sim_fpga_example.cfg", text);
    parse_sim_profile(text, out);
    return out;
}

TxLimits tx_limits() {
    TxLimits out;
    load_tx_limits(SYNWAVE_TEST_DIR "/transmitter_limits_example.cfg", out);
    return out;
}

struct Bench {
    SimFpgaDevice device{sim_profile(), kBoot};
    LinkService service{device};
    bool cut = false;       // the orders do not arrive
    bool silent = false;    // the beats do not arrive
    std::uint64_t now = 0;
    FpgaPort port{[this](const std::string& line) -> std::optional<std::string> {
                      if (cut) {
                          return std::nullopt;
                      }
                      return service.handle(line, true);
                  },
                  [this](const BeatMessage& beat) {
                      if (!silent) {
                          service.beat(beat, now * 1'000'000);
                      }
                  },
                  77};
    std::unique_ptr<SimulatedSupervisor> supervisor;

    explicit Bench(bool engine = true, const std::string& state_dir = {}, const ServiceLimits& services = {},
                   std::uint32_t generation = 1) {
        device.enable_engine(engine);
        device.set_generation(generation);
        supervisor = std::make_unique<SimulatedSupervisor>(tx_limits(), TxProfile{}, state_dir, services);
        supervisor->attach_fpga(port);
        run(100);
    }

    void run(std::uint64_t ms) {
        for (std::uint64_t i = 0; i < ms / 5; ++i) {
            now += 5;
            device.advance(5);
            supervisor->step(now);
        }
    }

    std::string say(const std::string& line) {
        run(10);
        return supervisor->command(line);
    }

    bool on_air() {
        say("ceiling -20 raise");
        say("arm");
        say("activate");
        run(100);
        return supervisor->transmitter().on_air() && device.on_air();
    }
};

bool arms_and_transmits_only_with_both_ends() {
    Bench bench;
    CHECK(has(bench.say("arm"), "no level ceiling"));
    CHECK(has(bench.say("ceiling -20 raise"), "ceiling=-20.0"));
    CHECK(has(bench.say("arm"), "ARMED_MUTED"));
    CHECK(bench.device.engine_state() == synwave::shared::CanonicalState::ArmedMuted);
    CHECK(!bench.device.on_air());
    CHECK(has(bench.say("activate"), "TX_ACTIVE"));
    bench.run(500);
    CHECK(bench.device.on_air() && bench.supervisor->transmitter().on_air());
    CHECK(has(bench.supervisor->state_line(), "\"fpga_state\":\"TX_ACTIVE\""));
    return true;
}

bool a_factory_fpga_never_arms() {
    Bench closed(false);
    closed.say("ceiling -20 raise");
    closed.say("arm");
    closed.run(100);
    CHECK(!closed.supervisor->transmitter().rf_requested());
    CHECK(closed.device.engine_state() == synwave::shared::CanonicalState::DisarmedReady);
    Bench unconfigured(true, {}, {}, 0);
    unconfigured.say("ceiling -20 raise");
    unconfigured.say("arm");
    unconfigured.run(100);
    CHECK(!unconfigured.supervisor->transmitter().rf_requested());
    return true;
}

bool a_mute_reaches_the_fpga_at_once() {
    Bench bench;
    CHECK(bench.on_air());
    CHECK(bench.supervisor->mute() == MuteResult::Confirmed);
    CHECK(!bench.device.on_air() && !bench.supervisor->transmitter().rf_requested());
    bench.run(500);
    CHECK(!bench.device.on_air());
    return true;
}

bool lost_heartbeat_latches_both_ends_and_needs_recovery() {
    Bench bench;
    CHECK(bench.on_air());
    bench.silent = true;
    bench.run(300);
    CHECK(!bench.device.on_air());
    CHECK(bench.device.fault_bits() == kFpgaFaultHeartbeat);
    CHECK(bench.supervisor->transmitter().state() == TxState::FaultLatched);
    CHECK(has(bench.say("arm"), "refused"));
    bench.silent = false;
    bench.run(200);
    CHECK(bench.device.fault_bits() != 0);  // nothing clears on its own
    CHECK(has(bench.say("recover"), "RECOVERY_CHECK"));
    bench.run(3000);
    CHECK(bench.device.fault_bits() == 0);
    CHECK(bench.supervisor->transmitter().state() == TxState::DisarmedReady);
    CHECK(!bench.device.on_air());
    return true;
}

bool a_lost_link_silences_and_latches() {
    Bench bench;
    CHECK(bench.on_air());
    bench.cut = true;
    bench.silent = true;
    bench.run(100);
    CHECK(bench.supervisor->transmitter().state() == TxState::FaultLatched);
    CHECK(!bench.device.on_air());  // its own watchdog
    CHECK(bench.supervisor->mute() == MuteResult::Unconfirmed);
    return true;
}

bool a_disarm_by_the_fpga_wins() {
    Bench bench;
    CHECK(bench.on_air());
    bench.service.disarm();
    bench.run(50);
    CHECK(!bench.supervisor->transmitter().rf_requested() && !bench.device.on_air());
    return true;
}

bool an_open_loop_at_the_fpga_latches() {
    Bench bench;
    CHECK(bench.on_air());
    bench.device.set_interlock(false);
    bench.run(50);
    CHECK(bench.supervisor->transmitter().fault() == "FPGA_FAULT");
    CHECK(has(bench.say("recover"), "the FPGA keeps its fault"));
    return true;
}

bool a_new_load_of_the_fpga_gets_the_ceiling_again() {
    Bench bench;
    CHECK(bench.on_air());
    bench.device.reload(kBoot + 1);
    bench.device.enable_engine(true);
    bench.device.set_generation(1);
    bench.run(200);
    CHECK(!bench.device.on_air() && !bench.supervisor->transmitter().rf_requested());
    CHECK((bench.device.inhibit_reason() & kInhibitNoCeiling) == 0);
    return true;
}

bool the_link_takes_orders_only_from_who_may() {
    SimFpgaDevice device(sim_profile(), kBoot);
    device.enable_engine(true);
    LinkService service(device);
    CHECK(has(service.handle("{\"v\":1,\"type\":\"session.open\",\"id\":\"1\",\"host_session_id\":5}", false), "FORBIDDEN"));
    CHECK(has(service.handle("{\"v\":1,\"type\":\"engine.arm\",\"id\":\"2\",\"txn\":1,\"generation\":1,\"validity_ms\":9}", true),
              "NOT_READY"));
    CHECK(has(service.handle("{\"v\":1,\"type\":\"engine.disarm\",\"id\":\"3\"}", false), "\"OK\""));
    CHECK(has(service.handle("{\"v\":2,\"type\":\"link.state\"}", true), "BAD_REQUEST"));
    CHECK(has(service.handle("{\"v\":1,\"v\":1,\"type\":\"link.state\"}", true), "BAD_REQUEST"));
    CHECK(has(service.handle("{\"v\":1,\"type\":\"bitstream.load\",\"id\":\"4\"}", true), "NOT_IMPLEMENTED"));
    CHECK(has(service.handle("{\"v\":1,\"type\":\"session.open\",\"id\":\"5\",\"host_session_id\":0}", true), "BAD_REQUEST"));
    return true;
}

bool old_or_foreign_beats_are_dropped() {
    SimFpgaDevice device(sim_profile(), kBoot);
    LinkService service(device);
    service.handle("{\"v\":1,\"type\":\"session.open\",\"id\":\"1\",\"host_session_id\":5}", true);
    CHECK(!service.beat(encode_beat(1, 0, kBoot), kBeatMaxAgeNs));
    CHECK(!service.beat(encode_beat(1, 10, kBoot + 1), 20));
    CHECK(!service.beat(encode_beat(0, 10, kBoot), 20));
    CHECK(!service.beat(encode_beat(1, 30, kBoot), 20));
    CHECK(!device.heartbeat_alive());
    CHECK(service.beat(encode_beat(1, 10, kBoot), 20));
    CHECK(device.heartbeat_alive() && service.dropped_beats() == 4);
    return true;
}

bool a_repeated_arm_is_not_taken_twice() {
    Bench bench;
    bench.say("ceiling -20 raise");
    const std::string order = "{\"v\":1,\"type\":\"engine.arm\",\"id\":\"9\",\"txn\":4000,\"generation\":1,\"validity_ms\":5000}";
    bench.run(20);
    const std::string first = bench.service.handle(order, true);
    CHECK(has(first, "\"OK\"") && has(first, "\"arm_id\":4000"));
    CHECK(bench.service.handle(order, true) == first);
    CHECK(has(bench.service.handle("{\"v\":1,\"type\":\"engine.arm\",\"id\":\"9\",\"txn\":4000,\"generation\":1,\"validity_ms\":6000}", true),
              "TXN_CONFLICT"));
    // Nobody asked this end for it: the supervisor takes it back.
    bench.run(100);
    CHECK(bench.device.engine_state() == synwave::shared::CanonicalState::DisarmedReady);
    return true;
}

std::string fresh_dir(const char* name) {
    const auto dir = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir.string();
}

ServiceLimits reference_services() {
    ServiceLimits out;
    out.reference = {true, 1, 1, 600, 10, 10, 1, 100, false};  // invented: one day without reference
    out.renew_window_days = 0;                          // only once used up
    return out;
}

bool fm_goes_on_for_its_time_and_is_renewed_by_order() {
    const std::string dir = fresh_dir("synwave_holdover_orders");
    Bench bench(true, dir, reference_services());
    CHECK(bench.on_air());
    bench.say("break REFERENCE_OK");
    CHECK(bench.supervisor->transmitter().on_air());  // there is time left
    CHECK(has(bench.supervisor->renew_holdover_order("ana", "panel"), "rejected"));
    bench.say("mute");
    CHECK(has(bench.supervisor->renew_holdover_order("ana", "panel"), "not used up"));
    return true;
}

bool an_exhausted_count_refuses_to_arm_until_renewed() {
    const std::string dir = fresh_dir("synwave_holdover_exhausted");
    {
        StateStore store(dir, "holdover");
        std::string record = holdover_record({true, 90000, 0.0});
        record.pop_back();
        CHECK(store.save({0, "", 0, record}));
    }
    Bench bench(true, dir, reference_services());
    bench.say("break REFERENCE_OK");
    bench.say("ceiling -20 raise");
    CHECK(has(bench.say("arm"), "REFERENCE_OK"));
    CHECK(has(bench.supervisor->state_line(), "CLOCK_HOLDOVER_LIMIT"));
    bench.say("local-only on");
    CHECK(has(bench.supervisor->renew_holdover_order("ana", "studio"), "local only"));
    CHECK(has(bench.supervisor->renew_holdover_order("ana", "panel"), "completed"));
    CHECK(!bench.supervisor->transmitter().rf_requested());  // it arms nothing
    CHECK(has(bench.supervisor->state_line(), "\"holdover_renewed_by\":\"ana@panel\""));
    CHECK(has(bench.say("arm"), "ARMED_MUTED"));
    return true;
}

bool a_damaged_count_is_exhausted_and_a_new_unit_has_nothing_to_renew() {
    const std::string dir = fresh_dir("synwave_holdover_damaged");
    {
        StateStore store(dir, "holdover");
        CHECK(store.save({0, "", 0, "nonsense"}));
    }
    Bench damaged(true, dir, reference_services());
    damaged.say("break REFERENCE_OK");
    damaged.say("ceiling -20 raise");
    CHECK(has(damaged.say("arm"), "REFERENCE_OK"));
    ServiceLimits services = reference_services();
    SimulatedSupervisor unit(tx_limits(), {}, {}, services);
    unit.command("break REFERENCE_OK");
    unit.step(10);
    CHECK(has(unit.renew_holdover_order("ana", "panel"), "not used up"));
    return true;
}

bool a_unit_that_never_had_a_reference_arms_with_an_alarm_unless_strict() {
    // The reference is broken before the first pass, so none was ever seen.
    SimulatedSupervisor unit(tx_limits(), {}, {}, reference_services());
    unit.require_ceiling(false);
    unit.command("break REFERENCE_OK");
    unit.step(10);
    CHECK(has(unit.command("arm"), "ARMED_MUTED"));
    CHECK(has(unit.state_line(), "\"reference_never_seen\":true"));
    CHECK(has(unit.state_line(), "REFERENCE_LOST"));
    ServiceLimits strict = reference_services();
    strict.reference.require_first_reference = true;
    SimulatedSupervisor held(tx_limits(), {}, {}, strict);
    held.require_ceiling(false);
    held.command("break REFERENCE_OK");
    held.step(10);
    CHECK(has(held.command("arm"), "REFERENCE_OK"));
    held.command("restore REFERENCE_OK");
    CHECK(has(held.command("arm"), "ARMED_MUTED"));
    return true;
}

bool a_new_period_is_taken_in_the_last_days_of_the_window() {
    ServiceLimits services = reference_services();
    services.renew_window_days = 1;  // the whole period of this invented unit
    Bench bench(true, fresh_dir("synwave_holdover_window"), services);
    bench.say("break REFERENCE_OK");
    CHECK(has(bench.supervisor->renew_holdover_order("ana", "panel"), "completed"));
    return true;
}

bool renewal_and_screen_orders_are_only_taken_when_given() {
    SimulatedSupervisor unit(tx_limits());
    const MuteOrder mute = [&] { return unit.mute(); };
    const std::string renew = "{\"v\":1,\"action\":\"holdover.renew\",\"actor\":\"ana\",\"origin\":\"panel\"}";
    const std::string cycle = "{\"v\":1,\"action\":\"hmi.power_cycle\"}";
    CHECK(has(answer_supervisor_line(renew, mute), "rejected"));
    CHECK(has(answer_supervisor_line(cycle, mute), "rejected"));
    ExtraOrders extra;
    extra.renew_holdover = [&](const std::string& actor, const std::string& origin) {
        return unit.renew_holdover_order(actor, origin);
    };
    extra.power_cycle = [&] { return unit.power_cycle_order(); };
    CHECK(has(answer_supervisor_line(renew, mute, {}, {}, {}, {}, extra), "no time without reference"));
    CHECK(has(answer_supervisor_line("{\"v\":1,\"action\":\"holdover.renew\",\"actor\":\"a\\\"b\"}", mute, {}, {}, {}, {}, extra),
              "not a version 1 request"));
    unit.step(0);
    CHECK(has(answer_supervisor_line(cycle, mute, {}, {}, {}, {}, extra), "completed"));
    CHECK(has(unit.state_line(), "\"screen_power\":false"));
    CHECK(has(unit.power_cycle_order(), "already off"));
    std::uint64_t now = 0;
    for (int i = 0; i < 2; ++i) {
        unit.step(now += 2500);
        CHECK(has(unit.state_line(), "\"screen_power\":true"));
        CHECK(has(unit.power_cycle_order(), "completed"));
    }
    unit.step(now += 2500);
    CHECK(has(unit.power_cycle_order(), "too many"));
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"arms and transmits only with both ends", arms_and_transmits_only_with_both_ends},
        {"a factory FPGA never arms", a_factory_fpga_never_arms},
        {"a mute reaches the FPGA at once", a_mute_reaches_the_fpga_at_once},
        {"a lost heartbeat latches both ends and needs recovery", lost_heartbeat_latches_both_ends_and_needs_recovery},
        {"a new unit arms with an alarm unless strict", a_unit_that_never_had_a_reference_arms_with_an_alarm_unless_strict},
        {"a new period in the last days of the window", a_new_period_is_taken_in_the_last_days_of_the_window},
        {"a lost link silences and latches", a_lost_link_silences_and_latches},
        {"a disarm by the FPGA wins", a_disarm_by_the_fpga_wins},
        {"an open loop at the FPGA latches", an_open_loop_at_the_fpga_latches},
        {"a new load of the FPGA gets the ceiling again", a_new_load_of_the_fpga_gets_the_ceiling_again},
        {"the link takes orders only from who may", the_link_takes_orders_only_from_who_may},
        {"old or foreign beats are dropped", old_or_foreign_beats_are_dropped},
        {"a repeated arm is not taken twice", a_repeated_arm_is_not_taken_twice},
        {"FM goes on for its time and is renewed only when used up", fm_goes_on_for_its_time_and_is_renewed_by_order},
        {"an exhausted count refuses to arm until renewed", an_exhausted_count_refuses_to_arm_until_renewed},
        {"a damaged count is exhausted, a new unit has nothing to renew", a_damaged_count_is_exhausted_and_a_new_unit_has_nothing_to_renew},
        {"renewal and screen orders are only taken when given", renewal_and_screen_orders_are_only_taken_when_given},
    });
}
