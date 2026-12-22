# Confirmation of silence

Simulation only: nothing here has run on hardware.

A transmitter is taken as silent only when three readings agree. They arrive in the register MUTE_FEEDBACK (0x5C) of SYNWAVE-FPGA.

| Reading | Bits | Silent when |
|---|---|---|
| Mute order held by the FPGA | 0 | set, and the link reads muted |
| Permission chain | 5 | clear |
| RF detector after the switch | 1, valid with 2 | set and valid |

A failed or invalid reading is never silence.

`Supervisor::attach_mute_feedback()` turns the confirmation on:

- A mute order in force that is not confirmed within `mute_confirm_ticks` latches `RF_MUTE_FEEDBACK_MISMATCH`, mutes and stops the stages.
- `request_on_air()` is refused while the silence that precedes it is not confirmed.
- `request_mute()` answers confirmed only when the three readings agree at that moment.
- `clear_fault()` needs the silence confirmed again. Clearing never gives the RF back.

Not covered: telling a blind detector from a healthy one while transmitting a signal. The host twin has no signal level.
