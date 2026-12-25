# Transmitter states and the simulated supervisor

Simulation only: nothing here has run on hardware, and nothing drives a pin. The hardware cut must act without any of this.

## States

`transmitter_state.hpp` has thirteen: `BOOT_SAFE`, `DISCOVERY`, `SELF_TEST`, `DISARMED_READY`, `CONFIG_STAGING`, `CONFIG_VALIDATING`, `CONFIG_PREPARING`, `CONFIG_COMMITTING`, `ARM_PENDING`, `ARMED_MUTED`, `TX_ACTIVE`, `FAULT_LATCHED` and `RECOVERY_CHECK`. The RF permission is requested only in `ARMED_MUTED` and `TX_ACTIVE`; only `TX_ACTIVE` transmits.

To be on air takes two orders: arm (every condition met, then a test of the safety loop) and activate, with the id of that arming. An arming expires. Going down (`mute`, `stop`) is never refused.

The names of the states and of the conditions are not written here: `shared.hpp` is the header SYNWAVE-CORE generates, copied with `tools/sync_contracts.py`.

## Conditions

A condition counts only while its latest reading is true and not older than its age limit. A profile without an amplifier or without a reference leaves those not applicable. While armed or on air a lost condition latches a fault with the first cause, except `REFERENCE_OK`, which is a normal stop, and `SIGNAL_READY`, which is only asked to arm and to activate. A recovery needs the person to name that cause, waits for it to stay away and ends disarmed.

## Limits

`load_tx_limits()` reads the ages and time limits from a private file outside the repository; without it nothing arms. `tests/transmitter_limits_example.cfg` shows the keys with invented values.

## Temperature of the converter module

Above 85 degrees the converter module is not usable (`dac_thermal.hpp`): the condition `DAC_READY` is lost, so armed or on air a fault latches and the RF goes. Without a reading it is not usable either. It comes back only at 80 degrees or below, and nothing is armed by that. Both figures are proposals, not measured.

A unit may set them from a private file (`--dac-limits FILE` of the simulated supervisor; `tests/dac_thermal_example.cfg` shows the keys `dac_mute_above_c` and `dac_release_c`), only downwards: the cut is never above 85 and the release is 5 degrees or more under the cut. A file out of those bounds is refused whole, it is said, and the factory 85/80 stay. The protection itself has no switch.

 In the simulated supervisor the sensor is the console order `dac-temp CELSIUS` or `dac-temp unread`.

## The simulated supervisor (Linux)

`synwave-supervisor-sim LIMITS_FILE [SOCKET_PATH [STATE_DIR]] [--socket-arm] [--no-require-ceiling]` starts disarmed. Its console takes `arm`, `activate`, `stop`, `mute`, `recover`, `break NAME`, `restore NAME`, `state` and `quit`. The socket takes the mute, `{"v":1,"type":"state.get"}` and a lower ceiling of the output level (below). Only when the program is started with `--socket-arm` (off by default) does it also take `{"v":1,"action":"arm"}`, answered with `arm_id` and `expires_in_ms`, and `{"v":1,"action":"activate","arm_id":N}`: that is how the simulated unit is put on air through SYNWAVE-SERVER. Nothing is sent again by either side, and a mute cancels the arming.

## Ceiling of the output level

The console takes `ceiling DBM` to lower it and `ceiling DBM raise` to raise it or to set the first one, only in `DISARMED_READY`. It is kept in the state directory, apart from the configuration, and sent to a stand-in of the block of the FPGA (`level_ceiling.hpp`: messages `0x003A` and `0x003B`, a proposal); the state line carries `level_ceiling_dbm`. Nothing is armed while there is none or the record is damaged; `--no-require-ceiling` switches the first of the two off. The conversion to the digital gain uses an invented calibration. It protects against a fault of the program, not against a host that has been taken over, and it does not limit the power on air. Over the socket the order is `{"v":1,"action":"ceiling","level_dbm":N}`, with `"raise":true` to raise it or to set the first one; that is how SYNWAVE-SERVER sends the ceiling of a person, so there is one ceiling. A raise is taken only when the program is started with `--socket-arm`; otherwise it is made at the console.

## Deadline, restart and configuration

`decision_loop.hpp` is one turn of the decision: the mute first, then the state machine. A turn later than its deadline (the simulated supervisor uses `fast_age_ms`) counts as a lost heartbeat.

`state_store.hpp` keeps the first latched fault and the last good configuration in two copies; the older one is written, synced and read back. At start a kept fault, or a record that cannot be read, leaves `FAULT_LATCHED`. Arming and transmission are never restored.

`config_coordinator.hpp` applies one configuration to every part from `DISARMED_READY`: all prepare, all commit and are read back, or the previous one stays.

With `synwave-supervisor-sim LIMITS_FILE SOCKET_PATH STATE_DIR` all three run in simulation.

## Relation with the stage supervisor

`supervisor.hpp` sequences the power stages of the amplifier and reports the same states. It uses `DISARMED_READY`, `ARMED_MUTED`, `TX_ACTIVE` and `FAULT_LATCHED`; start up and configuration are not its job, and it checks the conditions of `ARM_PENDING` and of a recovery inside the call, so `ARM_PENDING` and `RECOVERY_CHECK` are never seen. Switching the stages on and off is not a transmitter state: `pa_stages()` reads `Off`, `Starting`, `Up` or `ShuttingDown`. The two pieces of logic are not connected to each other yet.

Being on air takes the same two orders: `request_arm()`, which needs the stages up and returns an id, and `activate(id)`. The arming lasts `arm_validity_ticks` and is cancelled by a mute, a stop, a fault or anything that would have refused it. After a thermal mute the supervisor is disarmed: cooling down gives nothing back.
