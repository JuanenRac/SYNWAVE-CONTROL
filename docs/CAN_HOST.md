# Host end of the CAN bus (`synwave-can`)

Simulation only: no bus is opened and every module is made up. It informs and asks; it protects nothing, and every module keeps its own hardware cut.

`can_service.hpp` is the logic, `synwave-can-sim` the program (Linux). The frames are those of `schemas/catalog/can.json` of SYNWAVE-CORE; `tests/can_cases.json` is its copy of the shared cases.

- **Nodes.** A node counts from its claim. It is alive while its heartbeat counter changes within 300 ms (to be measured). Two units on one address, or a type other than the profile says, never read as ready.
- **`pa_ready`**: every amplifier and driver of the profile present and ready. **`cooling_ok`**: with a fan board, at most one of six fans stopped and the 48 V present; without it, true only when the profile does not require cooling. A reading older than 3 s counts as a stopped fan.
- **Permission.** The host heartbeat goes out every 100 ms only after a `can.permit` of the last 200 ms. Without it: three `INHIBIT` and no more beats.
- **Orders.** One open order per node, sent three times 50 ms apart; without an answer the node is taken as lost.
- **Bus off** forgets every node. **Fan hours** are kept in two checked copies; a damaged record reads unknown, never zero.
- **Switch.** `--off` leaves it without interface (`DISABLED`).

Not here: the fan curve and the monthly fan test, the firmware update of a node, and the list of nodes and measures for a server.

## `can.sock`

One line of JSON each way, two connections at most. Orders are taken only from the first connection of the same user that sends `can.permit`.

| Request | Answer |
|---|---|
| `{"v":1,"type":"can.permit","bias_allowed":false,"equipment_state":3}` | `can.summary` |
| `{"v":1,"type":"can.inhibit","reason":1}` | `can.summary` |
| `{"v":1,"type":"can.command","command_id":"c1","address":1,"order":1,"parameter":0,"value":2}` | `outcome` `ACCEPTED` or `REJECTED` |
| `{"v":1,"type":"can.summary.get"}` (anybody) | `can.summary` |

`can.summary` carries `state`, `pa_ready`, `cooling_ok`, `fans_failed`, `fan_supply_ok`, `fan_board_present`, `nodes`, `unexpected`, `conflicts`, `worst_alarm` (text, `-1` none) and `simulated`.

`synwave-supervisor-sim --can DIR` sends the permission every 100 ms, and `PA_READY` and `COOLING_OK` then need a summary not older than 500 ms. Without `--can` nothing changes.
