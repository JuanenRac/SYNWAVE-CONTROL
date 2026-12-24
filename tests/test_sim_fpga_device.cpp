// =============================================================================
// SYNWAVE - tests/test_sim_fpga_device.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The simulated FPGA link. The sizes and times are invented for the tests.
#include <fstream>
#include <sstream>

#include "synwave/sim_fpga_device.hpp"
#include "test_support.hpp"

using namespace synwave::control;
namespace frame = synwave::frame;
using frame::ChannelCause;
using frame::ChannelState;
using frame::Message;
using frame::Result;

namespace {

constexpr std::uint64_t kBoot = 0x1122334455667788u;

SimProfile profile() {
    std::ifstream file(SYNWAVE_TEST_DIR "/sim_fpga_example.cfg");
    std::ostringstream text;
    text << file.rdbuf();
    SimProfile out;
    parse_sim_profile(text.str(), out);
    return out;
}

Frame order(Message type, std::uint32_t sequence, std::size_t size = 0) {
    Frame out;
    out.type = static_cast<std::uint16_t>(type);
    out.sequence = sequence;
    out.boot_id = kBoot;
    out.payload.assign(size, 0);
    return out;
}

// Sends an order and reads the answer; a frame of type 0 means there was none.
Frame ask(SimFpgaDevice& device, const Frame& request) {
    std::vector<std::uint8_t> bytes;
    if (device.send_frame(pack_frame(request)) != LinkStatus::Ok || device.receive_frame(bytes) != LinkStatus::Ok) {
        return {};
    }
    return decode_frame(bytes).frame;
}

bool is(const Frame& answer, Message type, Result result) {
    return answer.type == static_cast<std::uint16_t>(type) && answer.payload.size() >= 20 &&
           get_le(answer.payload, 0, 2) == static_cast<std::uint16_t>(result);
}

bool hello(SimFpgaDevice& device, std::uint32_t sequence) {
    Frame request = order(Message::Hello, sequence, 24);
    put_le(request.payload, 8, 42, 8);
    return is(ask(device, request), Message::HelloAck, Result::Ok);
}

bool the_profile_is_all_or_nothing() {
    SimProfile out;
    CHECK(profile().loaded);
    CHECK(!parse_sim_profile("channels = 6\n", out));
    return true;
}

bool a_session_comes_first() {
    SimFpgaDevice device(profile(), kBoot);
    CHECK(is(ask(device, order(Message::GetStatus, 1)), Message::Nack, Result::NotReady));
    CHECK(hello(device, 5));
    const Frame status = ask(device, order(Message::GetStatus, 6));
    CHECK(is(status, Message::StatusReply, Result::Ok) && status.payload.size() == 56);
    CHECK(get_le(status.payload, 36, 4) == 1);
    CHECK(ask(device, order(Message::GetStatus, 6)).type == 0);  // repeated: dropped
    CHECK(device.repeated_frames() == 1);
    Frame other = order(Message::GetStatus, 7);
    other.boot_id = 9;
    CHECK(is(ask(device, other), Message::Nack, Result::StaleContext));
    return true;
}

bool disarm_waits_for_nothing_and_arming_is_never_taken() {
    SimFpgaDevice device(profile(), kBoot);
    Frame disarm = order(Message::EngineDisarm, 0, 4);
    disarm.boot_id = 1;
    CHECK(is(ask(device, disarm), Message::EngineDisarmAck, Result::Ok));
    CHECK(is(ask(device, disarm), Message::EngineDisarmAck, Result::Ok));
    CHECK(hello(device, 1));
    CHECK(is(ask(device, order(Message::EngineArmRequest, 2, 8)), Message::Nack, Result::NotReady));
    Frame answered = order(Message::GetStatus, 3);
    answered.flags = frame::kFlagResponse;
    CHECK(is(ask(device, answered), Message::Nack, Result::BadSchema));
    CHECK(is(ask(device, order(Message::FaultEvent, 4, 24)), Message::Nack, Result::BadSchema));
    return true;
}

bool a_broken_frame_gets_no_answer_and_the_mailbox_is_one_deep() {
    SimFpgaDevice device(profile(), kBoot);
    auto bytes = pack_frame(order(Message::GetStatus, 1));
    bytes.back() = static_cast<std::uint8_t>(bytes.back() ^ 1u);
    std::vector<std::uint8_t> answer;
    CHECK(device.send_frame(bytes) == LinkStatus::Ok && device.receive_frame(answer) == LinkStatus::Empty);
    CHECK(device.dropped_frames() == 1);
    CHECK(device.send_frame(pack_frame(order(Message::GetStatus, 1))) == LinkStatus::Ok);
    CHECK(device.send_frame(pack_frame(order(Message::GetStatus, 2))) == LinkStatus::Busy);
    const auto event = device.wait_event(std::chrono::milliseconds(0));
    CHECK(event && event->kind == FpgaEventKind::FrameWaiting);
    return true;
}

bool the_ceiling_is_kept_by_the_device() {
    SimFpgaDevice device(profile(), kBoot);
    CHECK(hello(device, 1));
    Frame request = order(Message::LevelCeilingSetRequest, 2, 8);
    put_le(request.payload, 0, 1000, 4);
    const Frame reply = ask(device, request);
    CHECK(is(reply, Message::LevelCeilingSetReply, Result::Ok) && get_le(reply.payload, 20, 4) == 1000);
    return true;
}

bool only_an_advancing_heartbeat_renews() {
    SimFpgaDevice device(profile(), kBoot);
    CHECK(device.heartbeat(1) == LinkStatus::Ok && !device.heartbeat_alive());  // before a HELLO
    CHECK(hello(device, 1));
    device.heartbeat(0);
    CHECK(!device.heartbeat_alive());
    device.heartbeat(1);
    CHECK(device.heartbeat_alive());
    device.advance(30);
    device.heartbeat(1);  // the same value again
    device.advance(30);
    CHECK(!device.heartbeat_alive());
    device.heartbeat(2);
    CHECK(device.heartbeat_alive());
    return true;
}

std::vector<QueueItem> series(unsigned count, std::uint64_t first, std::uint32_t sequence = 0) {
    std::vector<QueueItem> out;
    for (unsigned i = 0; i < count; ++i) {
        QueueItem item;
        item.slot = (sequence + i) % 8;
        item.length = 1024;
        item.sequence = sequence + i;
        item.flags = i == 0 ? frame::kBlockStart : std::uint16_t{0};
        item.emit_time = first + 10000u * i;
        out.push_back(item);
    }
    return out;
}

bool a_channel_fills_runs_and_empties() {
    SimFpgaDevice device(profile(), kBoot);
    CHECK(device.open_channel({3, 8, 1}) == LinkStatus::Invalid);  // no such channel
    CHECK(device.open_channel({0, 6, 1}) == LinkStatus::Invalid);  // not a power of two
    CHECK(device.open_channel({0, 8, 1}) == LinkStatus::Ok);
    CHECK(device.slot(0, 0).size() == 4096 && device.slot(0, 8).empty());
    device.slot(0, 0)[0] = 0x5A;
    CHECK(device.queue(0, series(2, 40000)) == LinkStatus::Ok);
    CHECK(device.channel_status(0).state == ChannelState::Fill);
    CHECK(device.queue(0, series(2, 60000, 2)) == LinkStatus::Ok);
    CHECK(device.channel_status(0).state == ChannelState::Ready);
    device.advance(40);
    CHECK(device.channel_status(0).state == ChannelState::Run && device.channel_status(0).cnt_played == 1);
    CHECK(device.played().front().data.front() == 0x5A && device.played().front().emit_time == 40000);
    device.advance(100);
    const ChannelStatus done = device.channel_status(0);
    CHECK(done.state == ChannelState::Empty && done.cnt_played == 4 && done.cnt_empty == 1);
    CHECK(done.producer == 4 && done.consumer == 4 && done.last_sequence == 3);
    return true;
}

bool a_series_that_ends_turns_the_channel_off() {
    SimFpgaDevice device(profile(), kBoot);
    CHECK(device.open_channel({1, 8, 0}) == LinkStatus::Ok);
    auto items = series(2, 20000);
    items.back().flags = frame::kBlockEnd;
    CHECK(device.queue(1, items) == LinkStatus::Ok);
    device.advance(60);
    CHECK(device.channel_status(1).state == ChannelState::Off && device.channel_status(1).cnt_played == 2);
    CHECK(device.channel_status(1).cnt_empty == 0);
    return true;
}

bool late_old_and_bad_blocks_are_not_played() {
    SimFpgaDevice device(profile(), kBoot);
    CHECK(device.open_channel({0, 8, 0}) == LinkStatus::Ok);
    device.advance(100);
    CHECK(device.queue(0, series(1, 10000)) == LinkStatus::Ok);
    CHECK(device.channel_status(0).cnt_late == 1 && device.played().empty());
    device.set_generation(2);
    CHECK(device.queue(0, series(1, 200000)) == LinkStatus::Ok);
    CHECK(device.channel_status(0).cnt_generation == 1);
    auto items = series(1, 100000000);
    items[0].generation = 2;
    CHECK(device.queue(0, items) == LinkStatus::Ok);
    CHECK(device.channel_status(0).state == ChannelState::Fault);
    CHECK(device.channel_status(0).cause == ChannelCause::AbsurdTime);
    CHECK(device.queue(0, items) == LinkStatus::BadState);
    CHECK(device.stop(0, StopMode::Drain) == LinkStatus::BadState);
    CHECK(device.stop(0, StopMode::Flush) == LinkStatus::Ok && device.channel_status(0).state == ChannelState::Off);
    CHECK(device.open_channel({4, 8, 0}) == LinkStatus::Ok);
    CHECK(device.queue(4, series(1, 200000)) == LinkStatus::Ok);  // an FM block on a DAB channel
    CHECK(device.channel_status(4).cause == ChannelCause::Format);
    return true;
}

bool a_full_ring_and_a_wrong_length_take_nothing() {
    SimFpgaDevice device(profile(), kBoot);
    CHECK(device.open_channel({0, 8, 0}) == LinkStatus::Ok);
    CHECK(device.queue(0, series(9, 1000000)) == LinkStatus::Full);
    auto items = series(2, 1000000);
    items[1].length = 1020;
    CHECK(device.queue(0, items) == LinkStatus::Invalid);
    CHECK(device.channel_status(0).producer == 0);
    return true;
}

bool a_slow_and_a_fast_clock_keep_the_count() {
    for (const std::int32_t ppm : {-100, 100}) {
        SimFpgaDevice device(profile(), kBoot);
        CHECK(device.open_channel({2, 8, 1}) == LinkStatus::Ok);
        CHECK(device.queue(2, series(4, 40000)) == LinkStatus::Ok);
        for (std::uint32_t sent = 4; sent < 400; ++sent) {
            device.advance(10, ppm);
            if (device.channel_status(2).level < 8) {
                auto next = series(1, 40000u + 10000u * sent, sent);
                next[0].flags = 0;
                CHECK(device.queue(2, next) == LinkStatus::Ok);
            }
        }
        CHECK(device.channel_status(2).cnt_late == 0 && device.channel_status(2).cnt_empty == 0);
        CHECK(device.channel_status(2).cnt_played > 390);
    }
    return true;
}

bool every_injected_fault_stops_and_nothing_restarts_alone() {
    SimFpgaDevice device(profile(), kBoot);
    CHECK(device.open_channel({0, 8, 0}) == LinkStatus::Ok);
    device.fail_read(0);
    CHECK(device.channel_status(0).cause == ChannelCause::PcieRead);
    device.set_link_down(true);
    CHECK(device.send_frame({}) == LinkStatus::NoDevice && device.heartbeat(1) == LinkStatus::NoDevice);
    device.set_link_down(false);
    CHECK(device.channel_status(0).state == ChannelState::Off);
    CHECK(device.open_channel({0, 8, 0}) == LinkStatus::Ok);
    device.lose_clock();
    CHECK(!device.time().running && device.channel_status(0).state == ChannelState::Off);
    device.restore_clock();
    CHECK(device.time().running && device.time().epoch == 1 && device.time().now == 0);
    device.advance(2500);
    CHECK(device.time().pps_count == 2 && device.time().pps_time == 2000000);
    device.block_mailbox(true);
    CHECK(device.send_frame(pack_frame(order(Message::GetStatus, 1))) == LinkStatus::Busy);
    CHECK(hello(device, 1) == false);
    device.reload(77);
    CHECK(device.info().boot_id == 77 && device.time().now == 0);
    CHECK(is(ask(device, order(Message::GetStatus, 9)), Message::Nack, Result::NotReady));
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"the profile is all or nothing", the_profile_is_all_or_nothing},
        {"a session comes first", a_session_comes_first},
        {"disarm waits for nothing and arming is never taken", disarm_waits_for_nothing_and_arming_is_never_taken},
        {"a broken frame gets no answer", a_broken_frame_gets_no_answer_and_the_mailbox_is_one_deep},
        {"the ceiling is kept by the device", the_ceiling_is_kept_by_the_device},
        {"only an advancing heartbeat renews", only_an_advancing_heartbeat_renews},
        {"a channel fills, runs and empties", a_channel_fills_runs_and_empties},
        {"a series that ends turns the channel off", a_series_that_ends_turns_the_channel_off},
        {"late, old and bad blocks are not played", late_old_and_bad_blocks_are_not_played},
        {"a full ring and a wrong length take nothing", a_full_ring_and_a_wrong_length_take_nothing},
        {"a slow and a fast clock keep the count", a_slow_and_a_fast_clock_keep_the_count},
        {"every injected fault stops", every_injected_fault_stops_and_nothing_restarts_alone},
    });
}
