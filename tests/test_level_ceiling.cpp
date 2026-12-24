// =============================================================================
// SYNWAVE - tests/test_level_ceiling.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The ceiling of the output level in the simulated supervisor. The figures are invented for the tests.
#include <filesystem>
#include <fstream>
#include <string>

#include "synwave/supervisor_console.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

TxLimits limits() {
    TxLimits out;
    load_tx_limits(SYNWAVE_TEST_DIR "/transmitter_limits_example.cfg", out);
    return out;
}

std::string fresh_folder(const char* name) {
    const auto path = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path.string();
}

bool messages() {
    const CeilingRequest request = encode_ceiling_request(0x01020304u);
    CHECK(request[0] == 4 && request[1] == 3 && request[2] == 2 && request[3] == 1);
    CHECK(request[4] == 0 && request[7] == 0);

    SimulatedCeilingBlock block;
    CHECK(block.ceiling() == 0);
    CHECK(decode_ceiling_reply(block.set(request, 7, false, true)).result == kFrameBadState);
    CHECK(decode_ceiling_reply(block.set(request, 7, true, false)).result == kFrameTxNotMuted);
    CHECK(decode_ceiling_reply(block.set(encode_ceiling_request(0), 7, true, true)).result == kFrameOutOfRange);
    CHECK(block.ceiling() == 0);
    const CeilingAnswer stored = decode_ceiling_reply(block.set(request, 9, true, true));
    CHECK(stored.result == kFrameOk && stored.ref_sequence == 9 && stored.stored == 0x01020304u);

    // Exactly the ceiling is allowed, one step above is not.
    block.set(encode_ceiling_request(0x80000000u), 1, true, true);
    CHECK(!block.over(0x80000000ull * 2, 0x80000000u));
    CHECK(block.over(0x80000000ull * 2 + 1, 0x80000000u));
    return true;
}

bool texts() {
    int tenths = 0;
    CHECK(parse_level_tenths("-12.5", tenths) && tenths == -125);
    CHECK(parse_level_tenths("40", tenths) && tenths == 400);
    CHECK(level_text(-5) == "-0.5");
    for (const char* bad : {"", "-", "41", "-100.1", "1.25", "1.", "a", "1000"}) {
        CHECK(!parse_level_tenths(bad, tenths));
    }
    CHECK(simulated_ceiling_gain(400) == 0xFFFFFFFFu);
    CHECK(simulated_ceiling_gain(-1000) > 0);
    CHECK(simulated_ceiling_gain(100) < simulated_ceiling_gain(101));
    return true;
}

bool supervisor_keeps_it() {
    const std::string folder = fresh_folder("synwave-ceiling-kept");
    {
        SimulatedSupervisor unit(limits(), {}, folder);
        unit.step(0);
        CHECK(has(unit.state_line(), "\"level_ceiling_dbm\":null"));
        CHECK(has(unit.command("ceiling 10"), "refused"));
        CHECK(has(unit.command("ceiling 10 raise"), "SIMULATED"));
        CHECK(has(unit.command("ceiling 12"), "refused"));
        CHECK(has(unit.command("ceiling -3"), "SIMULATED"));
        CHECK(has(unit.state_line(), "\"level_ceiling_dbm\":-3.0"));
        // Not while armed.
        CHECK(has(unit.command("arm"), "ARMED_MUTED"));
        CHECK(has(unit.command("ceiling -10"), "refused"));
        CHECK(has(unit.state_line(), "\"level_ceiling_dbm\":-3.0"));
    }
    SimulatedSupervisor again(limits(), {}, folder);
    again.step(0);
    CHECK(has(again.state_line(), "\"level_ceiling_dbm\":-3.0"));
    return true;
}

bool arming_without_one() {
    const std::string folder = fresh_folder("synwave-ceiling-required");
    SimulatedSupervisor unit(limits(), {}, folder);
    unit.step(0);
    CHECK(has(unit.command("arm"), "refused: no level ceiling"));
    CHECK(has(unit.arm_order(), "no level ceiling"));
    unit.command("ceiling 0 raise");
    CHECK(has(unit.command("arm"), "ARMED_MUTED"));

    SimulatedSupervisor off(limits(), {}, fresh_folder("synwave-ceiling-not-required"));
    off.require_ceiling(false);
    off.step(0);
    CHECK(has(off.command("arm"), "ARMED_MUTED"));
    return true;
}

bool damaged_record_blocks_arming() {
    const std::string folder = fresh_folder("synwave-ceiling-damaged");
    std::ofstream(folder + "/ceiling.a") << "not a record";
    SimulatedSupervisor unit(limits(), {}, folder);
    unit.step(0);
    CHECK(has(unit.state_line(), "\"level_ceiling_dbm\":null"));
    CHECK(has(unit.command("arm"), "refused: no level ceiling"));
    return true;
}

bool orders_of_the_socket() {
    SimulatedSupervisor unit(limits(), {}, fresh_folder("synwave-ceiling-socket"));
    unit.step(0);
    bool raise_taken = true;
    const MuteOrder mute = [] { return MuteResult::Confirmed; };
    const CeilingOrder order = [&](int tenths, bool raise) { return unit.ceiling_order(tenths, raise, raise_taken); };
    const auto say = [&](const std::string& line) { return answer_supervisor_line(line, mute, {}, {}, order); };
    const auto set = [&](const std::string& rest) { return say("{\"v\":1,\"action\":\"ceiling\"," + rest + "}"); };

    CHECK(has(set("\"level_dbm\":10"), "raising the ceiling needs the word raise"));
    CHECK(has(set("\"level_dbm\":10,\"raise\":true"), "\"completed\""));
    CHECK(has(unit.state_line(), "\"level_ceiling_dbm\":10.0"));
    raise_taken = false;
    CHECK(has(set("\"level_dbm\":12,\"raise\":true"), "not taken over this socket"));
    CHECK(has(set("\"level_dbm\":12"), "rejected"));
    CHECK(has(set("\"level_dbm\":-3.2"), "\"completed\""));
    CHECK(has(unit.state_line(), "\"level_ceiling_dbm\":-3.2"));
    for (const char* bad : {"\"level_dbm\":41", "\"level_dbm\":\"5\"", "\"level_dbm\":1.25", "\"level_dbm\":5,\"raise\":1",
                            "\"level_dbm\":5,\"level_dbm\":5", "\"raise\":true", "\"level_dbm\":5,\"arm_id\":1"}) {
        CHECK(has(set(bad), "not a version 1 request"));
    }
    CHECK(has(unit.state_line(), "\"level_ceiling_dbm\":-3.2"));
    // Without the callback the order does not exist.
    CHECK(has(answer_supervisor_line("{\"v\":1,\"action\":\"ceiling\",\"level_dbm\":0}", mute), "rejected"));
    return true;
}

}  // namespace

int main() {
    return run_cases({{"messages of the frame", messages},
                      {"level texts", texts},
                      {"the supervisor keeps it", supervisor_keeps_it},
                      {"arming without one", arming_without_one},
                      {"a damaged record", damaged_record_blocks_arming},
                      {"the order of the socket", orders_of_the_socket}});
}
