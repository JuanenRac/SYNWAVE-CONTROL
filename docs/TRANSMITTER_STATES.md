# Transmitter states and the simulated supervisor

Simulation only: nothing here has run on hardware, and nothing drives a pin. The hardware cut must act without any of this.

## States

`transmitter_state.hpp` has thirteen: `BOOT_SAFE`, `DISCOVERY`, `SELF_TEST`, `DISARMED_READY`, `CONFIG_STAGING`, `CONFIG_VALIDATING`, `CONFIG_PREPARING`, `CONFIG_COMMITTING`, `ARM_PENDING`, `ARMED_MUTED`, `TX_ACTIVE`, `FAULT_LATCHED` and `RECOVERY_CHECK`. The RF permission is requested only in `ARMED_MUTED` and `TX_ACTIVE`; only `TX_ACTIVE` transmits.

To be on air takes two orders: arm (every condition met, then a test of the safety loop) and activate, with the id of that arming. An arming expires. Going down (`mute`, `stop`) is never refused.

## Conditions

A condition counts only while its latest reading is true and not older than its age limit. A profile without an amplifier or without a reference leaves those not applicable. While armed or on air a lost condition latches a fault with the first cause, except `REFERENCE_OK`, which is a normal stop, and `SIGNAL_READY`, which is only asked to arm and to activate. A recovery needs the person to name that cause, waits for it to stay away and ends disarmed.

## Limits

`load_tx_limits()` reads the ages and time limits from a private file outside the repository; without it nothing arms. `tests/transmitter_limits_example.cfg` shows the keys with invented values.

## The simulated supervisor (Linux)

`synwave-supervisor-sim LIMITS_FILE [SOCKET_PATH]` starts disarmed. Its console takes `arm`, `activate`, `stop`, `mute`, `recover`, `break NAME`, `restore NAME`, `state` and `quit`. The socket takes the mute and `{"v":1,"type":"state.get"}`; it cannot arm.

## Relation with the stage supervisor

`supervisor.hpp` still sequences the power stages of the amplifier with its own six states. The two are not connected yet.
