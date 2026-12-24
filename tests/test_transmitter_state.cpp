// =============================================================================
// SYNWAVE - tests/test_transmitter_state.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The transmitter state machine and the simulated supervisor over it. Time is given by each case.
#include <cstdlib>
#include <string>

#include "synwave/supervisor_console.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

TxLimits limits() {
    TxLimits out;
    if (!load_tx_limits(std::string(SYNWAVE_TEST_DIR) + "/transmitter_limits_example.cfg", out)) {
        std::printf("cannot load the example transmitter limits\n");
        std::exit(2);
    }
    return out;
}

void healthy(Transmitter& tx, std::uint64_t now) {
    for (std::size_t i = 0; i < kConditionCount; ++i) {
        tx.set(static_cast<Condition>(i), true, now);
    }
}

Transmitter ready(const TxProfile& profile = {}) {
    Transmitter tx(limits(), profile);
    tx.begin_discovery();
    tx.discovery_done();
    tx.self_test_done(true);
    healthy(tx, 0);
    return tx;
}

Transmitter on_air() {
    Transmitter tx = ready();
    tx.request_arm(0);
    tx.activate(tx.arm_tested(true, 0), 0);
    return tx;
}

bool it_takes_two_orders_to_be_on_air() {
    Transmitter tx = ready();
    CHECK(tx.state() == TxState::DisarmedReady);
    CHECK(!tx.rf_requested());
    CHECK(!tx.activate(1, 0));
    CHECK(tx.request_arm(0));
    CHECK(!tx.rf_requested());
    const std::uint32_t id = tx.arm_tested(true, 10);
    CHECK(id != 0);
    CHECK(tx.state() == TxState::ArmedMuted && !tx.on_air());
    CHECK(!tx.activate(id + 1, 20));
    CHECK(tx.activate(id, 20));
    CHECK(tx.on_air());
    tx.stop();
    CHECK(tx.state() == TxState::DisarmedReady);
    CHECK(!tx.activate(id, 30));
    return true;
}

bool each_condition_missing_false_or_old_blocks_the_arming() {
    for (std::size_t i = 0; i < kConditionCount; ++i) {
        const auto one = static_cast<Condition>(i);
        Transmitter tx = ready();
        tx.set(one, false, 0);
        CHECK(!tx.request_arm(0));
        CHECK(tx.blockers(0).size() == 1 && tx.blockers(0).front() == one);
        Transmitter old = ready();
        for (std::size_t j = 0; j < kConditionCount; ++j) {
            if (j != i) {
                old.set(static_cast<Condition>(j), true, 10000);
            }
        }
        CHECK(!old.request_arm(10000));
    }
    Transmitter unread(limits());
    CHECK(unread.blockers(0).size() == kConditionCount);
    return true;
}

bool without_loaded_limits_nothing_arms() {
    Transmitter tx;
    tx.begin_discovery();
    tx.discovery_done();
    tx.self_test_done(true);
    healthy(tx, 0);
    CHECK(!tx.request_arm(0));
    TxLimits out;
    CHECK(!parse_tx_limits("slow_age_ms = 1\n", out));
    CHECK(!out.loaded);
    return true;
}

bool a_profile_decides_what_is_not_applicable() {
    Transmitter tx = ready(TxProfile{false, false});
    tx.set(Condition::PaReady, false, 0);
    tx.set(Condition::CoolingOk, false, 0);
    tx.set(Condition::ReferenceOk, false, 0);
    CHECK(tx.request_arm(0));
    return true;
}

bool a_lost_condition_on_air_latches_and_keeps_the_first_cause() {
    for (std::size_t i = 0; i < kConditionCount; ++i) {
        const auto one = static_cast<Condition>(i);
        Transmitter tx = on_air();
        tx.set(one, false, 5);
        tx.step(5);
        if (one == Condition::SignalReady) {
            CHECK(tx.on_air());
        } else if (one == Condition::ReferenceOk) {
            CHECK(tx.state() == TxState::DisarmedReady && tx.fault().empty());
        } else {
            CHECK(tx.state() == TxState::FaultLatched);
            CHECK(tx.fault() == condition_name(one));
            tx.latch("LATER");
            CHECK(tx.fault() == condition_name(one));
        }
        CHECK(one == Condition::SignalReady || !tx.rf_requested());
    }
    Transmitter stale = on_air();
    stale.step(10000);
    CHECK(stale.state() == TxState::FaultLatched);
    return true;
}

bool a_mute_is_taken_in_every_state_and_clears_no_fault() {
    Transmitter tx = on_air();
    tx.mute();
    CHECK(tx.state() == TxState::DisarmedReady);
    tx.latch("TEST");
    tx.mute();
    CHECK(tx.state() == TxState::FaultLatched);
    return true;
}

