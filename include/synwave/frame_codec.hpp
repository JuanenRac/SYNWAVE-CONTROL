// =============================================================================
// SYNWAVE - include/synwave/frame_codec.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Reads and writes the frames to the FPGA: format only. Order, duplicates, session and heartbeat belong to the two
// ends. The numbers come from frame.hpp, which SYNWAVE-CORE generates; tests/frame_vectors.txt holds the cases that
// every implementation accepts or refuses in the same way. A CRC detects errors; it does not authenticate.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "synwave/frame.hpp"

namespace synwave::control {

struct Frame {
    std::uint16_t type = 0;
    std::uint16_t flags = 0;
    std::uint16_t major = frame::kProtocolMajor;
    std::uint16_t minor = frame::kProtocolMinor;
    std::uint32_t sequence = 0;
    std::uint32_t transaction_id = 0;
    std::uint64_t boot_id = 0;
    std::uint32_t generation = 0;
    std::vector<std::uint8_t> payload;
};

struct Decoded {
    frame::Result result = frame::Result::Ok;
    bool answerable = false;  // both CRCs are right: a refusal can be answered, otherwise the bytes are dropped
    Frame frame;              // the header is filled when answerable or Ok
};

inline std::uint32_t frame_crc32c(std::span<const std::uint8_t> data, std::uint32_t crc = 0xFFFFFFFFu) {
    for (const std::uint8_t byte : data) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (frame::kCrc32cPolynomial & (0u - (crc & 1u)));
        }
    }
    return crc;  // not yet inverted, so that a second part can be added
}

inline void put_le(std::span<std::uint8_t> bytes, std::size_t at, std::uint64_t value, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

inline std::uint64_t get_le(std::span<const std::uint8_t> bytes, std::size_t at, std::size_t size) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < size; ++i) {
        value |= static_cast<std::uint64_t>(bytes[at + i]) << (8 * i);
    }
    return value;
}

inline const frame::MessageRule* message_rule(std::uint16_t type) {
    for (const auto& rule : frame::kMessages) {
        if (static_cast<std::uint16_t>(rule.id) == type) {
            return &rule;
        }
    }
    return nullptr;
}

// Type, reserved flags and length of the message, in this order.
inline frame::Result check_message(std::uint16_t type, std::uint16_t flags, std::size_t length) {
    const frame::MessageRule* rule = message_rule(type);
    if (rule == nullptr) {
        return frame::Result::BadType;
    }
    if ((flags & ~(frame::kFlagResponse | frame::kFlagEvent | frame::kFlagRetry)) != 0) {
        return frame::Result::BadSchema;
    }
    const bool wrong = rule->data_follows ? length < rule->payload_bytes : length != rule->payload_bytes;
    return length % 4 != 0 || wrong ? frame::Result::BadLength : frame::Result::Ok;
}

// The bytes of a frame with right CRCs and no other check, so that a test can build one that must be refused.
inline std::vector<std::uint8_t> pack_frame(const Frame& in) {
    std::vector<std::uint8_t> out(frame::kMinFrameBytes + in.payload.size(), 0);
    for (std::size_t i = 0; i < 4; ++i) {
        out[i] = static_cast<std::uint8_t>(frame::kMagic[i]);
    }
    put_le(out, 4, in.major, 2);
    put_le(out, 6, in.minor, 2);
    put_le(out, 8, in.type, 2);
    put_le(out, 10, in.flags, 2);
    put_le(out, 12, in.payload.size(), 4);
    put_le(out, 16, in.sequence, 4);
    put_le(out, 20, in.transaction_id, 4);
    put_le(out, 24, in.boot_id, 8);
    put_le(out, 32, in.generation, 4);
    const std::span<const std::uint8_t> all(out);
    put_le(out, 36, ~frame_crc32c(all.first(frame::kHeaderBytes)), 4);
    for (std::size_t i = 0; i < in.payload.size(); ++i) {
        out[frame::kHeaderBytes + i] = in.payload[i];
    }
    put_le(out, out.size() - 4, ~frame_crc32c(all.first(out.size() - 4)), 4);
    return out;
}

// Empty when the message is not a valid one.
inline std::vector<std::uint8_t> encode_frame(const Frame& in) {
    if (in.payload.size() > frame::kMaxPayloadBytes ||
        check_message(in.type, in.flags, in.payload.size()) != frame::Result::Ok) {
        return {};
    }
    return pack_frame(in);
}

// The first check that fails names the refusal.
inline Decoded decode_frame(std::span<const std::uint8_t> bytes) {
    using frame::Result;
    Decoded out;
    const auto refuse = [&out](Result result) {
        out.result = result;
        return out;
    };
    if (bytes.size() < frame::kMinFrameBytes || bytes.size() > frame::kMaxFrameBytes) {
        return refuse(Result::BadLength);
    }
    for (std::size_t i = 0; i < 4; ++i) {
        if (bytes[i] != static_cast<std::uint8_t>(frame::kMagic[i])) {
            return refuse(Result::BadMagic);
        }
    }
    const std::uint8_t zero[4] = {0, 0, 0, 0};
    const std::uint32_t header_crc = ~frame_crc32c(zero, frame_crc32c(bytes.first(frame::kHeaderBytes - 4)));
    if (header_crc != get_le(bytes, 36, 4)) {
        return refuse(Result::BadCrc);
    }
    const std::size_t length = static_cast<std::size_t>(get_le(bytes, 12, 4));
    if (length > frame::kMaxPayloadBytes || bytes.size() != frame::kMinFrameBytes + length) {
        return refuse(Result::BadLength);
    }
    if (static_cast<std::uint32_t>(~frame_crc32c(bytes.first(bytes.size() - 4))) != get_le(bytes, bytes.size() - 4, 4)) {
        return refuse(Result::BadCrc);
    }
    out.answerable = true;
    Frame& read = out.frame;
    read.major = static_cast<std::uint16_t>(get_le(bytes, 4, 2));
    read.minor = static_cast<std::uint16_t>(get_le(bytes, 6, 2));
    read.type = static_cast<std::uint16_t>(get_le(bytes, 8, 2));
    read.flags = static_cast<std::uint16_t>(get_le(bytes, 10, 2));
    read.sequence = static_cast<std::uint32_t>(get_le(bytes, 16, 4));
    read.transaction_id = static_cast<std::uint32_t>(get_le(bytes, 20, 4));
    read.boot_id = get_le(bytes, 24, 8);
    read.generation = static_cast<std::uint32_t>(get_le(bytes, 32, 4));
    const auto payload = bytes.subspan(frame::kHeaderBytes, length);
    read.payload.assign(payload.begin(), payload.end());
    if (read.major != frame::kProtocolMajor) {
        return refuse(Result::BadVersion);
    }
    return refuse(check_message(read.type, read.flags, length));
}

}  // namespace synwave::control
