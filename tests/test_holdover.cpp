// =============================================================================
// SYNWAVE - tests/test_holdover.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The reference rule, the holdover account across restarts, the supervisor that follows it and the resume gate.
#include "synwave/holdover.hpp"
#include "synwave/resume_gate.hpp"
#include "synwave/supervisor.hpp"

#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>

#include "protection_support.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

constexpr std::int64_t kDay = 86400;
constexpr Profile kFm{};
constexpr Profile kDab{true, false};
constexpr Profile kSfnFm{false, true};

ReferenceLimits example_limits() {
    ReferenceLimits limits;
    if (!load_reference_limits(SYNWAVE_TEST_DIR "/reference_limits_example.cfg", limits)) {
        std::printf("bad example limits\n");
        std::exit(2);
    }
    return limits;
}

ReferenceLimits strict_limits() {
    ReferenceLimits limits = example_limits();
    limits.require_first_reference = true;
    return limits;
}

Config defaults() {
    Config config;
    std::string error;
    if (!load_config_file(SYNWAVE_DEFAULTS_CFG, config, error)) {
        std::printf("bad test configuration: %s\n", error.c_str());
        std::exit(2);
    }
    return config;
}

bool dab_and_single_frequency_need_a_reference_to_arm() {
    // A unit that never had a reference may transmit, and says so; the strict option refuses it.
    HoldoverAccount fresh(example_limits());
    fresh.advance(10, false);
    CHECK(fresh.never_referenced());
    CHECK(fresh.may_arm(kFm));
    CHECK(fresh.may_arm(kDab));
    CHECK(fresh.may_arm(kSfnFm));
    CHECK(!fresh.must_stop(kDab));
    CHECK(!fresh.renew_by_order(kFm, 1000 * kDay));  // nothing was lost, nothing to renew
    ReferenceLimits strict = example_limits();
    strict.require_first_reference = true;
    HoldoverAccount account(strict);
    CHECK(!account.may_arm(kFm));
    CHECK(!account.may_arm(kDab));
    CHECK(!account.may_arm(kSfnFm));
    CHECK(account.must_stop(kSfnFm));
    account.advance(1, true);
    CHECK(account.may_arm(kDab));
    CHECK(account.may_arm(kSfnFm));
    account.advance(1, false);
    CHECK(!account.may_arm(kDab));
    CHECK(account.may_arm(kFm));
    return true;
}

bool the_limits_count_from_the_loss() {
    const ReferenceLimits limits = example_limits();
    HoldoverAccount account(limits);
    const std::int64_t fm = limits.holdover_fm_days * kDay;
    const std::int64_t dab = limits.holdover_dab_days * kDay;
    account.advance(100 * kDay, false);
    CHECK(account.state().spent_s == 0);  // never had one: nothing was lost
    account.advance(1, true);
    account.advance(dab - 1, false);
    CHECK(!account.must_stop(kDab));
    account.advance(1, false);
    CHECK(account.must_stop(kDab));
    CHECK(!account.must_stop(kFm));
    account.advance(fm - dab, false);
    CHECK(account.must_stop(kFm));
    CHECK(!account.may_arm(kFm));
    return true;
}

bool a_frequency_error_over_the_limit_stops_earlier() {
    const ReferenceLimits limits = example_limits();
    HoldoverAccount account(limits);
    account.advance(1, true);
    account.advance(1, false, -(limits.freq_limit_dab_hz + 1.0));
    CHECK(account.must_stop(kDab));
    CHECK(!account.must_stop(kFm));
    account.advance(1, false, limits.freq_limit_fm_hz + 1.0);
    CHECK(account.must_stop(kFm));
    HoldoverAccount blind(limits);
    blind.advance(1, true);
    blind.advance(1, false, std::numeric_limits<double>::quiet_NaN());
    CHECK(blind.must_stop(kFm));
    return true;
}

bool the_count_is_cleared_only_by_a_reference_held_long_enough_or_a_person() {
    const ReferenceLimits limits = example_limits();
    const std::int64_t fm = limits.holdover_fm_days * kDay;
    HoldoverAccount account(limits);
    account.advance(1000000, true);
    account.advance(fm + kDay, false);
    account.advance(limits.recover_s - 1, true);
    CHECK(account.state().spent_s == fm + kDay);
    account.advance(1, false);
    CHECK(account.must_stop(kFm));
    CHECK(!account.renew_by_order(kDab));
    CHECK(!account.renew_by_order(kSfnFm));
    CHECK(account.renew_by_order(kFm));
    CHECK(account.remaining_s(kFm) == fm);
    CHECK(!account.renew_by_order(kFm));  // nothing to renew
    account.advance(kDay, false);
    account.advance(limits.recover_s, true);
    CHECK(account.state().spent_s == 0);
    return true;
}

