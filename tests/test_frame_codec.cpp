// =============================================================================
// SYNWAVE - tests/test_frame_codec.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "synwave/frame_codec.hpp"
#include "test_support.hpp"

using namespace synwave::control;
namespace frame = synwave::frame;

namespace {

bool every_shared_case() {
    const std::string digits = "123456789";
    const std::vector<std::uint8_t> check(digits.begin(), digits.end());
    CHECK(static_cast<std::uint32_t>(~frame_crc32c(check)) == 0xE3069283u);

    // The cases of SYNWAVE-CORE: id result answerable type sequence transaction boot generation flags frame.
    std::ifstream file(SYNWAVE_TEST_DIR "/frame_vectors.txt");
    int cases = 0;
    for (std::string line; std::getline(file, line);) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::istringstream in(line);
        std::string id, result, hex;
        int answerable = 0;
        unsigned type = 0, flags = 0;
        std::uint32_t sequence = 0, transaction = 0, generation = 0;
        std::uint64_t boot = 0;
        CHECK(static_cast<bool>(in >> id >> result >> answerable >> type >> sequence >> transaction >> boot >>
                                generation >> flags >> hex));
        std::vector<std::uint8_t> bytes;
        for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
            bytes.push_back(static_cast<std::uint8_t>(std::strtoul(hex.substr(i, 2).c_str(), nullptr, 16)));
        }
        const Decoded read = decode_frame(bytes);
        CHECK(result == frame::name(read.result));
        if (result == "OK") {
            CHECK(read.frame.type == type && read.frame.sequence == sequence);
            CHECK(read.frame.transaction_id == transaction && read.frame.boot_id == boot);
            CHECK(read.frame.generation == generation && read.frame.flags == flags);
            CHECK(encode_frame(read.frame) == bytes);
        } else {
            CHECK(read.answerable == (answerable == 1));
        }
        ++cases;
    }
    CHECK(cases == 29);
    return true;
}

bool every_single_bit_error_is_dropped() {
    Frame heartbeat;
    heartbeat.type = static_cast<std::uint16_t>(frame::Message::Heartbeat);
    heartbeat.payload.assign(16, 0);
    const auto good = encode_frame(heartbeat);
    for (std::size_t bit = 0; bit < good.size() * 8; ++bit) {
        auto broken = good;
        broken[bit / 8] = static_cast<std::uint8_t>(broken[bit / 8] ^ (1u << (bit % 8)));
        const Decoded read = decode_frame(broken);
        CHECK(!read.answerable && read.result == (bit < 32 ? frame::Result::BadMagic : frame::Result::BadCrc));
    }
    heartbeat.payload.assign(12, 0);
    CHECK(encode_frame(heartbeat).empty());
    return true;
}

}  // namespace

int main() {
    return run_cases({{"every shared case", every_shared_case},
                      {"every single bit error is dropped", every_single_bit_error_is_dropped}});
}
