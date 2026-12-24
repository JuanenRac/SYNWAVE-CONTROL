// =============================================================================
// SYNWAVE - include/synwave/fan_service.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Running hours of each fan, the periodic test at full speed and the notice that a fan is due for replacement. A fan
// counts only while turns are read from it. A counter that cannot be read is unknown, never zero, until a service order
// resets it. The notice is an alarm only: nothing here touches the RF. The limits are read from a private file; without
// it hours are still counted, no test runs and no notice is given. Simulation.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "synwave/private_file.hpp"

namespace synwave::control {

inline constexpr std::size_t kFanMax = 8;

struct FanLimits {
    bool loaded = false;
    std::uint32_t change_hours = 0;
    std::uint32_t test_period_days = 0;  // days of running, not of the calendar
    std::uint32_t test_seconds = 0;
    std::uint32_t test_min_rpm = 0;  // what a fan has to reach at full speed
    std::uint32_t save_seconds = 0;
};

// All names are required and none may be zero.
inline bool parse_fan_limits(const std::string& text, FanLimits& limits) {
    std::vector<std::uint32_t> v;
    if (!detail::parse_named_numbers(
            text, {"fan_change_hours", "fan_test_period_days", "fan_test_seconds", "fan_test_min_rpm", "fan_save_seconds"}, v) ||
        v[0] == 0 || v[1] == 0 || v[2] == 0 || v[3] == 0 || v[4] == 0) {
        return false;
    }
    limits = {true, v[0], v[1], v[2], v[3], v[4]};
    return true;
}

inline bool load_fan_limits(const std::string& path, FanLimits& limits) {
    std::string text;
    return detail::read_text_file(path, text) && parse_fan_limits(text, limits);
}

// The turns read from each fan; empty: no reading.
using FanReadings = std::vector<std::optional<std::uint32_t>>;

enum class FanTest { NeverRun, Running, Passed, Failed, Skipped };

inline const char* fan_test_name(FanTest test) {
    switch (test) {
        case FanTest::NeverRun: return "never_run";
        case FanTest::Running: return "running";
        case FanTest::Passed: return "passed";
        case FanTest::Failed: return "failed";
        case FanTest::Skipped: return "skipped";
    }
    return "?";
}

class FanService {
public:
    // Saving period used while no limits file is loaded.
    static constexpr std::uint64_t kDefaultSaveMs = 60'000;

    explicit FanService(std::size_t fans, const FanLimits& limits = {})
        : limits_(limits), fans_(fans < kFanMax ? fans : kFanMax) {}

    std::size_t count() const { return fans_.size(); }

    // Whole hours of one fan; empty when the counter cannot be read.
    std::optional<std::uint64_t> hours(std::size_t fan) const {
        if (fan >= fans_.size() || !fans_[fan].known) {
            return std::nullopt;
        }
        return fans_[fan].ran_ms / 3'600'000;
    }

    // By its hours, or because it failed the last test.
    bool change_due(std::size_t fan) const {
        if (fan >= fans_.size() || !limits_.loaded) {
            return false;
        }
        const auto ran = hours(fan);
        return fans_[fan].failed || (ran && *ran >= limits_.change_hours);
    }

    bool change_due() const {
        for (std::size_t i = 0; i < fans_.size(); ++i) {
            if (change_due(i)) {
                return true;
            }
        }
        return false;
    }

    // True while the test asks every fan for full speed.
    bool full_speed() const { return test_ == FanTest::Running; }
    FanTest test() const { return test_; }

    // `elapsed_ms` have passed with these readings. An alarm makes a test that falls due be skipped, not one under way.
    void advance(std::uint64_t elapsed_ms, const FanReadings& rpm, bool alarm_active) {
        for (std::size_t i = 0; i < fans_.size(); ++i) {
            if (i < rpm.size() && rpm[i] && *rpm[i] > 0) {
                fans_[i].ran_ms += elapsed_ms;
            }
        }
        since_save_ms_ += elapsed_ms;
        if (!limits_.loaded) {
            return;
        }
        if (test_ == FanTest::Running) {
            tested_ms_ += elapsed_ms;
            if (tested_ms_ >= std::uint64_t{limits_.test_seconds} * 1000) {
                finish_test(rpm);
            }
            return;
        }
        since_test_ms_ += elapsed_ms;
        if (since_test_ms_ >= std::uint64_t{limits_.test_period_days} * 86'400'000) {
            order_test(alarm_active);
        }
    }

