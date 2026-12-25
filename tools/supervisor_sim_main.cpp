// =============================================================================
// SYNWAVE - tools/supervisor_sim_main.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// SIMULATED supervisor (Linux). Usage: synwave-supervisor-sim LIMITS_FILE [SOCKET_PATH [STATE_DIR]] [--socket-arm]
// [--no-require-ceiling] (arms without a stored level ceiling; without it none arms) [--fan-limits FILE] [--shed-limits FILE] (without them fan hours are counted and no load is switched)
// [--dac-limits FILE] (the temperature of the converter module, only lower than the factory 85/80) [--continuity FILE] (without it nothing is offered) [--boot-cause power|watchdog|software|update|unknown] (simulated;
// only "power" can lead to an offer to resume). [--reference-limits FILE] (counts the time without reference and lets an FM transmitter go on for it; without it there is
// none) [--renew-window-days N] (a new period may be
// asked for when no more than N days are left; 7 by default, 0 only once used up) [--require-first-reference] (no
// order to transmit until a reference was seen once; off by default) [--can DIR] (PA_READY and COOLING_OK also need
// synwave-can-sim on DIR/can.sock) [--level-calibration FILE] (the two limits of the output level on the simulated
// attenuator) [--link DIR] (arms and transmits only through synwave-link-sim on DIR/link.sock and DIR/link-hb.sock, and gives
// it the heartbeat) [--hmi-uid N] (the user allowed to order a power cycle of the screen; without it nobody). Console orders on standard input; the socket, when given, takes the mute, state.get and a lower ceiling of the output
// level, and "arm", "activate" and a higher ceiling only with --socket-arm (off by default). It ends with "quit" or at the end of the input.
#include <poll.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <memory>
#include <string>

#include "synwave/link_socket_linux.hpp"
#include "synwave/supervisor_console.hpp"
#include "synwave/supervisor_socket_linux.hpp"

using namespace synwave::control;

