// =============================================================================
// SYNWAVE - include/synwave/can_service.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The logic of the host end of the CAN bus (synwave-can, docs/CAN_HOST.md): the nodes seen, what they add up to for the
// supervisor (can.summary), the heartbeat that goes out only while the supervisor permits it, the orders to a node and
// the running hours of the fans. It decides neither to bias nor to arm, and it protects nothing: every module has its
// own hardware cut. The frames are those of schemas/catalog/can.json of SYNWAVE-CORE. SIMULATED: no bus is opened.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "synwave/fan_service.hpp"
#include "synwave/state_store.hpp"

namespace synwave::control {

struct CanFrame {
    std::uint16_t id = 0;  // class << 8 | message << 5 | address
    std::array<std::uint8_t, 8> data{};

    std::uint16_t base() const { return static_cast<std::uint16_t>(id & ~0x1Fu); }
    std::uint8_t address() const { return static_cast<std::uint8_t>(id & 0x1Fu); }
    std::uint64_t get(std::size_t at, std::size_t size) const {
        std::uint64_t value = 0;
        for (std::size_t i = 0; i < size && at + i < data.size(); ++i) {
            value |= static_cast<std::uint64_t>(data[at + i]) << (8 * i);
        }
        return value;
    }
    void put(std::size_t at, std::size_t size, std::uint64_t value) {
        for (std::size_t i = 0; i < size && at + i < data.size(); ++i) {
            data[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
        }
    }
};

namespace can {

inline constexpr std::uint16_t kAlarm = 0x000, kInhibit = 0x100, kCommand = 0x120, kCommandAck = 0x140,
                               kHostHeartbeat = 0x200, kNodeHeartbeat = 0x220, kMeasFan = 0x3A0,
                               kMeasFanSupply = 0x3C0, kClaim = 0x400;
inline constexpr std::uint8_t kOrderRequestClaim = 12;
inline constexpr std::uint8_t kFanBoard = 48;
inline constexpr std::uint8_t kFanBoardAddress = 23;

inline CanFrame frame(std::uint16_t base, std::uint8_t address) {
    CanFrame out;
    out.id = static_cast<std::uint16_t>(base | (address & 0x1F));
    return out;
}

}  // namespace can

inline constexpr std::size_t kCanFans = 6;
inline constexpr std::uint64_t kCanBeatEveryMs = 100;
inline constexpr std::uint64_t kCanPermitFreshMs = 200;
inline constexpr std::uint64_t kCanClaimAskMs = 10'000;
inline constexpr std::uint64_t kCanDiscoverMs = 3000;
inline constexpr std::uint64_t kCanAnswerMs = 50;
inline constexpr int kCanTries = 3;
inline constexpr std::uint64_t kCanMeasureFreshMs = 3000;

struct CanExpected {
    std::uint8_t address = 0;
    std::uint8_t type = 0;  // 1 to 5 amplifier and driver, 32 power supply, 48 fan board
};

struct CanConfig {
    bool enabled = true;  // false: no interface
    std::vector<CanExpected> expected;
    bool cooling_required = false;
    std::uint64_t node_timeout_ms = 300;  // TBD by measurement
    std::uint32_t supply_min_raw = 4000;  // 10 mV; proposed window of the 48 V of the fans
    std::uint32_t supply_max_raw = 5600;
};

enum class CanState { Disabled, Listening, Discovering, Online, Degraded, BusOff };

inline const char* can_state_name(CanState state) {
    switch (state) {
        case CanState::Disabled: return "DISABLED";
        case CanState::Listening: return "LISTENING";
        case CanState::Discovering: return "DISCOVERING";
        case CanState::Online: return "ONLINE";
        case CanState::Degraded: return "DEGRADED";
        case CanState::BusOff: return "BUS_OFF";
    }
    return "?";
}

struct CanSummary {
    CanState state = CanState::Disabled;
    bool pa_ready = false;
    bool cooling_ok = false;
    int fans_failed = 0;
    bool fan_supply_ok = false;
    bool fan_board_present = false;
    int nodes = 0;
    int unexpected = 0;
    int conflicts = 0;
    int worst_alarm = -1;  // severity 0 to 3, -1 none
};

inline std::string can_summary_line(const CanSummary& s) {
    const auto word = [](bool value) { return std::string(value ? "true" : "false"); };
    return "{\"v\":1,\"type\":\"can.summary\",\"state\":\"" + std::string(can_state_name(s.state)) +
           "\",\"pa_ready\":" + word(s.pa_ready) + ",\"cooling_ok\":" + word(s.cooling_ok) +
           ",\"fans_failed\":" + std::to_string(s.fans_failed) + ",\"fan_supply_ok\":" + word(s.fan_supply_ok) +
           ",\"fan_board_present\":" + word(s.fan_board_present) + ",\"nodes\":" + std::to_string(s.nodes) +
           ",\"unexpected\":" + std::to_string(s.unexpected) + ",\"conflicts\":" + std::to_string(s.conflicts) +
           ",\"worst_alarm\":\"" + std::to_string(s.worst_alarm) + "\",\"simulated\":true}";
}

class CanService {
public:
    using Send = std::function<void(const CanFrame&)>;

