# External reference and holdover

Simulation only: nothing here has run on hardware.

A DAB or single-frequency profile is not given the RF without a valid external reference. For plain FM the reference is optional.

When a reference that was there is lost, `HoldoverAccount` counts the time without it and the largest estimated frequency error:

| Setting | Default |
|---|---:|
| `holdover_fm_days` | 30 |
| `holdover_dab_days` | 7 |
| `freq_limit_fm_hz` | 300 |
| `freq_limit_dab_hz` | 10 |
| `holdover_recover_s` (good reference that clears the count) | 600 |

Past a limit the supervisor mutes and goes back to `Ready` (`HOLDOVER_LIMIT`, alarm `CLOCK_HOLDOVER_LIMIT`). It is not a latched fault; transmitting again needs a new order. An FM transmission without reference then also needs `renew_by_order()`, which starts a new period.

The record is written to a file and survives a restart. A record that is missing or unreadable counts as exhausted, so a new unit is initialised with `save_holdover(path, {})`.

## Resume after a mains cut

`resume_gate.hpp` only answers whether a resume would be allowed; nothing gives the RF back without a new order. The option is off by default. A "local only" lock that is set, or cannot be read, refuses it, and so do more than `resume_max_per_hour` resumes in an hour. A profile that needs a reference waits for it.

Not covered: the standby unit and the return to the main unit, and the file is not yet written by any program.