bool arming_is_cancelled_by_time_loop_or_heartbeat() {
    Transmitter slow = ready();
    CHECK(slow.request_arm(0));
    healthy(slow, 3001);
    CHECK(slow.arm_tested(true, 3001) == 0);
    CHECK(slow.state() == TxState::DisarmedReady);
    Transmitter stuck = ready();
    CHECK(stuck.request_arm(0));
    CHECK(stuck.arm_tested(false, 0) == 0);
    CHECK(stuck.state() == TxState::DisarmedReady);
    Transmitter silent = ready();
    CHECK(silent.request_arm(0));
    silent.heartbeat_lost();
    CHECK(silent.state() == TxState::DisarmedReady && silent.fault().empty());
    Transmitter armed = ready();
    CHECK(armed.request_arm(0));
    CHECK(armed.arm_tested(true, 0) != 0);
    healthy(armed, 45001);
    armed.step(45001);
    CHECK(armed.state() == TxState::DisarmedReady);
    Transmitter lost = on_air();
    lost.heartbeat_lost();
    CHECK(lost.state() == TxState::FaultLatched);
    return true;
}

bool recovery_waits_for_the_cause_to_stay_away_and_ends_disarmed() {
    Transmitter tx = on_air();
    tx.set(Condition::InterlockOk, false, 100);
    tx.step(100);
    CHECK(!tx.request_recovery("FPGA_READY", 200));
    CHECK(tx.request_recovery("INTERLOCK_OK", 200));
    for (std::uint64_t now = 200; now <= 7300; now += 100) {
        healthy(tx, now);
        tx.set(Condition::InterlockOk, false, now);
        tx.step(now);
    }
    CHECK(tx.state() == TxState::FaultLatched);
    CHECK(tx.request_recovery("INTERLOCK_OK", 8000));
    for (std::uint64_t now = 8000; now < 9500; now += 100) {
        healthy(tx, now);
        tx.step(now);
        CHECK(tx.state() == TxState::RecoveryCheck);
    }
    healthy(tx, 9500);
    tx.step(9500);
    CHECK(tx.state() == TxState::DisarmedReady && tx.fault().empty());
    return true;
}

bool a_restart_keeps_the_latched_fault() {
    Transmitter tx = on_air();
    tx.latch("TEST");
    tx.restart();
    CHECK(tx.state() == TxState::BootSafe);
    CHECK(tx.begin_discovery() && tx.discovery_done() && tx.self_test_done(true));
    CHECK(tx.state() == TxState::FaultLatched);
    Transmitter failed(limits());
    CHECK(failed.begin_discovery() && failed.discovery_done() && failed.self_test_done(false));
    CHECK(failed.state() == TxState::FaultLatched);
    return true;
}

bool configuration_is_one_transaction_with_a_read_back() {
    Transmitter tx = ready();
    CHECK(tx.config_begin(7));
    CHECK(!tx.request_arm(0));
    CHECK(!tx.config_next(8));
    CHECK(tx.config_abort(7));
    CHECK(tx.state() == TxState::DisarmedReady && tx.config_generation() == 0);
    CHECK(tx.config_begin(9));
    CHECK(tx.config_next(9) && tx.config_next(9) && tx.config_next(9));
    CHECK(tx.state() == TxState::ConfigCommitting);
    CHECK(!tx.config_abort(9));
    CHECK(tx.config_read_back(9, true));
    CHECK(tx.config_generation() == 1);
    CHECK(tx.config_begin(10) && tx.config_next(10) && tx.config_next(10) && tx.config_next(10));
    CHECK(tx.config_read_back(10, false));
    CHECK(tx.state() == TxState::FaultLatched);
    Transmitter busy = on_air();
    CHECK(!busy.config_begin(1));
    return true;
}

bool the_simulated_supervisor_starts_disarmed_and_the_socket_only_reads_and_mutes() {
    SimulatedSupervisor sim(limits());
    sim.require_ceiling(false);
    sim.step(0);
    CHECK(sim.transmitter().state() == TxState::DisarmedReady);
    const MuteOrder mute = [&] { return sim.mute(); };
    const StateQuery state = [&] { return sim.state_line(); };
    CHECK(answer_supervisor_line("{\"v\":1,\"type\":\"state.get\"}", mute, state).find("DISARMED_READY") !=
          std::string::npos);
    CHECK(answer_supervisor_line("{\"v\":1,\"type\":\"tx.arm\"}", mute, state).find("rejected") != std::string::npos);
    // A line that asks both is taken as the mute: the mute is never made harder to give.
    CHECK(answer_supervisor_line("{\"v\":1,\"type\":\"state.get\",\"action\":\"mute\"}", mute, state).find("RF reads muted") !=
          std::string::npos);
    CHECK(sim.command("activate").rfind("refused", 0) == 0);
    sim.command("arm");
    CHECK(sim.transmitter().state() == TxState::ArmedMuted);
    sim.command("activate");
    CHECK(sim.transmitter().on_air());
    CHECK(sim.state_line().size() < kSupervisorLineMax);
    CHECK(answer_supervisor_line("{\"v\":1,\"action\":\"mute\"}", mute, state).find("completed") != std::string::npos);
    CHECK(sim.transmitter().state() == TxState::DisarmedReady);
    sim.command("break INTERLOCK_OK");
    CHECK(sim.command("arm").find("INTERLOCK_OK") != std::string::npos);
    return true;
}

