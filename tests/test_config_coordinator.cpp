// =============================================================================
// SYNWAVE - tests/test_config_coordinator.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// One configuration for every part, or none.
#include <string>

#include "synwave/config_coordinator.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

struct Part {
    std::string held;
    std::string refuses;   // prepare refuses this document
    std::string fails_on;  // commit fails for this document
    bool stuck = false;    // no commit works any more after one failed
    bool broken = false;
    int aborted = 0;

    ConfigPart as(const char* name) {
        return {name,
                [this](const std::string& d) { return d != refuses; },
                [this](const std::string& d) {
                    if (broken || d == fails_on) {
                        broken = stuck;
                        return false;
                    }
                    held = d;
                    return true;
                },
                [this] { ++aborted; },
                [this] { return held; }};
    }
};

Transmitter ready() {
    Transmitter tx({true, 800, 400, 3000, 45000, 1500, 7000});
    tx.begin_discovery();
    tx.discovery_done();
    tx.self_test_done(true);
    return tx;
}

bool every_part_takes_the_same_configuration() {
    Transmitter tx = ready();
    Part a, b;
    ConfigCoordinator config(tx, {a.as("a"), b.as("b")});
    CHECK(config.apply("one") == ConfigResult::Applied);
    CHECK(a.held == "one" && b.held == "one" && config.active() == "one" && config.revision() == 1);
    CHECK(tx.state() == TxState::DisarmedReady && tx.config_generation() == 1);
    CHECK(config.apply("") == ConfigResult::Refused);
    return true;
}

bool one_refusal_to_prepare_changes_nothing() {
    Transmitter tx = ready();
    Part a, b;
    ConfigCoordinator config(tx, {a.as("a"), b.as("b")});
    CHECK(config.apply("one") == ConfigResult::Applied);
    b.refuses = "two";
    CHECK(config.apply("two") == ConfigResult::Refused);
    CHECK(config.failed_part() == "b" && a.held == "one" && b.held == "one" && config.revision() == 1);
    CHECK(a.aborted == 1 && b.aborted == 1);
    CHECK(tx.state() == TxState::DisarmedReady);
    return true;
}

bool a_failed_commit_puts_the_previous_one_back() {
    Transmitter tx = ready();
    Part a, b, c;
    ConfigCoordinator config(tx, {a.as("a"), b.as("b"), c.as("c")});
    CHECK(config.apply("one") == ConfigResult::Applied);
    b.fails_on = "two";
    CHECK(config.apply("two") == ConfigResult::RolledBack);
    CHECK(a.held == "one" && b.held == "one" && c.held == "one");
    CHECK(c.aborted == 1 && config.revision() == 1 && tx.config_generation() == 1);
    CHECK(tx.state() == TxState::DisarmedReady && tx.fault().empty());
    return true;
}

bool a_way_back_that_fails_latches() {
    Transmitter tx = ready();
    Part a, b;
    ConfigCoordinator config(tx, {a.as("a"), b.as("b")});
    CHECK(config.apply("one") == ConfigResult::Applied);
    b.fails_on = "two";
    b.stuck = true;
    CHECK(config.apply("two") == ConfigResult::Failed);
    CHECK(tx.state() == TxState::FaultLatched && tx.fault() == "CONFIG_READBACK");
    CHECK(config.apply("three") == ConfigResult::Refused);
    Transmitter first = ready();
    Part d;
    d.fails_on = "one";
    ConfigCoordinator none(first, {d.as("d")});  // nothing to go back to
    CHECK(none.apply("one") == ConfigResult::Failed);
    CHECK(first.state() == TxState::FaultLatched);
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"applied to all", every_part_takes_the_same_configuration},
        {"refused", one_refusal_to_prepare_changes_nothing},
        {"rolled back", a_failed_commit_puts_the_previous_one_back},
        {"failed way back", a_way_back_that_fails_latches},
    }) == 0 ? 0 : 1;
}
