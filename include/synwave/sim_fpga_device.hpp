// =============================================================================
// SYNWAVE - include/synwave/sim_fpga_device.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// SIMULATED FPGA and driver, on a host: mailbox, session, heartbeat, channels, time and faults on request. It emits
// nothing: the blocks it "plays" are only recorded. It proves no timing and no hardware. Sizes and times come from a
// private file kept outside the repository; tests/sim_fpga_example.cfg holds invented values. Of the orders it models
// HELLO, HEARTBEAT, GET_STATUS, ENGINE_DISARM, REGISTER_READ and the level ceiling. Configuration, arming and
// activating are answered NOT_READY: this device never arms. docs/FPGA_LINK.md.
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
            beating_ = false;
            events_.push_back({FpgaEventKind::LinkDown, 0});
        }
        link_down_ = down;
    }

    void lose_clock() {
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
            put_le(payload, 20, static_cast<std::uint32_t>(shared::CanonicalState::DisarmedReady), 4);
            put_le(payload, 36, 1, 4);  // the mute reads back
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
            const CeilingReply reply = ceiling_.set(order, request.sequence, true, true);
            std::vector<std::uint8_t> payload(reply.begin(), reply.end());
            put_le(payload, 12, generation_, 4);
            answer(request, Message::LevelCeilingSetReply, std::move(payload));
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
            session_ = session;
            beating_ = false;
            gap_ = false;
        }
        last_sequence_ = request.sequence;
        auto payload = prefix(request, frame::Result::Ok, 48);
        put_le(payload, 36, frame::kMaxPayloadBytes, 4);
        put_le(payload, 40, profile_.watchdog_ms, 4);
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
};

}  // namespace synwave::control
