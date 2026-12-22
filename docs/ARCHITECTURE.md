# SYNWAVE-CONTROL architecture

The boundary between the services and the hardware: abstraction, drivers and supervision.

Services reach devices only through it. Every driver has a simulated backend, because the hardware does not exist yet.

Flow: Services (requests) -> SYNWAVE-CONTROL (hardware abstraction) -> Devices (simulated backend).

## Today

A device interface and a simulated FPGA link that starts muted, can be muted on request, mutes again on reset or lost heartbeat and reports whether its heartbeat is alive. A host twin of the transmitter (three power stages with latency, heartbeat, interlock, temperature sensor and injectable faults) with a supervisor that starts, mutes and stops it in a configured order. A configuration file read strictly (unknown keys and inconsistent limits are refused) and deterministic scenarios with a fixed seed. Simulation only, with tests.

![Architecture](../images/architecture.svg)