    // `state_dir` empty: the fan hours are not kept.
    CanService(const CanConfig& config, Send send, const std::string& state_dir = {})
        : config_(config), send_(std::move(send)), fans_(kCanFans) {
        if (!state_dir.empty()) {
            store_.emplace(state_dir, "fans");
            StoredState stored;
            const LoadStatus status = store_->load(stored);
            if (status == LoadStatus::Loaded) {
                fans_.restore(stored.document);
            } else if (status == LoadStatus::Damaged) {
                fans_.forget();
            }
        }
    }

    void frame(const CanFrame& in, std::uint64_t now_ms) {
        if (!config_.enabled || bus_off_ || in.address() == 31 || in.address() == 0) {
            return;
        }
        const std::uint8_t address = in.address();
        if (in.base() == can::kClaim) {
            claim(address, in.get(0, 6), static_cast<std::uint8_t>(in.get(6, 1)), now_ms);
            return;
        }
        const auto found = nodes_.find(address);
        if (found == nodes_.end()) {
            return;  // nothing is taken from a node that has not said who it is
        }
        Node& node = found->second;
        if (in.base() == can::kNodeHeartbeat) {
            const auto counter = static_cast<std::uint16_t>(in.get(0, 2));
            if (!node.beaten || counter != node.counter) {  // a repeated counter is not a sign of life
                node.beaten = true;
                node.counter = counter;
                node.beat_at = now_ms;
                node.state = static_cast<std::uint8_t>(in.get(2, 1));
            }
        } else if (in.base() == can::kAlarm) {
            const int severity = static_cast<int>(in.get(2, 1));
            node.alarm = (in.get(3, 1) & 4) != 0 && severity <= 3 ? severity : -1;
        } else if (in.base() == can::kMeasFan && address == can::kFanBoardAddress) {
            const auto fan = static_cast<std::size_t>(in.get(0, 1));
            if (fan >= 1 && fan <= kCanFans) {
                const bool read = (in.get(6, 1) & 2) != 0;  // the quality bit of the speed
                speed_[fan - 1] = {read ? static_cast<std::uint32_t>(in.get(2, 2)) : 0, now_ms, true};
            }
        } else if (in.base() == can::kMeasFanSupply && address == can::kFanBoardAddress) {
            const auto raw = static_cast<std::uint32_t>(in.get(0, 2));
            supply_ = {(in.get(6, 1) & 1) != 0 ? raw : 0, now_ms, true};
        } else if (in.base() == can::kCommandAck && node.order && in.get(0, 1) == node.order->frame.get(0, 1) &&
                   in.get(1, 1) == node.order->frame.get(1, 1)) {
            last_result_ = static_cast<int>(in.get(2, 1));
            last_command_ = node.order->id;
            node.order.reset();
        }
    }

