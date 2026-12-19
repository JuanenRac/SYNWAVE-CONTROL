# SYNWAVE-CONTROL architecture

The boundary between the services and the hardware: abstraction, drivers and supervision.

Services reach devices only through it. Every driver has a simulated backend, because the hardware does not exist yet.

Flow: Services (requests) -> SYNWAVE-CONTROL (hardware abstraction) -> Devices (simulated backend).

## Today

A device interface and a simulated FPGA link that starts muted and mutes again on reset or lost heartbeat, with tests.

![Architecture](../images/architecture.svg)