int main(int argc, char** argv) {
    TxLimits limits;
    bool socket_arm = false;
    bool require_first_reference = false;
    bool require_ceiling = true;
    ServiceLimits services;
    bool options_ok = true;
    std::string link_dir;
    std::string can_dir;
    long long hmi_uid = -1;
    // The options are taken out; what is left are the positional arguments.
    int kept = 1;
    for (int i = 1; i < argc; ++i) {
        const std::string word = argv[i];
        if (word == "--socket-arm") {
            socket_arm = true;
        } else if (word == "--require-ceiling") {
            require_ceiling = true;  // the default, kept so that it can be said
        } else if (word == "--no-require-ceiling") {
            require_ceiling = false;
        } else if (word == "--fan-limits") {
            options_ok = options_ok && i + 1 < argc && load_fan_limits(argv[++i], services.fans);
        } else if (word == "--shed-limits") {
            options_ok = options_ok && i + 1 < argc && load_shed_limits(argv[++i], services.shed);
        } else if (word == "--dac-limits") {
            std::string text;
            options_ok = options_ok && i + 1 < argc && detail::read_text_file(argv[++i], text);
            if (options_ok && !parse_dac_thermal_limits(text, services.dac)) {
                std::fprintf(stderr, "dac limits refused (cut 85 at most, release 5 under it or more): the factory 85/80 stay\n");
            }
        } else if (word == "--continuity") {
            options_ok = options_ok && i + 1 < argc && load_continuity_options(argv[++i], services.continuity);
        } else if (word == "--reference-limits") {
            options_ok = options_ok && i + 1 < argc && load_reference_limits(argv[++i], services.reference);
        } else if (word == "--renew-window-days") {
            options_ok = options_ok && i + 1 < argc && parse_uid(argv[++i], services.renew_window_days) &&
                         services.renew_window_days <= 365;
        } else if (word == "--require-first-reference") {
            require_first_reference = true;
        } else if (word == "--level-calibration") {
            std::string text;
            options_ok = options_ok && i + 1 < argc && detail::read_text_file(argv[++i], text) &&
                         parse_level_calibration(text, services.level);
        } else if (word == "--can") {
            options_ok = options_ok && i + 1 < argc;
            can_dir = options_ok ? argv[++i] : "";
        } else if (word == "--link") {
            options_ok = options_ok && i + 1 < argc;
            link_dir = options_ok ? argv[++i] : "";
        } else if (word == "--hmi-uid") {
            std::uint32_t uid = 0;
            options_ok = options_ok && i + 1 < argc && parse_uid(argv[++i], uid);
            hmi_uid = options_ok ? static_cast<long long>(uid) : -1;
        } else if (word == "--boot-cause") {
            options_ok = options_ok && i + 1 < argc && parse_boot_cause(argv[++i], services.boot_cause);
        } else {
            argv[kept++] = argv[i];
        }
    }
    argc = kept;
    services.reference.require_first_reference = require_first_reference;
    if (!options_ok || argc < 2 || argc > 4 || !load_tx_limits(argv[1], limits)) {
        std::fprintf(stderr, "usage: %s LIMITS_FILE [SOCKET_PATH [STATE_DIR]] [--socket-arm] [--no-require-ceiling] [--fan-limits FILE] [--shed-limits FILE] [--continuity FILE] [--boot-cause CAUSE] [--dac-limits FILE] [--reference-limits FILE] [--renew-window-days N] [--require-first-reference] [--link DIR] [--can DIR] [--level-calibration FILE] [--hmi-uid N] (every file given has to be readable)\n", argv[0]);
        return 2;
    }
    Config config;
    config.supervisor_socket = argc >= 3 ? argv[2] : "";
    SupervisorSocket socket;
    std::string error;
    if (!socket_timeout_allowed(config, limits, error) || !socket.open(config, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    SimulatedSupervisor supervisor(limits, {}, argc == 4 ? argv[3] : "", services);
    supervisor.require_ceiling(require_ceiling);
    const MuteOrder mute = [&] { return supervisor.mute(); };
    const StateQuery state = [&] { return supervisor.state_line(); };
    AirOrders air;
    if (socket_arm) {
        air.arm = [&] { return supervisor.arm_order(); };
        air.activate = [&](std::uint32_t arm_id) { return supervisor.activate_order(arm_id); };
    }
    const CeilingOrder ceiling = [&](int tenths, bool raise) { return supervisor.ceiling_order(tenths, raise, socket_arm); };
    const ContinuityOrders continuity{[&] { return supervisor.continuity_line(); },
                                      [&](const PeerReport& report) { return supervisor.peer_order(report); }};
    ExtraOrders extra;
    if (socket_arm) {
        extra.renew_holdover = [&](const std::string& actor, const std::string& origin) {
            return supervisor.renew_holdover_order(actor, origin);
        };
    }
    if (hmi_uid >= 0) {
        socket.set_hmi_uid(static_cast<uid_t>(hmi_uid));
        extra.power_cycle = [&] { return supervisor.power_cycle_order(); };
    }
    LinkClient link(link_dir);
    std::unique_ptr<FpgaPort> port;
    if (!link_dir.empty()) {
        // A new session number on every start.
        const auto session = static_cast<std::uint64_t>(monotonic_ns()) ^ (static_cast<std::uint64_t>(getpid()) << 40);
        port = std::make_unique<FpgaPort>([&](const std::string& line) { return link.exchange(line); },
                                          [&](const BeatMessage& beat) { link.beat(beat); }, session);
        supervisor.attach_fpga(*port, monotonic_ns);
    }
    LinkClient can(can_dir, 20, "can.sock");
    if (!can_dir.empty()) {
        supervisor.attach_can([&](const std::string& line) { return can.exchange(line); });
    }
    const auto start = std::chrono::steady_clock::now();
    const auto now_ms = [&] {
        return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
    };
    // A pass several times within the shortest age a reading may have.
    // With the link, often enough for its heartbeat.
    const int quarter = static_cast<int>(limits.fast_age_ms / 4 > 0 ? limits.fast_age_ms / 4 : 1);
    const int period_ms = (port || !can_dir.empty()) && quarter > 10 ? 10 : quarter;
    std::string pending;
    for (;;) {
        supervisor.set_wall_clock(static_cast<std::int64_t>(std::time(nullptr)));
        supervisor.step(now_ms());
        socket.serve_once(0, mute, state, air, ceiling, continuity, extra);
        pollfd input{STDIN_FILENO, POLLIN, 0};
        if (poll(&input, 1, period_ms) <= 0) {
            continue;
        }
        char chunk[256];
        const ssize_t got = read(STDIN_FILENO, chunk, sizeof chunk);
        if (got <= 0) {
            supervisor.flush();
            return 0;
        }
        pending.append(chunk, static_cast<std::size_t>(got));
        for (std::size_t end = pending.find('\n'); end != std::string::npos; end = pending.find('\n')) {
            const std::string line = pending.substr(0, end);
            pending.erase(0, end + 1);
            if (line == "quit") {
                supervisor.flush();
                return 0;
            }
            supervisor.step(now_ms());
            std::printf("%s\n", supervisor.command(line).c_str());
            std::fflush(stdout);
        }
    }
}
