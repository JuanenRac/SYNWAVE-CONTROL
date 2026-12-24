// =============================================================================
// SYNWAVE - tests/test_continuity.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Coming back after a mains cut, the reserve unit and the black box, with a simulated clock and disk. Nothing here may
// ever put the transmitter on air by itself.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "synwave/supervisor_console.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

struct Scratch {
    std::filesystem::path dir;
    explicit Scratch(const char* name)
        : dir(std::filesystem::temp_directory_path() / ("synwave-continuity-" + std::string(name))) {
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
    }
    ~Scratch() { std::filesystem::remove_all(dir); }
    std::string path() const { return dir.string(); }
};

TxLimits limits() {
    TxLimits out;
    if (!load_tx_limits(std::string(SYNWAVE_TEST_DIR) + "/transmitter_limits_example.cfg", out)) {
        std::exit(2);
    }
    return out;
}

ServiceLimits services(BootCause cause, bool switched_on) {
    ServiceLimits out;
    if (switched_on && !load_continuity_options(std::string(SYNWAVE_TEST_DIR) + "/continuity_example.cfg", out.continuity)) {
        std::exit(2);
    }
    out.boot_cause = cause;
    return out;
}

// Runs the simulated supervisor for `seconds`, a step every 100 ms, from `ms` on.
void run(SimulatedSupervisor& unit, std::uint64_t& ms, std::uint64_t seconds) {
    for (std::uint64_t i = 0; i < seconds * 10; ++i) {
        ms += 100;
        unit.set_wall_clock(static_cast<std::int64_t>(1000000 + ms / 1000));
        unit.step(ms);
    }
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// Puts a unit on air and ends it as a cut does: without a clean shutdown.
bool cut_on_air(const std::string& directory, std::uint64_t& ms, bool switched_on) {
    SimulatedSupervisor unit(limits(), {}, directory, services(BootCause::Power, switched_on));
    unit.require_ceiling(false);
    run(unit, ms, 1);
    CHECK(has(unit.command("arm"), "ARMED_MUTED"));
    CHECK(has(unit.command("activate"), "TX_ACTIVE"));
    run(unit, ms, 1);
    return true;
}

bool everything_is_off_without_a_file() {
    Scratch scratch("off");
    std::uint64_t ms = 0;
    CHECK(cut_on_air(scratch.path(), ms, false));
    SimulatedSupervisor unit(limits(), {}, scratch.path(), services(BootCause::Power, false));
    unit.require_ceiling(false);
    run(unit, ms, 120);
    const std::string line = unit.continuity_line();
    CHECK(has(line, "\"resume\":\"off\""));
    CHECK(has(line, "\"was_on_air_at_cut\":true"));
    CHECK(has(line, "\"standby\":\"off\""));
    CHECK(unit.transmitter().state() == TxState::DisarmedReady);
    return true;
}

bool after_a_cut_it_is_only_offered_once_settled() {
    Scratch scratch("offer");
    std::uint64_t ms = 0;
    CHECK(cut_on_air(scratch.path(), ms, true));
    SimulatedSupervisor unit(limits(), {}, scratch.path(), services(BootCause::Power, true));
    unit.require_ceiling(false);
    run(unit, ms, 10);
    CHECK(has(unit.continuity_line(), "\"resume\":\"waiting\""));
    unit.command("peer 1 0 0 0 0");  // the other unit is on air
    run(unit, ms, 60);
    CHECK(has(unit.continuity_line(), "not confirmed silent"));
    unit.command("peer 0 0 1 0 0");
    run(unit, ms, 8);
    CHECK(has(unit.continuity_line(), "\"resume\":\"waiting\""));
    for (int i = 0; i < 8; ++i) {
        unit.command("peer 0 0 1 0 0");
        run(unit, ms, 5);
    }
    CHECK(has(unit.continuity_line(), "\"resume\":\"offered\""));
    CHECK(!unit.transmitter().on_air());
    CHECK(unit.transmitter().state() == TxState::DisarmedReady);
    unit.command("arm");
    unit.command("activate");
    CHECK(unit.transmitter().on_air());
    CHECK(has(unit.continuity_line(), "\"resume\":\"taken\""));
    return true;
}

bool a_second_cut_keeps_the_offer_and_other_starts_give_none() {
    Scratch scratch("causes");
    std::uint64_t ms = 0;
    CHECK(cut_on_air(scratch.path(), ms, true));
    {
        SimulatedSupervisor again(limits(), {}, scratch.path(), services(BootCause::Power, true));
        run(again, ms, 5);
    }
    {
        SimulatedSupervisor third(limits(), {}, scratch.path(), services(BootCause::Power, true));
        third.require_ceiling(false);
        run(third, ms, 60);
        CHECK(has(third.continuity_line(), "\"resume\":\"offered\""));
    }
    SimulatedSupervisor watchdog(limits(), {}, scratch.path(), services(BootCause::Watchdog, true));
    run(watchdog, ms, 60);
    CHECK(has(watchdog.continuity_line(), "\"resume\":\"not_applicable\""));
    return true;
}

bool a_clean_stop_an_order_or_a_fault_give_no_offer() {
    Scratch scratch("clean");
    std::uint64_t ms = 0;
    {
        SimulatedSupervisor unit(limits(), {}, scratch.path(), services(BootCause::Power, true));
        unit.require_ceiling(false);
        run(unit, ms, 1);
        unit.command("arm");
        unit.command("activate");
        unit.flush();
    }
    {
        SimulatedSupervisor unit(limits(), {}, scratch.path(), services(BootCause::Power, true));
        run(unit, ms, 60);
        CHECK(has(unit.continuity_line(), "\"resume\":\"not_applicable\""));
    }
    CHECK(cut_on_air(scratch.path(), ms, true));
    {
        SimulatedSupervisor unit(limits(), {}, scratch.path(), services(BootCause::Power, true));
        unit.require_ceiling(false);
        run(unit, ms, 60);
        unit.command("local-only on");
        CHECK(has(unit.continuity_line(), "local only"));
        unit.command("local-only off");
        unit.command("break INTERLOCK_OK");
        CHECK(has(unit.continuity_line(), "interlock"));
        unit.command("restore INTERLOCK_OK");
        unit.mute();
        run(unit, ms, 60);
        CHECK(has(unit.continuity_line(), "cancelled"));
    }
    return true;
}

bool the_record_is_bounded_and_a_damaged_one_offers_nothing() {
    Scratch scratch("limit");
    ContinuityOptions options;
    options.resume_after_power_cut = true;
    options.settle_s = 1;
    ResumeConditions good{true, true, LocalOnlyLock::Clear, true, true, true, true};
    std::int64_t now = 500;
    {
        ResumeAdvisor first(scratch.path(), options);
        first.boot(BootCause::Power);
        first.observe(true, now);
    }
    for (int cut = 0; cut < 4; ++cut) {
        ResumeAdvisor advisor(scratch.path(), options);
        advisor.boot(BootCause::Power);
        advisor.advise(good, now);
        now += 2;
        const Offer offer = advisor.advise(good, now);
        CHECK(offer.state == (cut < 3 ? OfferState::Offered : OfferState::Refused));
        advisor.observe(cut < 3, now);
    }
    for (const char* name : {"/resume.a", "/resume.b"}) {
        std::ofstream(scratch.path() + name) << "rubbish";
    }
    ResumeAdvisor damaged(scratch.path(), options);
    damaged.boot(BootCause::Power);
    CHECK(damaged.advise(good, now).state == OfferState::NotApplicable);
    ContinuityOptions untouched;
    CHECK(!parse_continuity_options("resume_after_power_cut = 1\n", untouched));
    CHECK(!untouched.resume_after_power_cut && !untouched.standby_unit);
    return true;
}

bool the_reserve_offers_and_never_with_both_on_air() {
    ContinuityOptions options;
    options.standby_unit = true;
    StandbyConditions own{true, LocalOnlyLock::Clear, 4, true, false, true, true};
    StandbyWatch watch(options, 0);
    CHECK(watch.advise(own, 100).state == OfferState::Refused);  // never heard
    watch.report({true, false, false, false, 4}, 100);
    CHECK(watch.advise(own, 105).state == OfferState::NotApplicable);
    CHECK(watch.advise(own, 110).state == OfferState::Offered);  // lost: the switch is on this side
    CHECK(watch.alarm(110) == "PEER_LOST");
    own.switch_on_own_side = false;
    CHECK(watch.advise(own, 110).state == OfferState::Refused);
    own.switch_on_own_side = true;
    watch.report({false, true, true, false, 4}, 120);
    CHECK(watch.advise(own, 121).state == OfferState::Offered);
    watch.report({true, true, false, false, 4}, 122);  // failed but still on air
    CHECK(watch.advise(own, 123).state == OfferState::NotApplicable);
    watch.report({false, true, true, false, 3}, 124);
    CHECK(watch.advise(own, 125).state == OfferState::Refused);  // old copy of the configuration
    options.separate_antennas = true;
    StandbyWatch apart(options, 0);
    apart.report({true, false, false, false, 4}, 0);
    CHECK(apart.advise(own, 60).state == OfferState::Refused);  // may still be on air
    own.peer_signal_absent = true;
    CHECK(apart.advise(own, 60).state == OfferState::Offered);
    return true;
}

bool a_peer_report_is_read_strictly() {
    PeerReport report;
    const std::string good =
        "{\"v\":1,\"action\":\"peer\",\"on_air\":false,\"failed\":true,\"muted\":true,\"local_only\":false,\"config_revision\":7}";
    CHECK(detail::is_peer(good, report));
    CHECK(!report.on_air && report.failed && report.muted_confirmed && !report.local_only && report.config_revision == 7);
    CHECK(!detail::is_peer("{\"v\":1,\"action\":\"peer\",\"on_air\":false}", report));
    CHECK(!detail::is_peer(good + "x", report));
    const ContinuityOrders orders{[] { return std::string("got\n"); }, [](const PeerReport&) { return std::string("noted\n"); }};
    const MuteOrder mute = [] { return MuteResult::Confirmed; };
    CHECK(answer_supervisor_line(good, mute, {}, {}, {}, orders) == "noted\n");
    CHECK(answer_supervisor_line("{\"v\":1,\"type\":\"continuity.get\"}", mute, {}, {}, {}, orders) == "got\n");
    CHECK(has(answer_supervisor_line(good, mute), "rejected"));
    return true;
}

std::string content(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

bool a_fault_writes_the_minute_before_and_the_time_after() {
    Scratch scratch("box");
    BlackBoxLimits box{5000, 2000, 1000, 100, 2};
    BlackBox black(scratch.path(), box);
    std::uint64_t ms = 0;
    for (; ms <= 20000; ms += 100) {
        black.sample(ms, "{\"n\":" + std::to_string(ms) + "}");
    }
    black.trigger(ms, "PA_HOT");
    for (int i = 0; i < 40; ++i) {
        ms += 100;
        black.sample(ms, "{}");
    }
    CHECK(black.last_id() == "bb-000001-PA_HOT");
    const std::string text = content(scratch.dir / "bb-000001-PA_HOT.jsonl");
    CHECK(has(text, "\"complete\":true") && has(text, "\"simulated\":true"));
    CHECK(has(text, "\"n\":19000") && !has(text, "\"n\":1000}"));
    black.trigger(ms, "X");
    black.flush();
    CHECK(has(content(scratch.dir / "bb-000002-X.jsonl"), "\"complete\":false"));
    CHECK(black.mark("bb-000001-PA_HOT", true));
    CHECK(!black.mark("../x", true));
    black.trigger(ms, "../Y");
    black.flush();
    const auto kept = black.captures();
    CHECK(kept.size() == 2 && kept[0] == "bb-000001-PA_HOT" && kept[1] == "bb-000003-___Y");
    BlackBox again(scratch.path(), box);  // the numbering goes on after a restart
    again.trigger(1, "Z");
    again.flush();
    CHECK(again.last_id() == "bb-000004-Z");
    return true;
}

bool a_disk_that_cannot_be_written_only_counts() {
    Scratch scratch("nodisk");
    const std::string blocked = scratch.path() + "/file";
    std::ofstream(blocked) << "x";
    BlackBox black(blocked + "/blackbox");
    black.trigger(1, "A");
    black.flush();
    CHECK(black.write_errors() == 1 && black.last_id().empty());
    return true;
}

bool the_supervisor_captures_a_latched_fault() {
    Scratch scratch("super");
    std::uint64_t ms = 0;
    ServiceLimits with = services(BootCause::Unknown, false);
    with.blackbox.after_ms = 1000;
    SimulatedSupervisor unit(limits(), {}, scratch.path(), with);
    unit.require_ceiling(false);
    run(unit, ms, 2);
    unit.command("arm");
    unit.command("activate");
    unit.command("break FPGA_READY");
    run(unit, ms, 3);
    CHECK(has(unit.continuity_line(), "bb-000001-FPGA_READY"));
    CHECK(has(unit.command("blackbox-keep bb-000001-FPGA_READY"), "SIMULATED"));
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"everything_is_off_without_a_file", everything_is_off_without_a_file},
        {"after_a_cut_it_is_only_offered_once_settled", after_a_cut_it_is_only_offered_once_settled},
        {"a_second_cut_keeps_the_offer_and_other_starts_give_none", a_second_cut_keeps_the_offer_and_other_starts_give_none},
        {"a_clean_stop_an_order_or_a_fault_give_no_offer", a_clean_stop_an_order_or_a_fault_give_no_offer},
        {"the_record_is_bounded_and_a_damaged_one_offers_nothing", the_record_is_bounded_and_a_damaged_one_offers_nothing},
        {"the_reserve_offers_and_never_with_both_on_air", the_reserve_offers_and_never_with_both_on_air},
        {"a_peer_report_is_read_strictly", a_peer_report_is_read_strictly},
        {"a_fault_writes_the_minute_before_and_the_time_after", a_fault_writes_the_minute_before_and_the_time_after},
        {"a_disk_that_cannot_be_written_only_counts", a_disk_that_cannot_be_written_only_counts},
        {"the_supervisor_captures_a_latched_fault", the_supervisor_captures_a_latched_fault},
    });
}
