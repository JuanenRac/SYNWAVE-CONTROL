// =============================================================================
// SYNWAVE - include/synwave/ocxo_discipline.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#pragma once

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>

#include "synwave/control_config.hpp"
#include "synwave/reference_registers.hpp"

namespace synwave::control {

// The converter that sets the tuning voltage of the OCXO. It keeps its output when software stops or restarts.
class TuningConverter {
public:
    virtual ~TuningConverter() = default;
    virtual bool read_code(int& code) = 0;
    virtual bool write_code(int code) = 0;
};

// Zero means "not set". The OCXO, the converter and the loop constants are not chosen yet, so there are no defaults for
// them and the loop is off. It can only be enabled once every one of them is given.
struct DisciplineConfig {
    bool enabled = false;
    int code_min = 0;                  // travel of the converter; set when code_max > code_min
    int code_max = 0;
    double ppb_per_code = 0.0;         // change of the OCXO frequency for one code up; the sign is the slope
    int max_step_codes = 0;            // largest change in one step
    double filter_weight = 0.0;        // weight of a new measurement, in (0, 1]
    double max_jump_ppb = 0.0;         // a measurement further than this from the filtered value is set aside
    int jump_confirm_samples = 0;      // that many agreeing set-aside values restart the filter; 0 = never
    int acquire_samples = 0;           // measurements in a row before the first change
    double step_interval_s = 0.0;      // time between samples; at least the gate of the FPGA plus settling

    bool has_range() const { return code_max > code_min; }
};

inline bool check_discipline_config(const DisciplineConfig& c, std::string& error) {
    if (c.code_max != c.code_min && !c.has_range()) {
        error = "code_max must be above code_min";
        return false;
    }
    if (c.max_step_codes < 0 || c.jump_confirm_samples < 0 || c.acquire_samples < 0 || c.max_jump_ppb < 0.0 ||
        c.step_interval_s < 0.0 || c.filter_weight < 0.0 || c.filter_weight > 1.0) {
        error = "a discipline value is out of range";
        return false;
    }
    // The converter must step by 1 ppb or less.
    if (std::fabs(c.ppb_per_code) > 1.0) {
        error = "ppb_per_code must not exceed 1 ppb";
        return false;
    }
    if (c.enabled && !(c.has_range() && c.ppb_per_code != 0.0 && c.max_step_codes > 0 && c.filter_weight > 0.0 &&
                       c.max_jump_ppb > 0.0 && c.acquire_samples > 0 && c.step_interval_s > 0.0)) {
        error = "enabled needs code_min, code_max, ppb_per_code, max_step_codes, filter_weight, max_jump_ppb, "
                "acquire_samples and step_interval_s";
        return false;
    }
    return true;
}

// Same strict key = value format as the other configuration file; `config` is untouched when refused.
inline bool parse_discipline_config(std::string_view text, DisciplineConfig& config, std::string& error) {
    DisciplineConfig next = config;
    std::istringstream stream{std::string(text)};
    std::string line;
    int number = 0;
    while (std::getline(stream, line)) {
        ++number;
        const std::string content = detail::trim(line.substr(0, line.find('#')));
        if (content.empty()) {
            continue;
        }
        const std::string where = "line " + std::to_string(number) + ": ";
        const std::size_t equals = content.find('=');
        if (equals == std::string::npos) {
            error = where + "expected key = value";
            return false;
        }
        const std::string key = detail::trim(content.substr(0, equals));
        const std::string value = detail::trim(content.substr(equals + 1));
        bool ok = false;
        if (key == "enabled") {
            ok = value == "true" || value == "false";
            next.enabled = value == "true";
        } else if (key == "code_min") {
            ok = detail::to_int(value, next.code_min);
        } else if (key == "code_max") {
            ok = detail::to_int(value, next.code_max);
        } else if (key == "max_step_codes") {
            ok = detail::to_int(value, next.max_step_codes);
        } else if (key == "jump_confirm_samples") {
            ok = detail::to_int(value, next.jump_confirm_samples);
        } else if (key == "acquire_samples") {
            ok = detail::to_int(value, next.acquire_samples);
        } else if (key == "ppb_per_code") {
            ok = detail::to_double(value, next.ppb_per_code);
        } else if (key == "filter_weight") {
            ok = detail::to_double(value, next.filter_weight);
        } else if (key == "max_jump_ppb") {
            ok = detail::to_double(value, next.max_jump_ppb);
        } else if (key == "step_interval_s") {
            ok = detail::to_double(value, next.step_interval_s);
        } else {
            error = where + "unknown key " + key;
            return false;
        }
        if (!ok) {
            error = where + "bad value for " + key;
            return false;
        }
    }
    if (!check_discipline_config(next, error)) {
        return false;
    }
    config = next;
    return true;
}

inline bool load_discipline_file(const std::string& path, DisciplineConfig& config, std::string& error) {
    std::ifstream file(path);
    if (!file) {
        error = "cannot open " + path;
        return false;
    }
    std::ostringstream content;
    content << file.rdbuf();
    return parse_discipline_config(content.str(), config, error);
}

enum class DisciplineAction {
    Disabled,       // the loop is off, or its configuration is not usable
    Waiting,        // the next sample is not due
    NoReference,    // no usable measurement: the trim is left where it is
    ConverterFault, // the converter did not answer
    Acquiring,      // measurements are being collected, nothing moved yet
    Rejected,       // a jump was set aside
    Held,           // nothing to change
    Trimmed,        // the converter moved
};

// The slow loop: it rejects jumps, filters and limits each step. It only ever writes the converter while the FPGA says
// the measurement is valid, never sends a rest value and never switches a clock.
class OcxoDiscipline {
public:
    OcxoDiscipline(const DisciplineConfig& config, StatusRegisters& registers, TuningConverter& converter)
        : config_(config), registers_(registers), converter_(converter) {
        std::string error;
        usable_ = check_discipline_config(config_, error);
    }

