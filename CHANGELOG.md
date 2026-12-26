# Changelog

All notable changes to this project are documented here.

## [Unreleased]

- Project manifest: maturity `functional`, shown by the README files and the banner. Tried with automated tests and simulation, not on real hardware.
- Shared lists synced with SYNWAVE-CORE: the administrator has the permission `programme` from the factory.

## [0.0.7] - Installable package for the compute module

- Package build (started by hand) with the simulated supervisor for ARM64 and its example limits, to be signed and installed by the install command of SYNWAVE-OS.

- README files and architecture page (eight languages) brought up to date with what is merged.

## [0.0.6] - CAN host, carrier rules, unit pair and arming without a first reference

### Added

- Host end of the CAN bus (`synwave-can-sim`, `docs/CAN_HOST.md`): nodes, `can.summary`, the permission of 200 ms, orders to a node, bus off and fan hours on `can.sock`. `synwave-supervisor-sim --can DIR` then needs it for `PA_READY` and `COOLING_OK`. Simulation only.
- I2C rules (`docs/CARRIER_I2C.md`): one channel of the separator at a time, the two limits of the output level on a simulated attenuator (`--level-calibration FILE`) and the record of the oscillator every ten minutes. Simulation only; the figures are proposals.
- Messages between two units and `synwave-pair-sim` (`docs/PAIR.md`): old, repeated and foreign beats are dropped and what is heard reaches the supervisor as the `peer` report. Local sockets only. Simulation only.
- The state line of the simulated supervisor gives `local_only`, `attenuator_steps` and `reference_never_seen`.
- Simulated link program `synwave-link-sim`: the simulated FPGA behind `link.sock` (orders and state, one client with the right to order, disarm when it goes) and `link-hb.sock` (heartbeat of 24 bytes, old or foreign ones dropped). Linux, simulation only.
- Simulated supervisor against the FPGA (`--link DIR`): arming and activating need both ends, the less permissive state wins, a fault of the FPGA or a lost link latches, a mute is confirmed only when the FPGA reads muted and the level ceiling is sent again after every new session. Simulation only.
- Simulated FPGA: model of arm, activate, disarm, latched faults and their clearing, off unless switched on; without it the device never arms.
- Simulated supervisor: time without reference of an FM transmitter (`--reference-limits FILE`) and its renewal by order (`holdover.renew`, console `holdover-renew`), only disarmed and only once used up.
- Simulated supervisor: `hmi.power_cycle` cuts the power of the screen and front LEDs for two seconds, three times per run at most and not during a copy; only for the user given with `--hmi-uid`.

- Silence when the converter module is over 85 degrees or has no temperature reading, with release at 80 degrees (`dac_thermal.hpp`, console order `dac-temp` of the simulated supervisor). Simulation only; the figures are proposals.
- The two temperatures of the converter module can be set from a private file, only downwards (cut 85 at most, release 5 degrees or more under it; anything else is refused and the factory figures stay): `--dac-limits FILE` of the simulated supervisor.

### Changed

- A unit that never had a reference may now be armed, with the alarm `REFERENCE_LOST`; `--require-first-reference` (off by default, meant for DAB in a single-frequency network) refuses it until a reference was seen once.
- A new period without reference may be asked for when no more than `--renew-window-days` of it are left (7 by default, 0 only once used up), not only once it is used up.

## [0.0.5] - Resume offer, reserve unit and black box in the simulated supervisor

- README (eight languages) and architecture page: what the repository does today and the current number of automated tests.
- CI: a push starts the workflow only on `main`, so a pull request is checked once.

### Added

- Simulated supervisor: an offer to resume after a mains cut (`continuity.hpp`, `docs/CONTINUITY.md`). Off unless a settings file switches it on; it never arms or gives the RF, and the usual arm and activate orders take it. Simulation only.
- Simulated supervisor: reserve unit over the network. It takes what the other unit reports, raises an alarm when it is lost or failed and, only when switched on, offers to take over, never while both could be on air. Simulation only.
- Simulated supervisor: black box (`blackbox.hpp`). The last minute and 30 s after a latched fault are written to a bounded set of captures with keep marks. Simulation only.
- Supervisor socket: `continuity.get` and the `peer` report; neither orders anything.

