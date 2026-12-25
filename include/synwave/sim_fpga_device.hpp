// =============================================================================
// SYNWAVE - include/synwave/sim_fpga_device.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// SIMULATED FPGA and driver, on a host: mailbox, session, heartbeat, channels, time and faults on request. It emits
// nothing: the blocks it "plays" are only recorded. It proves no timing and no hardware. Sizes and times come from a
// private file kept outside the repository; tests/sim_fpga_example.cfg holds invented values. Of the orders it models
// HELLO, HEARTBEAT, GET_STATUS, ENGINE_DISARM, REGISTER_READ and the level ceiling. Configuration is answered
// NOT_READY. Arming, activating and clearing a fault are modelled only after enable_engine(true), off by default: without
// it they are answered NOT_READY too and this device never arms. Even then nothing is emitted. docs/FPGA_LINK.md.
#pragma once

#include <algorithm>
#include <deque>
#include <string>
#include <utility>

#include "synwave/fpga_device.hpp"
#include "synwave/frame_codec.hpp"
#include "synwave/level_ceiling.hpp"
#include "synwave/private_file.hpp"
#include "synwave/shared.hpp"

namespace synwave::control {

// The cause bits of the latch of the simulated FPGA and those of its INHIBIT_REASON (both proposed, docs/REGISTER_MAP.md
// of SYNWAVE-FPGA).
inline constexpr std::uint32_t kFpgaFaultHeartbeat = 1u << 1, kFpgaFaultClock = 1u << 2, kFpgaFaultInterlock = 1u << 3,
                               kFpgaFaultLink = 1u << 5, kFpgaFaultNewSession = 1u << 11;
inline constexpr std::uint32_t kInhibitNotArmed = 1u << 0, kInhibitHeartbeat = 1u << 1, kInhibitClock = 1u << 2,
                               kInhibitInterlock = 1u << 3, kInhibitLatched = 1u << 6, kInhibitNoCeiling = 1u << 11;

struct SimProfile {
    bool loaded = false;
    std::uint32_t channels = 0, fm_channels = 0, dab_first = 0;
    std::uint32_t ring_min = 0, ring_max = 0, slot_bytes = 0;
    std::uint32_t fm_block_bytes = 0, dab_min_bytes = 0, dab_max_bytes = 0;
    std::uint32_t fm_block_units = 0, dab_frame_units = 0;
    std::uint32_t start_level = 0, max_lead_units = 0;
    std::uint32_t units_per_ms = 0, watchdog_ms = 0;
};

// All names are required; a zero or values that contradict each other load nothing.
inline bool parse_sim_profile(const std::string& text, SimProfile& out) {
    std::vector<std::uint32_t> v;
    if (!detail::parse_named_numbers(text,
                                     {"channels", "fm_channels", "dab_first", "ring_min", "ring_max", "slot_bytes",
                                      "fm_block_bytes", "dab_min_bytes", "dab_max_bytes", "fm_block_units",
                                      "dab_frame_units", "start_level", "max_lead_units", "units_per_ms",
                                      "watchdog_ms"},
                                     v) ||
        std::find(v.begin(), v.end(), 0u) != v.end()) {
        return false;
    }
    const SimProfile p{true, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11], v[12], v[13], v[14]};
    const bool power_of_two = (p.ring_min & (p.ring_min - 1)) == 0 && (p.ring_max & (p.ring_max - 1)) == 0;
    if (p.channels > 32 || p.fm_channels > p.dab_first || p.dab_first >= p.channels || !power_of_two ||
        p.ring_min > p.ring_max || p.ring_max > 1024 || p.start_level > p.ring_min || p.fm_block_bytes > p.slot_bytes ||
        p.dab_min_bytes > p.dab_max_bytes || p.dab_max_bytes > p.slot_bytes || p.slot_bytes > 0x10000) {
        return false;
    }
    out = p;
    return true;
}

// A block that left a channel, for a model of the modulator to read.
struct PlayedBlock {
    unsigned channel = 0;
    std::uint32_t sequence = 0;
    std::uint64_t emit_time = 0;
    std::vector<std::uint8_t> data;
};

class SimFpgaDevice final : public FpgaDevice {
public:
    // `boot_id` is what the driver writes once after a load: it must not be zero.
    SimFpgaDevice(const SimProfile& profile, std::uint64_t boot_id) : profile_(profile), boot_id_(boot_id) {
        channels_.resize(profile.channels);
    }

