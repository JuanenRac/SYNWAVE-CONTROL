// =============================================================================
// SYNWAVE - include/synwave/supervisor_protocol.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The messages of the supervisor socket: one line of JSON in each direction, 512 bytes at most with its line feed. The
// request is {"v":1,"action":"mute"} and the answer {"v":1,"status":"...","reason":"..."}. The only order is the mute.
// {"v":1,"type":"state.get"} reads the state, when the program serves it; it orders nothing.
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>

#include "synwave/supervisor.hpp"

namespace synwave::control {

inline constexpr std::size_t kSupervisorLineMax = 512;

using MuteOrder = std::function<MuteResult()>;
// The whole state line, with its line feed.
using StateQuery = std::function<std::string()>;

namespace detail {

inline void skip_blanks(std::string_view text, std::size_t& at) {
    while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\r')) {
        ++at;
    }
}

inline bool take(std::string_view text, std::size_t& at, char wanted) {
    skip_blanks(text, at);
    if (at >= text.size() || text[at] != wanted) {
        return false;
    }
    ++at;
    return true;
}

// The text between quotes, as written: an escape is kept, so an escaped word never equals a plain one.
inline bool take_string(std::string_view text, std::size_t& at, std::string_view& out) {
    if (!take(text, at, '"')) {
        return false;
    }
    const std::size_t begin = at;
    while (at < text.size() && text[at] != '"') {
        at += text[at] == '\\' ? 2 : 1;
    }
    if (at >= text.size()) {
        return false;
    }
    out = text.substr(begin, at - begin);
    ++at;
    return true;
}

// A string, a number or a word; nested objects and arrays are not part of this protocol.
inline bool take_scalar(std::string_view text, std::size_t& at, std::string_view& out, bool& quoted) {
    skip_blanks(text, at);
    quoted = at < text.size() && text[at] == '"';
    if (quoted) {
        return take_string(text, at, out);
    }
    const std::size_t begin = at;
    while (at < text.size() && std::string_view(",} \t\r{[\"").find(text[at]) == std::string_view::npos) {
        ++at;
    }
    out = text.substr(begin, at - begin);
    return !out.empty();
}

// True only for one flat object that says version 1 and `name` with the value `wanted`, each exactly once. A state
// request that also carries an action is not taken.
inline bool is_request(std::string_view text, std::string_view name, std::string_view wanted) {
    std::size_t at = 0;
    int versions = 0;
    int actions = 0;
    if (!take(text, at, '{')) {
        return false;
    }
    do {
        std::string_view key;
        std::string_view value;
        bool quoted = false;
        if (!take_string(text, at, key) || !take(text, at, ':') || !take_scalar(text, at, value, quoted)) {
            return false;
        }
        if (key == "v") {
            if (quoted || value != "1") {
                return false;
            }
            ++versions;
        } else if (key == name) {
            if (!quoted || value != wanted) {
                return false;
            }
            ++actions;
        } else if (name == "type" && key == "action") {
            return false;
        }
    } while (take(text, at, ','));
    if (!take(text, at, '}')) {
        return false;
    }
    skip_blanks(text, at);
    return at == text.size() && versions == 1 && actions == 1;
}

inline std::string supervisor_answer(std::string_view status, std::string_view reason) {
    return "{\"v\":1,\"status\":\"" + std::string(status) + "\",\"reason\":\"" + std::string(reason) + "\"}\n";
}

}  // namespace detail

// The answer line to one request line (without its line feed). `mute` is called only for a well formed mute request and
// `state` only for a well formed state request.
inline std::string answer_supervisor_line(std::string_view line, const MuteOrder& mute, const StateQuery& state = {}) {
    if (state && line.size() < kSupervisorLineMax && detail::is_request(line, "type", "state.get")) {
        return state();
    }
    if (line.size() >= kSupervisorLineMax || !detail::is_request(line, "action", "mute")) {
        return detail::supervisor_answer("rejected", "only a version 1 mute request is accepted");
    }
    switch (mute()) {
        case MuteResult::Confirmed: return detail::supervisor_answer("completed", "RF reads muted");
        case MuteResult::Unconfirmed:
            return detail::supervisor_answer("accepted", "mute ordered but not confirmed: use the physical button");
        case MuteResult::NotMuted: break;
    }
    return detail::supervisor_answer("failed", "RF does not read muted: use the physical button");
}

}  // namespace synwave::control
