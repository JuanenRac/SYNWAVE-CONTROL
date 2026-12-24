// =============================================================================
// SYNWAVE - tests/test_fan_service.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Fan hours, the periodic test and the change notice, on invented example values, also across a restart.
#include <cstdlib>
#include <filesystem>
#include <string>

#include "synwave/supervisor_console.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

constexpr std::uint64_t kHour = 3'600'000;

struct Scratch {
    std::filesystem::path dir;
    explicit Scratch(const char* name) : dir(std::filesystem::temp_directory_path() / ("synwave-fans-" + std::string(name))) {
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
    }
    ~Scratch() { std::filesystem::remove_all(dir); }
    std::string path() const { return dir.string(); }
};

FanLimits fan_limits() {
    FanLimits out;
    if (!load_fan_limits(std::string(SYNWAVE_TEST_DIR) + "/fan_limits_example.cfg", out)) {
        std::exit(2);
    }
    return out;
}

TxLimits tx_limits() {
    TxLimits out;
    if (!load_tx_limits(std::string(SYNWAVE_TEST_DIR) + "/transmitter_limits_example.cfg", out)) {
        std::exit(2);
    }
    return out;
}

bool only_a_turning_fan_counts_and_the_notice_comes_at_the_limit() {
    FanService fans(3, fan_limits());
    fans.advance(999 * kHour, {2000u, 0u, std::nullopt}, true);
    CHECK(*fans.hours(0) == 999 && *fans.hours(1) == 0 && *fans.hours(2) == 0 && !fans.change_due(0));
    fans.advance(kHour, {2000u, 0u, std::nullopt}, true);
    CHECK(fans.change_due(0) && !fans.change_due(1));
    CHECK(!fans.reset(0, "  ") && fans.change_due(0));
    CHECK(fans.reset(0, "fan changed") && *fans.hours(0) == 0 && !fans.change_due());
    return true;
}

bool the_test_runs_on_its_period_and_a_slow_or_unread_fan_fails_it() {
    FanService fans(3, fan_limits());
    fans.advance(48 * kHour, {2000u, 2000u, 2000u}, false);
    CHECK(fans.full_speed());
    fans.advance(9999, {3000u, 3000u, 3000u}, false);
    CHECK(fans.full_speed());
    fans.advance(1, {3000u, 1000u, std::nullopt}, false);
    CHECK(!fans.full_speed() && fans.test() == FanTest::Failed);
    CHECK(!fans.change_due(0) && fans.change_due(1) && fans.change_due(2));
    CHECK(fans.order_test(false));
    fans.advance(10000, {3000u, 3000u, 3000u}, false);
    CHECK(fans.test() == FanTest::Passed && !fans.change_due());
    CHECK(!fans.order_test(true) && fans.test() == FanTest::Skipped && !fans.full_speed());
    return true;
}

bool without_a_file_hours_are_counted_and_nothing_else_happens() {
    FanService fans(2);
    fans.advance(100000 * kHour, {2000u, 2000u}, false);
    CHECK(*fans.hours(0) == 100000 && !fans.change_due() && !fans.full_speed() && !fans.order_test(false));
    FanLimits refused;
    CHECK(!parse_fan_limits("fan_change_hours = 1\n", refused) && !refused.loaded);
    return true;
}

bool a_record_that_cannot_be_read_is_unknown_never_zero() {
    FanService fans(2, fan_limits());
    CHECK(!fans.restore("fans 1 2 0\n5"));
    CHECK(!fans.hours(0) && !fans.hours(1));
    fans.advance(2000 * kHour, {2000u, 2000u}, true);
    CHECK(!fans.hours(0) && !fans.change_due());
    CHECK(fans.reset(0, "fan changed") && *fans.hours(0) == 0 && !fans.hours(1));
    FanService again(2, fan_limits());
    CHECK(again.restore(fans.record()) && *again.hours(0) == 0 && !again.hours(1));
    return true;
}

bool the_supervisor_keeps_the_hours_across_a_restart() {
    Scratch scratch("restart");
    {
        SimulatedSupervisor supervisor(tx_limits(), {}, scratch.path(), {fan_limits(), {}});
        supervisor.require_ceiling(false);
        supervisor.step(0);
        supervisor.step(1000 * kHour);
        const std::string line = supervisor.state_line();
        CHECK(line.find("\"fan_hours\":[1000,1000,1000,1000]") != std::string::npos);
        CHECK(line.find("FAN_CHANGE_DUE") != std::string::npos);
        CHECK(supervisor.command("arm").find("ARMED_MUTED") != std::string::npos);  // a notice only
    }
    {
        SimulatedSupervisor supervisor(tx_limits(), {}, scratch.path(), {fan_limits(), {}});
        supervisor.require_ceiling(false);
        supervisor.step(0);
        CHECK(supervisor.state_line().find("\"fan_hours\":[1000,1000,1000,1000]") != std::string::npos);
        CHECK(supervisor.command("fan-reset 1 changed").find("refused") == std::string::npos);
    }
    SimulatedSupervisor supervisor(tx_limits(), {}, scratch.path(), {fan_limits(), {}});
    supervisor.require_ceiling(false);
    CHECK(supervisor.state_line().find("\"fan_hours\":[0,1000,1000,1000]") != std::string::npos);
    // Both copies damaged: unknown.
    std::filesystem::resize_file(scratch.dir / "fans.a", 3);
    std::filesystem::resize_file(scratch.dir / "fans.b", 3);
    SimulatedSupervisor damaged(tx_limits(), {}, scratch.path(), {fan_limits(), {}});
    damaged.require_ceiling(false);
    CHECK(damaged.state_line().find("\"fan_hours\":[null,null,null,null]") != std::string::npos);
    return true;
}

}  // namespace

int main() {
    return run_cases({{"only a turning fan counts; the notice at the limit", only_a_turning_fan_counts_and_the_notice_comes_at_the_limit},
                      {"the periodic test fails a slow or unread fan", the_test_runs_on_its_period_and_a_slow_or_unread_fan_fails_it},
                      {"without a file hours are counted only", without_a_file_hours_are_counted_and_nothing_else_happens},
                      {"an unreadable record is unknown, never zero", a_record_that_cannot_be_read_is_unknown_never_zero},
                      {"the supervisor keeps the hours across a restart", the_supervisor_keeps_the_hours_across_a_restart}});
}