    DeviceInfo info() override {
        return {boot_id_, profile_.channels, profile_.fm_channels, profile_.dab_first, profile_.slot_bytes};
    }

    LinkStatus send_frame(std::span<const std::uint8_t> bytes) override {
        if (link_down_) {
            return LinkStatus::NoDevice;
        }
        if (mailbox_blocked_ || !reply_.empty()) {
            return LinkStatus::Busy;
        }
        const Decoded in = decode_frame(bytes);
        if (!in.answerable) {
            ++dropped_;
        } else {
            handle(in);
        }
        return LinkStatus::Ok;
    }

    LinkStatus receive_frame(std::vector<std::uint8_t>& bytes) override {
        if (link_down_) {
            return LinkStatus::NoDevice;
        }
        if (reply_.empty()) {
            return LinkStatus::Empty;
        }
        bytes = std::move(reply_);
        reply_.clear();
        return LinkStatus::Ok;
    }

    // Renews the watchdog only when the value advances, after a HELLO and starting from a value other than zero.
    LinkStatus heartbeat(std::uint32_t counter) override {
        if (link_down_) {
            return LinkStatus::NoDevice;
        }
        const std::uint32_t step = counter - beat_;
        if (session_ != 0 && (beating_ ? step != 0 && step < 0x80000000u : counter != 0)) {
            beating_ = true;
            beat_ = counter;
            beat_at_ms_ = now_ms_;
        }
        return LinkStatus::Ok;
    }

    bool heartbeat_alive() const { return beating_ && now_ms_ - beat_at_ms_ < profile_.watchdog_ms; }

    // The model of arm and activate. Off unless a test or a simulated program switches it on; switching it off disarms.
    void enable_engine(bool enabled) {
        engine_ = enabled;
        if (!enabled) {
            disarm_engine();
        }
    }
    shared::CanonicalState engine_state() const {
        if (fault_bits_ != 0) {
            return shared::CanonicalState::FaultLatched;
        }
        return state_;
    }
    bool on_air() const { return engine_state() == shared::CanonicalState::TxActive; }
    std::uint32_t fault_bits() const { return fault_bits_; }
    // The safety loop of the simulated unit; opening it while armed or on air latches.
    void set_interlock(bool closed) {
        interlock_ = closed;
        if (!closed) {
            latch_if_armed(kFpgaFaultInterlock);
        }
    }
    std::uint32_t inhibit_reason() const {
        std::uint32_t bits = 0;
        bits |= engine_state() == shared::CanonicalState::TxActive || state_ == shared::CanonicalState::ArmedMuted
                    ? 0
                    : kInhibitNotArmed;
        bits |= heartbeat_alive() ? 0 : kInhibitHeartbeat;
        bits |= clock_lost_ ? kInhibitClock : 0;
        bits |= interlock_ ? 0 : kInhibitInterlock;
        bits |= fault_bits_ != 0 ? kInhibitLatched : 0;
        bits |= ceiling_.ceiling() == 0 ? kInhibitNoCeiling : 0;
        return bits;
    }

    LinkStatus open_channel(const ChannelConfig& config) override {
        if (link_down_) {
            return LinkStatus::NoDevice;
        }
        if (!exists(config.channel) || config.ring_size < profile_.ring_min || config.ring_size > profile_.ring_max ||
            (config.ring_size & (config.ring_size - 1)) != 0 || config.low_level >= config.ring_size) {
            return LinkStatus::Invalid;
        }
        Channel& channel = channels_[config.channel];
        if (channel.status.state != frame::ChannelState::Off) {
            return LinkStatus::BadState;
        }
        channel.slots.assign(config.ring_size, std::vector<std::uint8_t>(profile_.slot_bytes, 0));
        channel.status.state = frame::ChannelState::Fill;
        channel.status.cause = frame::ChannelCause::None;
        channel.status.low_level = config.low_level;
        channel.status.generation = generation_;
        return LinkStatus::Ok;
    }

    std::span<std::uint8_t> slot(unsigned channel, unsigned index) override {
        if (link_down_ || !exists(channel) || index >= channels_[channel].slots.size()) {
            return {};
        }
        return channels_[channel].slots[index];
    }

