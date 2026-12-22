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

#include "test_support.hpp"

using namespace synwave::control;

namespace {

constexpr std::int64_t kDay = 86400;
constexpr Profile kFm{};
constexpr Profile kDab{true, false};
constexpr Profile kSfnFm{false, true};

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
    HoldoverAccount account(defaults());
    CHECK(account.may_arm(kFm));
    CHECK(!account.may_arm(kDab));
    CHECK(!account.may_arm(kSfnFm));
    account.advance(1, true);
    CHECK(account.may_arm(kDab));
    CHECK(account.may_arm(kSfnFm));
    account.advance(1, false);
    CHECK(!account.may_arm(kDab));
    CHECK(account.may_arm(kFm));
    return true;
}

bool the_limits_count_from_the_loss() {
    HoldoverAccount account(defaults());
    account.advance(100 * kDay, false);
    CHECK(account.state().spent_s == 0);  // never had one: nothing was lost
    account.advance(1, true);
    account.advance(7 * kDay - 1, false);
    CHECK(!account.must_stop(kDab));
    account.advance(1, false);
    CHECK(account.must_stop(kDab));
    CHECK(!account.must_stop(kFm));
    account.advance(23 * kDay, false);
    CHECK(account.must_stop(kFm));
    CHECK(!account.may_arm(kFm));
    return true;
}

bool a_frequency_error_over_the_limit_stops_earlier() {
    HoldoverAccount account(defaults());
    account.advance(1, true);
    account.advance(1, false, -11.0);
    CHECK(account.must_stop(kDab));
    CHECK(!account.must_stop(kFm));
    account.advance(1, false, 301.0);
    CHECK(account.must_stop(kFm));
    HoldoverAccount blind(defaults());
    blind.advance(1, true);
    blind.advance(1, false, std::numeric_limits<double>::quiet_NaN());
    CHECK(blind.must_stop(kFm));
    return true;
}

bool the_count_is_cleared_only_by_a_reference_held_long_enough_or_a_person() {
    const Config config = defaults();
    HoldoverAccount account(config);
    account.advance(1000, true);
    account.advance(31 * kDay, false);
    account.advance(config.holdover_recover_s - 1, true);
    CHECK(account.state().spent_s == 31 * kDay);
    account.advance(1, false);
    CHECK(account.must_stop(kFm));
    CHECK(!account.renew_by_order(kDab));
    CHECK(!account.renew_by_order(kSfnFm));
    CHECK(account.renew_by_order(kFm));
    CHECK(account.remaining_s(kFm) == 30 * kDay);
    CHECK(!account.renew_by_order(kFm));  // nothing to renew
    account.advance(5 * kDay, false);
    account.advance(config.holdover_recover_s, true);
    CHECK(account.state().spent_s == 0);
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
    HoldoverAccount account(defaults(), exhausted_holdover());
    account.advance(kDay, false);
    CHECK(account.must_stop(kFm));
    return true;
}

struct Bench {
    Config config = defaults();
    TransmitterTwin twin{config};
    Supervisor supervisor{config, twin};
    HoldoverAccount holdover{config};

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
        for (int i = 0; i < 200 && supervisor.state() != State::Ready; ++i) {
            run(1);
        }
        return supervisor.state() == State::Ready;
    }
};

bool the_supervisor_follows_the_account() {
    Bench bench;
    CHECK(bench.supervisor.set_profile(kDab));
    CHECK(bench.start());
    CHECK(!bench.supervisor.request_on_air());
    bench.holdover.advance(1, true);
    CHECK(bench.supervisor.request_on_air());
    CHECK(!bench.supervisor.set_profile(kFm));  // not while on air
    bench.holdover.advance(kDay, false);
    bench.run(3);
    CHECK(bench.supervisor.state() == State::OnAir);
    bench.holdover.advance(6 * kDay, false);
    bench.run(1);
    CHECK(bench.supervisor.state() == State::Ready);
    CHECK(bench.supervisor.stopped_by_holdover());
    CHECK(bench.supervisor.fault() == Fault::None);
    CHECK(!bench.twin.rf_active());
    bench.holdover.advance(1, true);
    bench.run(10);
    CHECK(!bench.twin.rf_active());  // the reference coming back gives nothing back
    CHECK(bench.supervisor.request_on_air());
    CHECK(!bench.supervisor.stopped_by_holdover());
    return true;
}

