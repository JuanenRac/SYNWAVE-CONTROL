// =============================================================================
// SYNWAVE - include/synwave/carrier_i2c.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The I2C rules of the supervisor: one channel of the separator (TCA9548A) open at a time, and the programmable
// attenuator of the output stage behind an expander (TCA9535, proposed). The output level has two limits, a highest
// digital gain and a lowest attenuation; a request past either is refused, never clipped. Without an order, or after an
// error, the attenuator is left at its highest attenuation. SIMULATED: no bus of a computer is opened.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "synwave/private_file.hpp"

namespace synwave::control {

inline constexpr std::uint8_t kMuxChannels = 8;
inline constexpr std::uint8_t kExpanderChannel = 1;
inline constexpr std::uint8_t kAttenuatorExpander = 0x23;  // on channel 1
inline constexpr std::uint8_t kExpanderOutput = 2;         // output register pair of a TCA9535
inline constexpr std::uint8_t kExpanderDirection = 6;      // 0 = output
inline constexpr std::uint16_t kAttenuatorLatch = 1u << 6;  // ATT_LE; ATT_D0..D5 are the six bits below
inline constexpr int kAttenuatorStepsMax = 63;              // steps of 0.5 dB

// The bus as the supervisor sees it: the separator on the main bus, and the devices behind its channels.
class I2cBus {
public:
    virtual ~I2cBus() = default;
    virtual bool write_mux(std::uint8_t mask) = 0;
    virtual bool read_mux(std::uint8_t& mask) = 0;
    virtual bool write_register(std::uint8_t address, std::uint8_t reg, std::uint16_t value) = 0;
    virtual bool read_register(std::uint8_t address, std::uint8_t reg, std::uint16_t& value) = 0;
};

// Opens one channel, reads the separator back, runs the access and closes every channel. After an error, and on the
// first use, everything is closed before anything is opened.
class ChannelMux {
public:
    explicit ChannelMux(I2cBus& bus) : bus_(bus) {}

    template <typename Access>
    bool with_channel(std::uint8_t channel, Access&& access) {
        if (channel >= kMuxChannels || busy_ || (!closed_ && !close())) {
            return false;
        }
        busy_ = true;
        const auto mask = static_cast<std::uint8_t>(1u << channel);
        std::uint8_t read = 0;
        closed_ = false;
        const bool ok = bus_.write_mux(mask) && bus_.read_mux(read) && read == mask && access();
        const bool shut = close();
        busy_ = false;
        errors_ += ok && shut ? 0 : 1;
        return ok && shut;
    }

    bool close() {
        std::uint8_t read = 0xFF;
        closed_ = bus_.write_mux(0) && bus_.read_mux(read) && read == 0;
        return closed_;
    }

    std::uint32_t errors() const { return errors_; }

private:
    I2cBus& bus_;
    bool closed_ = false;
    bool busy_ = false;
    std::uint32_t errors_ = 0;
};

// What the output is at 0 dB of digital gain and no attenuation, in tenths of dBm. From a private file; never assumed.
struct LevelCalibration {
    bool loaded = false;
    int full_scale_tenths = 0;
};

inline bool parse_level_calibration(const std::string& text, LevelCalibration& out) {
    std::vector<std::uint32_t> v;
    if (!detail::parse_named_numbers(text, {"full_scale_tenths_dbm"}, v) || v[0] > 400) {
        return false;
    }
    out = {true, static_cast<int>(v[0])};
    return true;
}

struct LevelLimits {
    bool usable = false;
    int min_attenuation_steps = kAttenuatorStepsMax;
    int max_gain_tenths = 0;  // of dB, never above 0
};

// The two limits of a ceiling. Unusable (and silent) without calibration or when the attenuator cannot reach it.
inline LevelLimits level_limits(const LevelCalibration& calibration, int ceiling_tenths) {
    LevelLimits limits;
    if (!calibration.loaded) {
        return limits;
    }
    const int over = calibration.full_scale_tenths - ceiling_tenths;
    const int steps = over > 0 ? (over + 4) / 5 : 0;
    if (steps > kAttenuatorStepsMax) {
        return limits;
    }
    const int gain = ceiling_tenths - (calibration.full_scale_tenths - steps * 5);
    return {true, steps, gain < 0 ? gain : 0};
}

class AttenuatorStage {
public:
    AttenuatorStage(ChannelMux& mux, I2cBus& bus) : mux_(mux), bus_(bus) {}

