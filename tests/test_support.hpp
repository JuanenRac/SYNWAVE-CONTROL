// =============================================================================
// SYNWAVE - tests/test_support.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#pragma once

#include <cstdio>
#include <string>
#include <vector>

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);      \
            return false;                                                         \
        }                                                                         \
    } while (false)

struct TestCase {
    const char* name;
    bool (*run)();
};

// Runs every case, prints one line each and returns the number of failures.
inline int run_cases(const std::vector<TestCase>& cases) {
    int failures = 0;
    for (const TestCase& test : cases) {
        const bool ok = test.run();
        std::printf("%s %s\n", ok ? "PASS" : "FAIL", test.name);
        failures += ok ? 0 : 1;
    }
    return failures;
}
