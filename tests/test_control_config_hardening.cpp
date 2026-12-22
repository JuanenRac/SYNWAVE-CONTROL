// =============================================================================
// SYNWAVE - tests/test_control_config_hardening.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Regression tests for the configuration reader: numbers out of range, numbers that are not plain finite decimals,
// a seed that is not an unsigned 32-bit number and an order list with a trailing comma are refused, and the files
// that were valid before are still read.
#include "synwave/control_config.hpp"

#include <string>

#include "test_support.hpp"

using namespace synwave::control;

namespace {

bool accepted(const std::string& text) {
    Config config;
    std::string error;
    return parse_config(text, config, error);
}

// Refused, with a message, and the configuration it was given is left as it was.
bool refused_and_untouched(const std::string& text) {
    Config config;
    std::string error;
    const bool refused = !parse_config(text, config, error);
    return refused && !error.empty() && config == Config{};
}

}  // namespace

static bool an_integer_above_the_int_range_is_refused() {
    // 4294967296 would wrap to 0 and look like a valid value for this key if it were truncated.
    CHECK(refused_and_untouched("stage_latency_ticks = 4294967296\n"));
    CHECK(refused_and_untouched("stage_latency_ticks = 2147483648\n"));
    CHECK(refused_and_untouched("stage_timeout_ticks = 99999999999999999999\n"));
    CHECK(refused_and_untouched("max_start_retries = 18446744073709551616\n"));
    return true;
}

static bool an_integer_below_the_int_range_is_refused() {
    CHECK(refused_and_untouched("max_start_retries = -2147483649\n"));
    CHECK(refused_and_untouched("max_start_retries = -99999999999999999999\n"));
    return true;
}

static bool the_integer_limits_themselves_are_read() {
    Config config;
    std::string error;
    CHECK(parse_config("stage_latency_ticks = 2147483647\n", config, error));
    CHECK(config.stage_latency_ticks == 2147483647);
    CHECK(parse_config("stage_latency_ticks = +3\nsensor_stuck_ticks = 2\n", config, error));
    CHECK(config.stage_latency_ticks == 3);
    return true;
}

static bool a_double_that_is_not_a_number_is_refused() {
    CHECK(refused_and_untouched("heat_per_tick = nan\n"));
    CHECK(refused_and_untouched("heat_per_tick = NAN\n"));
    CHECK(refused_and_untouched("heat_per_tick = -nan\n"));
    CHECK(refused_and_untouched("noise_c = nan(1)\n"));
    return true;
}

static bool a_double_that_is_infinite_is_refused() {
    CHECK(refused_and_untouched("heat_per_tick = inf\n"));
    CHECK(refused_and_untouched("heat_per_tick = -inf\n"));
    CHECK(refused_and_untouched("cool_per_tick = Infinity\n"));
    // Too large for a double: strtod would return infinity.
    CHECK(refused_and_untouched("runaway_per_tick = 1e999\n"));
    CHECK(refused_and_untouched("runaway_per_tick = -1e999\n"));
    return true;
}

static bool a_hexadecimal_double_is_refused() {
    CHECK(refused_and_untouched("heat_per_tick = 0x10\n"));
    CHECK(refused_and_untouched("heat_per_tick = 0x1p3\n"));
    CHECK(refused_and_untouched("noise_c = -0X.8\n"));
    return true;
}

static bool plain_decimal_doubles_are_still_read() {
    Config config;
    std::string error;
    CHECK(parse_config("heat_per_tick = 1e2\ncool_per_tick = -0.5\nnoise_c = .25\n", config, error));
    CHECK(config.heat_per_tick == 100.0);
    CHECK(config.cool_per_tick == -0.5);
    CHECK(config.noise_c == 0.25);
    CHECK(parse_config("heat_per_tick = 2.\nrunaway_per_tick = +1.5E-1\n", config, error));
    CHECK(config.heat_per_tick == 2.0);
    CHECK(config.runaway_per_tick == 0.15);
    return true;
}

static bool a_negative_seed_is_refused() {
    CHECK(refused_and_untouched("seed = -1\n"));
    CHECK(refused_and_untouched("seed = -4294967295\n"));
    CHECK(refused_and_untouched("seed = -0\n"));
    return true;
}

static bool a_seed_above_32_bits_is_refused() {
    // 4294967296 would wrap to 0 if it were truncated.
    CHECK(refused_and_untouched("seed = 4294967296\n"));
    CHECK(refused_and_untouched("seed = 18446744073709551615\n"));
    CHECK(refused_and_untouched("seed = 18446744073709551616\n"));
    return true;
}

static bool the_seed_limits_themselves_are_read() {
    Config config;
    std::string error;
    CHECK(parse_config("seed = 4294967295\n", config, error));
    CHECK(config.seed == 4294967295u);
    CHECK(parse_config("seed = 0\n", config, error));
    CHECK(config.seed == 0u);
    CHECK(parse_config("seed = 1234567\n", config, error));
    CHECK(config.seed == 1234567u);
    return true;
}

static bool an_order_with_a_trailing_comma_is_refused() {
    CHECK(refused_and_untouched("startup_order = psu,exciter,pa,\n"));
    CHECK(refused_and_untouched("shutdown_order = pa, exciter, psu ,\n"));
    CHECK(refused_and_untouched("startup_order = psu,exciter,pa, \n"));
    CHECK(refused_and_untouched("startup_order = ,\n"));
    return true;
}

static bool the_reference_file_and_the_shipped_orders_are_still_accepted() {
    Config config;
    std::string error;
    CHECK(load_config_file(SYNWAVE_DEFAULTS_CFG, config, error));
    CHECK(config == Config{});
    CHECK(accepted("startup_order = psu, exciter, pa\nshutdown_order = pa , exciter , psu\n"));
    CHECK(accepted("startup_order = pa,psu,exciter\n"));
    return true;
}

int main() {
    return run_cases({
               {"an_integer_above_the_int_range_is_refused", an_integer_above_the_int_range_is_refused},
               {"an_integer_below_the_int_range_is_refused", an_integer_below_the_int_range_is_refused},
               {"the_integer_limits_themselves_are_read", the_integer_limits_themselves_are_read},
               {"a_double_that_is_not_a_number_is_refused", a_double_that_is_not_a_number_is_refused},
               {"a_double_that_is_infinite_is_refused", a_double_that_is_infinite_is_refused},
               {"a_hexadecimal_double_is_refused", a_hexadecimal_double_is_refused},
               {"plain_decimal_doubles_are_still_read", plain_decimal_doubles_are_still_read},
               {"a_negative_seed_is_refused", a_negative_seed_is_refused},
               {"a_seed_above_32_bits_is_refused", a_seed_above_32_bits_is_refused},
               {"the_seed_limits_themselves_are_read", the_seed_limits_themselves_are_read},
               {"an_order_with_a_trailing_comma_is_refused", an_order_with_a_trailing_comma_is_refused},
               {"the_reference_file_and_the_shipped_orders_are_still_accepted",
                the_reference_file_and_the_shipped_orders_are_still_accepted},
           }) == 0
               ? 0
               : 1;
}