    LinkStatus queue(unsigned number, std::span<const QueueItem> items) override {
        if (link_down_) {
            return LinkStatus::NoDevice;
        }
        if (!exists(number) || items.empty()) {
            return LinkStatus::Invalid;
        }
        Channel& channel = channels_[number];
        if (channel.status.state == frame::ChannelState::Off || channel.status.state == frame::ChannelState::Fault ||
            channel.draining) {
            return LinkStatus::BadState;
        }
        for (const QueueItem& item : items) {
            const bool length_ok =
                item.format == frame::Format::FmMpx
                    ? item.length == profile_.fm_block_bytes
                    : item.length >= profile_.dab_min_bytes && item.length <= profile_.dab_max_bytes;
            if (item.slot >= channel.slots.size() || !length_ok) {
                return LinkStatus::Invalid;
            }
        }
        if (channel.blocks.size() + items.size() > channel.slots.size()) {
            return LinkStatus::Full;
        }
        for (const QueueItem& item : items) {
            channel.blocks.push_back(item);
            ++channel.status.producer;
        }
        if (channel.status.state == frame::ChannelState::Empty) {
            channel.status.state = frame::ChannelState::Fill;
        }
        step(number);
        return LinkStatus::Ok;
    }

    LinkStatus stop(unsigned number, StopMode mode) override {
        if (link_down_) {
            return LinkStatus::NoDevice;
        }
        if (!exists(number)) {
            return LinkStatus::Invalid;
        }
        Channel& channel = channels_[number];
        if (mode == StopMode::Flush) {
            turn_off(channel);
        } else if (channel.status.state == frame::ChannelState::Fault) {
            return LinkStatus::BadState;  // a fault leaves only with a flush
        } else if (channel.blocks.empty()) {
            turn_off(channel);
        } else {
            channel.draining = true;
            step(number);
        }
        return LinkStatus::Ok;
    }

    ChannelStatus channel_status(unsigned number) override {
        if (link_down_ || !exists(number)) {
            return {};
        }
        ChannelStatus status = channels_[number].status;
        status.level = static_cast<std::uint32_t>(channels_[number].blocks.size());
        return status;
    }

    FpgaTime time() override {
        const std::uint64_t second = std::uint64_t{profile_.units_per_ms} * 1000;
        return {now_, now_ - now_ % second, static_cast<std::uint32_t>(now_ / second), epoch_, !link_down_ && !clock_lost_};
    }

    // The simulation has no thread of its own: a waiting event is returned, and the timeout is not waited for.
    std::optional<FpgaEvent> wait_event(std::chrono::milliseconds) override {
        if (events_.empty()) {
            return std::nullopt;
        }
        const FpgaEvent event = events_.front();
        events_.pop_front();
        return event;
    }

    // Moves the clock of the host by `ms`; the clock of the device may run `ppm` parts per million fast or slow.
    void advance(std::uint64_t ms, std::int32_t ppm = 0) {
        for (std::uint64_t i = 0; i < ms; ++i) {
            ++now_ms_;
            if (!heartbeat_alive()) {
                latch_if_armed(kFpgaFaultHeartbeat);
            }
            if (state_ == shared::CanonicalState::ArmedMuted && now_ms_ - armed_at_ms_ >= validity_ms_) {
                disarm_engine();
            }
            if (clock_lost_) {
                continue;
            }
            fraction_ += std::uint64_t{profile_.units_per_ms} * static_cast<std::uint64_t>(1000000 + ppm);
            now_ += fraction_ / 1000000;
            fraction_ %= 1000000;
            for (unsigned number = 0; number < channels_.size(); ++number) {
                step(number);
            }
        }
    }

    // A committed configuration: the channels are emptied and only blocks of this generation are played.
    void set_generation(std::uint32_t generation) {
        disarm_engine();
        generation_ = generation;
        for (Channel& channel : channels_) {
            channel.status.cnt_generation += static_cast<std::uint32_t>(channel.blocks.size());
            consume(channel, channel.blocks.size());
            channel.status.generation = generation;
            channel.expected = 0;
            if (channel.status.state != frame::ChannelState::Off && channel.status.state != frame::ChannelState::Fault) {
                channel.status.state = frame::ChannelState::Fill;
            }
        }
    }

    const std::vector<PlayedBlock>& played() const { return played_; }
    std::uint32_t dropped_frames() const { return dropped_; }
    std::uint32_t repeated_frames() const { return repeated_; }

