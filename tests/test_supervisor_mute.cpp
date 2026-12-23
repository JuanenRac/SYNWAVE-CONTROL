// =============================================================================
// SYNWAVE - tests/test_supervisor_mute.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The mute order against the simulated supervisor, its messages and the settings of its socket.
#include "synwave/supervisor_protocol.hpp"

#include <cstdlib>
#include <string>

#include "protection_support.hpp"
#include "test_support.hpp"

using namespace synwave::control;

namespace {

Config defaults() {
    Config config;
    std::string error;
    if (!load_config_file(SYNWAVE_DEFAULTS_CFG, config, error)) {
        std::printf("bad test configuration: %s\n", error.c_str());
        std::exit(2);
    }
    return config;
}

struct Bench {
    Config config = defaults();
    TransmitterTwin twin{config};
    Supervisor supervisor{config, twin};
    ExampleProtection protection{twin, supervisor};

    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) {
            twin.advance();
            supervisor.step();
        }
    }

    bool go_on_air() {
        if (!supervisor.request_start()) {
            return false;
        }
        for (int i = 0; i < 200 && supervisor.state() != State::Ready; ++i) {
            run(1);
        }
        return supervisor.request_on_air() && twin.rf_active();
    }

    bool every_stage_on() const {
        return twin.stage_on(Stage::Psu) && twin.stage_on(Stage::Exciter) && twin.stage_on(Stage::Pa);
    }
};

bool a_mute_on_air_takes_the_rf_off_and_keeps_the_stages() {
    Bench bench;
    CHECK(bench.go_on_air());
    CHECK(bench.supervisor.request_mute() == MuteResult::Confirmed);
    CHECK(!bench.twin.rf_active());
    CHECK(bench.supervisor.state() == State::Ready);
    CHECK(bench.supervisor.request_mute() == MuteResult::Confirmed);
    for (int i = 0; i < 400; ++i) {
        bench.run(1);
        CHECK(!bench.twin.rf_active());
    }
    CHECK(bench.every_stage_on());
    CHECK(bench.supervisor.fault() == Fault::None);
    CHECK(bench.supervisor.request_on_air());
    CHECK(bench.twin.rf_active());
    return true;
}

bool a_mute_during_an_automatic_inhibit_stops_the_automatic_release() {
    Bench bench;
    CHECK(bench.go_on_air());
    for (int i = 0; i < 200 && !bench.supervisor.rf_inhibited(); ++i) {
        bench.run(1);
    }
    CHECK(bench.twin.muted());
    CHECK(bench.supervisor.request_mute() == MuteResult::Confirmed);
    for (int i = 0; i < 400; ++i) {
        bench.run(1);
        CHECK(!bench.twin.rf_active());
    }
    return true;
}

bool a_mute_never_enables_the_rf_in_any_other_state() {
    Bench bench;
    CHECK(bench.supervisor.request_mute() == MuteResult::Confirmed);
    CHECK(bench.supervisor.state() == State::Off);
    CHECK(bench.supervisor.request_start());
    CHECK(bench.supervisor.request_mute() == MuteResult::Confirmed);
    CHECK(bench.supervisor.state() == State::Starting);
    for (int i = 0; i < 100; ++i) {
        bench.run(1);
        CHECK(!bench.twin.rf_active());
    }
    CHECK(bench.supervisor.state() == State::Ready);
    return true;
}

bool a_silent_link_is_not_confirmed() {
    Bench bench;
    CHECK(bench.go_on_air());
    bench.twin.set_telemetry_lost(true);
    bench.run(1);
    CHECK(bench.supervisor.request_mute() == MuteResult::Unconfirmed);
    CHECK(!bench.twin.rf_active());
    bench.twin.set_telemetry_lost(false);
    bench.run(20);
    CHECK(!bench.twin.rf_active());
    return true;
}

bool the_answers_say_only_what_is_known() {
    int calls = 0;
    MuteResult result = MuteResult::Confirmed;
    const MuteOrder mute = [&] {
        ++calls;
        return result;
    };
    const std::string request = "{\"v\":1,\"action\":\"mute\"}";
    const auto says = [&](const std::string& line, const char* status) {
        const std::string answer = answer_supervisor_line(line, mute);
        return answer.size() <= kSupervisorLineMax && answer.back() == '\n' &&
               answer.rfind("{\"v\":1,\"status\":\"" + std::string(status) + "\",", 0) == 0;
    };
    CHECK(says(request, "completed"));
    CHECK(says(" { \"action\" : \"mute\" , \"v\" : 1 , \"id\" : \"a\\\"b\" } \r", "completed"));
    result = MuteResult::Unconfirmed;
    CHECK(says(request, "accepted"));
    result = MuteResult::NotMuted;
    CHECK(says(request, "failed"));
    CHECK(calls == 4);
    for (const char* bad : {"", "mute", "{}", "{\"v\":1}", "{\"action\":\"mute\"}", "{\"v\":2,\"action\":\"mute\"}",
                            "{\"v\":\"1\",\"action\":\"mute\"}", "{\"v\":1,\"action\":\"unmute\"}",
                            "{\"v\":1,\"action\":mute}", "{\"v\":1,\"action\":\"mute\"", "{\"v\":1,\"action\":\"mute\"}x",
                            "{\"v\":1,\"action\":\"mute\",\"action\":\"unmute\"}",
                            "{\"v\":1,\"action\":\"mute\",\"x\":{}}", "{\"v\":1,\"action\":\"mute\",}"}) {
        CHECK(says(bad, "rejected"));
    }
    CHECK(says(request + std::string(kSupervisorLineMax, ' '), "rejected"));
    CHECK(calls == 4);
    return true;
}

bool the_socket_is_off_unless_configured_and_its_settings_are_bounded() {
    Config config = defaults();
    CHECK(config.supervisor_socket.empty());
    CHECK(config.supervisor_socket_mode == 0600);
    std::string error;
    CHECK(parse_config("supervisor_socket = /run/synwave/supervisor.sock\nsupervisor_socket_mode = 0660\n"
                       "supervisor_socket_timeout_ms = 450\n",
                       config, error));
    CHECK(config.supervisor_socket == "/run/synwave/supervisor.sock");
    CHECK(config.supervisor_socket_mode == 0660);
    CHECK(config.supervisor_socket_timeout_ms == 450);
    for (const char* bad : {"supervisor_socket =", "supervisor_socket = relative.sock", "supervisor_socket_mode = 0666",
                            "supervisor_socket_mode = 777", "supervisor_socket_timeout_ms = 9",
                            "supervisor_socket_timeout_ms = 451"}) {
        CHECK(!parse_config(bad, config, error));
    }
    CHECK(!parse_config("supervisor_socket = /" + std::string(100, 'a'), config, error));
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"a_mute_on_air_takes_the_rf_off_and_keeps_the_stages", a_mute_on_air_takes_the_rf_off_and_keeps_the_stages},
        {"a_mute_during_an_automatic_inhibit_stops_the_automatic_release",
         a_mute_during_an_automatic_inhibit_stops_the_automatic_release},
        {"a_mute_never_enables_the_rf_in_any_other_state", a_mute_never_enables_the_rf_in_any_other_state},
        {"a_silent_link_is_not_confirmed", a_silent_link_is_not_confirmed},
        {"the_answers_say_only_what_is_known", the_answers_say_only_what_is_known},
        {"the_socket_is_off_unless_configured_and_its_settings_are_bounded",
         the_socket_is_off_unless_configured_and_its_settings_are_bounded},
    });
}
