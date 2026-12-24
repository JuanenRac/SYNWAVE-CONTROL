// =============================================================================
// SYNWAVE - include/synwave/fpga_device.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// What the link program asks of the FPGA and its driver: frames through the mailbox, the heartbeat, the channels of
// signal blocks, the time and the events. SimFpgaDevice implements it on a host; a device for the Linux driver and one
// for the simulated RTL do not exist yet. Nothing here arms or starts emission.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "synwave/frame.hpp"

namespace synwave::control {

enum class LinkStatus {
    Ok,
    Empty,     // nothing to read
    Busy,      // the mailbox is full
    Full,      // the ring has no room
    Invalid,   // a command the driver refuses without touching the device
    BadState,  // the channel does not take it now
    NoDevice,  // the link is down
};

struct DeviceInfo {
    std::uint64_t boot_id = 0;
    unsigned channels = 0;  // channel numbers go from 0 to channels - 1; some may not exist
    unsigned fm_channels = 0;
    unsigned dab_first = 0;
    std::size_t slot_bytes = 0;
};

struct ChannelConfig {
    unsigned channel = 0;
    std::uint32_t ring_size = 0;  // descriptors, a power of two
    std::uint32_t low_level = 0;
};

struct QueueItem {
    unsigned slot = 0;
    std::uint32_t length = 0;
    frame::Format format = frame::Format::FmMpx;
    std::uint16_t flags = 0;  // frame::kBlock*
    std::uint32_t sequence = 0;
    std::uint32_t generation = 0;
    std::uint64_t emit_time = 0;  // in units of the clock of the device
};

enum class StopMode { Drain, Flush };

// Counters are never cleared; a program subtracts, modulo 2^32.
struct ChannelStatus {
    frame::ChannelState state = frame::ChannelState::Off;
    frame::ChannelCause cause = frame::ChannelCause::None;
    std::uint32_t producer = 0;
    std::uint32_t consumer = 0;
    std::uint32_t generation = 0;
    std::uint32_t level = 0;
    std::uint32_t low_level = 0;
    std::uint32_t cnt_empty = 0;
    std::uint32_t cnt_late = 0;
    std::uint32_t cnt_generation = 0;
    std::uint32_t cnt_error = 0;
    std::uint32_t last_sequence = 0;
    std::uint32_t cnt_played = 0;
};

struct FpgaTime {
    std::uint64_t now = 0;
    std::uint64_t pps_time = 0;
    std::uint32_t pps_count = 0;
    std::uint32_t epoch = 0;  // goes up when the time starts again from zero
    bool running = false;
};

enum class FpgaEventKind { FrameWaiting, Consumed, LowLevel, ChannelEmpty, ChannelFault, LinkDown, Reloaded };

struct FpgaEvent {
    FpgaEventKind kind = FpgaEventKind::FrameWaiting;
    unsigned channel = 0;
};

class FpgaDevice {
public:
    virtual ~FpgaDevice() = default;
    virtual DeviceInfo info() = 0;
    virtual LinkStatus send_frame(std::span<const std::uint8_t> frame) = 0;
    virtual LinkStatus receive_frame(std::vector<std::uint8_t>& frame) = 0;
    virtual LinkStatus heartbeat(std::uint32_t counter) = 0;
    virtual LinkStatus open_channel(const ChannelConfig& config) = 0;
    virtual std::span<std::uint8_t> slot(unsigned channel, unsigned index) = 0;  // empty when there is none
    virtual LinkStatus queue(unsigned channel, std::span<const QueueItem> items) = 0;  // all are taken or none
    virtual LinkStatus stop(unsigned channel, StopMode mode) = 0;
    virtual ChannelStatus channel_status(unsigned channel) = 0;
    virtual FpgaTime time() = 0;
    virtual std::optional<FpgaEvent> wait_event(std::chrono::milliseconds timeout) = 0;
};

}  // namespace synwave::control
