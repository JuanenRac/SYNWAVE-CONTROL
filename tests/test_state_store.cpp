// =============================================================================
// SYNWAVE - tests/test_state_store.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// What survives a restart, cuts while writing included, and that a restart never gives the RF back.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "synwave/supervisor_console.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

// An empty directory of its own, removed at the end of the case.
struct Scratch {
    std::filesystem::path dir;
    explicit Scratch(const char* name) : dir(std::filesystem::temp_directory_path() / ("synwave-store-" + std::string(name))) {
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
    }
    ~Scratch() { std::filesystem::remove_all(dir); }
    std::string path() const { return dir.string(); }
};

void cut(const std::filesystem::path& file, std::size_t keep) { std::filesystem::resize_file(file, keep); }

TxLimits limits() {
    TxLimits out;
    if (!load_tx_limits(std::string(SYNWAVE_TEST_DIR) + "/transmitter_limits_example.cfg", out)) {
        std::exit(2);
    }
    return out;
}

bool what_is_saved_is_read_back_and_the_newest_wins() {
    Scratch scratch("newest");
    StateStore store(scratch.path());
    StoredState state;
    CHECK(store.load(state) == LoadStatus::Fresh);
    CHECK(store.save({0, "", 1, "first"}));
    CHECK(store.save({0, "HEARTBEAT", 2, "second\nwith two lines"}));
    StateStore again(scratch.path());
    CHECK(again.load(state) == LoadStatus::Loaded);
    CHECK(state.fault == "HEARTBEAT" && state.revision == 2 && state.document == "second\nwith two lines");
    return true;
}

bool a_cut_while_writing_leaves_the_other_copy() {
    for (std::size_t keep : {0u, 1u, 16u, 30u}) {
        Scratch scratch("cut");
        StateStore store(scratch.path());
        StoredState state;
        CHECK(store.load(state) == LoadStatus::Fresh);
        CHECK(store.save({0, "", 1, "first"}));   // state.a
        CHECK(store.save({0, "", 2, "second"}));  // state.b
        cut(scratch.dir / "state.b", keep);
        StateStore again(scratch.path());
        CHECK(again.load(state) == LoadStatus::Loaded);
        CHECK(state.revision == 1 && state.document == "first");
        CHECK(again.save({0, "", 3, "third"}));  // over the broken copy
        CHECK(again.load(state) == LoadStatus::Loaded && state.revision == 3);
    }
    return true;
}

bool a_record_that_cannot_be_read_comes_back_latched() {
    Scratch scratch("damaged");
    StateStore store(scratch.path());
    StoredState state;
    CHECK(store.load(state) == LoadStatus::Fresh);
    CHECK(store.save({0, "", 1, "first"}));
    cut(scratch.dir / "state.a", 3);
    SimulatedSupervisor sim(limits(), {}, scratch.path());
    sim.require_ceiling(false);
    sim.step(0);
    CHECK(sim.transmitter().state() == TxState::FaultLatched);
    CHECK(sim.transmitter().fault() == "STATE_UNREADABLE");
    CHECK(sim.command("arm").rfind("refused", 0) == 0);
    return true;
}

bool a_restart_on_air_comes_back_disarmed_and_a_latched_fault_latched() {
    Scratch scratch("restart");
    {
        SimulatedSupervisor sim(limits(), {}, scratch.path());
        sim.require_ceiling(false);
        sim.step(0);
        CHECK(sim.command("config profile-1") != "");
        sim.command("arm");
        sim.command("activate");
        CHECK(sim.transmitter().on_air());
    }
    {
        SimulatedSupervisor sim(limits(), {}, scratch.path());
        sim.require_ceiling(false);
        sim.step(0);
        CHECK(sim.transmitter().state() == TxState::DisarmedReady);
        CHECK(!sim.transmitter().rf_requested());
        CHECK(sim.state_line().find("\"config_revision\":1") != std::string::npos);
        sim.command("arm");
        sim.command("activate");
        sim.command("break INTERLOCK_OK");
        CHECK(sim.transmitter().state() == TxState::FaultLatched);
    }
    SimulatedSupervisor sim(limits(), {}, scratch.path());
    sim.require_ceiling(false);
    sim.step(0);
    CHECK(sim.transmitter().state() == TxState::FaultLatched);
    CHECK(sim.transmitter().fault() == "INTERLOCK_OK");
    CHECK(sim.state_line().size() < kSupervisorLineMax);
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"saved and read back", what_is_saved_is_read_back_and_the_newest_wins},
        {"cut while writing", a_cut_while_writing_leaves_the_other_copy},
        {"unreadable record", a_record_that_cannot_be_read_comes_back_latched},
        {"restart", a_restart_on_air_comes_back_disarmed_and_a_latched_fault_latched},
    }) == 0 ? 0 : 1;
}
