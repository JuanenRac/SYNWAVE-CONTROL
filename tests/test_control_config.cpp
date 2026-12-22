// =============================================================================
// SYNWAVE - tests/test_control_config.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#include "synwave/control_config.hpp"

#include <string>

#include "test_support.hpp"

using namespace synwave::control;

static bool defaults_file_matches_the_built_in_defaults() {
    Config loaded;
    loaded.seed = 1;
    loaded.stage_latency_ticks = 99;
    std::string error;
    CHECK(load_config_file(SYNWAVE_DEFAULTS_CFG, loaded, error));
    CHECK(loaded == Config{});
    return true;
}

static bool values_comments_and_blank_lines_are_read() {
    Config config;
    std::string error;
    const std::string text =
        "# a comment\n"
        "\n"
        "  heat_per_tick = 1.25   # hotter\n"
        "seed=42\n"
        "startup_order = psu,exciter,pa\n"
        "shutdown_order = pa , exciter , psu\n";
    CHECK(parse_config(text, config, error));
    CHECK(config.heat_per_tick == 1.25);
    CHECK(config.seed == 42u);
    CHECK(config.shutdown_order.size() == 3);
    CHECK(config.shutdown_order[0] == Stage::Pa);
    return true;
}

static bool a_wrong_text_is_refused_and_changes_nothing() {
    const char* bad[] = {
        "bogus = 1\n",
        "stage_latency_ticks = many\n",
        "stage_latency_ticks = -1\n",
        "heat_per_tick\n",
        "startup_order = psu,psu,pa\n",
        "startup_order = psu,exciter\n",
        "shutdown_order = pa,exciter,transmitter\n",
        "temp_release_c = 80\n",
        "temp_trip_c = 60\n",
        "sensor_max_c = 50\n",
        "heartbeat_timeout_ticks = 0\n",
    };
    for (const char* text : bad) {
        Config config;
        std::string error;
        CHECK(!parse_config(std::string("stage_latency_ticks = 9\n") + text, config, error));
        CHECK(!error.empty());
        CHECK(config == Config{});
    }
    return true;
}

static bool a_missing_file_is_reported() {
    Config config;
    std::string error;
    CHECK(!load_config_file("no/such/file.cfg", config, error));
    CHECK(error.find("cannot open") != std::string::npos);
    return true;
}

static bool the_error_names_the_line() {
    Config config;
    std::string error;
    CHECK(!parse_config("seed = 1\nnope = 2\n", config, error));
    CHECK(error.find("line 2") != std::string::npos);
    return true;
}

int main() {
    return run_cases({
               {"defaults_file_matches_the_built_in_defaults", defaults_file_matches_the_built_in_defaults},
               {"values_comments_and_blank_lines_are_read", values_comments_and_blank_lines_are_read},
               {"a_wrong_text_is_refused_and_changes_nothing", a_wrong_text_is_refused_and_changes_nothing},
               {"a_missing_file_is_reported", a_missing_file_is_reported},
               {"the_error_names_the_line", the_error_names_the_line},
           }) == 0
               ? 0
               : 1;
}
