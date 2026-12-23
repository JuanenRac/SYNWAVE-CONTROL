# Protections of the power amplifier, the supply and the RF measurement

Simulation only: nothing here has run on hardware. These are the protections of the software supervisor. They do not replace the hardware cut, which must act without any software.

## Attaching them

`Supervisor::attach_protection(plant, limits)` takes a `PaPlant` (one sample with forward and reflected power, temperature, rail voltage and current; one drive setting) and the limits. Without it, or with limits that were not loaded, the supervisor starts no power stage.

The limits of a unit are read with `load_protection_limits()` from a private file kept outside the repository. Every key is required, exactly once; an unknown key or limits that contradict each other load nothing. `tests/protection_limits_example.cfg` shows the keys with invented values.

## One state machine

The states and the order of the stages are those of the supervisor. The next stage starts only after the supply rail reads inside its window. Every trip takes the RF off and the drive to zero in the same step, switches the stages off in the configured order and latches its own fault.

| Fault | Raised by |
|---|---|
| `reflected_power` | reflected power at its trip limit |
| `forward_power` | forward power at its trip limit |
| `pa_over_temperature` | amplifier temperature at its trip limit |
| `supply_voltage` | rail above its window, below it once up, or not up in time |
| `supply_current` | current above its limit |
| `pa_sensor` | impossible numbers at once; missing, saturated or repeated samples after `reading_stale_ticks` |

A single missing sample armed or on air mutes and disarms without latching; the RF returns only with a new arming and activation.

## Foldback

On air the drive starts at `foldback_min_percent` and moves `foldback_step_percent` per step: down while the reflected power or the temperature is at its foldback limit, up only while both are at their release limits, and holding in between.

## Reset

`clear_fault()` needs a readable sample within the release limits, besides the other conditions of the supervisor. It leaves the transmitter disarmed and muted: starting, arming and activating are new, separate orders. A cause that only exists with power on, such as a bad antenna, cannot be read while off; it trips again on the next attempt.

## Event log

`Supervisor::log()` keeps the latest 256 orders, refusals, inhibits, foldback steps and faults, stamped with the supervision step. It is kept in memory only, as is the latched fault: neither survives a restart.

## Not covered

No driver reaches a real amplifier, supply or detector, and no program loads the limits yet.