    // The permission of the supervisor. It is good for 200 ms.
    void permit(bool bias_allowed, std::uint8_t equipment_state, std::uint64_t now_ms) {
        permitted_ = true;
        permit_at_ = now_ms;
        bias_ = bias_allowed;
        equipment_state_ = equipment_state;
    }

    void inhibit(std::uint8_t reason) {
        permitted_ = false;
        beating_ = false;
        send_inhibit(reason);
    }

    // One order to one node at a time. False: unknown node, or it still has one open.
    bool command(const std::string& command_id, std::uint8_t address, std::uint8_t order, std::uint16_t parameter,
                 std::uint32_t value, std::uint64_t now_ms) {
        const auto found = nodes_.find(address);
        if (bus_off_ || found == nodes_.end() || found->second.order) {
            return false;
        }
        CanFrame out = can::frame(can::kCommand, address);
        out.put(0, 1, order);
        out.put(1, 1, ++counter_);
        out.put(2, 2, parameter);
        out.put(4, 4, value);
        found->second.order = OpenOrder{out, command_id, now_ms, 1};
        send_(out);
        return true;
    }
    int last_result() const { return last_result_; }  // the result of the node; -1: no answer
    const std::string& last_command() const { return last_command_; }

    // The controller left the bus: everything is forgotten and has to be found again.
    void bus_off() {
        bus_off_ = true;
        permitted_ = false;
        beating_ = false;
        nodes_.clear();
        speed_ = {};
        supply_ = {};
    }
    void bus_recovered() {
        bus_off_ = false;
        first_claim_.reset();
        asked_.reset();
    }

    void step(std::uint64_t now_ms) {
        const std::uint64_t elapsed = stepped_ && now_ms > now_ ? now_ms - now_ : 0;
        stepped_ = true;
        now_ = now_ms;
        if (!config_.enabled || bus_off_) {
            return;
        }
        if (nodes_.empty() && (!asked_ || now_ - *asked_ >= kCanClaimAskMs)) {
            asked_ = now_;
            CanFrame ask = can::frame(can::kCommand, 0);
            ask.put(0, 1, can::kOrderRequestClaim);
            ask.put(1, 1, ++counter_);
            send_(ask);
        }
        beat();
        for (auto& [address, node] : nodes_) {
            if (node.order && now_ - node.order->sent_at >= kCanAnswerMs) {
                if (node.order->tries >= kCanTries) {
                    last_result_ = -1;  // no answer: the node is taken as lost
                    last_command_ = node.order->id;
                    node.order.reset();
                    node.beaten = false;
                } else {
                    ++node.order->tries;
                    node.order->sent_at = now_;
                    send_(node.order->frame);
                }
            }
        }
        FanReadings rpm(kCanFans);
        for (std::size_t i = 0; i < kCanFans; ++i) {
            if (fresh(speed_[i])) {
                rpm[i] = speed_[i].value;
            }
        }
        fans_.advance(elapsed, rpm, false);
        keep(false);
    }

    void flush() { keep(true); }

    std::optional<std::uint64_t> fan_hours(std::size_t fan) const { return fans_.hours(fan); }