bool a_new_period_may_be_asked_for_near_the_end() {
    const ReferenceLimits limits = example_limits();
    const std::int64_t fm = limits.holdover_fm_days * kDay;
    HoldoverAccount account(limits);
    account.advance(1, true);
    account.advance(fm - kDay - 1, false);
    CHECK(!account.renew_by_order(kFm));        // only once used up
    CHECK(!account.renew_by_order(kFm, kDay));  // one second too early
    account.advance(1, false);
    CHECK(!account.renew_by_order(kDab, kDay));
    CHECK(account.renew_by_order(kFm, kDay));
    CHECK(account.remaining_s(kFm) == fm);
    return true;
}

bool nothing_is_allowed_without_the_limits_file() {
    HoldoverAccount account;
    account.advance(1000000, true);
    CHECK(!account.may_arm(kFm));
    CHECK(!account.may_arm(kDab));
    account.advance(1, false);
    CHECK(account.must_stop(kFm));
    CHECK(!account.renew_by_order(kFm));
    const ResumeInputs good{true, true, true, true, true, LocalOnlyLock::Clear, true, true};
    CHECK(may_resume(good, kFm, account, {}, 10000) == ResumeVerdict::Refused);
    ReferenceLimits limits;
    CHECK(!load_reference_limits("no_such_limits_file.cfg", limits));
    CHECK(!parse_reference_limits("", limits));
    CHECK(!parse_reference_limits("holdover_fm_days = 3", limits));
    CHECK(!parse_reference_limits("holdover_fm_days = 0\nholdover_dab_days = 2\nholdover_recover_s = 1\n"
                                  "freq_limit_fm_hz = 1\nfreq_limit_dab_hz = 1\nresume_max = 1\nresume_window_s = 1",
                                  limits));
    CHECK(!limits.loaded);
    return true;
}

bool a_restart_keeps_the_count_and_an_unreadable_record_gives_no_time() {
    const std::string path = "holdover_test_record.txt";
    const HoldoverState state{true, 12345, 2.5};
    CHECK(save_holdover(path, state) || (std::remove(path.c_str()) == 0 && save_holdover(path, state)));
    CHECK(load_holdover(path) == state);
    std::remove(path.c_str());
    CHECK(load_holdover(path) == exhausted_holdover());
    for (const char* text : {"", "holdover 1 1 5 0.0", "holdover 1 1 -5 0.0 end", "holdover 2 1 5 0.0 end",
                             "holdover 1 1 5 -1 end", "holdover 1 1 5 0.0 end more", "other 1 1 5 0.0 end"}) {
        CHECK(parse_holdover_record(text) == exhausted_holdover());
    }
    HoldoverAccount account(example_limits(), exhausted_holdover());
    account.advance(kDay, false);
    CHECK(account.must_stop(kFm));
    return true;
}

struct Bench {
    Config config = defaults();
    TransmitterTwin twin{config};
    Supervisor supervisor{config, twin};
    ExampleProtection protection{twin, supervisor};
    HoldoverAccount holdover{strict_limits()};  // the strict option: no first reference, no arming

    Bench() { supervisor.attach_holdover(holdover); }

    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) {
            twin.advance();
            supervisor.step();
        }
    }

    bool start() {
        if (!supervisor.request_start()) {
            return false;
        }
        for (int i = 0; i < 200 && seen(supervisor) != Seen::Ready; ++i) {
            run(1);
        }
        return seen(supervisor) == Seen::Ready;
    }
};

bool the_supervisor_follows_the_account() {
    Bench bench;
    CHECK(bench.supervisor.set_profile(kDab));
    CHECK(bench.start());
    CHECK(!arm_and_activate(bench.supervisor));
    bench.holdover.advance(1, true);
    CHECK(arm_and_activate(bench.supervisor));
    CHECK(!bench.supervisor.set_profile(kFm));  // not while on air
    bench.holdover.advance(kDay, false);
    bench.run(3);
    CHECK(seen(bench.supervisor) == Seen::OnAir);
    bench.holdover.advance(kDay, false);
    bench.run(1);
    CHECK(seen(bench.supervisor) == Seen::Ready);
    CHECK(bench.supervisor.stopped_by_holdover());
    CHECK(bench.supervisor.fault() == Fault::None);
    CHECK(!bench.twin.rf_active());
    bench.holdover.advance(1, true);
    bench.run(10);
    CHECK(!bench.twin.rf_active());  // the reference coming back gives nothing back
    CHECK(arm_and_activate(bench.supervisor));
    CHECK(!bench.supervisor.stopped_by_holdover());
    // Armed and waiting, the limit disarms too.
    bench.supervisor.request_mute();
    const std::uint32_t id = bench.supervisor.request_arm();
    CHECK(id != 0);
    bench.holdover.advance(3 * kDay, false);
    bench.run(1);
    CHECK(seen(bench.supervisor) == Seen::Ready && bench.supervisor.stopped_by_holdover());
    CHECK(!bench.supervisor.activate(id) && !bench.twin.rf_active());
    return true;
}

