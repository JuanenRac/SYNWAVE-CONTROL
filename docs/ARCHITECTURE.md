# SYNWAVE-CONTROL architecture

The boundary between the services and the hardware: abstraction, drivers and supervision.

Services reach devices only through it. Every driver has a simulated backend, because the hardware does not exist yet.

Flow: Services (requests) -> SYNWAVE-CONTROL (hardware abstraction) -> Devices (simulated backend).

## Host twin and supervisor (simulation only)

- `control_config.hpp` holds every tuned value (latencies, timeouts, retries, temperature limits, stage orders, the seed) and reads it from a `key = value` file; `tests/control_defaults.cfg` is the reference file. An unknown key, a bad value or inconsistent limits are refused.
- `transmitter_twin.hpp` is a deterministic twin: three power stages (supply, exciter, power amplifier) with switching latency, the FPGA link that mutes the RF, a heartbeat, an interlock and one temperature sensor. A bench injects faults: heartbeat loss, open interlock, sensor dropout, stuck or out-of-range reading, cooling failure and stages that fail to start. The twin counts any stage switched out of order instead of hiding it.
- `supervisor.hpp` brings the stages up and down in the configured order and keeps the RF muted whenever something it relies on is in doubt. Being on air takes two orders, arm and then activate, and a condition that clears never gives the RF back. An unavailable reading is never read as a zero.

Scenarios covered by the host tests: start, arming and activation, RF inhibit with hysteresis, interlock (running and starting), lost and briefly interrupted telemetry, sensor dropout (short and long), stuck and out-of-range sensor, cooling failure, start retries and their limit, a stage slower than its timeout, the order of the stop, refused starts and repeatability from a seed. Nothing here has run on hardware.

## Today

A device interface and a simulated FPGA link that starts muted, can be muted on request, mutes again on reset or lost heartbeat and reports whether its heartbeat is alive. A host twin of the transmitter (three power stages with latency, heartbeat, interlock, temperature sensor and injectable faults) with a supervisor that starts, mutes and stops it in a configured order. A configuration file read strictly (unknown keys and inconsistent limits are refused) and deterministic scenarios with a fixed seed. Simulation only, with tests. The supervisor never unmutes the RF by itself. It takes a mute order, also through a local Linux socket that only exists when configured and that a simulated supervisor program serves, and it has a slow discipline of the reference oscillator that is off by default and cannot be enabled until its values are chosen. In the same simulation it has protections of the power amplifier, its supply and the RF measurement, a mute confirmed by three readings, the external reference rule with holdover, a resume check that is off by default and a read-only check of the control registers. A supervisor without protections or limits starts no power stage. A simulated supervisor has the transmitter states, with arming and activating as two separate orders; it too runs only in simulation. It also has a simulated registry of the nodes of the unit, with no path to the RF.

The simulated supervisor can also offer to resume after a mains cut (off unless switched on), watch a reserve unit over the network and keep a black box of the last minute before a latched fault. None of this arms or gives the RF.

Simulated too, on a computer only: the host end of the CAN bus, the I2C rules of the carrier board, messages between two units and a link program with which the supervisor runs against the simulated FPGA. The supervisor silences the unit when the converter module is too hot or cannot be read. A unit that never had a time reference may be armed, with an alarm; an option that is off by default refuses it.

![Architecture](../images/architecture.svg)