    CanSummary summary() const {
        CanSummary s;
        if (!config_.enabled) {
            s.cooling_ok = !config_.cooling_required;
            return s;
        }
        if (bus_off_) {
            s.state = CanState::BusOff;
            return s;
        }
        for (const auto& [address, node] : nodes_) {
            s.nodes += 1;
            s.conflicts += node.conflict ? 1 : 0;
            s.worst_alarm = node.alarm > s.worst_alarm ? node.alarm : s.worst_alarm;
            bool wanted = node.type == can::kFanBoard;  // a fan board that was not asked for is used, not a stranger
            for (const CanExpected& one : config_.expected) {
                wanted = wanted || one.address == address;
            }
            s.unexpected += wanted ? 0 : 1;
        }
        bool amplifiers = false;
        bool pa_ready = true;
        bool all_present = true;
        for (const CanExpected& one : config_.expected) {
            const Node* node = healthy(one);
            all_present = all_present && node != nullptr;
            if (one.type >= 1 && one.type <= 5) {
                amplifiers = true;
                pa_ready = pa_ready && node != nullptr && node->state >= 2 && node->state <= 5;
            }
        }
        s.pa_ready = amplifiers && pa_ready;
        const auto board = nodes_.find(can::kFanBoardAddress);
        s.fan_board_present = board != nodes_.end() && alive(board->second) && board->second.type == can::kFanBoard &&
                              !board->second.conflict;
        if (s.fan_board_present) {
            for (const Measure& speed : speed_) {
                s.fans_failed += fresh(speed) && speed.value > 0 ? 0 : 1;
            }
            s.fan_supply_ok = fresh(supply_) && supply_.value >= config_.supply_min_raw &&
                              supply_.value <= config_.supply_max_raw;
            s.cooling_ok = s.fans_failed < 2 && s.fan_supply_ok;
        } else {
            s.cooling_ok = !config_.cooling_required;
            all_present = all_present && !config_.cooling_required;
        }
        if (nodes_.empty()) {
            s.state = CanState::Listening;
        } else if (first_claim_ && now_ - *first_claim_ < kCanDiscoverMs) {
            s.state = CanState::Discovering;
        } else {
            s.state = all_present && s.conflicts == 0 ? CanState::Online : CanState::Degraded;
        }
        return s;
    }

private:
    struct OpenOrder {
        CanFrame frame;
        std::string id;
        std::uint64_t sent_at = 0;
        int tries = 0;
    };
    struct Node {
        std::uint8_t type = 0;
        std::uint64_t fingerprint = 0;
        std::uint16_t counter = 0;
        std::uint64_t beat_at = 0;
        std::uint64_t claimed_at = 0;
        std::uint8_t state = 0;
        bool beaten = false;
        bool conflict = false;
        int alarm = -1;
        std::optional<OpenOrder> order{};
    };
    struct Measure {
        std::uint32_t value = 0;
        std::uint64_t at = 0;
        bool seen = false;
    };

    bool alive(const Node& node) const { return node.beaten && now_ - node.beat_at <= config_.node_timeout_ms; }
    bool fresh(const Measure& m) const { return m.seen && now_ - m.at <= kCanMeasureFreshMs; }

    const Node* healthy(const CanExpected& one) const {
        const auto found = nodes_.find(one.address);
        if (found == nodes_.end()) {
            return nullptr;
        }
        const Node& node = found->second;
        return alive(node) && !node.conflict && node.type == one.type ? &node : nullptr;
    }

    void claim(std::uint8_t address, std::uint64_t fingerprint, std::uint8_t type, std::uint64_t now_ms) {
        if (!first_claim_) {
            first_claim_ = now_ms;
        }
        Node fresh_node;
        fresh_node.type = type;
        fresh_node.fingerprint = fingerprint;
        fresh_node.claimed_at = now_ms;
        const auto found = nodes_.find(address);
        if (found == nodes_.end()) {
            nodes_.emplace(address, fresh_node);
            return;
        }
        Node& node = found->second;
        if (node.fingerprint == fingerprint) {
            return;
        }
        if (alive(node) || now_ms - node.claimed_at <= config_.node_timeout_ms) {
            node.conflict = true;  // two units on one address; it stays until the bus is found again
        } else {
            node = fresh_node;
        }
    }

    void beat() {
        const bool fresh_permit = permitted_ && now_ - permit_at_ <= kCanPermitFreshMs;
        if (!fresh_permit) {
            if (beating_) {
                beating_ = false;
                permitted_ = false;
                send_inhibit(1);
            }
            return;
        }
        if (beating_ && now_ - beat_at_ < kCanBeatEveryMs) {
            return;
        }
        CanFrame out = can::frame(can::kHostHeartbeat, 0);
        out.put(0, 2, ++beats_);
        out.put(2, 1, equipment_state_);
        out.put(3, 1, bias_ ? 1 : 0);
        send_(out);
        beat_at_ = now_;
        beating_ = true;
    }

