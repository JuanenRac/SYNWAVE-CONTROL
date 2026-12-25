// =============================================================================
// SYNWAVE - include/synwave/fpga_port.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The supervisor's end of the link: it asks for the state, gives the orders and sends the heartbeat. A state counts only
// while it is the answer just read; what is missing, late or odd reads as "no FPGA". How the lines travel is given by
// the caller: the sockets of the link program, or the service itself in a test (SIMULATION).
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>

#include "synwave/link_protocol.hpp"
#include "synwave/shared.hpp"

namespace synwave::control {

// What one read of the link said.
struct FpgaStatus {
    std::uint64_t boot_id = 0;
    std::string state;
    std::uint32_t fault_bits = 0;
    std::uint32_t generation = 0;
    bool rf_on = false;
    bool muted = false;
    bool clock_ok = false;
    bool heartbeat_seen = false;  // false while the FPGA says its watchdog is not fed

    bool armed() const { return state == shared::name(shared::CanonicalState::ArmedMuted) || on_air(); }
    bool on_air() const { return state == shared::name(shared::CanonicalState::TxActive); }
};

// An answer of the link to an order. `result` is "OK" only when the FPGA took it.
struct PortAnswer {
    std::string result = "NO_REPLY";
    LinkObject members;

    bool ok() const { return result == "OK"; }
    std::uint32_t number(const char* key) const {
        const auto value = link_number(members, key);
        return value && *value <= 0xFFFFFFFFull ? static_cast<std::uint32_t>(*value) : 0;
    }
};

class FpgaPort {
public:
    // One line out (without line feed) and its answer; nothing when there is none in time.
    using Exchange = std::function<std::optional<std::string>(const std::string&)>;
    using Beat = std::function<void(const BeatMessage&)>;

    // `session_id` is new on every start of the supervisor and never 0.
    FpgaPort(Exchange exchange, Beat beat, std::uint64_t session_id)
        : exchange_(std::move(exchange)), beat_(std::move(beat)), session_(session_id == 0 ? 1 : session_id),
          transaction_(static_cast<std::uint32_t>(session_id * 2654435761u)) {}

    // Reads the state; opens the session first when there is none or the FPGA was loaded again. A new session starts with
    // a disarm, so that nothing left armed by an earlier run stays so.
    std::optional<FpgaStatus> read() {
        PortAnswer answer = ask("link.state", "");
        std::uint64_t boot = link_number(answer.members, "boot_id").value_or(0);
        if (boot == 0) {
            open_ = false;
            return std::nullopt;
        }
        if (!open_ || boot != boot_ || answer.result == "NOT_READY") {
            open_ = false;
            disarm();
            if (!ask("session.open", ",\"host_session_id\":" + std::to_string(session_)).ok()) {
                return std::nullopt;
            }
            open_ = true;
            boot_ = boot;
            ++sessions_;
            answer = ask("link.state", "");
        }
        if (!answer.ok()) {
            return std::nullopt;
        }
        FpgaStatus out;
        out.boot_id = boot_;
        out.state = link_text(answer.members, "state");
        out.fault_bits = answer.number("fault_bits");
        out.generation = answer.number("generation");
        out.rf_on = answer.number("rf_on") != 0;
        out.muted = answer.number("muted") == 1;
        out.clock_ok = answer.number("clock_ok") == 1;
        out.heartbeat_seen = (answer.number("inhibit_reason") & 2u) == 0;
        generation_ = out.generation;
        return out;
    }

    // One beat with a new value. Sent only after a session is open; never repeated.
    void beat(std::uint64_t now_ns) {
        if (open_ && beat_) {
            counter_ = counter_ == 0xFFFFFFFFu ? 1 : counter_ + 1;
            beat_(encode_beat(counter_, now_ns, boot_));
        }
    }

    PortAnswer arm(std::uint32_t validity_ms) {
        return ask("engine.arm", member("txn", next()) + member("generation", generation_) + member("validity_ms", validity_ms));
    }
    PortAnswer activate(std::uint32_t arm_id) { return ask("tx.activate", member("txn", next()) + member("arm_id", arm_id)); }
    PortAnswer disarm() { return ask("engine.disarm", ""); }
    PortAnswer ceiling(std::uint32_t gain) { return ask("level_ceiling.set", member("txn", next()) + member("gain", gain)); }
    PortAnswer clear_fault(std::uint32_t fault_bits) {
        return ask("fault.clear", member("txn", next()) + member("fault_bits", fault_bits) + member("last_event", 0));
    }

    // Goes up with every session opened: what the FPGA keeps has to be sent again.
    std::uint32_t sessions() const { return sessions_; }

private:
    static std::string member(const char* name, std::uint64_t value) {
        return ",\"" + std::string(name) + "\":" + std::to_string(value);
    }

    std::uint32_t next() { return transaction_ = transaction_ == 0xFFFFFFFFu ? 1 : transaction_ + 1; }

    PortAnswer ask(const char* type, const std::string& members) {
        const std::string id = std::to_string(++asked_);
        const auto line = exchange_ ? exchange_("{\"v\":1,\"type\":\"" + std::string(type) + "\",\"id\":\"" + id + "\"" + members + "}")
                                    : std::nullopt;
        PortAnswer out;
        if (!line) {
            return out;
        }
        std::string_view text = *line;
        if (!text.empty() && text.back() == '\n') {
            text.remove_suffix(1);
        }
        auto parsed = parse_link_object(text);
        // An answer to another question is no answer.
        if (!parsed || link_text(*parsed, "v") != "1" || link_text(*parsed, "id") != id || link_text(*parsed, "type") != type) {
            return out;
        }
        out.result = link_text(*parsed, "result");
        out.members = std::move(*parsed);
        return out;
    }

    Exchange exchange_;
    Beat beat_;
    std::uint64_t session_;
    std::uint64_t boot_ = 0;
    std::uint64_t asked_ = 0;
    std::uint32_t transaction_;
    std::uint32_t generation_ = 0;
    std::uint32_t counter_ = 0;
    std::uint32_t sessions_ = 0;
    bool open_ = false;
};

}  // namespace synwave::control