bool the_socket_takes_the_two_orders_only_when_asked_to_and_a_mute_undoes_them() {
    SimulatedSupervisor sim(limits());
    sim.require_ceiling(false);
    sim.step(0);
    const MuteOrder mute = [&] { return sim.mute(); };
    const StateQuery state = [&] { return sim.state_line(); };
    AirOrders air;
    air.arm = [&] { return sim.arm_order(); };
    air.activate = [&](std::uint32_t id) { return sim.activate_order(id); };
    const std::string arm = "{\"v\":1,\"action\":\"arm\"}";
    const std::string activate = "{\"v\":1,\"action\":\"activate\",\"arm_id\":1}";
    CHECK(answer_supervisor_line(arm, mute, state).find("rejected") != std::string::npos);
    CHECK(sim.transmitter().state() == TxState::DisarmedReady);
    CHECK(answer_supervisor_line(activate, mute, state, air).find("rejected") != std::string::npos);
    const std::string armed = answer_supervisor_line(arm, mute, state, air);
    CHECK(armed.find("\"arm_id\":1,\"expires_in_ms\":45000") != std::string::npos);
    CHECK(sim.transmitter().state() == TxState::ArmedMuted);
    for (const char* bad : {"{\"v\":1,\"action\":\"activate\"}", "{\"v\":1,\"action\":\"activate\",\"arm_id\":\"1\"}",
                            "{\"v\":1,\"action\":\"activate\",\"arm_id\":0}",
                            "{\"v\":1,\"action\":\"activate\",\"arm_id\":1,\"arm_id\":1}",
                            "{\"v\":1,\"action\":\"activate\",\"arm_id\":4294967297}",
                            "{\"v\":1,\"action\":\"activate\",\"arm_id\":2}"}) {
        CHECK(answer_supervisor_line(bad, mute, state, air).find("rejected") != std::string::npos);
        CHECK(!sim.transmitter().on_air());
    }
    CHECK(answer_supervisor_line(activate, mute, state, air).find("completed") != std::string::npos);
    CHECK(sim.transmitter().on_air());
    CHECK(answer_supervisor_line("{\"v\":1,\"action\":\"mute\"}", mute, state, air).find("completed") != std::string::npos);
    CHECK(sim.transmitter().state() == TxState::DisarmedReady);
    // The number of an arming is used once: after a mute nothing gives the RF back.
    CHECK(answer_supervisor_line(activate, mute, state, air).find("rejected") != std::string::npos);
    sim.command("break INTERLOCK_OK");
    CHECK(answer_supervisor_line(arm, mute, state, air).find("INTERLOCK_OK") != std::string::npos);
    CHECK(sim.state_line().find("\"blockers\":\"INTERLOCK_OK\"") != std::string::npos);
    CHECK(sim.state_line().size() < kSupervisorLineMax);
    return true;
}

}  // namespace

int main() {
    const int failures = run_cases({
        {"two orders to be on air", it_takes_two_orders_to_be_on_air},
        {"each condition blocks the arming", each_condition_missing_false_or_old_blocks_the_arming},
        {"nothing arms without limits", without_loaded_limits_nothing_arms},
        {"profile and not applicable", a_profile_decides_what_is_not_applicable},
        {"lost condition on air", a_lost_condition_on_air_latches_and_keeps_the_first_cause},
        {"mute in every state", a_mute_is_taken_in_every_state_and_clears_no_fault},
        {"arming cancelled", arming_is_cancelled_by_time_loop_or_heartbeat},
        {"recovery", recovery_waits_for_the_cause_to_stay_away_and_ends_disarmed},
        {"restart keeps the fault", a_restart_keeps_the_latched_fault},
        {"configuration transaction", configuration_is_one_transaction_with_a_read_back},
        {"simulated supervisor", the_simulated_supervisor_starts_disarmed_and_the_socket_only_reads_and_mutes},
        {"orders over the socket", the_socket_takes_the_two_orders_only_when_asked_to_and_a_mute_undoes_them},
    });
    return failures == 0 ? 0 : 1;
}
