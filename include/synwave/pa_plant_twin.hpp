// =============================================================================
// SYNWAVE - include/synwave/pa_plant_twin.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Host twin of the power amplifier, its supply rail and its RF measurement, driven by the transmitter twin: it has RF
// only while that twin does. Every number is invented for the simulation and describes no hardware. The noise comes from
// a seed, so a run repeats.
#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

#include "synwave/protection.hpp"
#include "synwave/transmitter_twin.hpp"

namespace synwave::control {

struct PaPlantModel {
    std::uint32_t seed = 7;
    double full_power_w = 100.0;
    double reflection = 0.01;  // share of the forward power that comes back
    double ambient_c = 30.0;
    double rise_c = 20.0;  // above ambient at full drive
    double slew_c = 1.0;   // per tick
    double runaway_c = 3.0;
    double rail_v = 12.0;
    double idle_a = 1.0;
    double full_a = 10.0;
    double noise_w = 0.2;
};

class PaPlantTwin final : public PaPlant {
public:
    explicit PaPlantTwin(const TransmitterTwin& twin, const PaPlantModel& model = {})
        : twin_(twin), model_(model), random_(model.seed), temp_(model.ambient_c) {}

    PaReading read() override {
        while (tick_ < twin_.tick()) {
            ++tick_;
            advance();
        }
        PaReading r;
        r.valid = !dropout_;
        r.overload = overload_;
        r.sequence = static_cast<std::uint32_t>(frozen_at_.value_or(tick_));
        r.forward_w = forward_w();
        r.reflected_w = r.forward_w * model_.reflection;
        r.temp_c = temp_;
        r.rail_v = stuck_rail_v_.value_or(twin_.stage_on(Stage::Psu) ? model_.rail_v : 0.0);
        r.current_a = 0.0;
        if (twin_.stage_on(Stage::Pa)) {
            const double share = twin_.rf_active() ? drive_ / 100.0 : 0.0;
            r.current_a = stuck_current_a_.value_or(model_.idle_a + (model_.full_a - model_.idle_a) * share);
        }
        return r;
    }

    void set_drive_percent(int percent) override { drive_ = std::clamp(percent, 0, 100); }
    int drive_percent() const { return drive_; }

    // --- fault injection ---
    void set_reflection(double share) { model_.reflection = share; }
    void set_full_power(double watts) { model_.full_power_w = watts; }
    void set_ambient(double celsius) { model_.ambient_c = celsius; }
    void set_temperature(double celsius) { temp_ = celsius; }
    void set_cooling_failure(bool failed) { cooling_failure_ = failed; }
    void set_rail_volts(std::optional<double> volts) { stuck_rail_v_ = volts; }
    void set_current(std::optional<double> amps) { stuck_current_a_ = amps; }
    void set_dropout(bool on) { dropout_ = on; }
    void set_overload(bool on) { overload_ = on; }
    void set_frozen(bool on) { frozen_at_ = on ? std::optional<int>(tick_) : std::nullopt; }

private:
    double forward_w() const {
        if (!twin_.rf_active() || drive_ == 0) {
            return 0.0;
        }
        return std::max(0.0, model_.full_power_w * drive_ / 100.0 + noise_);
    }

    void advance() {
        noise_ = (random_.unit() * 2.0 - 1.0) * model_.noise_w;
        if (cooling_failure_ && twin_.stage_on(Stage::Pa)) {
            temp_ += model_.runaway_c;
            return;
        }
        const double share = twin_.rf_active() ? drive_ / 100.0 : 0.0;
        const double target = model_.ambient_c + model_.rise_c * share;
        temp_ += std::clamp(target - temp_, -model_.slew_c, model_.slew_c);
    }

    const TransmitterTwin& twin_;
    PaPlantModel model_;
    SeededRandom random_;
    int tick_ = 0;
    int drive_ = 0;
    double temp_;
    double noise_ = 0.0;
    bool cooling_failure_ = false;
    bool dropout_ = false;
    bool overload_ = false;
    std::optional<int> frozen_at_;
    std::optional<double> stuck_rail_v_;
    std::optional<double> stuck_current_a_;
};

}  // namespace synwave::control
