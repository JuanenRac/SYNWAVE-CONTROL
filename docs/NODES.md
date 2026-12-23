# Nodes of the unit

**Simulation only.** No bus is implemented: the announcements come from the tests. Nothing here has run on hardware.

`include/synwave/node_registry.hpp` keeps the nodes (modules) of the unit: power amplifiers, power supply and fan board.

| Step | How |
|---|---|
| Discovery | `announce()` takes what a node says about itself: its place (`id`), kind, fingerprint and whether it has a fault |
| Enrolment | `enrol(id, fingerprint, authorised_by)`: refused without a named authorisation, when nothing or two units answer at that place, or when the fingerprint is not the one answering |
| Health | `nodes()` gives each one as `discovered`, `online`, `silent`, `fault`, `replaced` or `conflict`; `tick()` is the clock, and a node not heard for more than the ticks given to the registry is silent |
| Removal | `remove(id, authorised_by)` |

The registry holds no FPGA link, supervisor or power stage, so enrolling a node cannot enable the RF. `all_enrolled_online()` is false with no node enrolled, with an enrolled node that is not online, or with an unknown one announcing itself. It may only be used to hold back; true grants nothing, and the supervisor does not read it yet.

The registry is kept in memory: the enrolled list of an installation is given to it at start, by enrolling it.
