// =============================================================================
// SYNWAVE - tests/test_swctrl_client.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// The read-only check of the control register bank against a host table of registers, with an invented example map.
#include "synwave/swctrl_client.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>

#include "test_support.hpp"

using namespace synwave::control;

namespace {

SwctrlMap example_map() {
    SwctrlMap map;
    if (!load_swctrl_map(SYNWAVE_TEST_DIR "/swctrl_map_example.cfg", map)) {
        std::printf("bad example map\n");
        std::exit(2);
    }
    return map;
}

struct Bank final : StatusRegisters {
    SwctrlMap map = example_map();
    std::map<std::uint32_t, std::uint32_t> values{{map.id_offset, map.magic},
                                                  {map.abi_offset, map.abi},
                                                  {map.status_offset, map.muted_mask},
                                                  {map.fault_offset, 0},
                                                  {map.rf_state_offset, 0}};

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
    const SwctrlSnapshot seen = read_swctrl(bank, bank.map);
    CHECK(seen.check == SwctrlCheck::Safe);
    CHECK(!seen.fault_latched);
    bank.values[bank.map.fault_offset] = bank.map.fault_mask;
    CHECK(read_swctrl(bank, bank.map).fault_latched);
    return true;
}

bool anything_but_disarmed_and_muted_is_refused() {
    Bank bank;
    bank.values[bank.map.rf_state_offset] = 1;
    CHECK(read_swctrl(bank, bank.map).check == SwctrlCheck::NotSafe);
    bank.values[bank.map.rf_state_offset] = 0;
    bank.values[bank.map.status_offset] = bank.map.muted_mask | bank.map.armed_mask;
    CHECK(read_swctrl(bank, bank.map).check == SwctrlCheck::NotSafe);
    bank.values[bank.map.status_offset] = 0;
    CHECK(read_swctrl(bank, bank.map).check == SwctrlCheck::NotSafe);
    return true;
}

bool unknown_identity_version_and_failed_reads_are_refused() {
    Bank bank;
    bank.values[bank.map.id_offset] = 0;
    CHECK(read_swctrl(bank, bank.map).check == SwctrlCheck::UnknownDevice);
    bank.values[bank.map.id_offset] = bank.map.magic;
    bank.values[bank.map.abi_offset] = bank.map.abi + 1;
    CHECK(read_swctrl(bank, bank.map).check == SwctrlCheck::UnsupportedAbi);
    const SwctrlMap map = example_map();
    for (const std::uint32_t missing :
         {map.id_offset, map.abi_offset, map.status_offset, map.fault_offset, map.rf_state_offset}) {
        Bank broken;
        broken.values.erase(missing);
        CHECK(read_swctrl(broken, map).check == SwctrlCheck::Unreadable);
    }
    return true;
}

bool nothing_is_accepted_without_a_complete_map() {
    Bank bank;
    SwctrlMap map;
    CHECK(read_swctrl(bank, map).check == SwctrlCheck::NotConfigured);
    CHECK(!load_swctrl_map("no_such_map_file.cfg", map));
    CHECK(!parse_swctrl_map("magic = 0x1", map));
    CHECK(!parse_swctrl_map("unknown = 1", map));
    CHECK(!map.loaded);
    return true;
}

}  // namespace

int main() {
    const bool ok = the_reset_bank_is_safe() && anything_but_disarmed_and_muted_is_refused() &&
                    unknown_identity_version_and_failed_reads_are_refused() && nothing_is_accepted_without_a_complete_map();
    return ok ? 0 : 1;
}