    // Faults on request.
    void set_link_down(bool down) {
        if (down && !link_down_) {
            for (Channel& channel : channels_) {
                turn_off(channel);
            }
            reply_.clear();
            latch_if_armed(kFpgaFaultLink);
            beating_ = false;
            events_.push_back({FpgaEventKind::LinkDown, 0});
        }
        link_down_ = down;
    }

    void lose_clock() {
        latch_if_armed(kFpgaFaultClock);
        clock_lost_ = true;
        for (Channel& channel : channels_) {
            turn_off(channel);
        }
    }

    void restore_clock() {
        if (clock_lost_) {
            clock_lost_ = false;
            now_ = 0;
            fraction_ = 0;
            ++epoch_;
        }
    }

    void fail_read(unsigned number) {
        if (exists(number) && channels_[number].status.state != frame::ChannelState::Off) {
            fault(number, frame::ChannelCause::PcieRead);
        }
    }

    void block_mailbox(bool blocked) { mailbox_blocked_ = blocked; }

    // A new load of the FPGA: nothing of the session or the configuration stays.
    void reload(std::uint64_t boot_id) {
        const SimProfile profile = profile_;
        *this = SimFpgaDevice(profile, boot_id);
        events_.push_back({FpgaEventKind::Reloaded, 0});
    }

private:
    struct Channel {
        ChannelStatus status;
        std::vector<std::vector<std::uint8_t>> slots;
        std::deque<QueueItem> blocks;
        std::uint64_t expected = 0;  // time of the next block of the chain; 0 when none is running
        bool draining = false;
        bool ended = false;  // the last block played closed its series
    };

    void disarm_engine() {
        state_ = shared::CanonicalState::DisarmedReady;
        arm_id_ = 0;
    }

    void latch_if_armed(std::uint32_t cause) {
        if (state_ != shared::CanonicalState::DisarmedReady) {
            fault_bits_ |= cause;
            disarm_engine();
        }
    }

    // The same order again answers the same; the same number for another order is a conflict.
    bool repeated_order(const Frame& request) {
        if (request.transaction_id != last_transaction_) {
            return false;
        }
        if (request.type == last_type_ && request.payload == last_request_) {
            ++repeated_;
            answer(request, static_cast<frame::Message>(last_reply_type_), last_reply_);
        } else {
            refuse(request, frame::Result::TxnConflict);
        }
        return true;
    }

    void answer_order(const Frame& request, frame::Message type, std::vector<std::uint8_t> payload) {
        last_transaction_ = request.transaction_id;
        last_type_ = request.type;
        last_request_ = request.payload;
        last_reply_type_ = static_cast<std::uint16_t>(type);
        last_reply_ = payload;
        answer(request, type, std::move(payload));
    }

    // What keeps an arming or an activation from being taken, as bits of INHIBIT_REASON without "not armed".
    std::uint32_t arm_causes() const { return inhibit_reason() & ~kInhibitNotArmed; }

    static frame::Result cause_result(std::uint32_t causes) {
        using frame::Result;
        if (causes == 0) {
            return Result::Ok;
        }
        if ((causes & kInhibitLatched) != 0) {
            return Result::FaultLatched;
        }
        if ((causes & kInhibitInterlock) != 0) {
            return Result::InterlockActive;
        }
        return (causes & kInhibitClock) != 0 ? Result::ClockUnlocked : Result::NotReady;
    }

