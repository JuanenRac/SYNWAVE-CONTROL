// =============================================================================
// SYNWAVE - include/synwave/pair.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The messages between two units of a pair (synwave-pair, docs/PAIR.md). It only informs: what the other unit says of
// itself becomes the "peer" report of the supervisor, which decides with its own conditions. No message orders "go on
// air". Old, repeated or foreign beats are dropped, and "silent" counts only when the other unit read it of itself.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>

#include "synwave/link_protocol.hpp"

namespace synwave::control {

inline constexpr std::uint64_t kPairBeatMs = 1000;
inline constexpr std::uint32_t kPairLostMinS = 5;
inline constexpr std::uint32_t kPairLostMaxS = 120;
inline constexpr std::size_t kPairBootsKept = 8;

struct PairBeat {
    std::string pair_id;
    std::string serial;
    std::uint64_t boot = 0;  // another number on every start
    std::uint64_t seq = 0;
    std::string state;
    bool rf_measured_mute = false;
    bool serving = false;
    bool local_only = false;
    std::uint32_t revision = 0;
};

inline bool pair_name_allowed(const std::string& name) {
    return !name.empty() && name.size() <= 64 &&
           name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-.") == std::string::npos;
}

inline std::string encode_pair_beat(const PairBeat& b) {
    const auto word = [](bool value) { return std::string(value ? "true" : "false"); };
    return "{\"v\":1,\"type\":\"pair.beat\",\"pair_id\":\"" + b.pair_id + "\",\"serial\":\"" + b.serial +
           "\",\"boot\":" + std::to_string(b.boot) + ",\"seq\":" + std::to_string(b.seq) + ",\"state\":\"" + b.state +
           "\",\"rf_measured_mute\":" + word(b.rf_measured_mute) + ",\"serving\":" + word(b.serving) +
           ",\"local_only\":" + word(b.local_only) + ",\"config_revision\":" + std::to_string(b.revision) + "}";
}

inline std::optional<PairBeat> decode_pair_beat(const std::string& line) {
    const auto object = parse_link_object(line);
    if (!object || link_text(*object, "v") != "1" || link_text(*object, "type") != "pair.beat") {
        return std::nullopt;
    }
    const auto flag = [&](const char* key, bool& out) {
        const std::string text = link_text(*object, key);
        out = text == "true";
        return text == "true" || text == "false";
    };
    PairBeat b;
    b.pair_id = link_text(*object, "pair_id");
    b.serial = link_text(*object, "serial");
    b.state = link_text(*object, "state");
    const auto boot = link_number(*object, "boot");
    const auto seq = link_number(*object, "seq");
    const auto revision = link_number(*object, "config_revision");
    if (!pair_name_allowed(b.pair_id) || !pair_name_allowed(b.serial) || !pair_name_allowed(b.state) || !boot || !seq ||
        !revision || *revision > 0xFFFFFFFFull || !flag("rf_measured_mute", b.rf_measured_mute) ||
        !flag("serving", b.serving) || !flag("local_only", b.local_only)) {
        return std::nullopt;
    }
    b.boot = *boot;
    b.seq = *seq;
    b.revision = static_cast<std::uint32_t>(*revision);
    return b;
}

// One member of the state line of a supervisor, which is not a flat object: the word or text after its name.
inline std::string pair_state_member(const std::string& line, const std::string& name) {
    const std::string key = "\"" + name + "\":";
    std::size_t at = line.find(key);
    if (at == std::string::npos) {
        return {};
    }
    at += key.size();
    const bool quoted = at < line.size() && line[at] == '"';
    at += quoted ? 1 : 0;
    const std::size_t end = line.find_first_of(quoted ? "\"" : ",}", at);
    return end == std::string::npos ? std::string() : line.substr(at, end - at);
}

// The "peer" report the supervisor socket takes.
inline std::string pair_peer_order(const PairBeat& b) {
    const auto word = [](bool value) { return std::string(value ? "true" : "false"); };
    return "{\"v\":1,\"action\":\"peer\",\"on_air\":" + word(b.serving) + ",\"failed\":" +
           word(b.state == "FAULT_LATCHED") + ",\"muted\":" + word(b.rf_measured_mute) + ",\"local_only\":" +
           word(b.local_only) + ",\"config_revision\":" + std::to_string(b.revision) + "}";
}

class PairReceiver {
public:
    PairReceiver(std::string pair_id, std::string own_serial, std::uint32_t lost_after_s = 10)
        : pair_id_(std::move(pair_id)),
          own_(std::move(own_serial)),
          lost_ms_(1000ull * (lost_after_s < kPairLostMinS   ? kPairLostMinS
                              : lost_after_s > kPairLostMaxS ? kPairLostMaxS
                                                             : lost_after_s)) {}

    // A line from any of the networks. The same beat over a second network is a repeat and is dropped.
    std::optional<PairBeat> accept(const std::string& line, std::uint64_t now_ms) {
        const auto beat = decode_pair_beat(line);
        if (!beat || beat->pair_id != pair_id_ || beat->serial == own_ || (!peer_.empty() && beat->serial != peer_)) {
            ++dropped_;
            return std::nullopt;
        }
        if (boots_.empty() || beat->boot != boots_.back()) {
            for (const std::uint64_t old : boots_) {
                if (old == beat->boot) {
                    ++dropped_;
                    return std::nullopt;
                }
            }
            boots_.push_back(beat->boot);
            if (boots_.size() > kPairBootsKept) {
                boots_.pop_front();
            }
        } else if (beat->seq <= seq_) {
            ++dropped_;
            return std::nullopt;
        }
        peer_ = beat->serial;
        seq_ = beat->seq;
        heard_at_ = now_ms;
        return beat;
    }

    bool lost(std::uint64_t now_ms) const { return !heard_at_ || now_ms - *heard_at_ >= lost_ms_; }
    std::uint64_t dropped() const { return dropped_; }

private:
    std::string pair_id_;
    std::string own_;
    std::string peer_;
    std::uint64_t lost_ms_;
    std::uint64_t seq_ = 0;
    std::deque<std::uint64_t> boots_;
    std::optional<std::uint64_t> heard_at_;
    std::uint64_t dropped_ = 0;
};

}  // namespace synwave::control
