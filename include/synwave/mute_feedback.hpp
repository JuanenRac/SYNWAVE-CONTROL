// =============================================================================
// SYNWAVE - include/synwave/mute_feedback.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Silence is confirmed by three readings that agree: the mute order as the FPGA holds it, the permission chain
// (RF_PERMIT_FB) and the RF detector after the switch (MUTE_FB). All three arrive in MUTE_FEEDBACK. It only reads.
#pragma once

#include <cstdint>

#include "synwave/reference_registers.hpp"

namespace synwave::control {

// The alarm a latched disagreement raises.
inline constexpr const char* kMuteMismatchAlarm = "RF_MUTE_FEEDBACK_MISMATCH";

// Confirmed: the three readings say silent. Disagrees: they are readable and at least one does not. Unreadable: there is
// no valid reading, which is never taken as silence.
enum class Silence { Confirmed, Disagrees, Unreadable };

inline Silence read_silence(StatusRegisters& registers, bool link_muted) {
    std::uint32_t value = 0;
    if (!registers.read(kRegMuteFeedback, value) || (value & kMuteReadingValid) == 0) {
        return Silence::Unreadable;
    }
    const bool agreed = link_muted && (value & kMuteRequested) != 0 && (value & kMutePermission) == 0 &&
                        (value & kMuteReadBack) != 0;
    return agreed ? Silence::Confirmed : Silence::Disagrees;
}

}  // namespace synwave::control