bool fm_after_the_time_ran_out_needs_the_renewal_and_a_new_order() {
    Bench bench;
    bench.holdover.advance(1, true);
    bench.holdover.advance(example_limits().holdover_fm_days * kDay, false);
    CHECK(bench.start());
    CHECK(!arm_and_activate(bench.supervisor));
    CHECK(bench.holdover.renew_by_order(kFm));
    bench.run(3);
    CHECK(!bench.twin.rf_active());
    CHECK(arm_and_activate(bench.supervisor));
    return true;
}

bool a_profile_that_needs_a_reference_is_refused_without_an_account() {
    const Config config = defaults();
    TransmitterTwin twin{config};
    Supervisor supervisor{config, twin};
    ExampleProtection protection{twin, supervisor};
    CHECK(supervisor.set_profile(kDab));
    CHECK(supervisor.request_start());
    for (int i = 0; i < 200 && seen(supervisor) != Seen::Ready; ++i) {
        twin.advance();
        supervisor.step();
    }
    CHECK(seen(supervisor) == Seen::Ready);
    CHECK(!arm_and_activate(supervisor));
    return true;
}

bool a_resume_goes_with_the_lock() {
    HoldoverAccount account(example_limits());
    const ResumeInputs good{true, true, true, true, true, LocalOnlyLock::Clear, true, true};
    CHECK(may_resume(ResumeInputs{}, kFm, account, {}, 0) == ResumeVerdict::Refused);
    CHECK(may_resume(good, kFm, account, {}, 10000) == ResumeVerdict::Allowed);
    ResumeInputs in = good;
    in.lock = LocalOnlyLock::Set;
    CHECK(may_resume(in, kFm, account, {}, 10000) == ResumeVerdict::Refused);
    in.lock = LocalOnlyLock::Unreadable;
    CHECK(may_resume(in, kFm, account, {}, 10000) == ResumeVerdict::Refused);
    for (bool ResumeInputs::* field : {&ResumeInputs::option_enabled, &ResumeInputs::boot_after_mains_cut,
                                       &ResumeInputs::was_on_air, &ResumeInputs::no_fault,
                                       &ResumeInputs::interlock_closed, &ResumeInputs::peer_silent}) {
        ResumeInputs one = good;
        one.*field = false;
        CHECK(may_resume(one, kFm, account, {}, 10000) == ResumeVerdict::Refused);
    }
    CHECK(may_resume(good, kFm, account, {9000}, 10000) == ResumeVerdict::Allowed);
    CHECK(may_resume(good, kFm, account, {9000, 9500}, 10000) == ResumeVerdict::Refused);
    CHECK(may_resume(good, kFm, account, {1000, 9500}, 10000) == ResumeVerdict::Allowed);
    CHECK(may_resume(good, kDab, account, {}, 10000) == ResumeVerdict::Wait);
    account.advance(1, true);
    CHECK(may_resume(good, kDab, account, {}, 10000) == ResumeVerdict::Allowed);
    account.advance(example_limits().holdover_fm_days * kDay, false);
    CHECK(may_resume(good, kFm, account, {}, 10000) == ResumeVerdict::Refused);
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"dab_and_single_frequency_need_a_reference_to_arm", dab_and_single_frequency_need_a_reference_to_arm},
        {"the_limits_count_from_the_loss", the_limits_count_from_the_loss},
        {"a_frequency_error_over_the_limit_stops_earlier", a_frequency_error_over_the_limit_stops_earlier},
        {"the_count_is_cleared_only_by_a_reference_held_long_enough_or_a_person",
         the_count_is_cleared_only_by_a_reference_held_long_enough_or_a_person},
        {"a_restart_keeps_the_count_and_an_unreadable_record_gives_no_time",
         a_restart_keeps_the_count_and_an_unreadable_record_gives_no_time},
        {"the_supervisor_follows_the_account", the_supervisor_follows_the_account},
        {"fm_after_the_time_ran_out_needs_the_renewal_and_a_new_order",
         fm_after_the_time_ran_out_needs_the_renewal_and_a_new_order},
        {"a_profile_that_needs_a_reference_is_refused_without_an_account",
         a_profile_that_needs_a_reference_is_refused_without_an_account},
        {"a_resume_goes_with_the_lock", a_resume_goes_with_the_lock},
        {"a new period may be asked for near the end", a_new_period_may_be_asked_for_near_the_end},
        {"nothing_is_allowed_without_the_limits_file", nothing_is_allowed_without_the_limits_file},
    });
}
