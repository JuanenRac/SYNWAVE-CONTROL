// =============================================================================
// SYNWAVE - tools/pair_sim_main.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// SIMULATED synwave-pair (Linux): two units of one computer, over local datagram sockets; nothing reaches a network.
// Usage: synwave-pair-sim --id PAIR --serial SERIAL --listen PATH --peer PATH [--peer PATH2] --supervisor SOCKET
// [--lost-s N] (5 to 120, 10 by default). Every second it reads the state of its supervisor, tells the other unit and
// passes what the other one says to its supervisor. It orders nothing else; not started, the pair does not exist.
#include <poll.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>

#include "synwave/link_socket_linux.hpp"
#include "synwave/pair.hpp"

using namespace synwave::control;

namespace {

// One line to the supervisor on a connection of its own; empty without an answer.
std::string ask(const std::string& path, const std::string& line) {
    const int fd = detail::connect_local(path, SOCK_STREAM);
    if (fd < 0) {
        return {};
    }
    const std::string out = line + "\n";
    std::string answer;
    if (send(fd, out.data(), out.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(out.size())) {
        pollfd ready{fd, POLLIN, 0};
        char chunk[4096];
        ssize_t got = 0;
        while (answer.find('\n') == std::string::npos && answer.size() < sizeof chunk && poll(&ready, 1, 200) > 0 &&
               (got = recv(fd, chunk, sizeof chunk, 0)) > 0) {
            answer.append(chunk, static_cast<std::size_t>(got));
        }
    }
    close(fd);
    return answer.substr(0, answer.find('\n'));
}

}  // namespace

int main(int argc, char** argv) {
    std::string id;
    std::string serial;
    std::string listen_path;
    std::string supervisor;
    std::vector<std::string> peers;
    std::uint32_t lost_s = 10;
    bool ok = true;
    for (int i = 1; ok && i < argc; i += 2) {
        const std::string word = argv[i];
        ok = i + 1 < argc;
        const std::string value = ok ? argv[i + 1] : "";
        if (word == "--id") {
            id = value;
        } else if (word == "--serial") {
            serial = value;
        } else if (word == "--listen") {
            listen_path = value;
        } else if (word == "--peer") {
            peers.push_back(value);
        } else if (word == "--supervisor") {
            supervisor = value;
        } else {
            ok = ok && word == "--lost-s" && parse_uid(value, lost_s);
        }
    }
    sockaddr_un address{};
    if (!ok || !pair_name_allowed(id) || !pair_name_allowed(serial) || peers.empty() || peers.size() > 2 ||
        supervisor.empty() || !detail::local_address(listen_path, address)) {
        std::fprintf(stderr, "usage: %s --id PAIR --serial SERIAL --listen PATH --peer PATH [--peer PATH2] --supervisor SOCKET [--lost-s N]\n", argv[0]);
        return 2;
    }
    const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    unlink(listen_path.c_str());
    if (fd < 0 || bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0 ||
        chmod(listen_path.c_str(), 0660) != 0) {
        std::fprintf(stderr, "cannot create %s\n", listen_path.c_str());
        return 1;
    }
    PairReceiver receiver(id, serial, lost_s);
    PairBeat mine;
    mine.pair_id = id;
    mine.serial = serial;
    mine.boot = static_cast<std::uint64_t>(monotonic_ns()) ^ (static_cast<std::uint64_t>(getpid()) << 40);
    std::uint64_t next_beat = 0;
    bool was_lost = true;
    for (;;) {
        const std::uint64_t now = monotonic_ns() / 1'000'000;
        if (now >= next_beat) {
            next_beat = now + kPairBeatMs;
            const std::string state = ask(supervisor, "{\"v\":1,\"type\":\"state.get\"}");
            // A supervisor that does not answer is not beaten for: the other unit then counts this one as lost.
            if (!pair_state_member(state, "state").empty()) {
                mine.seq += 1;
                mine.state = pair_state_member(state, "state");
                mine.rf_measured_mute = pair_state_member(state, "rf_silent") == "true";
                mine.serving = mine.state == "TX_ACTIVE";
                mine.local_only = pair_state_member(state, "local_only") == "true";
                mine.revision = static_cast<std::uint32_t>(std::strtoul(pair_state_member(state, "config_revision").c_str(), nullptr, 10));
                const std::string line = encode_pair_beat(mine);
                for (const std::string& peer : peers) {
                    sockaddr_un to{};
                    if (detail::local_address(peer, to)) {
                        static_cast<void>(sendto(fd, line.data(), line.size(), MSG_DONTWAIT,
                                                 reinterpret_cast<const sockaddr*>(&to), sizeof to));
                    }
                }
            }
        }
        pollfd ready{fd, POLLIN, 0};
        if (poll(&ready, 1, 100) > 0) {
            char chunk[1024];
            const ssize_t got = recv(fd, chunk, sizeof chunk, 0);
            if (got > 0) {
                const auto beat = receiver.accept(std::string(chunk, static_cast<std::size_t>(got)),
                                                  monotonic_ns() / 1'000'000);
                if (beat) {
                    static_cast<void>(ask(supervisor, pair_peer_order(*beat)));
                }
            }
        }
        const bool lost = receiver.lost(monotonic_ns() / 1'000'000);
        if (lost != was_lost) {
            was_lost = lost;
            std::printf("%s\n", lost ? "PEER_LOST" : "PEER_HEARD");
            std::fflush(stdout);
        }
    }
}
