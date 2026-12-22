// =============================================================================
// SYNWAVE - include/synwave/swctrl_client.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The host side of the control register bank SWCTRL ABI 0.1 (proposed), read only. ABI 0.1 has no transmit control: the
// bank must read disarmed and muted. Anything else, an unknown identity or version, or a failed read, is refused.
#pragma once

#include <cstdint>

#include "synwave/reference_registers.hpp"

namespace synwave::control {

inline constexpr std::uint32_t kRegIdMagic = 0x00;
inline constexpr std::uint32_t kRegAbiVersion = 0x04;
inline constexpr std::uint32_t kRegStatus = 0x10;
inline constexpr std::uint32_t kRegFaultSticky = 0x14;
inline constexpr std::uint32_t kRegRfState = 0x28;

inline constexpr std::uint32_t kSwctrlMagic = 0x53594E57u;  // "SYNW"
inline constexpr std::uint32_t kSwctrlAbi = 0x00000001u;    // major 0, minor 1

inline constexpr std::uint32_t kStatusFpgaReady = 1u << 0;
inline constexpr std::uint32_t kStatusClockLock = 1u << 2;
inline constexpr std::uint32_t kStatusDacReady = 1u << 3;
inline constexpr std::uint32_t kStatusFaultActive = 1u << 4;
inline constexpr std::uint32_t kStatusRfArmed = 1u << 5;
inline constexpr std::uint32_t kStatusMuteAsserted = 1u << 6;

// Safe: the identity and ABI are known and the bank reads disarmed and muted. Every other value forbids control.
enum class SwctrlCheck { Safe, Unreadable, UnknownDevice, UnsupportedAbi, NotSafe };

struct SwctrlSnapshot {
    SwctrlCheck check = SwctrlCheck::Unreadable;
    std::uint32_t status = 0;  // only meaningful when check is Safe or NotSafe
    bool fault_latched = false;
};

inline SwctrlSnapshot read_swctrl(StatusRegisters& registers) {
    SwctrlSnapshot out;
    std::uint32_t magic = 0;
    std::uint32_t abi = 0;
    if (!registers.read(kRegIdMagic, magic)) {
        return out;
    }
    if (magic != kSwctrlMagic) {
        out.check = SwctrlCheck::UnknownDevice;
        return out;
    }
    if (!registers.read(kRegAbiVersion, abi)) {
        return out;
    }
    if (abi != kSwctrlAbi) {
        out.check = SwctrlCheck::UnsupportedAbi;
        return out;
    }
    std::uint32_t status = 0;
    std::uint32_t sticky = 0;
    std::uint32_t rf_state = 0;
    if (!registers.read(kRegStatus, status) || !registers.read(kRegFaultSticky, sticky) ||
        !registers.read(kRegRfState, rf_state)) {
        return out;
    }
    out.status = status;
    out.fault_latched = (sticky & 1u) != 0;
    const bool safe = rf_state == 0 && (status & kStatusRfArmed) == 0 && (status & kStatusMuteAsserted) != 0;
    out.check = safe ? SwctrlCheck::Safe : SwctrlCheck::NotSafe;
    return out;
}

}  // namespace synwave::control