    // The periodic test, also on a person's order. False: not started (no limits, one already running, or an alarm, in
    // which case it is recorded as skipped and waits for the next period).
    bool order_test(bool alarm_active) {
        if (!limits_.loaded || test_ == FanTest::Running) {
            return false;
        }
        since_test_ms_ = 0;
        changed_ = true;
        if (alarm_active) {
            test_ = FanTest::Skipped;
            return false;
        }
        test_ = FanTest::Running;
        tested_ms_ = 0;
        return true;
    }

    // After a fan is changed. It has to say why; only this turns an unknown counter into a number again.
    bool reset(std::size_t fan, const std::string& reason) {
        if (fan >= fans_.size() || reason.find_first_not_of(" \t") == std::string::npos) {
            return false;
        }
        fans_[fan] = {};
        changed_ = true;
        return true;
    }

    std::string record() const {
        std::string text = "fans 1 " + std::to_string(fans_.size()) + " " + std::to_string(since_test_ms_) + "\n";
        for (const Fan& fan : fans_) {
            text += (fan.known ? std::to_string(fan.ran_ms) : std::string("?")) + (fan.failed ? " 1\n" : " 0\n");
        }
        return text;
    }

    // From what record() gave. False, and every counter unknown, when the text is not a whole record. A fan the record
    // does not have is unknown too.
    bool restore(const std::string& text) {
        std::istringstream in(text);
        std::string tag;
        int version = 0;
        std::size_t held = 0;
        std::uint64_t since = 0;
        std::vector<Fan> read;
        bool ok = static_cast<bool>(in >> tag >> version >> held >> since) && tag == "fans" && version == 1 && held <= kFanMax;
        for (std::size_t i = 0; ok && i < held; ++i) {
            std::string ran;
            int failed = -1;
            ok = static_cast<bool>(in >> ran >> failed) && (failed == 0 || failed == 1) &&
                 (ran == "?" || (!ran.empty() && ran.size() <= 18 && ran.find_first_not_of("0123456789") == std::string::npos));
            if (ok) {
                read.push_back({ran == "?" ? 0 : std::stoull(ran), ran != "?", failed == 1});
            }
        }
        std::string rest;
        if (!ok || (in >> rest)) {
            forget();
            return false;
        }
        since_test_ms_ = since;
        for (std::size_t i = 0; i < fans_.size(); ++i) {
            fans_[i] = i < read.size() ? read[i] : Fan{0, false, false};
        }
        return true;
    }

    // What was kept cannot be read: every counter is unknown.
    void forget() {
        for (Fan& fan : fans_) {
            fan = {0, false, false};
        }
    }

    // True when the record is worth writing: something changed, or the saving period passed.
    bool save_due() const {
        return changed_ || since_save_ms_ >= (limits_.loaded ? std::uint64_t{limits_.save_seconds} * 1000 : kDefaultSaveMs);
    }

    void saved() {
        changed_ = false;
        since_save_ms_ = 0;
    }

private:
    struct Fan {
        std::uint64_t ran_ms = 0;
        bool known = true;
        bool failed = false;
    };

    // A fan with no reading has not passed.
    void finish_test(const FanReadings& rpm) {
        test_ = FanTest::Passed;
        for (std::size_t i = 0; i < fans_.size(); ++i) {
            fans_[i].failed = !(i < rpm.size() && rpm[i] && *rpm[i] >= limits_.test_min_rpm);
            if (fans_[i].failed) {
                test_ = FanTest::Failed;
            }
        }
        changed_ = true;
    }

    FanLimits limits_;
    std::vector<Fan> fans_;
    FanTest test_ = FanTest::NeverRun;
    std::uint64_t tested_ms_ = 0;
    std::uint64_t since_test_ms_ = 0;
    std::uint64_t since_save_ms_ = 0;
    bool changed_ = false;
};

}  // namespace synwave::control
