// =============================================================================
// SYNWAVE - tests/test_decision_loop.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The deadline of a turn and the order to mute taken before the state machine. Time is given by each case.
#include <cstdlib>
#include <string>

#include "synwave/decision_loop.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

constexpr std::uint32_t kDeadline = 100;

TxLimits limits() {
    return {true, 800, 400, 3000, 45000, 1500, 7000};  // invented example values
}

void healthy(Transmitter& tx, std::uint64_t now) {
    for (std::size_t i = 0; i < kConditionCount; ++i) {
        tx.set(static_cast<Condition>(i), true, now);
    }
}

bool go_on_air(Transmitter& tx) {
    tx.begin_discovery();
    tx.discovery_done();
    tx.self_test_done(true);
    healthy(tx, 0);
    return tx.request_arm(0) && tx.activate(tx.arm_tested(true, 0), 0);
}

bool turns_in_time_give_the_heartbeat_and_keep_the_air() {
    Transmitter tx(limits());
    CHECK(go_on_air(tx));
    DecisionLoop loop(tx, kDeadline);
    for (std::uint64_t now = 0; now <= 1000; now += kDeadline) {
        healthy(tx, now);
        CHECK(loop.turn(now));
    }
    CHECK(tx.on_air());
    CHECK(loop.late_turns() == 0);
    return true;
}

bool a_late_turn_cuts_and_latches() {
    for (const std::uint64_t second : {std::uint64_t{101 + 50}, std::uint64_t{10}}) {  // too late, and time backwards
        Transmitter tx(limits());
        CHECK(go_on_air(tx));
        DecisionLoop loop(tx, kDeadline);
        CHECK(loop.turn(50));
        healthy(tx, second);
        CHECK(!loop.turn(second));
        CHECK(!tx.rf_requested());
        CHECK(tx.state() == TxState::FaultLatched && tx.fault() == "HEARTBEAT");
        CHECK(loop.late_turns() == 1);
    }
    return true;
}

bool a_late_turn_while_arming_only_cancels() {
    Transmitter tx(limits());
    tx.begin_discovery();
    tx.discovery_done();
    tx.self_test_done(true);
    DecisionLoop loop(tx, kDeadline);
    CHECK(loop.turn(0));
    healthy(tx, 500);
    CHECK(tx.request_arm(500));
    CHECK(!loop.turn(500));
    CHECK(tx.state() == TxState::DisarmedReady && tx.fault().empty());
    return true;
}

bool a_mute_left_from_outside_is_taken_by_the_next_turn() {
    Transmitter tx(limits());
    CHECK(go_on_air(tx));
    DecisionLoop loop(tx, kDeadline);
    loop.request_mute();
    CHECK(tx.on_air());
    CHECK(loop.turn(10));
    CHECK(tx.state() == TxState::DisarmedReady && tx.fault().empty());
    return true;
}

bool a_socket_timeout_not_below_the_fast_age_is_refused() {
    Config config;
    std::string error;
    TxLimits tight = limits();
    tight.fast_age_ms = 100;
    CHECK(socket_timeout_allowed(config, tight, error));  // no socket, nothing is held
    config.supervisor_socket = "/run/synwave/supervisor.sock";
    config.supervisor_socket_timeout_ms = 100;
    CHECK(!socket_timeout_allowed(config, tight, error) && !error.empty());
    config.supervisor_socket_timeout_ms = 99;
    CHECK(socket_timeout_allowed(config, tight, error));
    config.supervisor_socket_timeout_ms = 450;
    CHECK(!socket_timeout_allowed(config, limits(), error));
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"turns in time", turns_in_time_give_the_heartbeat_and_keep_the_air},
        {"late turn on air", a_late_turn_cuts_and_latches},
        {"late turn while arming", a_late_turn_while_arming_only_cancels},
        {"mute mark", a_mute_left_from_outside_is_taken_by_the_next_turn},
        {"socket timeout", a_socket_timeout_not_below_the_fast_age_is_refused},
    }) == 0 ? 0 : 1;
}
