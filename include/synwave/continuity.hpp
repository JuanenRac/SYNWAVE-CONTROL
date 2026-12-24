// =============================================================================
// SYNWAVE - include/synwave/continuity.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Coming back after a mains cut, and standing in for another unit. Both are off unless a settings file switches them on,
// and both only ever OFFER: nothing here arms, activates or gives the RF. A person (or the program that person told to)
// takes the offer with the same "arm" and "activate" orders as always. SIMULATION only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

#include "synwave/private_file.hpp"
#include "synwave/resume_gate.hpp"
#include "synwave/state_store.hpp"

namespace synwave::control {

// Every default forbids. Times are in seconds.
struct ContinuityOptions {
    bool resume_after_power_cut = false;
    bool standby_unit = false;       // this unit is the reserve of another
    bool separate_antennas = false;  // else both units share one antenna through a changeover switch
    std::uint32_t settle_s = 30;     // conditions have to stay good this long before an offer
    std::uint32_t peer_timeout_s = 10;
    std::uint32_t resume_max = 3;  // resumes taken inside the window
    std::uint32_t resume_window_s = 3600;
};

// All names are required, the three switches as 0 or 1. Anything else loads nothing, which leaves everything off.
inline bool parse_continuity_options(const std::string& text, ContinuityOptions& options) {
    std::vector<std::uint32_t> v;
    if (!detail::parse_named_numbers(text,
                                     {"resume_after_power_cut", "standby_unit", "separate_antennas", "settle_s",
                                      "peer_timeout_s", "resume_max", "resume_window_s"},
                                     v) ||
        v[0] > 1 || v[1] > 1 || v[2] > 1 || v[3] == 0 || v[4] == 0 || v[6] == 0) {
        return false;
    }
    options = {v[0] == 1, v[1] == 1, v[2] == 1, v[3], v[4], v[5], v[6]};
    return true;
}

inline bool load_continuity_options(const std::string& path, ContinuityOptions& options) {
    std::string text;
    return detail::read_text_file(path, text) && parse_continuity_options(text, options);
}

// Why the control computer started. Only Power can ever lead to an offer; what cannot be told is Unknown.
enum class BootCause { Unknown, Power, Watchdog, Software, Update };

inline bool parse_boot_cause(const std::string& text, BootCause& cause) {
    const char* const names[] = {"unknown", "power", "watchdog", "software", "update"};
    for (int i = 0; i < 5; ++i) {
        if (text == names[i]) {
            cause = static_cast<BootCause>(i);
            return true;
        }
    }
    return false;
}

enum class OfferState { Off, NotApplicable, Refused, Waiting, Offered, Taken };

inline const char* offer_name(OfferState state) {
    const char* const names[] = {"off", "not_applicable", "refused", "waiting", "offered", "taken"};
    return names[static_cast<int>(state)];
}

struct Offer {
    OfferState state = OfferState::Off;
    std::string reason;
};

// What a unit keeps to know, after a cut, that it was on air, and the times of the resumes already taken.
struct ResumeRecord {
    bool was_on_air = false;
    bool clean_shutdown = true;
    std::vector<std::int64_t> attempts_s;
};

inline std::string encode_resume(const ResumeRecord& record) {
    std::string text = "resume 1 " + std::to_string(record.was_on_air ? 1 : 0) + " " +
                       std::to_string(record.clean_shutdown ? 1 : 0) + " " + std::to_string(record.attempts_s.size());
    for (const std::int64_t at : record.attempts_s) {
        text += " " + std::to_string(at);
    }
    return text;
}

inline bool decode_resume(const std::string& text, ResumeRecord& record) {
    std::istringstream in(text);
    std::string tag;
    int version = 0;
    int on_air = -1;
    int clean = -1;
    std::size_t count = 0;
    if (!(in >> tag >> version >> on_air >> clean >> count) || tag != "resume" || version != 1 || (on_air != 0 && on_air != 1) ||
        (clean != 0 && clean != 1) || count > 64) {
        return false;
    }
    ResumeRecord found{on_air == 1, clean == 1, {}};
    for (std::size_t i = 0; i < count; ++i) {
        std::int64_t at = 0;
        if (!(in >> at)) {
            return false;
        }
        found.attempts_s.push_back(at);
    }
    record = found;
    return true;
}

// The readings an offer to resume depends on. Every default forbids.
struct ResumeConditions {
    bool no_fault = false;
    bool interlock_closed = false;
    LocalOnlyLock lock = LocalOnlyLock::Unreadable;
    bool reference_ok = false;  // only asked of a profile that needs one
    bool needs_reference = true;
    bool peer_silent = false;  // true without a peer, or with the peer confirmed silent
    bool ready = false;        // every other condition to arm is met
};

// Keeps what is needed across restarts (in `directory`, two copies) and says whether a resume is offered.
class ResumeAdvisor {
public:
    ResumeAdvisor(const std::string& directory, const ContinuityOptions& options)
        : options_(options), store_(directory, "resume") {
        StoredState stored;
        const LoadStatus status = store_.load(stored);
        if (status == LoadStatus::Loaded && decode_resume(stored.document, record_)) {
            previous_ = record_;
        } else if (status != LoadStatus::Fresh) {
            damaged_ = true;
        }
    }

