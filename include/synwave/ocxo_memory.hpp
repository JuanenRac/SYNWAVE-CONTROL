// =============================================================================
// SYNWAVE - include/synwave/ocxo_memory.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The last adjustment of the oven oscillator, its drift and its temperature, written every ten minutes while the
// discipline is good, in two checked copies. What cannot be read starts from the middle of the travel. A sensor beside
// the oscillator that is too hot, or moves too fast, makes the learned drift unreliable: a warning, nothing else.
#pragma once

#include <cstdint>
#include <cstdio>
#include <deque>
#include <optional>
#include <string>
#include <utility>

#include "synwave/state_store.hpp"

namespace synwave::control {

inline constexpr std::uint64_t kOcxoSaveEveryMs = 600'000;
inline constexpr int kOcxoHotTenths = 680;   // proposed
inline constexpr int kOcxoSwingTenths = 50;  // within the window below, proposed
inline constexpr std::uint64_t kOcxoSwingWindowMs = 600'000;

struct OcxoAdjustment {
    int code = 0;
    double drift_ppb_per_day = 0.0;
    int temperature_tenths = 0;
    std::int64_t date_s = 0;
    bool stored = false;  // false: nothing was read, `code` is the middle of the travel
};

class OcxoMemory {
public:
    // `directory` empty: nothing is kept.
    OcxoMemory(const std::string& directory, int code_min, int code_max) {
        last_.code = code_min + (code_max - code_min) / 2;
        if (directory.empty()) {
            return;
        }
        store_.emplace(directory, "ocxo");
        StoredState found;
        if (store_->load(found) != LoadStatus::Loaded) {
            return;
        }
        OcxoAdjustment read;
        long long date = 0;
        if (std::sscanf(found.document.c_str(), "ocxo 1 %d %lf %d %lld", &read.code, &read.drift_ppb_per_day,
                        &read.temperature_tenths, &date) == 4 &&
            read.code >= code_min && read.code <= code_max) {
            read.date_s = date;
            read.stored = true;
            last_ = read;
        }
    }

    const OcxoAdjustment& last() const { return last_; }
    bool drift_unreliable() const { return unreliable_; }
    bool write_failed() const { return write_failed_; }

    // One pass. `locked` says the discipline is following a good reference; only then is anything written, the first
    // time ten minutes after the lock.
    void step(std::uint64_t now_ms, bool locked, int code, double drift_ppb_per_day,
              std::optional<int> temperature_tenths, std::int64_t date_s) {
        watch(now_ms, temperature_tenths);
        if (!locked || !temperature_tenths) {
            since_.reset();
            return;
        }
        if (!since_) {
            since_ = now_ms;
        }
        if (now_ms - *since_ < kOcxoSaveEveryMs) {
            return;
        }
        since_ = now_ms;
        last_ = {code, drift_ppb_per_day, *temperature_tenths, date_s, true};
        if (!store_) {
            return;
        }
        char text[128];
        std::snprintf(text, sizeof text, "ocxo 1 %d %.9f %d %lld\n", code, drift_ppb_per_day, *temperature_tenths,
                      static_cast<long long>(date_s));
        StoredState state;
        state.document = text;
        write_failed_ = !store_->save(state);
    }

private:
    void watch(std::uint64_t now_ms, std::optional<int> temperature) {
        if (!temperature) {
            unreliable_ = true;
            return;
        }
        seen_.push_back({now_ms, *temperature});
        while (!seen_.empty() && now_ms - seen_.front().first > kOcxoSwingWindowMs) {
            seen_.pop_front();
        }
        int low = *temperature;
        int high = *temperature;
        for (const auto& one : seen_) {
            low = one.second < low ? one.second : low;
            high = one.second > high ? one.second : high;
        }
        unreliable_ = *temperature > kOcxoHotTenths || high - low > kOcxoSwingTenths;
    }

    std::optional<StateStore> store_;
    OcxoAdjustment last_;
    std::deque<std::pair<std::uint64_t, int>> seen_;
    std::optional<std::uint64_t> since_;
    bool unreliable_ = false;
    bool write_failed_ = false;
};

}  // namespace synwave::control
