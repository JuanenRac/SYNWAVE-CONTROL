// =============================================================================
// SYNWAVE - tests/test_can_service.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The host end of the CAN bus against made-up modules: the frames of SYNWAVE-CORE, the permission, the faults and what
// the simulated supervisor does with the summary.
#include <deque>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "synwave/can_protocol_host.hpp"
#include "synwave/supervisor_console.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

struct Bus {
    std::deque<CanFrame> to_nodes;
    std::deque<CanFrame> to_host;
    std::vector<CanFrame> sent;  // everything the host sent
    std::vector<SimCanNode> nodes;
    CanService service;
    std::uint64_t now = 0;

    explicit Bus(const CanConfig& config, std::vector<SimCanNode> modules, const std::string& dir = {})
        : nodes(std::move(modules)), service(config, [this](const CanFrame& f) { to_nodes.push_back(f); sent.push_back(f); }, dir) {}

    void run(std::uint64_t ms, bool permit = false) {
        const CanService::Send reply = [this](const CanFrame& f) { to_host.push_back(f); };
        for (const std::uint64_t end = now + ms; now < end; now += 10) {
            if (permit && now % 100 == 0) {
                service.permit(true, 3, now);
            }
            for (SimCanNode& node : nodes) {
                node.step(now, reply);
            }
            for (; !to_host.empty(); to_host.pop_front()) {
                service.frame(to_host.front(), now);
            }
            service.step(now);
            for (; !to_nodes.empty(); to_nodes.pop_front()) {
                for (SimCanNode& node : nodes) {
                    node.receive(to_nodes.front(), reply);
                }
            }
        }
    }

    std::size_t count(std::uint16_t base) const {
        std::size_t n = 0;
        for (const CanFrame& f : sent) {
            n += f.base() == base ? 1 : 0;
        }
        return n;
    }
};

CanConfig amplifier_config() {
    CanConfig config;
    config.expected = {{1, 1}, {2, 1}};
    config.cooling_required = true;
    return config;
}

std::vector<SimCanNode> full_set() { return {{1, 1, 11}, {2, 1, 12}, {23, 48, 13}}; }

// The text after "name": in one line of the cases, up to the next comma, quote or brace.
std::string value_of(const std::string& line, const std::string& name) {
    const std::string key = "\"" + name + "\": ";
    std::size_t at = line.find(key);
    if (at == std::string::npos) {
        return {};
    }
    at += key.size() + (line[at + key.size()] == '"' ? 1 : 0);
    return line.substr(at, line.find_first_of(",\"}", at) - at);
}

bool the_frames_are_those_of_the_shared_cases() {
    struct Field { const char* message; const char* name; std::size_t at; std::size_t size; };
    const Field fields[] = {{"INHIBIT", "reason", 0, 1}, {"COMMAND", "order", 0, 1}, {"COMMAND", "counter", 1, 1},
                            {"COMMAND", "parameter", 2, 2}, {"COMMAND", "value", 4, 4}, {"COMMAND_ACK", "result", 2, 1},
                            {"HOST_HEARTBEAT", "counter", 0, 2}, {"HOST_HEARTBEAT", "flags", 3, 1},
                            {"NODE_HEARTBEAT", "counter", 0, 2}, {"NODE_HEARTBEAT", "state", 2, 1},
                            {"MEAS_FAN", "fan", 0, 1}, {"MEAS_FAN", "speed", 2, 2}, {"MEAS_FAN", "quality", 6, 1},
                            {"MEAS_FAN_SUPPLY", "voltage", 0, 2}, {"MEAS_FAN_SUPPLY", "quality", 6, 1},
                            {"ALARM", "severity", 2, 1}, {"ALARM", "flags", 3, 1}, {"CLAIM", "node_type", 6, 1}};
    const std::pair<const char*, std::uint16_t> bases[] = {
        {"ALARM", can::kAlarm}, {"INHIBIT", can::kInhibit}, {"COMMAND", can::kCommand},
        {"COMMAND_ACK", can::kCommandAck}, {"HOST_HEARTBEAT", can::kHostHeartbeat},
        {"NODE_HEARTBEAT", can::kNodeHeartbeat}, {"MEAS_FAN", can::kMeasFan},
        {"MEAS_FAN_SUPPLY", can::kMeasFanSupply}, {"CLAIM", can::kClaim}};
    std::ifstream file(SYNWAVE_TEST_DIR "/can_cases.json");
    CHECK(static_cast<bool>(file));
    int checked = 0;
    for (std::string line; std::getline(file, line);) {
        const std::string message = value_of(line, "message");
        for (const auto& [name, base] : bases) {
            if (message != name) {
                continue;
            }
            CanFrame frame;
            frame.id = static_cast<std::uint16_t>(std::stoul(value_of(line, "id"), nullptr, 16));
            const std::string data = value_of(line, "data");
            CHECK(data.size() == 16);
            for (std::size_t i = 0; i < 8; ++i) {
                frame.data[i] = static_cast<std::uint8_t>(std::stoul(data.substr(2 * i, 2), nullptr, 16));
            }
            CHECK(frame.base() == base);
            CHECK(frame.address() == std::stoul(value_of(line, "address")));
            for (const Field& field : fields) {
                const std::string expected = value_of(line, field.name);
                if (message == field.message && !expected.empty()) {
                    CHECK(frame.get(field.at, field.size) == std::stoull(expected));
                    ++checked;
                }
            }
        }
    }
    CHECK(checked >= 15);
    return true;
}