    void engine_order(const Frame& request) {
        using frame::Message;
        using frame::Result;
        using shared::CanonicalState;
        const auto type = static_cast<Message>(request.type);
        if (request.transaction_id == 0) {
            refuse(request, Result::OutOfRange);
            return;
        }
        if (repeated_order(request)) {
            return;
        }
        if (type == Message::FaultClearRequest) {
            const auto seen = static_cast<std::uint32_t>(get_le(request.payload, 0, 4));
            Result result = Result::Ok;
            if (fault_bits_ == 0) {
                result = Result::BadState;
            } else if ((fault_bits_ & ~seen) != 0) {
                result = Result::StaleContext;  // nobody clears what has not been seen
            } else if (!interlock_ || clock_lost_) {
                result = Result::FaultLatched;
            } else {
                fault_bits_ = 0;
                disarm_engine();
            }
            auto payload = prefix(request, result, 28);
            put_le(payload, 20, fault_bits_, 4);
            put_le(payload, 24, static_cast<std::uint32_t>(engine_state()), 4);
            answer_order(request, Message::FaultClearReply, std::move(payload));
            return;
        }
        // After a jump of the sequence the host has to read the state before it arms or activates.
        if (gap_) {
            refuse(request, Result::BadState, 1);
            return;
        }
        if (type == Message::EngineArmRequest) {
            const auto validity = static_cast<std::uint32_t>(get_le(request.payload, 0, 4));
            std::uint32_t causes = arm_causes();
            Result result = cause_result(causes);
            if (result == Result::Ok) {
                if (validity == 0 || get_le(request.payload, 4, 4) != 0) {
                    result = Result::OutOfRange;
                } else if (generation_ == 0) {
                    result = Result::NotReady;  // no configuration has been committed
                } else if (request.generation != generation_) {
                    result = Result::StaleContext;
                } else if (state_ != CanonicalState::DisarmedReady) {
                    result = Result::BadState;
                } else {
                    state_ = CanonicalState::ArmedMuted;
                    arm_id_ = request.transaction_id;
                    armed_at_ms_ = now_ms_;
                    validity_ms_ = validity;
                }
            }
            auto payload = prefix(request, result, 28);
            put_le(payload, 20, result == Result::Ok ? arm_id_ : 0, 4);
            put_le(payload, 24, causes, 4);
            answer_order(request, Message::EngineArmReply, std::move(payload));
            return;
        }
        const auto id = static_cast<std::uint32_t>(get_le(request.payload, 0, 4));
        const std::uint32_t causes = arm_causes();
        Result result = cause_result(causes);
        if (result == Result::Ok) {
            if (state_ != CanonicalState::ArmedMuted || id == 0 || id != arm_id_) {
                result = Result::BadState;
            } else {
                state_ = CanonicalState::TxActive;
                arm_id_ = 0;
            }
        }
        auto payload = prefix(request, result, 24);
        put_le(payload, 20, causes, 4);
        answer_order(request, Message::TxActivateReply, std::move(payload));
    }

    bool exists(unsigned number) const {
        return number < profile_.channels && (number < profile_.fm_channels || number >= profile_.dab_first);
    }

    std::uint64_t duration(const QueueItem& item) const {
        return item.format == frame::Format::FmMpx ? profile_.fm_block_units : profile_.dab_frame_units;
    }

    void consume(Channel& channel, std::size_t count) {
        for (std::size_t i = 0; i < count && !channel.blocks.empty(); ++i) {
            channel.blocks.pop_front();
            ++channel.status.consumer;
        }
    }

    void turn_off(Channel& channel) {
        channel.blocks.clear();
        channel.slots.clear();
        channel.status.producer = 0;
        channel.status.consumer = 0;
        channel.status.state = frame::ChannelState::Off;
        channel.expected = 0;
        channel.draining = false;
        channel.ended = false;
    }

    void fault(unsigned number, frame::ChannelCause cause) {
        Channel& channel = channels_[number];
        channel.status.state = frame::ChannelState::Fault;
        channel.status.cause = cause;
        ++channel.status.cnt_error;
        events_.push_back({FpgaEventKind::ChannelFault, number});
    }

    // What the descriptor of the next block may not say.
    frame::ChannelCause refusal(unsigned number, const QueueItem& item) const {
        const auto wanted = number < profile_.fm_channels ? frame::Format::FmMpx : frame::Format::DabFrame;
        if (item.format != wanted) {
            return frame::ChannelCause::Format;
        }
        const unsigned known = frame::kBlockStart | frame::kBlockEnd | frame::kBlockSubstitute;
        if ((item.flags & ~known) != 0) {
            return frame::ChannelCause::ReservedBits;
        }
        return item.emit_time > now_ + profile_.max_lead_units ? frame::ChannelCause::AbsurdTime : frame::ChannelCause::None;
    }

