// =============================================================================
// SYNWAVE - tools/link_sim_main.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// SIMULATED link program (Linux): synwave-link against the simulated FPGA. Usage: synwave-link-sim SIM_PROFILE SOCKET_DIR
// [--enable-engine] [--loaded-generation N] [--orders-uid N]. It makes SOCKET_DIR/link.sock and SOCKET_DIR/link-hb.sock.
// Without --enable-engine the simulated FPGA never arms; without --loaded-generation it has no configuration and never
// arms either. Orders are taken from the user given, by default the one that runs this program. Nothing is emitted.
#include <unistd.h>

#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>

#include "synwave/link_socket_linux.hpp"
#include "synwave/sim_fpga_device.hpp"

using namespace synwave::control;

namespace {
volatile std::sig_atomic_t stop_asked = 0;
}

int main(int argc, char** argv) {
    bool engine = false;
    std::uint32_t generation = 0;
    std::uint32_t uid = getuid();
    bool options_ok = argc >= 3;
    for (int i = 3; options_ok && i < argc; ++i) {
        const std::string word = argv[i];
        if (word == "--enable-engine") {
            engine = true;
        } else if (word == "--loaded-generation") {
            options_ok = i + 1 < argc && parse_uid(argv[++i], generation);
        } else if (word == "--orders-uid") {
            options_ok = i + 1 < argc && parse_uid(argv[++i], uid);
        } else {
            options_ok = false;
        }
    }
    std::string text;
    SimProfile profile;
    if (!options_ok || !detail::read_text_file(argv[1], text) || !parse_sim_profile(text, profile)) {
        std::fprintf(stderr, "usage: %s SIM_PROFILE SOCKET_DIR [--enable-engine] [--loaded-generation N] [--orders-uid N]\n", argv[0]);
        return 2;
    }
    std::random_device random;
    const std::uint64_t boot = (static_cast<std::uint64_t>(random()) << 32 | random()) | 1u;
    SimFpgaDevice device(profile, boot);
    device.enable_engine(engine);
    device.set_generation(generation);
    LinkService service(device);
    LinkServer server(service, static_cast<uid_t>(uid));
    std::string error;
    if (!server.open(argv[2], error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::signal(SIGINT, [](int) { stop_asked = 1; });
    std::signal(SIGTERM, [](int) { stop_asked = 1; });
    std::printf("SIMULATED link ready\n");
    std::fflush(stdout);
    std::uint64_t last = monotonic_ns() / 1'000'000;
    while (stop_asked == 0) {
        server.serve_once(1);
        const std::uint64_t now = monotonic_ns() / 1'000'000;
        device.advance(now - last);
        last = now;
    }
    service.disarm();
    return 0;
}
