// =============================================================================
// SYNWAVE - include/synwave/link_service.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// What the link program does, apart from its sockets: the frames to the FPGA (session, sequence, retries) behind the
// line contract of the supervisor, and the heartbeat it passes on. It decides nothing about arming: it carries the
// orders of the supervisor and says what the FPGA answered. It never repeats a heartbeat or an order on its own.
// Runs against any FpgaDevice; only the simulated one exists (SIMULATION).
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "synwave/fpga_device.hpp"
#include "synwave/link_protocol.hpp"
#include "synwave/shared.hpp"

namespace synwave::control {

class LinkService {
public:
    static constexpr int kTries = 3;

    explicit LinkService(FpgaDevice& device) : device_(device) {}

    // One request line without its line feed; the answer with it. `may_order` is false for a client that may only read.
    std::string handle(std::string_view line, bool may_order) {
        const auto request = parse_link_object(line);
        if (!request || link_text(*request, "v") != "1" || link_text(*request, "type").empty()) {
            return reply("", "", "BAD_REQUEST");
        }
        const std::string type = link_text(*request, "type");
        const std::string id = link_text(*request, "id");
        if (id.size() > 32 || type.size() > 32 || id.find('\\') != std::string::npos || type.find('\\') != std::string::npos) {
            return reply("", "", "BAD_REQUEST");
        }
        if (type == "link.state") {
            return state_line(id);
        }
        // Taking the RF off is taken from whoever may talk to this socket.
        if (type == "engine.disarm") {
            return reply(type, id, disarm() ? "OK" : "NO_REPLY");
        }
        if (!may_order) {
            return reply(type, id, "FORBIDDEN");
        }
        const auto number = [&](const char* key) { return link_number(*request, key); };
        if (type == "session.open") {
            const auto session = number("host_session_id");
            return session && *session != 0 ? open_session(id, *session) : reply(type, id, "BAD_REQUEST");
        }
        const auto txn = number("txn");
        const auto narrow = [&](const char* key) {
            const auto value = number(key);
            return value && *value <= 0xFFFFFFFFull ? value : std::nullopt;
        };
        if (type == "engine.arm") {
            const auto generation = narrow("generation");
            const auto validity = narrow("validity_ms");
            if (!narrow("txn") || !generation || !validity) {
                return reply(type, id, "BAD_REQUEST");
            }
            std::vector<std::uint8_t> payload(8, 0);
            put_le(payload, 0, *validity, 4);
            return order(type, id, frame::Message::EngineArmRequest, frame::Message::EngineArmReply,
                         static_cast<std::uint32_t>(*txn), static_cast<std::uint32_t>(*generation), payload,
                         {{"arm_id", 20}, {"causes", 24}});
        }
        if (type == "tx.activate") {
            const auto arm_id = narrow("arm_id");
            if (!narrow("txn") || !arm_id) {
                return reply(type, id, "BAD_REQUEST");
            }
            std::vector<std::uint8_t> payload(4, 0);
            put_le(payload, 0, *arm_id, 4);
            return order(type, id, frame::Message::TxActivateRequest, frame::Message::TxActivateReply,
                         static_cast<std::uint32_t>(*txn), generation_, payload, {{"causes", 20}});
        }
        if (type == "level_ceiling.set") {
            const auto gain = narrow("gain");
            if (!narrow("txn") || !gain) {
                return reply(type, id, "BAD_REQUEST");
            }
            std::vector<std::uint8_t> payload(8, 0);
            put_le(payload, 0, *gain, 4);
            return order(type, id, frame::Message::LevelCeilingSetRequest, frame::Message::LevelCeilingSetReply,
                         static_cast<std::uint32_t>(*txn), generation_, payload, {{"stored", 20}});
        }
        if (type == "fault.clear") {
            const auto bits = narrow("fault_bits");
            const auto last = narrow("last_event");
            if (!narrow("txn") || !bits || !last) {
                return reply(type, id, "BAD_REQUEST");
            }
            std::vector<std::uint8_t> payload(8, 0);
            put_le(payload, 0, *bits, 4);
            put_le(payload, 4, *last, 4);
            return order(type, id, frame::Message::FaultClearRequest, frame::Message::FaultClearReply,
                         static_cast<std::uint32_t>(*txn), generation_, payload, {{"fault_bits", 20}});
        }
        return reply(type, id, "NOT_IMPLEMENTED");
    }

    // The heartbeat of the supervisor: written only when it is whole, recent and for the FPGA that is there.
    bool beat(std::span<const std::uint8_t> bytes, std::uint64_t now_ns) {
        const auto message = decode_beat(bytes);
        if (!message || message->sent_ns > now_ns || now_ns - message->sent_ns >= kBeatMaxAgeNs ||
            message->boot_id != device_.info().boot_id || device_.heartbeat(message->counter) != LinkStatus::Ok) {
            ++dropped_beats_;
            return false;
        }
        return true;
    }

    // Takes the RF off; it needs no session and is never refused by this end.
    bool disarm() {
        std::vector<std::uint8_t> payload(4, 0);
        std::vector<std::uint8_t> answered;
        return exchange(frame::Message::EngineDisarm, frame::Message::EngineDisarmAck, 0, generation_, payload, answered);
    }

