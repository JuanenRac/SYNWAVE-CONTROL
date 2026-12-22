# Changelog

All notable changes to this project are documented here.

## [Unreleased]

### Added

- Host twin of the transmitter (three power stages with latency, heartbeat, interlock, temperature sensor and injectable faults) and a supervisor that starts, mutes and stops it in a configured order; simulation only.
- Configuration file for the twin and the supervisor (latencies, timeouts, retries, temperature limits, stage orders, seed) with a strict reader that refuses unknown keys and inconsistent limits.
- Deterministic host scenarios with a fixed seed: start, RF inhibit with hysteresis, interlocks, lost and interrupted telemetry, sensor faults, start retries, stop order and repeatability.
- The simulated FPGA link can be muted by request and reports whether its heartbeat is alive.
- `tests/test_control_limits.cpp`, run by `ctest`: edges of every configuration key and of the temperature order, broken and oversized configuration text, requests made in the wrong state, retries at their limit, and a seeded run with random faults that checks the RF is never on outside the on-air state and the stage order is never broken. No production code changed.

### Fixed

- The supervisor no longer unmutes the RF by itself. After an automatic inhibit (high temperature, a reading in doubt or a short heartbeat gap) it goes back to `Ready` and stays muted until a new `request_on_air()`, which is accepted only with a live heartbeat and, after such an inhibit, the temperature at or below the release limit. After a mute or a trip for temperature the release limit also holds across a stop and a new start. Regression tests in `tests/test_control_scenarios.cpp` and `tests/test_control_limits.cpp`, in simulation only.
- The configuration reader no longer accepts values that were silently altered or unsafe: an integer outside the `int` range (it was truncated), a decimal that is `nan`, `inf`, hexadecimal or too large for a double, a `seed` that is negative or above 4294967295 (it wrapped around) and an order list with a trailing comma. Each is refused with the existing "bad value" error and leaves the configuration untouched; the reference file and plain decimal values are still read. Regression tests in `tests/test_control_config_hardening.cpp`, run by `ctest`.

### Changed

- The project manifest now declares `evidence: simulator`: the transmitter twin, the supervisor and the deterministic host scenarios (`tests/test_control_scenarios.cpp`, together with `tests/test_control_config.cpp` and `tests/test_simulated_fpga_link.cpp`) are run by `ctest` in CI. Nothing has run on SYNWAVE hardware: the evidence is simulation only, and maturity stays scaffolding.
- READMEs (eight languages) and `docs/ARCHITECTURE.md` regenerated from the shared source, and the `notes` field of the project manifest now describes the simulator models instead of the old skeleton.
- The name and e-mail of the author are now in the file headers and in an author section of the README in the eight languages.
- README (eight languages): SYNWAVE-UPDATER added to the related repositories.
- The workflows use the newer pinned versions of the actions they call.

## [0.0.1]

- Repository skeleton: Device interface and simulated FPGA link, muted by default; tests.