    // Call once at start, before anything else.
    void boot(BootCause cause) {
        was_on_air_ = previous_.was_on_air && !previous_.clean_shutdown;
        applicable_ = !damaged_ && was_on_air_ && cause == BootCause::Power;
        reason_ = damaged_                        ? "the record cannot be read"
                  : !previous_.was_on_air         ? "was not on air"
                  : previous_.clean_shutdown      ? "was switched off in order"
                  : cause != BootCause::Power     ? "the start was not after a mains cut"
                                                  : "";
        record_.clean_shutdown = false;
        record_.was_on_air = applicable_;  // kept while the offer stands, so a second cut does not lose it
        save();
    }

    // Whether the unit was on air when it stopped without an order: an alarm worth showing even with the option off.
    bool was_on_air_at_cut() const { return was_on_air_; }

    // Call on every pass. Being on air takes any standing offer, and counts as a resume when one stood.
    void observe(bool on_air, std::int64_t now_s) {
        if (on_air && applicable_) {
            if (offered_) {
                record_.attempts_s.push_back(now_s);
                if (record_.attempts_s.size() > 16) {
                    record_.attempts_s.erase(record_.attempts_s.begin());
                }
                taken_ = true;
            }
            applicable_ = false;
            record_.was_on_air = false;
        }
        const bool keep = on_air || applicable_;
        if (keep != record_.was_on_air || dirty_) {
            record_.was_on_air = keep;
            save();
        }
    }

    // An order of a person to mute or stop ends the offer for this start.
    void cancel() {
        if (applicable_) {
            applicable_ = false;
            reason_ = "cancelled by an order";
        }
        record_.was_on_air = false;
        save();
    }

    // An orderly end of the program: the next start offers nothing.
    void clean_shutdown() {
        record_.clean_shutdown = true;
        save();
    }

    Offer advise(const ResumeConditions& now, std::int64_t now_s) {
        offered_ = false;
        if (taken_) {
            return {OfferState::Taken, "resumed by an order"};
        }
        if (!options_.resume_after_power_cut) {
            return {OfferState::Off, was_on_air_ ? "was on air when the power went" : "switched off"};
        }
        if (!applicable_) {
            return {OfferState::NotApplicable, reason_};
        }
        const char* refused = !now.no_fault                        ? "a fault is latched"
                              : !now.interlock_closed              ? "the interlock is open"
                              : now.lock != LocalOnlyLock::Clear   ? "local only"
                              : !now.peer_silent                   ? "the other unit is not confirmed silent"
                                                                   : nullptr;
        std::size_t recent = 0;
        for (const std::int64_t at : record_.attempts_s) {
            // A time ahead of now means the clock cannot be trusted: it counts.
            if (at > now_s || now_s - at < static_cast<std::int64_t>(options_.resume_window_s)) {
                ++recent;
            }
        }
        if (refused == nullptr && recent >= options_.resume_max) {
            refused = "resume limit reached";
        }
        const bool waiting = !now.ready || (now.needs_reference && !now.reference_ok);
        if (refused != nullptr || waiting) {
            good_since_ = -1;
            if (refused != nullptr) {
                return {OfferState::Refused, refused};
            }
            return {OfferState::Waiting, now.needs_reference && !now.reference_ok ? "waiting for the reference"
                                                                                 : "waiting for the conditions"};
        }
        if (good_since_ < 0 || now_s < good_since_) {
            good_since_ = now_s;
        }
        if (now_s - good_since_ < static_cast<std::int64_t>(options_.settle_s)) {
            return {OfferState::Waiting, "settling"};
        }
        offered_ = true;
        return {OfferState::Offered, "arm and activate to resume"};
    }

private:
    void save() { dirty_ = !store_.save({0, "", 0, encode_resume(record_)}); }

