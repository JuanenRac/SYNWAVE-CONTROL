# Mains cut, reserve unit and black box

Simulation only: nothing here has run on hardware, and nothing drives a pin or a changeover switch.

Both ways of coming back are **off** unless a settings file switches them on, and both only **offer**. Nothing arms, activates or gives the RF. The offer is taken with the usual two orders, arm and then activate.

## Settings

`--continuity FILE` gives `name = number` lines, all required (`tests/continuity_example.cfg`): `resume_after_power_cut`, `standby_unit` and `separate_antennas` (0 or 1), `settle_s`, `peer_timeout_s`, `resume_max` and `resume_window_s`. Without the file, or with one that does not read whole, everything is off. `--boot-cause power|watchdog|software|update|unknown` stands for what the hardware would tell; the default is `unknown`, which never leads to an offer. A state directory is needed.

## Resume after a mains cut

The configuration, the ceiling of the output level and a latched fault already outlive a restart. In addition the unit keeps whether it was on air. It offers to resume only when it was on air, was not switched off in order and started because power came back; no fault is latched; the interlock is closed; the "local only" lock is not set; the other unit, if there is one, says it is silent; and every condition to arm has held for `settle_s` seconds. A profile that needs a reference waits for it. A mute or stop order ends the offer. At most `resume_max` offers are taken in `resume_window_s` seconds. A record that cannot be read offers nothing. With the option off, `was_on_air_at_cut` still tells that the unit was on air.

## Reserve unit

The other unit reports over the network through a program such as SYNWAVE-SERVER. With `standby_unit = 1` this unit is offered to take over when the other one says it failed and is confirmed muted, or has not been heard for `peer_timeout_s` seconds. It is refused with "local only" on either unit, an old copy of the configuration, no reference where one is needed, this unit not ready, the changeover switch on the other side (shared antenna) or, with separate antennas, a silent peer whose signal may still be on air. With the option off a lost or failed peer is only an alarm.

On the simulated bench the switch always reads this side and the other signal is never heard.

## Black box

With a state directory, `blackbox/` holds the captures: the state line of the last 60 s (at most 10 a second), 30 s more after a latched fault, as `bb-<number>-<cause>.jsonl`. The first line is a header (`id`, `cause`, `fault_ms`, `complete`, `simulated`), then one `{"t_ms":N,"data":{...}}` line each. A capture cut by the end of the program has `complete` false. At most 50 are kept; the oldest without an `<id>.keep` mark goes first. A failed write is counted and nothing else. The files are what a server reads and offers for download.

## Contract on the supervisor socket

One line of JSON each way, as in `TRANSMITTER_STATES.md`.

`{"v":1,"type":"continuity.get"}` is answered with `resume` and `standby` (`off`, `not_applicable`, `refused`, `waiting`, `offered`, `taken`), `resume_reason`, `standby_reason`, `was_on_air_at_cut`, `peer_alarm` (empty, `PEER_LOST` or `PEER_FAILED`), `blackbox_last`, `blackbox_capturing`, `blackbox_write_errors` and `simulated`. The reasons are short English texts for a log, not keys.

`{"v":1,"action":"peer","on_air":false,"failed":true,"muted":true,"local_only":false,"config_revision":3}` passes on what the other unit says, every member once. It is answered `completed` and orders nothing; send it well within `peer_timeout_s`.

Console: `continuity`, `local-only on|off`, `peer ON_AIR FAILED MUTED LOCAL_ONLY REVISION` (0 or 1 each, then the revision), `blackbox-keep ID`, `blackbox-free ID`.
