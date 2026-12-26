# =============================================================================
# SYNWAVE - CMakeLists.txt
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
cmake_minimum_required(VERSION 3.22)
project(synwave_control VERSION 0.0.7 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  add_compile_options(/W4 /WX)
else()
  add_compile_options(-Wall -Wextra -Wpedantic -Werror)
endif()

enable_testing()
add_executable(test_simulated_fpga_link tests/test_simulated_fpga_link.cpp)
target_include_directories(test_simulated_fpga_link PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
add_test(NAME test_simulated_fpga_link COMMAND test_simulated_fpga_link)

# The twin, the supervisor and the scenarios read their numbers from this file.
set(SYNWAVE_DEFAULTS_CFG_PATH "${CMAKE_CURRENT_SOURCE_DIR}/tests/control_defaults.cfg")
set(SYNWAVE_CONTROL_TESTS test_control_config test_control_scenarios test_control_limits test_control_config_hardening
    test_supervisor_mute test_mute_feedback test_swctrl_client
    test_holdover test_protection test_transmitter_state test_supervisor_arming test_node_registry
    test_decision_loop test_state_store test_config_coordinator
    test_fan_service test_load_shed test_level_ceiling
    test_frame_codec test_sim_fpga_device test_continuity
    test_dac_thermal test_fpga_link_supervisor
    test_can_service test_carrier_i2c test_pair)
# The local socket of the supervisor exists only on Linux.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  list(APPEND SYNWAVE_CONTROL_TESTS test_supervisor_socket test_link_socket)
  find_package(Threads REQUIRED)
endif()
foreach(name IN LISTS SYNWAVE_CONTROL_TESTS)
  add_executable(${name} tests/${name}.cpp)
  target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/tests")
  target_compile_definitions(${name} PRIVATE SYNWAVE_DEFAULTS_CFG="${SYNWAVE_DEFAULTS_CFG_PATH}"
    SYNWAVE_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
  add_test(NAME ${name} COMMAND ${name})
endforeach()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_link_libraries(test_link_socket PRIVATE Threads::Threads)
endif()

# The shared lists of SYNWAVE-CORE: the copy is the recorded one and no other header writes it again.
add_test(NAME shared_lists COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
  -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_shared_lists.cmake)

# The simulated supervisor program: it serves the mute and the state on the local socket.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(synwave-supervisor-sim tools/supervisor_sim_main.cpp)
  target_include_directories(synwave-supervisor-sim PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  add_test(NAME supervisor_sim_starts_disarmed COMMAND sh -c
    "printf 'state\\nquit\\n' | $<TARGET_FILE:synwave-supervisor-sim> ${CMAKE_CURRENT_SOURCE_DIR}/tests/transmitter_limits_example.cfg")
  set_tests_properties(supervisor_sim_starts_disarmed PROPERTIES PASS_REGULAR_EXPRESSION "state=DISARMED_READY")
  # The simulated link program: the simulated FPGA behind link.sock and link-hb.sock.
  add_executable(synwave-link-sim tools/link_sim_main.cpp)
  target_include_directories(synwave-link-sim PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  add_test(NAME sim_programs_over_their_sockets COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_sim_programs.sh
    $<TARGET_FILE:synwave-link-sim> $<TARGET_FILE:synwave-supervisor-sim> ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  # The host end of the CAN bus and the messages of a pair, each with the supervisor, over their sockets.
  add_executable(synwave-can-sim tools/can_sim_main.cpp)
  target_include_directories(synwave-can-sim PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  add_executable(synwave-pair-sim tools/pair_sim_main.cpp)
  target_include_directories(synwave-pair-sim PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  add_test(NAME can_and_pair_over_their_sockets COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_can_pair.sh
    $<TARGET_FILE:synwave-can-sim> $<TARGET_FILE:synwave-pair-sim> $<TARGET_FILE:synwave-supervisor-sim>
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
endif()

# The OCXO discipline and its telemetry, against the host twin. discipline_defaults.cfg is the shipped file (loop off).
add_executable(test_ocxo_discipline tests/test_ocxo_discipline.cpp)
target_include_directories(test_ocxo_discipline PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/tests")
target_compile_definitions(test_ocxo_discipline PRIVATE
  SYNWAVE_BENCH_CFG="${CMAKE_CURRENT_SOURCE_DIR}/tests/discipline_bench.cfg"
  SYNWAVE_SHIPPED_CFG="${CMAKE_CURRENT_SOURCE_DIR}/tests/discipline_defaults.cfg")
add_test(NAME test_ocxo_discipline COMMAND test_ocxo_discipline)