- README (eight languages): the number of automated tests is the one the CI of main runs.

## [0.0.4] - FPGA link on the host and a fuller simulated supervisor

- Simulated supervisor: by default nothing is armed while no ceiling of the output level is stored; `--no-require-ceiling` switches that off. Simulation only.
- Link to the FPGA on a host (`docs/FPGA_LINK.md`): a frame codec that reproduces the shared cases of SYNWAVE-CORE, the `FpgaDevice` interface and `SimFpgaDevice` with mailbox, session, heartbeat, channels of signal blocks, time and faults on request. It never arms. `tools/sync_contracts.py` also copies `frame.hpp` and the test vectors. Simulation only.
- Simulated supervisor: its socket takes the ceiling of the output level (`{"v":1,"action":"ceiling","level_dbm":N}`), so that SYNWAVE-SERVER keeps the same one. Lowering is always taken; raising it, or setting the first one, needs `"raise":true` and the program started with `--socket-arm`. Only while disarmed; it gives no RF and arms nothing.
- Simulated supervisor: a ceiling of the output level (console `ceiling DBM [raise]`, only while disarmed), kept across restarts in two copies, sent to a stand-in of the FPGA block with the proposed messages `0x003A` / `0x003B`, and shown as `level_ceiling_dbm` in the state line. A damaged record blocks arming; `--require-ceiling` (off by default) also blocks it with none. Shared lists with the permission `level_ceiling`.

- Shared lists of SYNWAVE-CORE synced (`include/synwave/shared.hpp`): the permissions `arm` and `transmit` are added. The socket of the supervisor behaves as before.
- The simulated supervisor does not start with a socket whose `supervisor_socket_timeout_ms` is not lower than `fast_age_ms`: a client may hold the thread of supervision for that long. Simulation only.
- Fan hours and load shedding in the simulated supervisor (`fan_service.hpp`, `load_shed.hpp`, `docs/FANS_AND_LOADS.md`): the running hours of each fan are kept across restarts and are unknown, never zero, when the record cannot be read; a periodic test at full speed and the notice `FAN_CHANGE_DUE`; when power runs short the service USB and then the front LEDs are switched off and come back in reverse order (`PWR_LOAD_SHED`), never the reference outputs. Limits come from private files; without them no test runs and nothing is switched. Simulation only; the RF is not touched.
- The socket of the simulated supervisor takes `arm` and `activate` when the program is started with `--socket-arm` (off by default); a mute cancels them, and `state.get` also names the conditions that are not met. Simulation only, nothing is transmitted.
- Decision turn with a deadline (`decision_loop.hpp`): the order to mute is taken before the state machine; a turn that comes late, or a clock that goes back, counts as a lost heartbeat (armed or on air it latches, while arming it cancels). Simulation only.
- What survives a restart (`state_store.hpp`): the first latched fault and the last good configuration, in two copies with a counter and a CRC-32C. A record that cannot be read comes back latched; no restart arms or transmits. Simulation only.
- One configuration for every part or none (`config_coordinator.hpp`): prepare in all, commit and read back; a failed commit puts the previous one back, and latches when it cannot. Simulation only.
- The simulated supervisor takes a state directory and a `config` order, and `state.get` also gives the three simulated readings of a mute, the configuration revision and whether the state was saved.
- README (eight languages): the quick facts give the number of automated tests. The list of repositories includes SYNWAVE-IOS.

### Added

- The registry of nodes compares them with the places and kinds an amplifier profile expects (`compare_with()`): missing, not enrolled, another kind, not online or not in the profile. It can only be a reason not to arm, and nothing reads it yet. Simulation only.


### Changed

- The project manifest and the texts of the README files (eight languages) describe what the repository does today in place of calling it a skeleton.
- The names of the transmitter states, of the arm conditions, of the telemetry quality and of the holdover cause come from the header SYNWAVE-CORE generates (`include/synwave/shared.hpp`, copied by `tools/sync_contracts.py`). The names are the same as before; the test `shared_lists` fails when the copy is edited or another header writes them again.

## [0.0.3] - Supervisor state machine, amplifier protections and safe unmute

### Changed

