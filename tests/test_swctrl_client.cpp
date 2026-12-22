// =============================================================================
// SYNWAVE - tests/test_swctrl_client.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The read-only check of the SWCTRL bank against a host table of registers.
#include "synwave/swctrl_client.hpp"

#include <map>

#include "test_support.hpp"

using namespace synwave::control;

namespace {

struct Bank final : StatusRegisters {
    std::map<std::uint32_t, std::uint32_t> values{{kRegIdMagic, kSwctrlMagic},
                                                  {kRegAbiVersion, kSwctrlAbi},
                                                  {kRegStatus, kStatusMuteAsserted},
                                                  {kRegFaultSticky, 0},
                                                  {kRegRfState, 0}};

    bool read(std::uint32_t offset, std::uint32_t& value) override {
        const auto found = values.find(offset);
        if (found == values.end()) {
            return false;
        }
        value = found->second;
        return true;
    }
};

bool the_reset_bank_is_safe() {
    Bank bank;
    const SwctrlSnapshot seen = read_swctrl(bank);
    CHECK(seen.check == SwctrlCheck::Safe);
    CHECK(!seen.fault_latched);
    bank.values[kRegFaultSticky] = 1;
    CHECK(read_swctrl(bank).fault_latched);
    return true;
}

bool anything_but_disarmed_and_muted_is_refused() {
    Bank bank;
    bank.values[kRegRfState] = 1;
    CHECK(read_swctrl(bank).check == SwctrlCheck::NotSafe);
    bank.values[kRegRfState] = 0;
    bank.values[kRegStatus] = kStatusMuteAsserted | kStatusRfArmed;
    CHECK(read_swctrl(bank).check == SwctrlCheck::NotSafe);
    bank.values[kRegStatus] = kStatusFpgaReady;
    CHECK(read_swctrl(bank).check == SwctrlCheck::NotSafe);
    return true;
}

bool unknown_identity_version_and_failed_reads_are_refused() {
    Bank bank;
    bank.values[kRegIdMagic] = 0;
    CHECK(read_swctrl(bank).check == SwctrlCheck::UnknownDevice);
    bank.values[kRegIdMagic] = kSwctrlMagic;
    bank.values[kRegAbiVersion] = 0x00000002u;
    CHECK(read_swctrl(bank).check == SwctrlCheck::UnsupportedAbi);
    bank.values[kRegAbiVersion] = 0x00000101u;
    CHECK(read_swctrl(bank).check == SwctrlCheck::UnsupportedAbi);
    for (const std::uint32_t missing : {kRegIdMagic, kRegAbiVersion, kRegStatus, kRegFaultSticky, kRegRfState}) {
        Bank broken;
        broken.values.erase(missing);
        CHECK(read_swctrl(broken).check == SwctrlCheck::Unreadable);
    }
    return true;
}

}  // namespace

int main() {
    const bool ok = the_reset_bank_is_safe() && anything_but_disarmed_and_muted_is_refused() &&
                    unknown_identity_version_and_failed_reads_are_refused();
    return ok ? 0 : 1;
}
