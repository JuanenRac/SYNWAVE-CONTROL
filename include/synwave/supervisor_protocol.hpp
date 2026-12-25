// =============================================================================
// SYNWAVE - include/synwave/supervisor_protocol.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The messages of the supervisor socket: one line of JSON in each direction, 512 bytes at most with its line feed. The
// request is {"v":1,"action":"mute"} and the answer {"v":1,"status":"...","reason":"..."}. The mute takes the RF off and
// is always taken. {"v":1,"type":"state.get"} reads the state, when the program serves it; it orders nothing.
// A program may also take the two orders it needs to be on air, off unless it is started to do so (SIMULATION only):
// {"v":1,"action":"arm"}, answered with "arm_id" and "expires_in_ms", and {"v":1,"action":"activate","arm_id":N} with
// that number. Each is one order on one connection: nothing is kept, repeated or sent again.
// A program that keeps a ceiling of the output level may take {"v":1,"action":"ceiling","level_dbm":N}, N from -100 to 40
// with at most one decimal. To raise it, or to set the first one, the request also has to say "raise":true. It gives no
// RF and arms nothing.
// Continuity (docs/CONTINUITY.md): {"v":1,"type":"continuity.get"} reads what is offered, and {"v":1,"action":"peer",
// "on_air":B,"failed":B,"muted":B,"local_only":B,"config_revision":N} passes on what the other unit says of itself.
// Neither orders anything.
// {"v":1,"action":"holdover.renew","actor":"NAME","origin":"panel"} gives an FM transmitter whose time without reference
// is used up, or near its end, a new period (docs/REFERENCE_HOLDOVER.md); it arms nothing and is an order towards the air, so a program takes
// it only when it takes "arm". {"v":1,"action":"hmi.power_cycle"} switches the screen and front LEDs off and on again;
// a program takes it only from the user it is told the screen service runs as.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "synwave/continuity.hpp"
#include "synwave/level_ceiling.hpp"
#include "synwave/supervisor.hpp"

namespace synwave::control {

inline constexpr std::size_t kSupervisorLineMax = 512;

using MuteOrder = std::function<MuteResult()>;
// The whole state line, with its line feed.
using StateQuery = std::function<std::string()>;
// The orders towards the air. Both return the whole answer line, with its line feed; an empty one is not taken.
struct AirOrders {
    std::function<std::string()> arm;
    std::function<std::string(std::uint32_t)> activate;
};

// The ceiling of the output level, in tenths of dBm, and whether raising it was said. Returns the whole answer line.
using CeilingOrder = std::function<std::string(int, bool)>;

// What a program that serves continuity gives the socket: the state line and where a report of the other unit goes.
struct ContinuityOrders {
    std::function<std::string()> get;
    std::function<std::string(const PeerReport&)> peer;
};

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

// True only for {"v":1,"action":"activate","arm_id":N}, each exactly once and N from 1 to 4294967295.
inline bool is_activate(std::string_view text, std::uint32_t& arm_id) {
    std::size_t at = 0;
    int versions = 0;
    int actions = 0;
    int ids = 0;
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
        if (key == "v" && !quoted && value == "1") {
            ++versions;
        } else if (key == "action" && quoted && value == "activate") {
            ++actions;
        } else if (key == "arm_id" && !quoted && !value.empty() && value.size() <= 10) {
            std::uint64_t number = 0;
            for (const char digit : value) {
                if (digit < '0' || digit > '9') {
                    return false;
                }
                number = number * 10 + static_cast<std::uint64_t>(digit - '0');
            }
            if (number == 0 || number > 0xFFFFFFFFULL) {
                return false;
            }
            arm_id = static_cast<std::uint32_t>(number);
            ++ids;
        } else {
            return false;
        }
    } while (take(text, at, ','));
    if (!take(text, at, '}')) {
        return false;
    }
    skip_blanks(text, at);
    return at == text.size() && versions == 1 && actions == 1 && ids == 1;
}

// True only for {"v":1,"action":"ceiling","level_dbm":N} with an optional "raise":true or false, each at most once.
inline bool is_ceiling(std::string_view text, int& tenths, bool& raise) {
    std::size_t at = 0;
    int versions = 0;
    int actions = 0;
    int levels = 0;
    int raises = 0;
    raise = false;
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
        if (key == "v" && !quoted && value == "1") {
            ++versions;
        } else if (key == "action" && quoted && value == "ceiling") {
            ++actions;
        } else if (key == "level_dbm" && !quoted && parse_level_tenths(std::string(value), tenths)) {
            ++levels;
        } else if (key == "raise" && !quoted && (value == "true" || value == "false")) {
            raise = value == "true";
            ++raises;
        } else {
            return false;
        }
    } while (take(text, at, ','));
    if (!take(text, at, '}')) {
        return false;
    }
    skip_blanks(text, at);
    return at == text.size() && versions == 1 && actions == 1 && levels == 1 && raises <= 1;
}

