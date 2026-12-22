// =============================================================================
// SYNWAVE - include/synwave/reference_registers.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#pragma once

#include <cstdint>

namespace synwave::control {

// The read-only FPGA registers used here (register map of SYNWAVE-FPGA, proposed).
inline constexpr std::uint32_t kRegMuteFeedback = 0x5C;
inline constexpr std::uint32_t kRegRefStatus = 0x68;
inline constexpr std::uint32_t kRegRefError = 0x6C;

inline constexpr std::uint32_t kMuteRequested = 1u << 0;
inline constexpr std::uint32_t kMuteReadBack = 1u << 1;
inline constexpr std::uint32_t kMuteReadingValid = 1u << 2;
inline constexpr std::uint32_t kMuteLoopClosed = 1u << 3;
inline constexpr std::uint32_t kMuteCutLatched = 1u << 4;
inline constexpr std::uint32_t kMutePermission = 1u << 5;

inline constexpr std::uint32_t kRefPresent = 1u << 0;
inline constexpr std::uint32_t kRefValid = 1u << 1;
inline constexpr std::uint32_t kRefPpsPresent = 1u << 2;

// How software reads the FPGA. A failed read is false, never a zero value.
class StatusRegisters {
public:
    virtual ~StatusRegisters() = default;
    virtual bool read(std::uint32_t offset, std::uint32_t& value) = 0;
};

struct ReferenceMeasurement {
    bool read_ok = false;
    bool present = false;
    bool valid = false;
    double error_ppb = 0.0;  // external minus OCXO; only meaningful while valid
};

// REF_STATUS is read first; REF_ERROR counts only with its valid bit, and the bit is read again afterwards so that a
// reference lost between the two reads is not taken as an error of zero.
inline ReferenceMeasurement read_reference(StatusRegisters& registers) {
    ReferenceMeasurement out;
    std::uint32_t status = 0;
    std::uint32_t raw = 0;
    std::uint32_t again = 0;
    if (!registers.read(kRegRefStatus, status) || !registers.read(kRegRefError, raw) || !registers.read(kRegRefStatus, again)) {
        return out;
    }
    out.read_ok = true;
    out.present = (again & kRefPresent) != 0;
    out.valid = (status & again & kRefValid) != 0;
    if (out.valid) {
        out.error_ppb = static_cast<double>(static_cast<std::int32_t>(raw)) / 10.0;
    }
    return out;
}

}  // namespace synwave::control
