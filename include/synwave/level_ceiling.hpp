// =============================================================================
// SYNWAVE - include/synwave/level_ceiling.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The ceiling of the output level: the two messages of the frame to the FPGA, a stand-in of the block that keeps it
// (the rules of rtl/synwave_level_ceiling.sv of SYNWAVE-FPGA) and the text the supervisor works with. The messages are
// a proposal with no hardware behind them. It limits the digital signal, not the power on air, and protects against a
// fault of the program, not against a host that has been taken over. SIMULATED: nothing is sent anywhere.
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace synwave::control {

inline constexpr std::uint16_t kMsgLevelCeilingSetRequest = 0x003A;
inline constexpr std::uint16_t kMsgLevelCeilingSetReply = 0x003B;

// The result codes of a reply that this message uses.
inline constexpr std::uint16_t kFrameOk = 0;
inline constexpr std::uint16_t kFrameBadLength = 3;
inline constexpr std::uint16_t kFrameOutOfRange = 7;
inline constexpr std::uint16_t kFrameBadState = 8;
inline constexpr std::uint16_t kFrameTxNotMuted = 20;

// Request: the ceiling in Q0.32 and a reserved word. Little endian, as every integer of the frame.
using CeilingRequest = std::array<std::uint8_t, 8>;
// Reply: the common prefix of 20 bytes (result, detail, answered sequence, failing field, generation, retry) and the
// ceiling that stays stored.
using CeilingReply = std::array<std::uint8_t, 24>;

namespace detail {

template <std::size_t N>
void put_le(std::array<std::uint8_t, N>& bytes, std::size_t at, std::uint32_t value, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFu);
    }
}

template <std::size_t N>
std::uint32_t get_le(const std::array<std::uint8_t, N>& bytes, std::size_t at, std::size_t size) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < size; ++i) {
        value |= static_cast<std::uint32_t>(bytes[at + i]) << (8 * i);
    }
    return value;
}

}  // namespace detail

inline CeilingRequest encode_ceiling_request(std::uint32_t ceiling) {
    CeilingRequest bytes{};
    detail::put_le(bytes, 0, ceiling, 4);
    return bytes;
}

struct CeilingAnswer {
    std::uint16_t result = 0;
    std::uint32_t ref_sequence = 0;
    std::uint32_t stored = 0;
};

inline CeilingAnswer decode_ceiling_reply(const CeilingReply& bytes) {
    return {static_cast<std::uint16_t>(detail::get_le(bytes, 0, 2)), detail::get_le(bytes, 4, 4),
            detail::get_le(bytes, 20, 4)};
}

// The block of the FPGA that keeps the ceiling. Zero after power on: nothing may be armed by it.
class SimulatedCeilingBlock {
public:
    CeilingReply set(const CeilingRequest& request, std::uint32_t sequence, bool disarmed, bool mute_confirmed) {
        const std::uint32_t value = detail::get_le(request, 0, 4);
        std::uint16_t result = kFrameOk;
        std::uint32_t failing = 0xFFFFFFFFu;
        if (detail::get_le(request, 4, 4) != 0) {
            result = kFrameOutOfRange;
            failing = 4;
        } else if (!disarmed) {
            result = kFrameBadState;
        } else if (!mute_confirmed) {
            result = kFrameTxNotMuted;
        } else if (value == 0) {
            result = kFrameOutOfRange;
            failing = 0;
        } else {
            ceiling_ = value;
        }
        CeilingReply reply{};
        detail::put_le(reply, 0, result, 2);
        detail::put_le(reply, 4, sequence, 4);
        detail::put_le(reply, 8, failing, 4);
        detail::put_le(reply, 20, ceiling_, 4);
        return reply;
    }

    std::uint32_t ceiling() const { return ceiling_; }

    // The added gains of the active channels times the gain of the sum, all Q0.32. Compared exactly, never trimmed.
    bool over(std::uint64_t channel_gains, std::uint32_t sum_gain) const {
        const std::uint64_t limit = ceiling_;
        const std::uint64_t whole = channel_gains >> 32;
        const std::uint64_t part = channel_gains & 0xFFFFFFFFu;
        // demand = channel_gains * sum_gain, and the limit is ceiling * 2^32: compared in 32 bit halves.
        const std::uint64_t low = part * sum_gain;
        const std::uint64_t high = whole * sum_gain + (low >> 32);
        return high > limit || (high == limit && (low & 0xFFFFFFFFu) != 0);
    }

private:
    std::uint32_t ceiling_ = 0;
};

// A level in tenths of dBm, from -100.0 to 40.0: an optional minus, up to three digits and at most one decimal.
inline bool parse_level_tenths(const std::string& text, int& tenths) {
    std::size_t at = !text.empty() && text[0] == '-' ? 1 : 0;
    int value = 0;
    std::size_t digits = 0;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9' && digits < 4) {
        value = value * 10 + (text[at++] - '0');
        ++digits;
    }
    if (digits == 0 || digits > 3) {
        return false;
    }
    value *= 10;
    if (at < text.size()) {
        if (text.size() - at != 2 || text[at] != '.' || text[at + 1] < '0' || text[at + 1] > '9') {
            return false;
        }
        value += text[at + 1] - '0';
    }
    if (text[0] == '-') {
        value = -value;
    }
    if (value < -1000 || value > 400) {
        return false;
    }
    tenths = value;
    return true;
}

inline std::string level_text(int tenths) {
    const int size = tenths < 0 ? -tenths : tenths;
    return std::string(tenths < 0 ? "-" : "") + std::to_string(size / 10) + "." + std::to_string(size % 10);
}

// The digital gain of a level with an invented calibration: the top of the range, 40 dBm, is full scale. A unit takes
// this from its own calibration. Never zero, which would mean no ceiling.
inline std::uint32_t simulated_ceiling_gain(int tenths) {
    const double scaled = std::pow(10.0, (tenths / 10.0 - 40.0) / 20.0) * 4294967296.0;
    if (scaled >= 4294967295.0) {
        return 0xFFFFFFFFu;
    }
    return scaled < 1.0 ? 1u : static_cast<std::uint32_t>(scaled);
}

}  // namespace synwave::control