    // The highest attenuation is latched and then the expander lines are made outputs.
    bool start() {
        ready_ = latch(kAttenuatorStepsMax) && mux_.with_channel(kExpanderChannel, [&] {
            return bus_.write_register(kAttenuatorExpander, kExpanderDirection, 0);
        });
        return ready_;
    }

    void limits(const LevelLimits& limits) {
        limits_ = limits;
        const int floor = limits_.usable ? limits_.min_attenuation_steps : kAttenuatorStepsMax;
        if (steps_ < floor) {
            static_cast<void>(move(floor));
        }
    }

    // False: refused (past a limit of either) or not read back; on a failed write the highest attenuation is asked.
    bool set(int steps, int gain_tenths) {
        if (!limits_.usable || steps < limits_.min_attenuation_steps || steps > kAttenuatorStepsMax ||
            gain_tenths > limits_.max_gain_tenths) {
            return false;
        }
        return move(steps);
    }

    int steps() const { return steps_; }
    bool ready() const { return ready_; }

private:
    bool move(int steps) {
        if ((!ready_ && !start()) || !latch(steps)) {
            ready_ = false;
            static_cast<void>(latch(kAttenuatorStepsMax));
            return false;
        }
        return true;
    }

    // Data with the latch low, high and low again, each read back.
    bool latch(int steps) {
        const auto data = static_cast<std::uint16_t>(steps);
        const bool ok = mux_.with_channel(kExpanderChannel, [&] {
            for (const std::uint16_t value : {data, static_cast<std::uint16_t>(data | kAttenuatorLatch), data}) {
                std::uint16_t read = 0;
                if (!bus_.write_register(kAttenuatorExpander, kExpanderOutput, value) ||
                    !bus_.read_register(kAttenuatorExpander, kExpanderOutput, read) || read != value) {
                    return false;
                }
            }
            return true;
        });
        if (ok) {
            steps_ = steps;
        }
        return ok;
    }

    ChannelMux& mux_;
    I2cBus& bus_;
    LevelLimits limits_{};
    int steps_ = kAttenuatorStepsMax;
    bool ready_ = false;
};

// A bus in memory with faults on request.
class SimI2cBus final : public I2cBus {
public:
    bool write_mux(std::uint8_t mask) override {
        if (mux_dead) {
            return false;
        }
        if (!mux_stuck) {
            mux_ = mask;
        }
        two_open = two_open || (mask & (mask - 1)) != 0;
        return true;
    }
    bool read_mux(std::uint8_t& mask) override {
        mask = mux_;
        return !mux_dead;
    }
    bool write_register(std::uint8_t address, std::uint8_t reg, std::uint16_t value) override {
        if (!reachable()) {
            return false;
        }
        registers_[{address, reg}] = value;
        if (reg == kExpanderOutput && address == kAttenuatorExpander && (value & kAttenuatorLatch) != 0) {
            latched = value & 0x3F;
        }
        return true;
    }
    bool read_register(std::uint8_t address, std::uint8_t reg, std::uint16_t& value) override {
        if (!reachable()) {
            return false;
        }
        value = registers_[{address, reg}];
        return true;
    }

    bool mux_dead = false;
    bool mux_stuck = false;
    bool devices_dead = false;
    bool two_open = false;
    int latched = -1;  // what the attenuator took at its last latch

private:
    bool reachable() const { return !devices_dead && mux_ == (1u << kExpanderChannel); }

    std::uint8_t mux_ = 0;
    std::map<std::pair<std::uint8_t, std::uint8_t>, std::uint16_t> registers_;
};

}  // namespace synwave::control
