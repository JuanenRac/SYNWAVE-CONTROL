// =============================================================================
// SYNWAVE - tools/can_sim_main.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// SIMULATED synwave-can (Linux): the host end of the bus with made-up modules, on DIR/can.sock. Usage:
// synwave-can-sim DIR [--node ADDR:TYPE]... (a simulated module) [--expect ADDR:TYPE]... (what the profile asks for)
// [--cooling-required] [--state-dir DIR] (fan hours) [--off] (no interface). Console on standard input: "silent ADDR",
// "back ADDR", "fans-stopped N", "bus-off", "bus-on", "quit". No bus of a computer is opened.
#include <poll.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <deque>
#include <sstream>
#include <string>
#include <vector>

#include "synwave/can_protocol_host.hpp"
#include "synwave/link_socket_linux.hpp"

using namespace synwave::control;

namespace {

bool address_and_type(const std::string& text, std::uint32_t& address, std::uint32_t& type) {
    const std::size_t colon = text.find(':');
    return colon != std::string::npos && parse_uid(text.substr(0, colon), address) &&
           parse_uid(text.substr(colon + 1), type) && address >= 1 && address <= 30 && type >= 1 && type <= 255;
}

struct Client {
    int fd;
    std::string pending;
    bool orders;
};

}  // namespace

int main(int argc, char** argv) {
    CanConfig config;
    std::vector<SimCanNode> nodes;
    std::string directory;
    std::string state_dir;
    bool ok = true;
    for (int i = 1; i < argc; ++i) {
        const std::string word = argv[i];
        std::uint32_t address = 0;
        std::uint32_t type = 0;
        if (word == "--node" || word == "--expect") {
            ok = ok && i + 1 < argc && address_and_type(argv[++i], address, type);
            if (ok && word == "--node") {
                nodes.push_back({static_cast<std::uint8_t>(address), static_cast<std::uint8_t>(type),
                                 0x1000u + nodes.size()});
            } else if (ok) {
                config.expected.push_back({static_cast<std::uint8_t>(address), static_cast<std::uint8_t>(type)});
            }
        } else if (word == "--cooling-required") {
            config.cooling_required = true;
        } else if (word == "--off") {
            config.enabled = false;
        } else if (word == "--state-dir") {
            ok = ok && i + 1 < argc;
            state_dir = ok ? argv[++i] : "";
        } else {
            ok = ok && directory.empty();
            directory = word;
        }
    }
    if (!ok || directory.empty()) {
        std::fprintf(stderr, "usage: %s DIR [--node ADDR:TYPE] [--expect ADDR:TYPE] [--cooling-required] [--state-dir DIR] [--off]\n", argv[0]);
        return 2;
    }
    std::string error;
    const std::string path = directory + "/can.sock";
    const int listening = detail::listen_local(path, SOCK_STREAM, error);
    if (listening < 0) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::deque<CanFrame> to_nodes;
    std::deque<CanFrame> to_host;
    CanService service(config, [&](const CanFrame& frame) { to_nodes.push_back(frame); }, state_dir);
    const CanService::Send reply = [&](const CanFrame& frame) { to_host.push_back(frame); };
    std::vector<Client> clients;
    const auto start = std::chrono::steady_clock::now();
    const auto now_ms = [&] {
        return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
    };
    bool console = true;
    std::string typed;
    for (;;) {
        for (SimCanNode& node : nodes) {
            node.step(now_ms(), reply);
        }
        while (!to_host.empty() || !to_nodes.empty()) {
            if (!to_nodes.empty()) {
                for (SimCanNode& node : nodes) {
                    node.receive(to_nodes.front(), reply);
                }
                to_nodes.pop_front();
            } else {
                service.frame(to_host.front(), now_ms());
                to_host.pop_front();
            }
        }
        service.step(now_ms());
        std::vector<pollfd> waiting{{listening, POLLIN, 0}, {console ? STDIN_FILENO : -1, POLLIN, 0}};
        for (const Client& client : clients) {
            waiting.push_back({client.fd, POLLIN, 0});
        }
        if (poll(waiting.data(), waiting.size(), 10) <= 0) {
            continue;
        }
        for (std::size_t i = clients.size(); i-- > 0;) {
            if (waiting[2 + i].revents == 0) {
                continue;
            }
            Client& client = clients[i];
            char chunk[1024];
            const ssize_t got = recv(client.fd, chunk, sizeof chunk, 0);
            bool keep = got > 0;
            if (got > 0) {
                client.pending.append(chunk, static_cast<std::size_t>(got));
                for (std::size_t end = client.pending.find('\n'); keep && end != std::string::npos;
                     end = client.pending.find('\n')) {
                    const std::string line = client.pending.substr(0, end);
                    client.pending.erase(0, end + 1);
                    // The right to order goes to the first connection of this user that permits.
                    const auto object = parse_link_object(line);
                    if (!client.orders && object && link_text(*object, "type") == "can.permit" &&
                        detail::peer_is(client.fd, getuid())) {
                        bool taken = false;
                        for (const Client& other : clients) {
                            taken = taken || other.orders;
                        }
                        client.orders = !taken;
                    }
                    const std::string answer = answer_can_line(service, line, client.orders, now_ms());
                    keep = send(client.fd, answer.data(), answer.size(), MSG_NOSIGNAL | MSG_DONTWAIT) ==
                           static_cast<ssize_t>(answer.size());
                }
                keep = keep && client.pending.size() < kLinkLineMax;
            }
            if (!keep) {
                close(client.fd);
                clients.erase(clients.begin() + static_cast<std::ptrdiff_t>(i));
            }
        }
        if (waiting[0].revents != 0) {
            const int fd = accept4(listening, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
            if (fd >= 0 && clients.size() < 2) {
                clients.push_back({fd, {}, false});
            } else if (fd >= 0) {
                close(fd);
            }
        }
        if (waiting[1].revents != 0) {
            char chunk[256];
            const ssize_t got = read(STDIN_FILENO, chunk, sizeof chunk);
            if (got <= 0) {
                console = false;  // no console: it runs until it is stopped
                continue;
            }
            typed.append(chunk, static_cast<std::size_t>(got));
            for (std::size_t end = typed.find('\n'); end != std::string::npos; end = typed.find('\n')) {
                std::istringstream in(typed.substr(0, end));
                typed.erase(0, end + 1);
                std::string word;
                std::string value;
                std::uint32_t number = 0;
                in >> word >> value;
                const bool given = parse_uid(value, number);
                if (word == "quit") {
                    service.flush();
                    unlink(path.c_str());
                    return 0;
                }
                if (word == "bus-off") {
                    service.bus_off();
                } else if (word == "bus-on") {
                    service.bus_recovered();
                } else if (given && (word == "silent" || word == "back" || word == "fans-stopped")) {
                    for (SimCanNode& node : nodes) {
                        if (word == "fans-stopped") {
                            node.stopped_fans = static_cast<int>(number);
                        } else if (node.address == number) {
                            node.silent = word == "silent";
                        }
                    }
                }
                std::printf("%s\n", can_summary_line(service.summary()).c_str());
                std::fflush(stdout);
            }
        }
    }
}