    void send_inhibit(std::uint8_t reason) {
        CanFrame out = can::frame(can::kInhibit, 0);
        out.put(0, 1, reason);
        out.put(1, 1, ++counter_);
        for (int i = 0; i < kCanTries; ++i) {
            send_(out);
        }
    }

    void keep(bool now) {
        if (!store_ || (!now && !fans_.save_due())) {
            return;
        }
        StoredState state;
        state.document = fans_.record();
        if (store_->save(state)) {
            fans_.saved();
        }
    }

    CanConfig config_;
    Send send_;
    FanService fans_;
    std::optional<StateStore> store_;
    std::map<std::uint8_t, Node> nodes_;
    std::array<Measure, kCanFans> speed_{};
    Measure supply_{};
    std::optional<std::uint64_t> first_claim_;
    std::optional<std::uint64_t> asked_;
    std::uint64_t beat_at_ = 0;
    std::uint64_t permit_at_ = 0;
    std::uint64_t now_ = 0;
    std::uint16_t beats_ = 0;
    std::uint8_t counter_ = 0;
    std::uint8_t equipment_state_ = 0;
    int last_result_ = -1;
    std::string last_command_;
    bool stepped_ = false;
    bool permitted_ = false;
    bool beating_ = false;
    bool bias_ = false;
    bool bus_off_ = false;
};

// A module on a bus in memory: it says who it is, beats, and answers orders. Faults are asked through its members.
struct SimCanNode {
    SimCanNode(std::uint8_t at, std::uint8_t kind, std::uint64_t unit) : address(at), type(kind), fingerprint(unit) {}

    std::uint8_t address = 1;
    std::uint8_t type = 1;
    std::uint64_t fingerprint = 1;
    bool silent = false;
    bool deaf = false;     // does not answer orders
    int stopped_fans = 0;  // fan board only
    bool claimed = false;
    std::uint16_t counter = 0;
    std::uint64_t beat_at = 0;

    void receive(const CanFrame& in, const CanService::Send& send) {
        if (silent || (in.address() != address && in.address() != 0) || in.base() != can::kCommand) {
            return;
        }
        if (in.get(0, 1) == can::kOrderRequestClaim) {
            claimed = false;
        } else if (!deaf && in.address() == address) {
            CanFrame ack = can::frame(can::kCommandAck, address);
            ack.put(0, 1, in.get(0, 1));
            ack.put(1, 1, in.get(1, 1));
            ack.put(4, 4, in.get(4, 4));
            send(ack);
        }
    }

    void step(std::uint64_t now_ms, const CanService::Send& send) {
        if (silent) {
            return;
        }
        if (!claimed) {
            claimed = true;
            CanFrame claim = can::frame(can::kClaim, address);
            claim.put(0, 6, fingerprint);
            claim.put(6, 1, type);
            send(claim);
        }
        if (counter != 0 && now_ms - beat_at < kCanBeatEveryMs) {
            return;
        }
        beat_at = now_ms;
        CanFrame beat = can::frame(can::kNodeHeartbeat, address);
        beat.put(0, 2, ++counter);
        beat.put(2, 1, 2);  // READY
        send(beat);
        if (type != can::kFanBoard) {
            return;
        }
        for (int fan = 1; fan <= static_cast<int>(kCanFans); ++fan) {
            CanFrame speed = can::frame(can::kMeasFan, address);
            speed.put(0, 1, static_cast<std::uint64_t>(fan));
            speed.put(1, 1, 60);
            speed.put(2, 2, fan <= stopped_fans ? 0 : 3000);
            speed.put(6, 1, 3);
            send(speed);
        }
        CanFrame supply = can::frame(can::kMeasFanSupply, address);
        supply.put(0, 2, 4800);
        supply.put(6, 1, 1);
        send(supply);
    }
};

}  // namespace synwave::control