bool a_full_set_is_ready_after_discovery() {
    Bus bus(amplifier_config(), full_set());
    CHECK(bus.service.summary().state == CanState::Listening);
    CHECK(!bus.service.summary().pa_ready);
    bus.run(500);
    CHECK(bus.service.summary().state == CanState::Discovering);
    bus.run(3000);
    const CanSummary s = bus.service.summary();
    CHECK(s.state == CanState::Online);
    CHECK(s.pa_ready && s.cooling_ok && s.fan_board_present && s.fan_supply_ok);
    CHECK(s.fans_failed == 0 && s.nodes == 3 && s.unexpected == 0);
    return true;
}

bool a_lost_module_and_stopped_fans_are_told_apart() {
    Bus bus(amplifier_config(), full_set());
    bus.run(3500);
    bus.nodes[2].stopped_fans = 1;
    bus.run(1000);
    CHECK(bus.service.summary().fans_failed == 1 && bus.service.summary().cooling_ok);
    bus.nodes[2].stopped_fans = 2;
    bus.run(1000);
    CHECK(!bus.service.summary().cooling_ok && bus.service.summary().pa_ready);
    bus.nodes[0].silent = true;
    bus.run(500);
    CHECK(!bus.service.summary().pa_ready);
    CHECK(bus.service.summary().state == CanState::Degraded);
    bus.nodes[2].silent = true;
    bus.run(500);
    CHECK(!bus.service.summary().fan_board_present && !bus.service.summary().cooling_ok);
    return true;
}

bool a_repeated_address_or_a_wrong_type_never_reads_ready() {
    auto modules = full_set();
    modules.push_back({1, 1, 99});
    Bus twice(amplifier_config(), modules);
    twice.run(4000);
    CHECK(twice.service.summary().conflicts == 1 && !twice.service.summary().pa_ready);
    auto wrong = full_set();
    wrong[1].type = 2;
    Bus other(amplifier_config(), wrong);
    other.run(4000);
    CHECK(!other.service.summary().pa_ready);
    return true;
}

bool the_heartbeat_needs_a_fresh_permission() {
    Bus bus(amplifier_config(), full_set());
    bus.run(3500);
    CHECK(bus.count(can::kHostHeartbeat) == 0);
    bus.run(1000, true);
    CHECK(bus.count(can::kHostHeartbeat) >= 8);
    CHECK(bus.count(can::kInhibit) == 0);
    const std::size_t beats = bus.count(can::kHostHeartbeat);
    bus.run(1000);  // the supervisor goes quiet
    CHECK(bus.count(can::kInhibit) == 3);
    CHECK(bus.count(can::kHostHeartbeat) <= beats + 2);
    const std::size_t after = bus.count(can::kHostHeartbeat);
    bus.run(1000);
    CHECK(bus.count(can::kHostHeartbeat) == after && bus.count(can::kInhibit) == 3);
    return true;
}

bool an_order_is_read_back_or_the_node_is_lost() {
    Bus bus(amplifier_config(), full_set());
    bus.run(3500);
    CHECK(bus.service.command("c1", 1, 1, 0, 2, bus.now));
    CHECK(!bus.service.command("c2", 1, 1, 0, 2, bus.now));  // one open per node
    bus.run(100);
    CHECK(bus.service.last_command() == "c1" && bus.service.last_result() == 0);
    bus.nodes[0].deaf = true;
    const std::size_t sent = bus.count(can::kCommand);
    CHECK(bus.service.command("c3", 1, 1, 0, 2, bus.now));
    bus.run(160);
    CHECK(bus.count(can::kCommand) == sent + 3);
    CHECK(bus.service.last_command() == "c3" && bus.service.last_result() == -1);
    CHECK(!bus.service.command("c4", 9, 1, 0, 2, bus.now));
    return true;
}

bool bus_off_forgets_everything_until_found_again() {
    Bus bus(amplifier_config(), full_set());
    bus.run(3500);
    bus.service.bus_off();
    CHECK(bus.service.summary().state == CanState::BusOff);
    CHECK(!bus.service.summary().pa_ready && !bus.service.summary().cooling_ok);
    bus.service.bus_recovered();
    bus.run(4000);
    CHECK(bus.service.summary().state == CanState::Online);
    return true;
}

