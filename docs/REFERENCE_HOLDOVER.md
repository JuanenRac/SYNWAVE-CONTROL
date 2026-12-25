# External reference and holdover

Simulation only: nothing here has run on hardware.

A unit that has **never** had a reference may be given the RF, with the alarm `REFERENCE_LOST` and `reference_never_seen` in the state. The strict option (`require_first_reference`, off by default, meant for DAB in a single-frequency network) refuses it until a reference was seen once. After that, a DAB or single-frequency profile is not given the RF without a valid external reference; for plain FM the reference is optional.

When a reference that was there is lost, `HoldoverAccount` counts the time without it and the largest estimated frequency error.

The limits (time allowed for FM and for DAB, frequency error for each, time of good reference that clears the count, resumes allowed and the window they are counted in) are not in this repository. They are read with `load_reference_limits()` from a private file with these names: `holdover_fm_days`, `holdover_dab_days`, `holdover_recover_s`, `freq_limit_fm_hz`, `freq_limit_dab_hz`, `resume_max`, `resume_window_s`. Until a complete file is loaded, an attached account allows no order to transmit and no resume. `tests/reference_limits_example.cfg` holds invented values for the tests only.

A new period (`renew_by_order()`) may be asked for once the time is used up, or already when no more than a chosen window of it is left.

Past a limit the supervisor mutes and disarms, back to `DISARMED_READY` (`HOLDOVER_LIMIT`, alarm `CLOCK_HOLDOVER_LIMIT`). It is not a latched fault; transmitting again needs a new arming and activation. An FM transmission without reference then also needs `renew_by_order()`, which starts a new period.

## In the simulated supervisor

With `--reference-limits FILE` (off without it) the supervisor counts the time without reference of an FM transmitter,
kept in two copies in the state directory; every start adds ten minutes for what may not have been saved, and damaged
copies count as used up. While there is time left of a reference that was there, `REFERENCE_OK` stays true. A new period
is given by the console order `holdover-renew` or by `{"v":1,"action":"holdover.renew","actor":"NAME","origin":"panel"}`
on the supervisor socket (only with `--socket-arm`): only disarmed, only without a reference and only once the time is
used up or no more than `--renew-window-days` of it are left (7 by default, 0 only once used up), and under "local only"
only from the panel. It arms nothing. `--require-first-reference` switches the strict option on; the count, and so both
choices, need `--reference-limits`.

The record is written to a file and survives a restart. A record that is missing or unreadable counts as exhausted, so a new unit is initialised with `save_holdover(path, {})`.

## Resume after a mains cut

`resume_gate.hpp` only answers whether a resume would be allowed; nothing gives the RF back without a new order. The option is off by default. A "local only" lock that is set, or cannot be read, refuses it, and so do more resumes than allowed inside the window. A profile that needs a reference waits for it.

Not covered: the standby unit and the return to the main unit, and the file is not yet written by any program.
