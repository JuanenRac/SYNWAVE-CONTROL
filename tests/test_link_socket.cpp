// =============================================================================
// SYNWAVE - tests/test_link_socket.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The two sockets of the simulated link program (Linux), served from a second thread.
#include <unistd.h>

#include <atomic>
#include <cstdlib>
#include <thread>

#include "synwave/link_socket_linux.hpp"
#include "synwave/sim_fpga_device.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

bool has(const std::optional<std::string>& text, const char* part) {
    return text && text->find(part) != std::string::npos;
}

SimProfile sim_profile() {
    std::string text;
    SimProfile out;
    detail::read_text_file(SYNWAVE_TEST_DIR "/sim_fpga_example.cfg", text);
    parse_sim_profile(text, out);
    return out;
}

struct Server {
    SimFpgaDevice device{sim_profile(), 0x99};
    LinkService service{device};
    LinkServer server;
    std::atomic<bool> stop{false};
    std::thread thread;
    std::string directory;

    explicit Server(uid_t orders) : server(service, orders) {
        char pattern[] = "/tmp/synwave-link-XXXXXX";
        directory = mkdtemp(pattern);
        std::string error;
        if (server.open(directory, error)) {
            thread = std::thread([this] {
                while (!stop) {
                    server.serve_once(2);
                }
            });
        }
    }
    void halt() {
        stop = true;
        if (thread.joinable()) {
            thread.join();
        }
    }
    ~Server() {
        halt();
        rmdir(directory.c_str());
    }
};

const char* const kOpen = "{\"v\":1,\"type\":\"session.open\",\"id\":\"1\",\"host_session_id\":5}";

bool one_connection_gives_the_orders() {
    Server server(getuid());
    LinkClient first(server.directory, 500);
    LinkClient second(server.directory, 500);
    CHECK(has(first.exchange("{\"v\":1,\"type\":\"link.state\",\"id\":\"0\"}"), "NOT_READY"));
    // Reading or disarming takes no right away from the one that will give the orders.
    CHECK(has(second.exchange("{\"v\":1,\"type\":\"engine.disarm\",\"id\":\"9\"}"), "\"OK\""));
    CHECK(has(first.exchange(kOpen), "\"OK\""));
    CHECK(has(second.exchange(kOpen), "FORBIDDEN"));
    CHECK(has(second.exchange("{\"v\":1,\"type\":\"link.state\",\"id\":\"2\"}"), "\"OK\""));
    first.beat(encode_beat(1, monotonic_ns(), 0x99));
    usleep(20000);
    server.halt();
    CHECK(server.device.heartbeat_alive());
    return true;
}

bool another_user_only_reads_and_gives_no_beat() {
    Server server(getuid() + 1);
    LinkClient client(server.directory, 500);
    CHECK(has(client.exchange(kOpen), "FORBIDDEN"));
    client.beat(encode_beat(1, monotonic_ns(), 0x99));
    usleep(20000);
    server.halt();
    CHECK(!server.device.heartbeat_alive());
    return true;
}

bool nobody_there_answers_nothing() {
    LinkClient client("/nonexistent");
    CHECK(!client.exchange(kOpen));
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"one connection gives the orders", one_connection_gives_the_orders},
        {"another user only reads and gives no beat", another_user_only_reads_and_gives_no_beat},
        {"nobody there answers nothing", nobody_there_answers_nothing},
    });
}
