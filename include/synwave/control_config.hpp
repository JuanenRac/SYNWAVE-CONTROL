// =============================================================================
// SYNWAVE - include/synwave/control_config.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#pragma once

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace synwave::control {

// The power stages of the transmitter, lowest first. A stage may only be on while every lower one is on.
enum class Stage { Psu = 0, Exciter = 1, Pa = 2 };
inline constexpr std::size_t kStageCount = 3;

inline const char* stage_name(Stage stage) {
    switch (stage) {
        case Stage::Psu: return "psu";
        case Stage::Exciter: return "exciter";
        case Stage::Pa: return "pa";
    }
    return "?";
}

inline bool parse_stage(std::string_view text, Stage& out) {
    for (const Stage candidate : {Stage::Psu, Stage::Exciter, Stage::Pa}) {
        if (text == stage_name(candidate)) {
            out = candidate;
            return true;
        }
    }
    return false;
}

// Every tuned value lives here and in a key = value file, never in the logic.
struct Config {
    std::uint32_t seed = 1234567;
    // Twin: how long a stage takes to switch, the temperature model and the sensor noise.
    int stage_latency_ticks = 2;
    double ambient_c = 30.0;
    double heat_per_tick = 0.8;
    double cool_per_tick = 0.5;
    double runaway_per_tick = 1.5;
    double noise_c = 0.05;
    // Supervisor: waits, retries and the limits that mute or stop the transmitter.
    int stage_timeout_ticks = 6;
    int max_start_retries = 2;
    int retry_backoff_ticks = 3;
    int heartbeat_timeout_ticks = 3;
    // How long a mute order may stay unconfirmed by the mute feedback before the mismatch is latched.
    int mute_confirm_ticks = 3;
    // Holdover without the external reference (holdover.hpp) and the resume limit (resume_gate.hpp).
    int holdover_fm_days = 30;
    int holdover_dab_days = 7;
    int holdover_recover_s = 600;
    double freq_limit_fm_hz = 300.0;
    double freq_limit_dab_hz = 10.0;
    int resume_max_per_hour = 3;
    int sensor_stale_ticks = 3;
    int sensor_stuck_ticks = 8;
    double temp_inhibit_c = 70.0;
    double temp_release_c = 65.0;
    double temp_trip_c = 85.0;
    double sensor_min_c = -20.0;
    double sensor_max_c = 150.0;
    std::vector<Stage> startup_order{Stage::Psu, Stage::Exciter, Stage::Pa};
    std::vector<Stage> shutdown_order{Stage::Pa, Stage::Exciter, Stage::Psu};

    // Local socket that takes the mute order (supervisor_socket_linux.hpp). Empty: no socket is created. The mode says
    // who may connect (0600 owner only, 0660 owner and group); the timeout bounds the wait for one request line.
    std::string supervisor_socket;
    int supervisor_socket_mode = 0600;
    int supervisor_socket_timeout_ms = 100;

    bool operator==(const Config&) const = default;
};

namespace detail {

inline std::string trim(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };
    while (begin < end && blank(text[begin])) {
        ++begin;
    }
    while (end > begin && blank(text[end - 1])) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

inline bool to_int(const std::string& text, int& out) {
    if (text.empty()) {
        return false;
    }
    char* end = nullptr;
    errno = 0;
    const long value = std::strtol(text.c_str(), &end, 10);
    // A value that does not fit a long, or does not fit an int, is refused instead of being truncated.
    if (*end != '\0' || errno == ERANGE || value < std::numeric_limits<int>::min() ||
        value > std::numeric_limits<int>::max()) {
        return false;
    }
    out = static_cast<int>(value);
    return true;
}

// Plain decimal notation only (optional sign, digits, a point, an exponent): no hexadecimal, no "nan", no "inf".
// A result that is not finite (an exponent too large for a double) is refused too.
inline bool to_double(const std::string& text, double& out) {
    if (text.empty()) {
        return false;
    }
    for (const char c : text) {
        const bool plain = (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.' || c == 'e' || c == 'E';
        if (!plain) {
            return false;
        }
    }
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (*end != '\0' || !std::isfinite(value)) {
        return false;
    }
    out = value;
    return true;
}

// The seed is an unsigned 32-bit number: a sign other than + and any value above 2^32 - 1 are refused.
inline bool to_seed(const std::string& text, std::uint32_t& out) {
    if (text.empty() || text.front() == '-') {
        return false;
    }
    char* end = nullptr;
    errno = 0;
    const unsigned long long value = std::strtoull(text.c_str(), &end, 10);
    if (*end != '\0' || errno == ERANGE || value > std::numeric_limits<std::uint32_t>::max()) {
        return false;
    }
    out = static_cast<std::uint32_t>(value);
    return true;
}

inline bool to_order(const std::string& text, std::vector<Stage>& out) {
    std::vector<Stage> order;
    // getline drops an empty item after the last comma, so a trailing comma is refused here.
    const std::string trimmed = trim(text);
    if (trimmed.empty() || trimmed.back() == ',') {
        return false;
    }
    std::istringstream stream(text);
    std::string item;
    while (std::getline(stream, item, ',')) {
        Stage stage{};
        if (!parse_stage(trim(item), stage)) {
            return false;
        }
        order.push_back(stage);
    }
    if (order.size() != kStageCount) {
        return false;
    }
    for (const Stage wanted : {Stage::Psu, Stage::Exciter, Stage::Pa}) {
        int found = 0;
        for (const Stage stage : order) {
            found += stage == wanted ? 1 : 0;
        }
        if (found != 1) {
            return false;
        }
    }
    out = order;
    return true;
}

struct IntKey {
    const char* name;
    int Config::*member;
    int minimum;
};
struct DoubleKey {
    const char* name;
    double Config::*member;
};

inline const IntKey kIntKeys[] = {
    {"stage_latency_ticks", &Config::stage_latency_ticks, 0},
    {"stage_timeout_ticks", &Config::stage_timeout_ticks, 1},
    {"max_start_retries", &Config::max_start_retries, 0},
    {"retry_backoff_ticks", &Config::retry_backoff_ticks, 1},
    {"heartbeat_timeout_ticks", &Config::heartbeat_timeout_ticks, 1},
    {"mute_confirm_ticks", &Config::mute_confirm_ticks, 1},
    {"holdover_fm_days", &Config::holdover_fm_days, 1},
    {"holdover_dab_days", &Config::holdover_dab_days, 1},
    {"holdover_recover_s", &Config::holdover_recover_s, 1},
    {"resume_max_per_hour", &Config::resume_max_per_hour, 0},
    {"sensor_stale_ticks", &Config::sensor_stale_ticks, 1},
    {"sensor_stuck_ticks", &Config::sensor_stuck_ticks, 2},
};

inline const DoubleKey kDoubleKeys[] = {
    {"ambient_c", &Config::ambient_c},
    {"heat_per_tick", &Config::heat_per_tick},
    {"cool_per_tick", &Config::cool_per_tick},
    {"runaway_per_tick", &Config::runaway_per_tick},
    {"noise_c", &Config::noise_c},
    {"temp_inhibit_c", &Config::temp_inhibit_c},
    {"temp_release_c", &Config::temp_release_c},
    {"temp_trip_c", &Config::temp_trip_c},
    {"sensor_min_c", &Config::sensor_min_c},
    {"sensor_max_c", &Config::sensor_max_c},
    {"freq_limit_fm_hz", &Config::freq_limit_fm_hz},
    {"freq_limit_dab_hz", &Config::freq_limit_dab_hz},
};

}  // namespace detail

// Applies a key = value text on top of `config`. Lines may carry a # comment. An unknown key, a malformed value or an
// inconsistent result is refused with a message in `error`; `config` is left untouched then.
inline bool parse_config(std::string_view text, Config& config, std::string& error) {
    Config candidate = config;
    std::istringstream stream{std::string(text)};
    std::string line;
    int number = 0;
    while (std::getline(stream, line)) {
        ++number;
        const std::size_t hash = line.find('#');
        const std::string content = detail::trim(hash == std::string::npos ? line : line.substr(0, hash));
        if (content.empty()) {
            continue;
        }
        const std::size_t equals = content.find('=');
        const std::string where = "line " + std::to_string(number) + ": ";
        if (equals == std::string::npos) {
            error = where + "expected key = value";
            return false;
        }
        const std::string key = detail::trim(content.substr(0, equals));
        const std::string value = detail::trim(content.substr(equals + 1));
        bool known = false;
        bool ok = true;
        if (key == "seed") {
            known = true;
            ok = detail::to_seed(value, candidate.seed);
        } else if (key == "startup_order") {
            known = true;
            ok = detail::to_order(value, candidate.startup_order);
        } else if (key == "shutdown_order") {
            known = true;
            ok = detail::to_order(value, candidate.shutdown_order);
        } else if (key == "supervisor_socket") {
            known = true;
            // An absolute path that fits a Unix socket address.
            ok = value.size() > 1 && value.size() <= 100 && value.front() == '/';
            candidate.supervisor_socket = value;
        } else if (key == "supervisor_socket_mode") {
            known = true;
            ok = value == "0600" || value == "0660";
            candidate.supervisor_socket_mode = value == "0660" ? 0660 : 0600;
        } else if (key == "supervisor_socket_timeout_ms") {
            known = true;
            // Below the 500 ms a client waits by default; supervision does not run while a request is read.
            int parsed = 0;
            ok = detail::to_int(value, parsed) && parsed >= 10 && parsed <= 450;
            candidate.supervisor_socket_timeout_ms = parsed;
        }
        for (const detail::IntKey& entry : detail::kIntKeys) {
            if (key == entry.name) {
                known = true;
                int parsed = 0;
                ok = detail::to_int(value, parsed) && parsed >= entry.minimum;
                candidate.*(entry.member) = parsed;
            }
        }
        for (const detail::DoubleKey& entry : detail::kDoubleKeys) {
            if (key == entry.name) {
                known = true;
                double parsed = 0.0;
                ok = detail::to_double(value, parsed);
                candidate.*(entry.member) = parsed;
            }
        }
        if (!known) {
            error = where + "unknown key " + key;
            return false;
        }
        if (!ok) {
            error = where + "bad value for " + key;
            return false;
        }
    }
    if (!(candidate.temp_release_c < candidate.temp_inhibit_c && candidate.temp_inhibit_c < candidate.temp_trip_c)) {
        error = "temperatures must satisfy release < inhibit < trip";
        return false;
    }
    if (!(candidate.sensor_min_c < candidate.ambient_c && candidate.temp_trip_c < candidate.sensor_max_c)) {
        error = "the sensor range must contain the ambient and the trip temperature";
        return false;
    }
    if (!(candidate.freq_limit_fm_hz > 0.0 && candidate.freq_limit_dab_hz > 0.0)) {
        error = "the frequency limits must be above zero";
        return false;
    }
    config = candidate;
    return true;
}

inline bool load_config_file(const std::string& path, Config& config, std::string& error) {
    std::ifstream file(path);
    if (!file) {
        error = "cannot open " + path;
        return false;
    }
    std::ostringstream content;
    content << file.rdbuf();
    return parse_config(content.str(), config, error);
}

}  // namespace synwave::control
