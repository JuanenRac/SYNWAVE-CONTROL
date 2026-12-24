// =============================================================================
// SYNWAVE - include/synwave/config_coordinator.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// One configuration for every part, or none: all prepare, then all commit and are read back. A refusal to prepare leaves
// the previous one in force. A failed commit puts the previous one back in the parts already touched; when that is not
// possible the fault latches. Only from DISARMED_READY, so the RF is not asked for meanwhile. Simulation only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "synwave/state_store.hpp"
#include "synwave/transmitter_state.hpp"

namespace synwave::control {

struct ConfigPart {
    std::string name;
    std::function<bool(const std::string&)> prepare;
    std::function<bool(const std::string&)> commit;
    std::function<void()> abort;
    std::function<std::string()> read_back;
};

enum class ConfigResult {
    Applied,
    Refused,     // nothing changed
    RolledBack,  // a commit failed, the previous configuration is back
    Failed,      // parts may differ: CONFIG_READBACK is latched
};

class ConfigCoordinator {
public:
    ConfigCoordinator(Transmitter& transmitter, std::vector<ConfigPart> parts)
        : tx_(transmitter), parts_(std::move(parts)) {}

    // The configuration in force; empty until one is applied or restored.
    const std::string& active() const { return active_; }
    std::uint32_t revision() const { return revision_; }
    // The part that refused or failed last.
    const std::string& failed_part() const { return failed_; }

    // The last good configuration of the store. It is sent to nobody here and CONFIG_VALID stays a reading.
    void restore(const StoredState& state) {
        active_ = state.document;
        revision_ = state.revision;
    }

    ConfigResult apply(const std::string& document) {
        failed_.clear();
        const std::uint32_t txn = ++transactions_;
        if (document.empty() || document.size() > kStoredDocumentMax || !tx_.config_begin(txn)) {
            return ConfigResult::Refused;
        }
        tx_.config_next(txn);  // VALIDATING
        tx_.config_next(txn);  // PREPARING
        for (std::size_t i = 0; i < parts_.size(); ++i) {
            if (!parts_[i].prepare(document)) {
                failed_ = parts_[i].name;
                for (std::size_t k = 0; k <= i; ++k) {
                    parts_[k].abort();
                }
                tx_.config_abort(txn);
                return ConfigResult::Refused;
            }
        }
        tx_.config_next(txn);  // COMMITTING
        std::size_t touched = 0;
        while (touched < parts_.size() && failed_.empty()) {
            ConfigPart& part = parts_[touched++];
            if (!part.commit(document) || part.read_back() != document) {
                failed_ = part.name;
            }
        }
        if (failed_.empty()) {
            active_ = document;
            ++revision_;
            tx_.config_read_back(txn, true);
            return ConfigResult::Applied;
        }
        for (std::size_t k = touched; k < parts_.size(); ++k) {
            parts_[k].abort();
        }
        bool back = !active_.empty();
        for (std::size_t k = 0; back && k < touched; ++k) {
            back = parts_[k].prepare(active_) && parts_[k].commit(active_) && parts_[k].read_back() == active_;
        }
        if (back) {
            tx_.config_rolled_back(txn);
            return ConfigResult::RolledBack;
        }
        tx_.config_read_back(txn, false);
        return ConfigResult::Failed;
    }

private:
    Transmitter& tx_;
    std::vector<ConfigPart> parts_;
    std::string active_;
    std::string failed_;
    std::uint32_t revision_ = 0;
    std::uint32_t transactions_ = 0;
};

}  // namespace synwave::control
