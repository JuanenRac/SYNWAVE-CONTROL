// =============================================================================
// SYNWAVE - include/synwave/reference_telemetry.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

#include "synwave/ocxo_discipline.hpp"
#include "synwave/reference_registers.hpp"

namespace synwave::control {

// Names of the quality field of the telemetry contract of SYNWAVE-CORE.
enum class Quality { Valid, Invalid, Unavailable };

inline const char* quality_name(Quality quality) {
    switch (quality) {
        case Quality::Valid: return "VALID";
        case Quality::Invalid: return "INVALID";
        case Quality::Unavailable: return "UNAVAILABLE";
    }
    return "UNAVAILABLE";
}

// One reading. `value` counts only when the quality is Valid.
struct TelemetryReading {
    const char* metric_id = "";
    Quality quality = Quality::Unavailable;
    double value = 0.0;
    const char* unit = "";
    std::string sensor_state;
};

// CLOCK_REF_ERROR (ppb), RF_MUTE_FB (1 = the detector confirms silence), RF_CHAIN_STATE (bit 0 loop closed, bit 1 cut
// latched, bit 2 permission present) and CLOCK_OCXO_TUNE (% of the travel), in that order. It only reads.
inline std::array<TelemetryReading, 4> read_reference_telemetry(StatusRegisters& registers, TuningConverter& converter,
                                                                 const DisciplineConfig& config) {
    std::array<TelemetryReading, 4> out{{{"CLOCK_REF_ERROR", Quality::Unavailable, 0.0, "ppb", ""},
                                         {"RF_MUTE_FB", Quality::Unavailable, 0.0, "bool", ""},
                                         {"RF_CHAIN_STATE", Quality::Unavailable, 0.0, "bitmask", ""},
                                         {"CLOCK_OCXO_TUNE", Quality::Unavailable, 0.0, "%", ""}}};

    const ReferenceMeasurement measured = read_reference(registers);
    if (measured.read_ok) {
        if (measured.valid) {
            out[0].quality = Quality::Valid;
            out[0].value = measured.error_ppb;
        } else {
            // Without an external reference there is no datum; with one that cannot be measured the datum is bad.
            out[0].quality = measured.present ? Quality::Invalid : Quality::Unavailable;
        }
    }

    std::uint32_t mute = 0;
    if (registers.read(kRegMuteFeedback, mute)) {
        out[1].quality = (mute & kMuteReadingValid) != 0 ? Quality::Valid : Quality::Invalid;
        out[1].value = (mute & kMuteReadBack) != 0 ? 1.0 : 0.0;
        const bool closed = (mute & kMuteLoopClosed) != 0;
        const bool cut = (mute & kMuteCutLatched) != 0;
        const bool permission = (mute & kMutePermission) != 0;
        out[2].quality = Quality::Valid;
        out[2].value = (closed ? 1.0 : 0.0) + (cut ? 2.0 : 0.0) + (permission ? 4.0 : 0.0);
        out[2].sensor_state = std::string("loop_closed=") + (closed ? "1" : "0") + " cut_latched=" + (cut ? "1" : "0") +
                              " permission=" + (permission ? "1" : "0");
    }

    int code = 0;
    if (config.has_range() && converter.read_code(code)) {
        if (code >= config.code_min && code <= config.code_max) {
            out[3].quality = Quality::Valid;
            out[3].value = 100.0 * (static_cast<double>(code) - config.code_min) /
                           (static_cast<double>(config.code_max) - config.code_min);
            // At the end of its travel the OCXO has aged out of reach: a warning, not a good lock.
            if (code == config.code_min || code == config.code_max) {
                out[3].sensor_state = "at_limit";
            }
        } else {
            out[3].quality = Quality::Invalid;
        }
    }
    return out;
}

// One document of the telemetry contract. A reading that is not valid carries a null value, never a zero.
inline std::string telemetry_json(const TelemetryReading& reading, const std::string& source_id) {
    std::string out = std::string("{\"schema_version\":\"0.1\",\"metric_id\":\"") + reading.metric_id +
                      "\",\"source_id\":\"" + source_id + "\",\"value\":";
    if (reading.quality == Quality::Valid) {
        char text[32];
        std::snprintf(text, sizeof text, "%.10g", reading.value);
        out += text;
    } else {
        out += "null";
    }
    out += std::string(",\"unit\":\"") + reading.unit + "\",\"quality\":\"" + quality_name(reading.quality) + "\"";
    if (!reading.sensor_state.empty()) {
        out += ",\"sensor_state\":\"" + reading.sensor_state + "\"";
    }
    return out + "}";
}

}  // namespace synwave::control