bool fm_after_the_time_ran_out_needs_the_renewal_and_a_new_order() {
    Bench bench;
    bench.holdover.advance(1, true);
    bench.holdover.advance(30 * kDay, false);
    CHECK(bench.start());
    CHECK(!bench.supervisor.request_on_air());
    CHECK(bench.holdover.renew_by_order(kFm));
    bench.run(3);
    CHECK(!bench.twin.rf_active());
    CHECK(bench.supervisor.request_on_air());
    return true;
}

bool a_profile_that_needs_a_reference_is_refused_without_an_account() {
    const Config config = defaults();
    TransmitterTwin twin{config};
    Supervisor supervisor{config, twin};
    CHECK(supervisor.set_profile(kDab));
    CHECK(supervisor.request_start());
    for (int i = 0; i < 200 && supervisor.state() != State::Ready; ++i) {
        twin.advance();
        supervisor.step();
    }
    CHECK(supervisor.state() == State::Ready);
    CHECK(!supervisor.request_on_air());
    return true;
}

bool a_resume_goes_with_the_lock() {
    const Config config = defaults();
    HoldoverAccount account(config);
    const ResumeInputs good{true, true, true, true, true, LocalOnlyLock::Clear, true, true};
    CHECK(may_resume(ResumeInputs{}, kFm, account, {}, 0, config) == ResumeVerdict::Refused);
    CHECK(may_resume(good, kFm, account, {}, 10000, config) == ResumeVerdict::Allowed);
    ResumeInputs in = good;
    in.lock = LocalOnlyLock::Set;
    CHECK(may_resume(in, kFm, account, {}, 10000, config) == ResumeVerdict::Refused);
    in.lock = LocalOnlyLock::Unreadable;
    CHECK(may_resume(in, kFm, account, {}, 10000, config) == ResumeVerdict::Refused);
    for (bool ResumeInputs::* field : {&ResumeInputs::option_enabled, &ResumeInputs::boot_after_mains_cut,
                                       &ResumeInputs::was_on_air, &ResumeInputs::no_fault,
                                       &ResumeInputs::interlock_closed, &ResumeInputs::peer_silent}) {
        ResumeInputs one = good;
        one.*field = false;
        CHECK(may_resume(one, kFm, account, {}, 10000, config) == ResumeVerdict::Refused);
    }
    CHECK(may_resume(good, kFm, account, {9000, 9500}, 10000, config) == ResumeVerdict::Allowed);
    CHECK(may_resume(good, kFm, account, {9000, 9500, 9900}, 10000, config) == ResumeVerdict::Refused);
    CHECK(may_resume(good, kFm, account, {1000, 9500, 9900}, 10000, config) == ResumeVerdict::Allowed);
    CHECK(may_resume(good, kDab, account, {}, 10000, config) == ResumeVerdict::Wait);
    account.advance(1, true);
    CHECK(may_resume(good, kDab, account, {}, 10000, config) == ResumeVerdict::Allowed);
    account.advance(30 * kDay, false);
    CHECK(may_resume(good, kFm, account, {}, 10000, config) == ResumeVerdict::Refused);
    return true;
}

bool the_settings_are_bounded() {
    Config config = defaults();
    std::string error;
    CHECK(!parse_config("holdover_fm_days = 0", config, error));
    CHECK(!parse_config("freq_limit_dab_hz = 0", config, error));
    CHECK(!parse_config("resume_max_per_hour = -1", config, error));
    CHECK(parse_config("holdover_dab_days = 3", config, error));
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
        {"the_settings_are_bounded", the_settings_are_bounded},
    });
}
