// =============================================================================
// SYNWAVE - include/synwave/can_protocol_host.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// One line of can.sock (docs/CAN_HOST.md). Only the connection that has the right to order may permit, inhibit or send
// a command; anybody may read the summary.
#pragma once

#include <cstdint>
#include <string>

#include "synwave/can_service.hpp"
#include "synwave/link_protocol.hpp"

namespace synwave::control {

inline std::string answer_can_line(CanService& service, const std::string& line, bool orders, std::uint64_t now_ms) {
    const auto rejected = [](const char* why) {
        return "{\"v\":1,\"outcome\":\"REJECTED\",\"reason\":\"" + std::string(why) + "\"}\n";
    };
    const auto object = parse_link_object(line);
    if (!object || link_text(*object, "v") != "1") {
        return rejected("not a version 1 request");
    }
    const std::string type = link_text(*object, "type");
    const auto number = [&](const char* key, std::uint64_t most) {
        auto value = link_number(*object, key);
        if (value && *value > most) {
            value.reset();
        }
        return value;
    };
    if (type == "can.summary.get") {
        return can_summary_line(service.summary()) + "\n";
    }
    if (type != "can.permit" && type != "can.inhibit" && type != "can.command") {
        return rejected("unknown type");
    }
    if (!orders) {
        return rejected("read only");
    }
    if (type == "can.permit") {
        const std::string bias = link_text(*object, "bias_allowed");
        const auto state = number("equipment_state", 255);
        if ((bias != "true" && bias != "false") || !state) {
            return rejected("bias_allowed and equipment_state are needed");
        }
        service.permit(bias == "true", static_cast<std::uint8_t>(*state), now_ms);
        return can_summary_line(service.summary()) + "\n";
    }
    if (type == "can.inhibit") {
        service.inhibit(static_cast<std::uint8_t>(number("reason", 255).value_or(0)));
        return can_summary_line(service.summary()) + "\n";
    }
    const std::string id = link_text(*object, "command_id");
    const auto address = number("address", 30);
    const auto order = number("order", can::kOrderRequestClaim);
    const auto parameter = number("parameter", 0xFFFF);
    const auto value = number("value", 0xFFFFFFFFull);
    if (id.empty() || !address || !order || !parameter || !value) {
        return rejected("command_id, address, order, parameter and value are needed");
    }
    return service.command(id, static_cast<std::uint8_t>(*address), static_cast<std::uint8_t>(*order),
                           static_cast<std::uint16_t>(*parameter), static_cast<std::uint32_t>(*value), now_ms)
               ? std::string("{\"v\":1,\"outcome\":\"ACCEPTED\"}\n")
               : rejected("unknown node, or it has an order open");
}

}  // namespace synwave::control