    ContinuityOptions options_;
    StateStore store_;
    ResumeRecord previous_;
    ResumeRecord record_;
    std::string reason_ = "not started";
    std::int64_t good_since_ = -1;
    bool damaged_ = false;
    bool was_on_air_ = false;
    bool applicable_ = false;
    bool offered_ = false;
    bool taken_ = false;
    bool dirty_ = false;
};

// What the other unit says of itself; it arrives over the network.
struct PeerReport {
    bool on_air = true;
    bool failed = false;
    bool muted_confirmed = false;
    bool local_only = true;
    std::uint32_t config_revision = 0;
};

// Own readings. Every default forbids.
struct StandbyConditions {
    bool ready = false;  // healthy, disarmed, every condition to arm met
    LocalOnlyLock lock = LocalOnlyLock::Unreadable;
    std::uint32_t config_revision = 0;  // of the copy of the configuration of the other unit held here
    bool switch_on_own_side = false;    // shared antenna: the changeover switch reads this side
    bool peer_signal_absent = false;    // separate antennas: the other one is not heard on air
    bool reference_ok = false;
    bool needs_reference = true;
};

// Watches the other unit and says when this one is offered to take over. It never moves a switch and never arms.
class StandbyWatch {
public:
    StandbyWatch(const ContinuityOptions& options, std::int64_t start_s) : options_(options), heard_s_(start_s) {}

    void report(const PeerReport& report, std::int64_t now_s) {
        report_ = report;
        heard_ = true;
        heard_s_ = now_s;
    }

    bool peer_lost(std::int64_t now_s) const {
        return now_s - heard_s_ >= static_cast<std::int64_t>(options_.peer_timeout_s);
    }

    // True when the other unit can be taken as silent: it says so, now, and confirmed by its own readings.
    bool peer_silent(std::int64_t now_s) const {
        return heard_ && !peer_lost(now_s) && !report_.on_air && report_.muted_confirmed;
    }

    // "PEER_LOST", "PEER_FAILED" or empty: an alarm also with the option off.
    std::string alarm(std::int64_t now_s) const {
        return peer_lost(now_s) ? "PEER_LOST" : report_.failed && heard_ ? "PEER_FAILED" : "";
    }

    Offer advise(const StandbyConditions& own, std::int64_t now_s) const {
        if (!options_.standby_unit) {
            return {OfferState::Off, "switched off"};
        }
        if (!heard_) {
            return {OfferState::Refused, "the other unit was never heard"};
        }
        const bool lost = peer_lost(now_s);
        const bool says_failed = !lost && report_.failed && !report_.on_air && report_.muted_confirmed;
        if (!lost && !says_failed) {
            return {OfferState::NotApplicable, "the other unit answers"};
        }
        const char* refused =
            own.lock != LocalOnlyLock::Clear || report_.local_only       ? "local only"
            : own.config_revision != report_.config_revision             ? "the copy of the configuration is old"
            : !options_.separate_antennas && !own.switch_on_own_side     ? "the changeover switch is on the other side"
            : options_.separate_antennas && lost && !own.peer_signal_absent ? "the other unit may still be on air"
            : own.needs_reference && !own.reference_ok                   ? "no reference"
            : !own.ready                                                 ? "this unit is not ready"
                                                                         : nullptr;
        if (refused != nullptr) {
            return {OfferState::Refused, refused};
        }
        return {OfferState::Offered, lost ? "the other unit does not answer" : "the other unit failed"};
    }

private:
    ContinuityOptions options_;
    PeerReport report_;
    std::int64_t heard_s_;
    bool heard_ = false;
};

}  // namespace synwave::control
