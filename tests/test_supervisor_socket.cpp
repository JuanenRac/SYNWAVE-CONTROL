// =============================================================================
// SYNWAVE - tests/test_supervisor_socket.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The Linux supervisor socket with the simulated supervisor behind it and a client on the same computer.
#include "synwave/supervisor_socket_linux.hpp"

#include <cstdlib>
#include <string>

#include "protection_support.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

const std::string kMute = "{\"v\":1,\"action\":\"mute\"}\n";

// A directory only this user can enter, removed at the end of the case.
struct Scratch {
    char name[32] = "/tmp/synwave-sup-XXXXXX";
    std::string path;
    Scratch() {
        if (mkdtemp(name) == nullptr) {
            std::exit(2);
        }
        path = std::string(name) + "/s.sock";
    }
    ~Scratch() {
        unlink(path.c_str());
        rmdir(name);
    }
};

int connect_to(const std::string& path) {
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    path.copy(addr.sun_path, sizeof addr.sun_path - 1);
    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd >= 0 && connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

// Connects, sends, lets the server take its turn and returns what came back. The socket buffers both directions, so no
// thread is needed.
std::string order(SupervisorSocket& server, const std::string& path, const std::string& request, const MuteOrder& mute) {
    const int fd = connect_to(path);
    if (fd < 0 || send(fd, request.data(), request.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(request.size()) ||
        !server.serve_once(1000, mute)) {
        return "no exchange";
    }
    std::string reply;
    char chunk[128];
    ssize_t got = 0;
    while ((got = recv(fd, chunk, sizeof chunk, 0)) > 0) {
        reply.append(chunk, static_cast<std::size_t>(got));
    }
    ::close(fd);
    return reply;
}

bool starts(const std::string& reply, const char* status) {
    return reply.rfind("{\"v\":1,\"status\":\"" + std::string(status) + "\",", 0) == 0;
}

bool nothing_is_created_without_configuration() {
    Config config;
    SupervisorSocket server;
    std::string error;
    CHECK(server.open(config, error));
    CHECK(!server.listening());
    CHECK(!server.serve_once(0, [] { return MuteResult::Confirmed; }));
    return true;
}

bool an_order_over_the_socket_mutes_the_simulated_transmitter() {
    Scratch scratch;
    Config config;
    config.supervisor_socket = scratch.path;
    TransmitterTwin twin(config);
    Supervisor supervisor(config, twin);
    ExampleProtection protection{twin, supervisor};
    CHECK(supervisor.request_start());
    for (int i = 0; i < 200 && supervisor.state() != State::Ready; ++i) {
        twin.advance();
        supervisor.step();
    }
    CHECK(supervisor.request_on_air());
    const MuteOrder mute = [&] { return supervisor.request_mute(); };

    SupervisorSocket server;
    std::string error;
    CHECK(server.open(config, error));
    CHECK(!server.serve_once(0, mute));
    CHECK(starts(order(server, scratch.path, "{\"v\":1,\"action\":\"unmute\"}\n", mute), "rejected"));
    CHECK(twin.rf_active());
    CHECK(starts(order(server, scratch.path, kMute, mute), "completed"));
    CHECK(!twin.rf_active());
    CHECK(supervisor.state() == State::Ready);
    CHECK(starts(order(server, scratch.path, kMute, mute), "completed"));
    return true;
}

bool a_broken_request_is_refused_and_orders_nothing() {
    Scratch scratch;
    Config config;
    config.supervisor_socket = scratch.path;
    config.supervisor_socket_timeout_ms = 30;
    SupervisorSocket server;
    std::string error;
    CHECK(server.open(config, error));
    int calls = 0;
    const MuteOrder mute = [&] {
        ++calls;
        return MuteResult::Confirmed;
    };
    CHECK(starts(order(server, scratch.path, "{\"v\":1,\"action\":\"mute\"}", mute), "rejected"));  // no line feed
    CHECK(starts(order(server, scratch.path, std::string(600, 'x') + "\n", mute), "rejected"));
    CHECK(calls == 0);
    // A client that leaves before the answer does not stop the server, and its order is carried out.
    const int fd = connect_to(scratch.path);
    CHECK(fd >= 0 && send(fd, kMute.data(), kMute.size(), MSG_NOSIGNAL) > 0);
    ::close(fd);
    CHECK(server.serve_once(1000, mute));
    CHECK(calls == 1);
    CHECK(starts(order(server, scratch.path, kMute, mute), "completed"));
    return true;
}

bool the_socket_file_has_the_configured_permissions_and_is_removed() {
    for (const int mode : {0600, 0660}) {
        Scratch scratch;
        Config config;
        config.supervisor_socket = scratch.path;
        config.supervisor_socket_mode = mode;
        struct stat found{};
        {
            SupervisorSocket server;
            std::string error;
            CHECK(server.open(config, error));
            CHECK(lstat(scratch.path.c_str(), &found) == 0 && S_ISSOCK(found.st_mode));
            CHECK((found.st_mode & 0777) == static_cast<mode_t>(mode));
        }
        CHECK(lstat(scratch.path.c_str(), &found) != 0);
    }
    return true;
}

bool a_path_in_use_is_left_alone_and_a_dead_socket_is_replaced() {
    Scratch scratch;
    Config config;
    config.supervisor_socket = scratch.path;
    std::string error;
    SupervisorSocket first;
    CHECK(first.open(config, error));
    SupervisorSocket second;
    CHECK(!second.open(config, error));
    CHECK(!second.listening());
    // The first one has that probe waiting and still serves.
    CHECK(first.serve_once(1000, [] { return MuteResult::Confirmed; }));
    CHECK(starts(order(first, scratch.path, kMute, [] { return MuteResult::Confirmed; }), "completed"));
    first.close();

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    scratch.path.copy(addr.sun_path, sizeof addr.sun_path - 1);
    const int dead = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK(dead >= 0 && bind(dead, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == 0);
    ::close(dead);
    CHECK(second.open(config, error));
    second.close();

    std::FILE* file = std::fopen(scratch.path.c_str(), "w");
    CHECK(file != nullptr);
    std::fclose(file);
    CHECK(!second.open(config, error));
    struct stat found{};
    CHECK(lstat(scratch.path.c_str(), &found) == 0 && S_ISREG(found.st_mode));
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"nothing_is_created_without_configuration", nothing_is_created_without_configuration},
        {"an_order_over_the_socket_mutes_the_simulated_transmitter",
         an_order_over_the_socket_mutes_the_simulated_transmitter},
        {"a_broken_request_is_refused_and_orders_nothing", a_broken_request_is_refused_and_orders_nothing},
        {"the_socket_file_has_the_configured_permissions_and_is_removed",
         the_socket_file_has_the_configured_permissions_and_is_removed},
        {"a_path_in_use_is_left_alone_and_a_dead_socket_is_replaced",
         a_path_in_use_is_left_alone_and_a_dead_socket_is_replaced},
    });
}