// True only for the peer report with every member exactly once.
inline bool is_peer(std::string_view text, PeerReport& report) {
    std::size_t at = 0;
    unsigned seen = 0;
    PeerReport found;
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
        const bool boolean = !quoted && (value == "true" || value == "false");
        unsigned bit = 0;
        if (key == "v" && !quoted && value == "1") {
            bit = 1;
        } else if (key == "action" && quoted && value == "peer") {
            bit = 2;
        } else if (key == "on_air" && boolean) {
            bit = 4;
            found.on_air = value == "true";
        } else if (key == "failed" && boolean) {
            bit = 8;
            found.failed = value == "true";
        } else if (key == "muted" && boolean) {
            bit = 16;
            found.muted_confirmed = value == "true";
        } else if (key == "local_only" && boolean) {
            bit = 32;
            found.local_only = value == "true";
        } else if (key == "config_revision" && !quoted && !value.empty() && value.size() <= 9 &&
                   value.find_first_not_of("0123456789") == std::string_view::npos) {
            bit = 64;
            for (const char digit : value) {
                found.config_revision = found.config_revision * 10 + static_cast<std::uint32_t>(digit - '0');
            }
        }
        if (bit == 0 || (seen & bit) != 0) {
            return false;
        }
        seen |= bit;
    } while (take(text, at, ','));
    if (!take(text, at, '}')) {
        return false;
    }
    skip_blanks(text, at);
    if (at != text.size() || seen != 127) {
        return false;
    }
    report = found;
    return true;
}

// The members of one flat object of 4096 bytes at most; text and numbers or words are kept as written. A member twice
// is refused.
inline std::optional<std::map<std::string, std::string, std::less<>>> parse_flat_object(std::string_view text) {
    if (text.size() > 4096) {
        return std::nullopt;
    }
    std::map<std::string, std::string, std::less<>> out;
    std::size_t at = 0;
    if (!take(text, at, '{')) {
        return std::nullopt;
    }
    do {
        std::string_view key;
        std::string_view value;
        bool quoted = false;
        if (!take_string(text, at, key) || !take(text, at, ':') || !take_scalar(text, at, value, quoted) ||
            !out.emplace(key, value).second) {
            return std::nullopt;
        }
    } while (take(text, at, ','));
    if (!take(text, at, '}')) {
        return std::nullopt;
    }
    skip_blanks(text, at);
    if (at != text.size()) {
        return std::nullopt;
    }
    return out;
}

inline std::string supervisor_answer(std::string_view status, std::string_view reason) {
    return "{\"v\":1,\"status\":\"" + std::string(status) + "\",\"reason\":\"" + std::string(reason) + "\"}\n";
}

}  // namespace detail

// Orders a program may take beside the older ones. Each returns the whole answer line.
struct ExtraOrders {
    std::function<std::string(const std::string& actor, const std::string& origin)> renew_holdover;
    std::function<std::string()> power_cycle;
};

// The answer line to one request line (without its line feed). Each callback is called only for a well formed request of
// its own; without `air` the program takes no order towards the air.
inline std::string answer_supervisor_line(std::string_view line, const MuteOrder& mute, const StateQuery& state = {},
                                          const AirOrders& air = {}, const CeilingOrder& ceiling = {},
                                          const ContinuityOrders& continuity = {}, const ExtraOrders& extra = {}) {
    if ((extra.renew_holdover || extra.power_cycle) && line.size() < kSupervisorLineMax) {
        const auto object = detail::parse_flat_object(line);
        const auto text = [&object](const char* key) {
            const auto found = object->find(key);
            return found == object->end() ? std::string() : found->second;
        };
        // An actor name or an origin is a short word without escapes: it goes into the state line.
        const auto plain = [](const std::string& word) {
            return word.size() <= 32 && word.find_first_of("\\\"{}") == std::string::npos;
        };
        if (object && text("v") == "1") {
            if (extra.renew_holdover && text("action") == "holdover.renew" && plain(text("actor")) && plain(text("origin"))) {
                return extra.renew_holdover(text("actor"), text("origin"));
            }
            if (extra.power_cycle && text("action") == "hmi.power_cycle") {
                return extra.power_cycle();
            }
        }
    }
    if (state && line.size() < kSupervisorLineMax && detail::is_request(line, "type", "state.get")) {
        return state();
    }
    if (air.arm && line.size() < kSupervisorLineMax && detail::is_request(line, "action", "arm")) {
        return air.arm();
    }
    std::uint32_t arm_id = 0;
    if (air.activate && line.size() < kSupervisorLineMax && detail::is_activate(line, arm_id)) {
        return air.activate(arm_id);
    }
    if (continuity.get && line.size() < kSupervisorLineMax && detail::is_request(line, "type", "continuity.get")) {
        return continuity.get();
    }
    PeerReport report;
    if (continuity.peer && line.size() < kSupervisorLineMax && detail::is_peer(line, report)) {
        return continuity.peer(report);
    }
    int tenths = 0;
    bool raise = false;
    if (ceiling && line.size() < kSupervisorLineMax && detail::is_ceiling(line, tenths, raise)) {
        return ceiling(tenths, raise);
    }
    if (line.size() >= kSupervisorLineMax || !detail::is_request(line, "action", "mute")) {
        return detail::supervisor_answer("rejected", "not a version 1 request this program takes");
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