- README (eight languages) brought up to date from the shared sources: what is here today and the features row of the status table now say what is in the repository.
- The stage supervisor reports the canonical transmitter states (`DISARMED_READY`, `ARMED_MUTED`, `TX_ACTIVE`, `FAULT_LATCHED`) instead of its own six; switching the amplifier stages is read apart with `pa_stages()`. A latched fault reads `FAULT_LATCHED` from the moment it is raised, also while the stages go down.
- Going on air now takes two orders: `request_arm()`, which gives no RF and returns an id, and `activate(id)`; `request_on_air()` is removed. After a thermal mute, a reading in doubt, a heartbeat gap, the holdover limit, a mute, a stop or a cleared fault the supervisor is disarmed, so a single order no longer brings the RF back. An arming is cancelled by any of those and expires after `arm_validity_ticks` (new setting). Simulation only; regression tests in `tests/test_supervisor_arming.cpp`.
- A supervisor without attached protections, or with limits that were not loaded, now refuses to start any power stage.

### Fixed

- The supervisor no longer unmutes the RF by itself. After an automatic inhibit (high temperature, a reading in doubt or a short heartbeat gap) it goes back to `Ready` and stays muted until a new `request_on_air()`, which is accepted only with a live heartbeat and, after such an inhibit, the temperature at or below the release limit. After a mute or a trip for temperature the release limit also holds across a stop and a new start. Regression tests in `tests/test_control_scenarios.cpp` and `tests/test_control_limits.cpp`, in simulation only.


### Added

- Registry of the nodes of the unit (`node_registry.hpp`): discovery from their announcements, enrolment of the exact unit seen with a named authorisation, health (online, silent, fault, replaced, conflict) and removal. It has no path to the RF. There is no bus yet; tested with made-up announcements. See `docs/NODES.md`. Simulation only.
- Transmitter state machine with thirteen states (`transmitter_state.hpp`): conditions that count only while true and fresh, two orders to be on air (arm, with a test of the safety loop, then activate with the id of that arming), a mute that is never refused, latched faults with a recovery that ends disarmed at most, and configuration as one transaction. The ages and time limits are read from a private file; without it nothing arms. See `docs/TRANSMITTER_STATES.md`. Simulation only.
- A simulated supervisor program (`tools/supervisor_sim_main.cpp`, Linux): it starts disarmed, takes its orders at its console and serves the mute and a new read-only `state.get` request on the local socket. Simulation only.
- Protections of the power amplifier, its supply and the RF measurement in the supervisor (`protection.hpp`, `attach_protection()`): trips for reflected and forward power, amplifier temperature, rail voltage, current and an unreadable, repeated or impossible sample, each latched with its own fault; drive folded back for reflected power or temperature and recovered only at the release limits; the rail checked before the next stage starts; rules for clearing a fault; and a bounded event log. The limits are read from a private file. See `docs/PROTECTION.md`. Simulation only, with a host twin of the amplifier (`pa_plant_twin.hpp`) and seeded fault injection in `tests/test_protection.cpp`.
- External reference rule and holdover (`holdover.hpp`): a DAB or single-frequency profile is not given the RF without a valid reference; after a loss the time and the frequency error are counted and kept across restarts. The limits are read from a private file outside the repository; without it no order is allowed, and past a limit the supervisor goes back to `Ready`, muted, until a new order. An unreadable record counts as exhausted. See `docs/REFERENCE_HOLDOVER.md`. Simulation only.
- Resume gate (`resume_gate.hpp`): says whether a resume after a mains cut would be allowed; off by default, refused by a "local only" lock that is set or unreadable and by too many resumes inside the window. It gives no RF back: nothing is wired to it.
- Silence confirmed by three readings (`mute_feedback.hpp`): the mute order held by the FPGA, the permission chain and the RF detector. With the feedback attached, a mute order not confirmed within `mute_confirm_ticks` latches `RF_MUTE_FEEDBACK_MISMATCH` and stops the transmitter, the RF is not given without a confirmed silence, and a mute is answered as completed only when the three agree. See `docs/SILENCE_CONFIRMATION.md`. Simulation only.
- Read-only check of the control register bank (`swctrl_client.hpp`), with its map read from a private file: no map, an unknown identity or version, a failed read or anything other than disarmed and muted is refused. Tested against a host table of registers.
- A mute order for the supervisor (`request_mute()`): it takes the RF off in any state, leaves the power stages as they are and never enables the RF; from on air it goes back to `Ready`, muted, until a new `request_on_air()`. It reports whether the mute is confirmed.
- A local (Unix domain) socket on Linux that takes that order, one JSON line in each direction and one connection for each order. No socket exists unless `supervisor_socket` is set in the configuration; it is owner only (`0600`) unless `supervisor_socket_mode = 0660`. It answers `completed` only when the link reads muted with a live heartbeat, `accepted` when it cannot be confirmed, `failed` when the RF does not read muted and `rejected` for anything else. It is a component to be polled by the process that runs the supervisor; no such program is provided yet. Tested only against the simulated twin.
- Software side of the external reference: the FPGA registers `MUTE_FEEDBACK`, `REF_STATUS` and `REF_ERROR` are read, and the telemetry `CLOCK_REF_ERROR`, `RF_MUTE_FB`, `RF_CHAIN_STATE` and `CLOCK_OCXO_TUNE` is built from them and from the tuning converter. A reading that is not valid carries no value.
- Slow OCXO discipline (jump rejection, filter, limited steps, acquisition before the first change) with its own strict configuration file. It is off by default and cannot be enabled until every value is given, because the oscillator and the converter are not chosen. The trim is left where it is without a valid measurement.
- Host twin of the registers, the converter and the oscillator, and `tests/test_ocxo_discipline.cpp`; simulation only.

