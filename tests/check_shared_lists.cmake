# =============================================================================
# SYNWAVE - tests/check_shared_lists.cmake
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
# The lists of states, codes and permissions are the generated header of SYNWAVE-CORE: the copy is not edited here and no
# other header writes one of its state or condition names again. Run with -DROOT=<repository>.
cmake_minimum_required(VERSION 3.22)

file(READ "${ROOT}/include/synwave/shared.hpp" shared)
string(REPLACE "\r\n" "\n" shared "${shared}")
string(SHA256 found "${shared}")
file(READ "${ROOT}/tools/contracts/SOURCE.json" record)
string(JSON wanted GET "${record}" sha256 shared.hpp)
if(NOT found STREQUAL wanted)
  message(FATAL_ERROR "include/synwave/shared.hpp differs from its record: edit SYNWAVE-CORE and run tools/sync_contracts.py")
endif()

file(GLOB headers "${ROOT}/include/synwave/*.hpp")
foreach(header IN LISTS headers)
  if(header MATCHES "/shared\\.hpp$")
    continue()
  endif()
  file(READ "${header}" text)
  foreach(name BOOT_SAFE DISARMED_READY ARMED_MUTED CONFIG_COMMITTING RECOVERY_CHECK SYSTEM_READY REFERENCE_OK INTERLOCK_OK)
    string(FIND "${text}" "\"${name}\"" at)
    if(NOT at EQUAL -1)
      message(FATAL_ERROR "${header} writes ${name} itself: take it from shared.hpp")
    endif()
  endforeach()
endforeach()
