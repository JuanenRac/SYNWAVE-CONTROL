// =============================================================================
// SYNWAVE - include/synwave/reference_twin.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#pragma once

#include <cmath>
#include <cstdint>

#include "synwave/ocxo_discipline.hpp"
#include "synwave/reference_registers.hpp"

namespace synwave::control {

// A host stand-in for the FPGA registers, the tuning converter and the OCXO. Every number is given by the bench and
// none of it describes a real part. The measurement is refreshed once per gate, in units of 0.1 ppb, and a reference
// further than the FPGA limit (100 ppm) is not valid.
class ReferenceTwin final : public StatusRegisters, public TuningConverter {
public:
    ReferenceTwin(int start_code, int centre_code, double ppb_per_code, double gate_s)
        : code_(start_code), centre_(centre_code), slope_(ppb_per_code), gate_s_(gate_s) {}

    // The frequency of the OCXO against nominal with the converter at its centre, its drift, and the reference.
    double ocxo_offset_ppb = 0.0;
    double ocxo_drift_ppb_per_s = 0.0;
    double external_offset_ppb = 0.0;
    bool reference_present = true;
    bool registers_fail = false;
    bool converter_fail = false;
    std::uint32_t mute_feedback = 0;

    void advance(double seconds) {
        ocxo_offset_ppb += ocxo_drift_ppb_per_s * seconds;
        if (!reference_present) {
            measured_ = false;
            gate_elapsed_ = 0.0;
            return;
        }
        gate_elapsed_ += seconds;
        if (gate_elapsed_ >= gate_s_) {
            gate_elapsed_ = 0.0;
            const double error = error_ppb();
            measured_ = std::fabs(error) <= 100000.0;
            raw_ = measured_ ? static_cast<std::int32_t>(std::llround(error * 10.0)) : 0;
        }
    }

    // Ground truth, external minus OCXO.
    double error_ppb() const { return external_offset_ppb - (ocxo_offset_ppb + (code_ - centre_) * slope_); }
    int code() const { return code_; }
    int writes() const { return writes_; }

    bool read(std::uint32_t offset, std::uint32_t& value) override {
        if (registers_fail) {
            return false;
        }
        if (offset == kRegMuteFeedback) {
            value = mute_feedback;
        } else if (offset == kRegRefStatus) {
            value = (reference_present ? kRefPresent : 0u) | (reference_present && measured_ ? kRefValid : 0u);
        } else if (offset == kRegRefError) {
            value = reference_present && measured_ ? static_cast<std::uint32_t>(raw_) : 0u;
        } else {
            return false;
        }
        return true;
    }

    bool read_code(int& code) override {
        if (converter_fail) {
            return false;
        }
        code = code_;
        return true;
    }

    bool write_code(int code) override {
        if (converter_fail) {
            return false;
        }
        code_ = code;
        ++writes_;
        return true;
    }

private:
    int code_;
    int centre_;
    double slope_;
    double gate_s_;
    double gate_elapsed_ = 0.0;
    bool measured_ = false;
    std::int32_t raw_ = 0;
    int writes_ = 0;
};

}  // namespace synwave::control
