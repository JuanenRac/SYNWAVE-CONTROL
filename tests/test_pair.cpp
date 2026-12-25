// =============================================================================
// SYNWAVE - tests/test_pair.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The messages between two units: what is dropped, when the other is lost and what reaches the supervisor.
#include <string>

#include "synwave/pair.hpp"
#include "synwave/supervisor_console.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

PairBeat beat(std::uint64_t boot, std::uint64_t seq) {
    return {"site-1", "B2", boot, seq, "TX_ACTIVE", false, true, false, 3};
}

bool a_beat_reads_back_and_a_broken_one_does_not() {
    const auto read = decode_pair_beat(encode_pair_beat(beat(7, 1)));
    CHECK(read && read->serial == "B2" && read->serving && read->revision == 3 && read->boot == 7);
    CHECK(!decode_pair_beat("{\"v\":1,\"type\":\"pair.beat\"}"));
    CHECK(!decode_pair_beat("{\"v\":2}"));
    CHECK(!decode_pair_beat("noise"));
    return true;
}

bool old_repeated_and_foreign_beats_are_dropped() {
    PairReceiver receiver("site-1", "A1");
    CHECK(receiver.lost(0));
    CHECK(receiver.accept(encode_pair_beat(beat(7, 5)), 1000));
    CHECK(!receiver.accept(encode_pair_beat(beat(7, 5)), 1001));  // the second network
    CHECK(!receiver.accept(encode_pair_beat(beat(7, 4)), 1002));
    PairBeat other = beat(7, 9);
    other.pair_id = "site-2";
    CHECK(!receiver.accept(encode_pair_beat(other), 1003));
    PairBeat own = beat(7, 9);
    own.serial = "A1";
    CHECK(!receiver.accept(encode_pair_beat(own), 1004));
    PairBeat third = beat(8, 1);
    third.serial = "C3";
    CHECK(!receiver.accept(encode_pair_beat(third), 1005));
    CHECK(receiver.accept(encode_pair_beat(beat(8, 1)), 2000));   // restarted
    CHECK(!receiver.accept(encode_pair_beat(beat(7, 100)), 2001));  // replay of the start before
    CHECK(receiver.dropped() == 6);
    return true;
}

bool it_is_lost_after_the_configured_time() {
    PairReceiver receiver("site-1", "A1", 1);  // raised to the lowest allowed, 5 s
    receiver.accept(encode_pair_beat(beat(7, 1)), 1000);
    CHECK(!receiver.lost(5999));
    CHECK(receiver.lost(6000));
    PairReceiver usual("site-1", "A1");
    usual.accept(encode_pair_beat(beat(7, 1)), 0);
    CHECK(!usual.lost(9999) && usual.lost(10000));
    return true;
}

bool the_state_line_of_a_supervisor_gives_its_members() {
    TxLimits limits;
    CHECK(load_tx_limits(SYNWAVE_TEST_DIR "/transmitter_limits_example.cfg", limits));
    SimulatedSupervisor unit(limits);
    unit.step(0);
    const std::string line = unit.state_line();
    CHECK(pair_state_member(line, "state") == "DISARMED_READY");
    CHECK(pair_state_member(line, "rf_silent") == "true");
    CHECK(pair_state_member(line, "local_only") == "false");
    CHECK(pair_state_member(line, "config_revision") == "0");
    CHECK(pair_state_member(line, "nothing").empty());
    return true;
}

bool the_supervisor_takes_the_report_and_orders_nothing() {
    PairBeat failed = beat(7, 1);
    failed.state = "FAULT_LATCHED";
    failed.serving = false;
    failed.rf_measured_mute = true;
    TxLimits limits;
    CHECK(load_tx_limits(SYNWAVE_TEST_DIR "/transmitter_limits_example.cfg", limits));
    SimulatedSupervisor unit(limits);
    unit.step(0);
    const ContinuityOrders orders{[&] { return unit.continuity_line(); },
                                  [&](const PeerReport& report) { return unit.peer_order(report); }};
    const std::string answer =
        answer_supervisor_line(pair_peer_order(failed), [&] { return unit.mute(); }, {}, {}, {}, orders);
    CHECK(answer.find("completed") != std::string::npos);
    CHECK(unit.continuity_line().find("PEER_FAILED") != std::string::npos);
    CHECK(!unit.transmitter().rf_requested());
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"a beat reads back", a_beat_reads_back_and_a_broken_one_does_not},
        {"old, repeated and foreign beats are dropped", old_repeated_and_foreign_beats_are_dropped},
        {"lost after the configured time", it_is_lost_after_the_configured_time},
        {"the state line gives its members", the_state_line_of_a_supervisor_gives_its_members},
        {"the supervisor takes the report", the_supervisor_takes_the_report_and_orders_nothing},
    });
}