    // `now_s` is a monotonic time.
    DisciplineAction step(double now_s) {
        if (!usable_ || !config_.enabled) {
            return DisciplineAction::Disabled;
        }
        const ReferenceMeasurement measured = read_reference(registers_);
        if (!measured.valid) {
            forget();  // a reference that comes back is acquired again
            return DisciplineAction::NoReference;
        }
        if (sampled_ && now_s - last_sample_s_ < config_.step_interval_s) {
            return DisciplineAction::Waiting;
        }
        sampled_ = true;
        last_sample_s_ = now_s;

        if (samples_ == 0) {
            filtered_ = measured.error_ppb;
        } else if (std::fabs(measured.error_ppb - filtered_) > config_.max_jump_ppb) {
            ++rejected_total_;
            agreeing_ = (agreeing_ > 0 && std::fabs(measured.error_ppb - candidate_) <= config_.max_jump_ppb) ? agreeing_ + 1 : 1;
            candidate_ = measured.error_ppb;
            if (config_.jump_confirm_samples == 0 || agreeing_ < config_.jump_confirm_samples) {
                return DisciplineAction::Rejected;
            }
            filtered_ = measured.error_ppb;  // the new value held: acquire it from the start
            samples_ = 0;
        } else {
            filtered_ += config_.filter_weight * (measured.error_ppb - filtered_);
        }
        agreeing_ = 0;
        if (samples_ < config_.acquire_samples) {
            ++samples_;
        }
        if (samples_ < config_.acquire_samples) {
            return DisciplineAction::Acquiring;
        }

        int code = 0;
        if (!converter_.read_code(code)) {
            return DisciplineAction::ConverterFault;
        }
        const double wanted = filtered_ / config_.ppb_per_code;
        const double limit = static_cast<double>(config_.max_step_codes);
        const long long change = std::llround(std::clamp(wanted, -limit, limit));
        const long long target = std::clamp<long long>(static_cast<long long>(code) + change, config_.code_min, config_.code_max);
        if (target == code) {
            return DisciplineAction::Held;
        }
        if (!converter_.write_code(static_cast<int>(target))) {
            return DisciplineAction::ConverterFault;
        }
        // What has just been corrected is no longer in the error.
        filtered_ -= static_cast<double>(target - code) * config_.ppb_per_code;
        return DisciplineAction::Trimmed;
    }

    double filtered_ppb() const { return filtered_; }
    int rejected_total() const { return rejected_total_; }

private:
    void forget() {
        samples_ = 0;
        agreeing_ = 0;
        sampled_ = false;
        filtered_ = 0.0;
    }

    DisciplineConfig config_;
    StatusRegisters& registers_;
    TuningConverter& converter_;
    bool usable_ = false;
    bool sampled_ = false;
    double last_sample_s_ = 0.0;
    double filtered_ = 0.0;
    double candidate_ = 0.0;
    int samples_ = 0;
    int agreeing_ = 0;
    int rejected_total_ = 0;
};

}  // namespace synwave::control