### Changed

- README (eight languages) and architecture page brought up to date from the shared sources: no automatic unmute, the mute order and the reference oscillator discipline, off by default.

## [0.0.2] - First release

### Added

- Host twin of the transmitter (three power stages with latency, heartbeat, interlock, temperature sensor and injectable faults) and a supervisor that starts, mutes and stops it in a configured order; simulation only.
- Configuration file for the twin and the supervisor (latencies, timeouts, retries, temperature limits, stage orders, seed) with a strict reader that refuses unknown keys and inconsistent limits.
- Deterministic host scenarios with a fixed seed: start, RF inhibit with hysteresis, interlocks, lost and interrupted telemetry, sensor faults, start retries, stop order and repeatability.
- The simulated FPGA link can be muted by request and reports whether its heartbeat is alive.
- `tests/test_control_limits.cpp`, run by `ctest`: edges of every configuration key and of the temperature order, broken and oversized configuration text, requests made in the wrong state, retries at their limit, and a seeded run with random faults that checks the RF is never on outside the on-air state and the stage order is never broken. No production code changed.

### Fixed

- The configuration reader no longer accepts values that were silently altered or unsafe: an integer outside the `int` range (it was truncated), a decimal that is `nan`, `inf`, hexadecimal or too large for a double, a `seed` that is negative or above 4294967295 (it wrapped around) and an order list with a trailing comma. Each is refused with the existing "bad value" error and leaves the configuration untouched; the reference file and plain decimal values are still read. Regression tests in `tests/test_control_config_hardening.cpp`, run by `ctest`.

### Changed

- The project manifest now declares `evidence: simulator`: the transmitter twin, the supervisor and the deterministic host scenarios (`tests/test_control_scenarios.cpp`, together with `tests/test_control_config.cpp` and `tests/test_simulated_fpga_link.cpp`) are run by `ctest` in CI. Nothing has run on SYNWAVE hardware: the evidence is simulation only, and maturity stays scaffolding.
- READMEs (eight languages) and `docs/ARCHITECTURE.md` regenerated from the shared source, and the `notes` field of the project manifest now describes the simulator models instead of the old skeleton.
- The name and e-mail of the author are now in the file headers and in an author section of the README in the eight languages.
- README (eight languages): SYNWAVE-UPDATER added to the related repositories.
- The workflows use the newer pinned versions of the actions they call.

### Known limitations

- The supervisor removes a mute on its own, with no new request from the operator: while on air, after a heartbeat gap shorter than the telemetry timeout, after a brief unusable temperature reading or after a temperature inhibit, it unmutes the RF as soon as the link accepts it and the temperature reading is usable and at or below the release limit.

## [0.0.1]

- Repository skeleton: Device interface and simulated FPGA link, muted by default; tests.
