// =============================================================================
// SYNWAVE - include/synwave/link_protocol.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The two contracts between the supervisor and the link program (docs/FPGA_LINK.md): one flat JSON object per line for
// orders and state, and a fixed message of 24 bytes for the heartbeat. A proposal checked in SIMULATION only.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "synwave/frame_codec.hpp"
#include "synwave/supervisor_protocol.hpp"

namespace synwave::control {

inline constexpr std::size_t kLinkLineMax = 4096;

// The members of one flat object. Text and numbers or words are kept as written; a member twice is refused.
using LinkObject = std::map<std::string, std::string, std::less<>>;

inline std::optional<LinkObject> parse_link_object(std::string_view text) {
    static_assert(kLinkLineMax == 4096);
    return detail::parse_flat_object(text);
}

inline std::string link_text(const LinkObject& object, std::string_view key) {
    const auto found = object.find(key);
    return found == object.end() ? std::string() : found->second;
}

inline std::optional<std::uint64_t> link_number(const LinkObject& object, std::string_view key) {
    const std::string text = link_text(object, key);
    if (text.empty() || text.size() > 20 || text.find_first_not_of("0123456789") != std::string::npos) {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    for (const char digit : text) {
        const auto next = static_cast<std::uint64_t>(digit - '0');
        if (value > (UINT64_MAX - next) / 10) {
            return std::nullopt;
        }
        value = value * 10 + next;
    }
    return value;
}

inline constexpr std::size_t kBeatBytes = 24;
using BeatMessage = std::array<std::uint8_t, kBeatBytes>;
// A beat older than this when it arrives is dropped (proposed).
inline constexpr std::uint64_t kBeatMaxAgeNs = 30'000'000;

// "SWHB", the counter (never 0), the monotonic time it was sent and the boot of the FPGA the sender believes it has.
inline BeatMessage encode_beat(std::uint32_t counter, std::uint64_t sent_ns, std::uint64_t boot_id) {
    BeatMessage out{'S', 'W', 'H', 'B'};
    put_le(out, 4, counter, 4);
    put_le(out, 8, sent_ns, 8);
    put_le(out, 16, boot_id, 8);
    return out;
}

struct Beat {
    std::uint32_t counter = 0;
    std::uint64_t sent_ns = 0;
    std::uint64_t boot_id = 0;
};

inline std::optional<Beat> decode_beat(std::span<const std::uint8_t> bytes) {
    if (bytes.size() != kBeatBytes || bytes[0] != 'S' || bytes[1] != 'W' || bytes[2] != 'H' || bytes[3] != 'B') {
        return std::nullopt;
    }
    Beat out{static_cast<std::uint32_t>(get_le(bytes, 4, 4)), get_le(bytes, 8, 8), get_le(bytes, 16, 8)};
    return out.counter != 0 ? std::optional<Beat>(out) : std::nullopt;
}

}  // namespace synwave::control