    void step(unsigned number) {
        using State = frame::ChannelState;
        Channel& channel = channels_[number];
        while (channel.status.state == State::Fill || channel.status.state == State::Ready ||
               channel.status.state == State::Run) {
            if (channel.blocks.empty()) {
                if (channel.status.state == State::Run && now_ >= channel.expected) {
                    if (channel.draining || channel.ended) {
                        turn_off(channel);
                    } else {
                        channel.status.state = State::Empty;
                        channel.expected = 0;
                        ++channel.status.cnt_empty;
                        events_.push_back({FpgaEventKind::ChannelEmpty, number});
                    }
                }
                return;
            }
            const QueueItem item = channel.blocks.front();
            const frame::ChannelCause cause = refusal(number, item);
            if (cause != frame::ChannelCause::None) {
                fault(number, cause);
                return;
            }
            if (item.generation != generation_) {
                ++channel.status.cnt_generation;
                consume(channel, 1);
                continue;
            }
            const bool start = (item.flags & frame::kBlockStart) != 0;
            if (item.emit_time + 2 * std::uint64_t{profile_.units_per_ms} <= now_ || (!start && channel.expected != 0 && item.emit_time < channel.expected)) {
                ++channel.status.cnt_late;
                consume(channel, 1);
                continue;
            }
            if (channel.status.state == State::Fill) {
                const bool complete = std::any_of(channel.blocks.begin(), channel.blocks.end(), [](const QueueItem& b) {
                    return (b.flags & frame::kBlockEnd) != 0;
                });
                if (channel.blocks.size() < profile_.start_level && !complete && !channel.draining) {
                    return;
                }
                channel.status.state = State::Ready;
            }
            if (now_ < item.emit_time) {
                // A gap in the chain that no START explains is an empty buffer.
                if (channel.status.state == State::Run && !start && item.emit_time > channel.expected &&
                    now_ >= channel.expected) {
                    channel.status.state = State::Ready;
                    ++channel.status.cnt_empty;
                    events_.push_back({FpgaEventKind::ChannelEmpty, number});
                }
                return;
            }
            const auto& data = channel.slots[item.slot];
            played_.push_back({number, item.sequence, item.emit_time,
                               {data.begin(), data.begin() + static_cast<std::ptrdiff_t>(item.length)}});
            channel.status.state = State::Run;
            channel.status.last_sequence = item.sequence;
            ++channel.status.cnt_played;
            channel.expected = item.emit_time + duration(item);
            channel.ended = (item.flags & frame::kBlockEnd) != 0;
            consume(channel, 1);
            events_.push_back({FpgaEventKind::Consumed, number});
            if (channel.blocks.size() == channel.status.low_level) {
                events_.push_back({FpgaEventKind::LowLevel, number});
            }
        }
    }

    void answer(const Frame& request, frame::Message type, std::vector<std::uint8_t> payload) {
        Frame out;
        out.type = static_cast<std::uint16_t>(type);
        out.flags = frame::kFlagResponse;
        out.sequence = ++sent_;
        out.transaction_id = request.transaction_id;
        out.boot_id = boot_id_;
        out.generation = generation_;
        out.payload = std::move(payload);
        reply_ = pack_frame(out);
        events_.push_back({FpgaEventKind::FrameWaiting, 0});
    }

    // The 20 bytes every answer begins with, in a payload of `size` bytes.
    std::vector<std::uint8_t> prefix(const Frame& request, frame::Result result, std::size_t size,
                                     std::uint16_t detail = 0) const {
        std::vector<std::uint8_t> payload(size, 0);
        put_le(payload, 0, static_cast<std::uint16_t>(result), 2);
        put_le(payload, 2, detail, 2);
        put_le(payload, 4, request.sequence, 4);
        put_le(payload, 8, 0xFFFFFFFFu, 4);
        put_le(payload, 12, generation_, 4);
        return payload;
    }

    void refuse(const Frame& request, frame::Result result, std::uint16_t detail = 0) {
        answer(request, frame::Message::Nack, prefix(request, result, 20, detail));
    }

