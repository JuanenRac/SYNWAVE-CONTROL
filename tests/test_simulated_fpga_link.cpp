// =============================================================================
// SYNWAVE - tests/test_simulated_fpga_link.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#include "synwave/simulated_fpga_link.hpp"

#include <cstdio>

#define CHECK(condition) do { if (!(condition)) { std::printf("FAIL line %d\n", __LINE__); return 1; } } while (false)

int main() {
    synwave::control::SimulatedFpgaLink link;
    CHECK(link.muted());
    CHECK(!link.request_unmute());
    link.heartbeat();
    link.set_interlock(true);
    CHECK(link.request_unmute());
    link.heartbeat_lost();
    CHECK(link.muted());
    link.heartbeat();
    CHECK(link.request_unmute());
    link.set_interlock(false);
    CHECK(link.muted());
    link.reset();
    CHECK(!link.request_unmute());
    return 0;
}