    // The client that gave the orders has gone: nothing stays armed for it.
    void orders_lost() {
        session_ = 0;
        disarm();
    }

    std::uint32_t dropped_beats() const { return dropped_beats_; }

private:
    struct Field {
        const char* name;
        std::size_t at;
    };

    static std::string reply(std::string_view type, std::string_view id, std::string_view result,
                             const std::string& more = {}) {
        return "{\"v\":1,\"type\":\"" + std::string(type) + "\",\"id\":\"" + std::string(id) + "\",\"result\":\"" +
               std::string(result) + "\"" + more + "}\n";
    }

    static std::string member(const char* name, std::uint64_t value) {
        return ",\"" + std::string(name) + "\":" + std::to_string(value);
    }

    // Sends and waits for its answer, up to three times with the same transaction. Old answers are thrown away first.
    bool exchange(frame::Message type, frame::Message expected, std::uint32_t transaction, std::uint32_t generation,
                  const std::vector<std::uint8_t>& payload, std::vector<std::uint8_t>& answered) {
        std::vector<std::uint8_t> bytes;
        while (device_.receive_frame(bytes) == LinkStatus::Ok) {
        }
        for (int attempt = 0; attempt < kTries; ++attempt) {
            Frame out;
            out.type = static_cast<std::uint16_t>(type);
            out.flags = attempt == 0 ? 0 : frame::kFlagRetry;
            out.sequence = ++sequence_;
            out.transaction_id = transaction;
            out.boot_id = device_.info().boot_id;
            out.generation = generation;
            out.payload = payload;
            if (device_.send_frame(pack_frame(out)) != LinkStatus::Ok || device_.receive_frame(bytes) != LinkStatus::Ok) {
                continue;
            }
            const Decoded in = decode_frame(bytes);
            if (in.result != frame::Result::Ok || in.frame.payload.size() < 20 || in.frame.transaction_id != transaction ||
                (in.frame.type != static_cast<std::uint16_t>(expected) &&
                 in.frame.type != static_cast<std::uint16_t>(frame::Message::Nack))) {
                continue;
            }
            answered = in.frame.payload;
            generation_ = in.frame.generation;
            return true;
        }
        return false;
    }

    static std::string result_name(const std::vector<std::uint8_t>& payload) {
        return frame::name(static_cast<frame::Result>(get_le(payload, 0, 2)));
    }

    std::string order(const std::string& type, const std::string& id, frame::Message message, frame::Message expected,
                      std::uint32_t transaction, std::uint32_t generation, const std::vector<std::uint8_t>& payload,
                      std::initializer_list<Field> fields) {
        if (session_ == 0) {
            return reply(type, id, "NOT_READY");
        }
        std::vector<std::uint8_t> answered;
        if (!exchange(message, expected, transaction, generation, payload, answered)) {
            return reply(type, id, "NO_REPLY");
        }
        std::string more;
        for (const Field& field : fields) {
            if (answered.size() >= field.at + 4) {
                more += member(field.name, get_le(answered, field.at, 4));
            }
        }
        return reply(type, id, result_name(answered), more);
    }

    std::string open_session(const std::string& id, std::uint64_t session) {
        std::vector<std::uint8_t> payload(24, 0);
        put_le(payload, 4, frame::kMaxPayloadBytes, 4);
        put_le(payload, 8, session, 8);
        std::vector<std::uint8_t> answered;
        if (!exchange(frame::Message::Hello, frame::Message::HelloAck, 0, 0, payload, answered) || answered.size() < 48 ||
            get_le(answered, 0, 2) != 0) {
            session_ = 0;
            return reply("session.open", id, "NO_REPLY");
        }
        session_ = session;
        return reply("session.open", id, "OK",
                     member("watchdog_ms", get_le(answered, 40, 4)) + member("fault_bits", get_le(answered, 44, 4)));
    }

    // Read from the FPGA now. Without an answer it says only that the link is down: nothing old is passed on.
    std::string state_line(const std::string& id) {
        std::vector<std::uint8_t> answered;
        const std::uint64_t boot = device_.info().boot_id;
        const std::string common = member("boot_id", boot) + member("dropped_beats", dropped_beats_);
        if (session_ == 0) {
            return reply("link.state", id, "NOT_READY", common);
        }
        if (!exchange(frame::Message::GetStatus, frame::Message::StatusReply, 0, generation_, {}, answered) ||
            answered.size() < 56 || get_le(answered, 0, 2) != 0) {
            return reply("link.state", id, "NO_REPLY", common);
        }
        const auto state = static_cast<shared::CanonicalState>(get_le(answered, 20, 4));
        return reply("link.state", id, "OK",
                     common + ",\"state\":\"" + shared::name(state) + "\"" + member("rf_on", get_le(answered, 24, 4)) +
                         member("fault_bits", get_le(answered, 28, 4)) + member("inhibit_reason", get_le(answered, 32, 4)) +
                         member("muted", get_le(answered, 36, 4)) + member("clock_ok", get_le(answered, 40, 4)) +
                         member("generation", generation_));
    }

    FpgaDevice& device_;
    std::uint64_t session_ = 0;
    std::uint32_t sequence_ = 0;
    std::uint32_t generation_ = 0;
    std::uint32_t dropped_beats_ = 0;
};

}  // namespace synwave::control