    void handle(const Decoded& in) {
        using frame::Message;
        using frame::Result;
        const Frame& request = in.frame;
        if (in.result != Result::Ok) {
            refuse(request, in.result);
            return;
        }
        const auto type = static_cast<Message>(request.type);
        // Direction: an order carries no flag but the one of a retry.
        if (type == Message::FaultEvent || type == Message::Nack || (request.flags & ~frame::kFlagRetry) != 0) {
            refuse(request, Result::BadSchema);
            return;
        }
        // Disarming waits for no session, boot or sequence, and does not move the sequence.
        if (type == Message::EngineDisarm) {
            disarm_engine();
            answer(request, Message::EngineDisarmAck, prefix(request, Result::Ok, 20));
            return;
        }
        if (type == Message::Hello) {
            hello(request);
            return;
        }
        if (session_ == 0) {
            refuse(request, Result::NotReady);
            return;
        }
        if (request.boot_id != boot_id_) {
            refuse(request, Result::StaleContext);
            return;
        }
        const std::uint32_t ahead = request.sequence - last_sequence_;
        if (ahead == 0 || ahead >= 0x80000000u) {
            ++repeated_;
            return;
        }
        gap_ = gap_ || ahead > 1;
        last_sequence_ = request.sequence;
        if (type == Message::Heartbeat) {
            return;  // it informs; only the register renews the watchdog
        }
        if (type == Message::GetStatus) {
            gap_ = false;
            auto payload = prefix(request, Result::Ok, 56);
            put_le(payload, 20, static_cast<std::uint32_t>(engine_state()), 4);
            put_le(payload, 24, on_air() ? 1u : 0u, 4);
            put_le(payload, 28, fault_bits_, 4);
            put_le(payload, 32, inhibit_reason(), 4);
            put_le(payload, 36, on_air() ? 0u : 1u, 4);  // the mute reads back
            put_le(payload, 40, clock_lost_ ? 0u : 1u, 4);
            put_le(payload, 52, static_cast<std::uint32_t>(now_ms_ / 1000), 4);
            answer(request, Message::StatusReply, std::move(payload));
        } else if (type == Message::RegisterRead) {
            // The map of a unit is private: every address reads 0 here.
            auto payload = prefix(request, Result::Ok, 28);
            put_le(payload, 20, get_le(request.payload, 0, 4), 4);
            answer(request, Message::RegisterReadReply, std::move(payload));
        } else if (type == Message::LevelCeilingSetRequest) {
            CeilingRequest order{};
            std::copy(request.payload.begin(), request.payload.end(), order.begin());
            const CeilingReply reply =
                ceiling_.set(order, request.sequence, state_ == shared::CanonicalState::DisarmedReady, !on_air());
            std::vector<std::uint8_t> payload(reply.begin(), reply.end());
            put_le(payload, 12, generation_, 4);
            answer(request, Message::LevelCeilingSetReply, std::move(payload));
        } else if (engine_ && (type == Message::EngineArmRequest || type == Message::TxActivateRequest ||
                               type == Message::FaultClearRequest)) {
            engine_order(request);
        } else {
            refuse(request, Result::NotReady, gap_ ? 1 : 0);
        }
    }

    void hello(const Frame& request) {
        const std::uint64_t session = get_le(request.payload, 8, 8);
        if (session == 0) {
            refuse(request, frame::Result::OutOfRange);
            return;
        }
        if (session != session_) {
            latch_if_armed(kFpgaFaultNewSession);
            last_transaction_ = 0;
            session_ = session;
            beating_ = false;
            gap_ = false;
        }
        last_sequence_ = request.sequence;
        auto payload = prefix(request, frame::Result::Ok, 48);
        put_le(payload, 36, frame::kMaxPayloadBytes, 4);
        put_le(payload, 40, profile_.watchdog_ms, 4);
        put_le(payload, 44, fault_bits_, 4);
        answer(request, frame::Message::HelloAck, std::move(payload));
    }

    SimProfile profile_;
    std::uint64_t boot_id_;
    std::vector<Channel> channels_;
    std::deque<FpgaEvent> events_;
    std::vector<PlayedBlock> played_;
    std::vector<std::uint8_t> reply_;
    SimulatedCeilingBlock ceiling_;
    std::uint64_t session_ = 0, now_ = 0, fraction_ = 0, now_ms_ = 0, beat_at_ms_ = 0;
    std::uint32_t beat_ = 0, sent_ = 0, last_sequence_ = 0, generation_ = 0, epoch_ = 0, dropped_ = 0, repeated_ = 0;
    bool beating_ = false, gap_ = false, link_down_ = false, clock_lost_ = false, mailbox_blocked_ = false;
    bool engine_ = false, interlock_ = true;
    shared::CanonicalState state_ = shared::CanonicalState::DisarmedReady;
    std::uint32_t fault_bits_ = 0, arm_id_ = 0, last_transaction_ = 0, validity_ms_ = 0;
    std::uint16_t last_type_ = 0, last_reply_type_ = 0;
    std::uint64_t armed_at_ms_ = 0;
    std::vector<std::uint8_t> last_request_, last_reply_;
};

}  // namespace synwave::control
