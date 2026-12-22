// =============================================================================
// SYNWAVE - include/synwave/simulated_fpga_link.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#pragma once

namespace synwave::control {

// What every device offers to the services above it.
class Device {
public:
    virtual ~Device() = default;
    virtual bool muted() const = 0;
    virtual void reset() = 0;
};

// A stand-in for the link to the FPGA, for work without hardware. It starts muted.
class SimulatedFpgaLink final : public Device {
public:
    bool muted() const override { return muted_; }

    void reset() override {
        muted_ = true;
        alive_ = false;
    }

    void heartbeat() { alive_ = true; }

    bool alive() const { return alive_; }

    // The supervisor asks for silence; it stays until a new, successful request_unmute().
    void mute() { muted_ = true; }

    void heartbeat_lost() {
        alive_ = false;
        muted_ = true;
    }

    void set_interlock(bool closed) {
        interlock_closed_ = closed;
        if (!closed) {
            muted_ = true;
        }
    }

    // Succeeds only with a live link and a closed interlock.
    bool request_unmute() {
        muted_ = !(alive_ && interlock_closed_);
        return !muted_;
    }

private:
    bool muted_ = true;
    bool alive_ = false;
    bool interlock_closed_ = false;
};

}  // namespace synwave::control