bool without_interface_or_profile_it_says_so() {
    CanConfig off = amplifier_config();
    off.enabled = false;
    Bus none(off, full_set());
    none.run(4000);
    CHECK(none.service.summary().state == CanState::Disabled && !none.service.summary().pa_ready);
    CHECK(none.sent.empty());
    Bus empty(CanConfig{}, {});
    empty.run(4000);
    CHECK(empty.service.summary().state == CanState::Listening && empty.service.summary().cooling_ok);
    return true;
}

bool fan_hours_survive_a_restart_and_a_damaged_record_is_unknown() {
    const auto dir = std::filesystem::temp_directory_path() / "synwave_can_hours";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    {
        CanService service(amplifier_config(), [](const CanFrame&) {}, dir.string());
        SimCanNode board{23, 48, 13};
        for (std::uint64_t now = 0; now <= 2 * 3600'000; now += 1000) {
            board.step(now, [&](const CanFrame& f) { service.frame(f, now); });
            service.step(now);
        }
        service.flush();
    }
    CanService again(amplifier_config(), [](const CanFrame&) {}, dir.string());
    CHECK(again.fan_hours(0) && *again.fan_hours(0) >= 1);
    std::ofstream(dir / "fans.a") << "broken";
    std::ofstream(dir / "fans.b") << "broken";
    CanService damaged(amplifier_config(), [](const CanFrame&) {}, dir.string());
    CHECK(!damaged.fan_hours(0));
    return true;
}

bool a_line_of_the_socket_orders_only_with_the_right() {
    Bus bus(amplifier_config(), full_set());
    bus.run(3500);
    const std::string permit = "{\"v\":1,\"type\":\"can.permit\",\"bias_allowed\":false,\"equipment_state\":3}";
    CHECK(answer_can_line(bus.service, permit, false, bus.now).find("read only") != std::string::npos);
    CHECK(answer_can_line(bus.service, permit, true, bus.now).find("\"pa_ready\":true") != std::string::npos);
    CHECK(answer_can_line(bus.service, "{\"v\":1,\"type\":\"can.summary.get\"}", false, bus.now).find("ONLINE") !=
          std::string::npos);
    CHECK(answer_can_line(bus.service, "{\"v\":1,\"type\":\"can.command\",\"command_id\":\"x\",\"address\":1,"
                                       "\"order\":99,\"parameter\":0,\"value\":0}", true, bus.now)
              .find("REJECTED") != std::string::npos);
    CHECK(answer_can_line(bus.service, "not json", true, bus.now).find("REJECTED") != std::string::npos);
    return true;
}

bool the_supervisor_needs_the_summary_to_arm_and_latches_when_it_goes() {
    Bus bus(amplifier_config(), full_set());
    TxLimits limits;
    CHECK(load_tx_limits(SYNWAVE_TEST_DIR "/transmitter_limits_example.cfg", limits));
    SimulatedSupervisor supervisor(limits);
    supervisor.require_ceiling(false);
    bool link = true;
    supervisor.attach_can([&](const std::string& line) -> std::optional<std::string> {
        if (!link) {
            return std::nullopt;
        }
        std::string answer = answer_can_line(bus.service, line, true, bus.now);
        answer.pop_back();  // as the socket client gives it, without its line feed
        return answer;
    });
    supervisor.step(0);
    CHECK(supervisor.command("arm").find("PA_READY") != std::string::npos);
    for (int i = 0; i < 400; ++i) {
        bus.run(10);
        supervisor.step(bus.now);
    }
    CHECK(supervisor.command("arm").find("ARMED_MUTED") != std::string::npos);
    CHECK(bus.count(can::kHostHeartbeat) > 0);
    link = false;
    for (int i = 0; i < 100; ++i) {
        bus.run(10);
        supervisor.step(bus.now);
    }
    CHECK(supervisor.state_line().find("FAULT_LATCHED") != std::string::npos);
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"the frames are those of the shared cases", the_frames_are_those_of_the_shared_cases},
        {"a full set is ready after discovery", a_full_set_is_ready_after_discovery},
        {"a lost module and stopped fans are told apart", a_lost_module_and_stopped_fans_are_told_apart},
        {"a repeated address or a wrong type never reads ready", a_repeated_address_or_a_wrong_type_never_reads_ready},
        {"the heartbeat needs a fresh permission", the_heartbeat_needs_a_fresh_permission},
        {"an order is read back or the node is lost", an_order_is_read_back_or_the_node_is_lost},
        {"bus off forgets everything until found again", bus_off_forgets_everything_until_found_again},
        {"without interface or profile it says so", without_interface_or_profile_it_says_so},
        {"fan hours survive a restart", fan_hours_survive_a_restart_and_a_damaged_record_is_unknown},
        {"the socket orders only with the right", a_line_of_the_socket_orders_only_with_the_right},
        {"the supervisor needs the summary", the_supervisor_needs_the_summary_to_arm_and_latches_when_it_goes},
    });
}
