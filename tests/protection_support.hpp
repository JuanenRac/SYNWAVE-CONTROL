// =============================================================================
// SYNWAVE - tests/protection_support.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#pragma once

#include <cstdio>
#include <cstdlib>
#include <string>

#include "synwave/pa_plant_twin.hpp"
#include "synwave/supervisor.hpp"

inline synwave::control::ProtectionLimits example_limits() {
    synwave::control::ProtectionLimits limits;
    if (!synwave::control::load_protection_limits(std::string(SYNWAVE_TEST_DIR) + "/protection_limits_example.cfg",
                                                  limits)) {
        std::printf("cannot load the example protection limits\n");
        std::exit(2);
    }
    return limits;
}

// A healthy simulated amplifier attached to a supervisor, with the example limits.
struct ExampleProtection {
    synwave::control::PaPlantTwin plant;

    ExampleProtection(const synwave::control::TransmitterTwin& twin, synwave::control::Supervisor& supervisor)
        : plant(twin) {
        supervisor.attach_protection(plant, example_limits());
    }
};
