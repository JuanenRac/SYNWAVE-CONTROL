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

// The transmitter state and the power stages read together, so that a scenario can ask for one thing.
enum class Seen { Off, Starting, Ready, Armed, OnAir, ShuttingDown, Faulted };

inline Seen seen(const synwave::control::Supervisor& supervisor) {
    using synwave::control::PaStages;
    using synwave::control::TxState;
    if (supervisor.pa_stages() == PaStages::ShuttingDown) {
        return Seen::ShuttingDown;
    }
    switch (supervisor.state()) {
        case TxState::FaultLatched: return Seen::Faulted;
        case TxState::ArmedMuted: return Seen::Armed;
        case TxState::TxActive: return Seen::OnAir;
        default: break;
    }
    switch (supervisor.pa_stages()) {
        case PaStages::Starting: return Seen::Starting;
        case PaStages::Up: return Seen::Ready;
        default: return Seen::Off;
    }
}

// The two orders it takes to be on air, one after the other.
inline bool arm_and_activate(synwave::control::Supervisor& supervisor) {
    return supervisor.activate(supervisor.request_arm());
}
