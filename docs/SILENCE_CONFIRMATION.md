# Confirmation of silence

Simulation only: nothing here has run on hardware.

A transmitter is taken as silent only when three readings agree: the mute order as the FPGA holds it (and the link reads muted), the permission chain (absent) and the RF detector after the switch (silent, and valid). Where they are read is described with SYNWAVE-FPGA.

A failed or invalid reading is never silence.

`Supervisor::attach_mute_feedback()` turns the confirmation on:

- A mute order in force that is not confirmed within `mute_confirm_ticks` latches `RF_MUTE_FEEDBACK_MISMATCH`, mutes and stops the stages.
- `request_arm()` and `activate()` are refused while the silence that precedes it is not confirmed.
- `request_mute()` answers confirmed only when the three readings agree at that moment.
- `clear_fault()` needs the silence confirmed again. Clearing never gives the RF back.

Not covered: telling a blind detector from a healthy one while transmitting a signal. The host twin has no signal level.
