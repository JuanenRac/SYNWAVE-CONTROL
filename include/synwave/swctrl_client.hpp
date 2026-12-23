// =============================================================================
// SYNWAVE - include/synwave/swctrl_client.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The host side of a control register bank, read only. There is no transmit control here: the bank must read disarmed and
// muted. Where each register and bit is comes from a private map file kept outside the repository; without one, or with
// an unknown identity or version, or a failed read, it is refused.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "synwave/private_file.hpp"
#include "synwave/reference_registers.hpp"

namespace synwave::control {

struct SwctrlMap {
    bool loaded = false;
    std::uint32_t id_offset = 0;
    std::uint32_t abi_offset = 0;
    std::uint32_t status_offset = 0;
    std::uint32_t fault_offset = 0;
    std::uint32_t rf_state_offset = 0;
    std::uint32_t magic = 0;
    std::uint32_t abi = 0;
    std::uint32_t armed_mask = 0;
    std::uint32_t muted_mask = 0;
    std::uint32_t fault_mask = 0;
};

// All names are required, and a mask of zero is refused.
inline bool parse_swctrl_map(const std::string& text, SwctrlMap& map) {
    std::vector<std::uint32_t> v;
    if (!detail::parse_named_numbers(text,
                                     {"id_offset", "abi_offset", "status_offset", "fault_offset", "rf_state_offset",
                                      "magic", "abi", "armed_mask", "muted_mask", "fault_mask"},
                                     v) ||
        v[7] == 0 || v[8] == 0 || v[9] == 0) {
        return false;
    }
    map = {true, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9]};
    return true;
}

inline bool load_swctrl_map(const std::string& path, SwctrlMap& map) {
    std::string text;
    return detail::read_text_file(path, text) && parse_swctrl_map(text, map);
}

// Safe: the identity and version are known and the bank reads disarmed and muted. Every other value forbids control.
enum class SwctrlCheck { Safe, NotConfigured, Unreadable, UnknownDevice, UnsupportedAbi, NotSafe };

struct SwctrlSnapshot {
    SwctrlCheck check = SwctrlCheck::Unreadable;
    std::uint32_t status = 0;  // only meaningful when check is Safe or NotSafe
    bool fault_latched = false;
};

inline SwctrlSnapshot read_swctrl(StatusRegisters& registers, const SwctrlMap& map) {
    SwctrlSnapshot out;
    if (!map.loaded) {
        out.check = SwctrlCheck::NotConfigured;
        return out;
    }
    std::uint32_t magic = 0;
    std::uint32_t abi = 0;
    if (!registers.read(map.id_offset, magic)) {
        return out;
    }
    if (magic != map.magic) {
        out.check = SwctrlCheck::UnknownDevice;
        return out;
    }
    if (!registers.read(map.abi_offset, abi)) {
        return out;
    }
    if (abi != map.abi) {
        out.check = SwctrlCheck::UnsupportedAbi;
        return out;
    }
    std::uint32_t status = 0;
    std::uint32_t sticky = 0;
    std::uint32_t rf_state = 0;
    if (!registers.read(map.status_offset, status) || !registers.read(map.fault_offset, sticky) ||
        !registers.read(map.rf_state_offset, rf_state)) {
        return out;
    }
    out.status = status;
    out.fault_latched = (sticky & map.fault_mask) != 0;
    const bool safe = rf_state == 0 && (status & map.armed_mask) == 0 && (status & map.muted_mask) != 0;
    out.check = safe ? SwctrlCheck::Safe : SwctrlCheck::NotSafe;
    return out;
}

}  // namespace synwave::control
