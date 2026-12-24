# Fan hours and loads switched off to save power

Simulation only: nothing here has run on hardware, and nothing here touches the RF.

## Fans

`fan_service.hpp` counts the running hours of each fan, only while turns are read from it. The hours are kept across restarts in two copies (`fans.a`, `fans.b` in the state directory of the supervisor). A counter that cannot be read is unknown (`null`), never zero, until a service order resets that fan with a reason.

Every period of running time all fans are asked for full speed for a while; a fan that does not reach the minimum, or has no reading, fails. The test is skipped, and recorded as skipped, while something is already wrong. It can also be ordered. A fan that has reached its hours, or failed the last test, raises `FAN_CHANGE_DUE`: a notice, with no effect on the transmission.

The limits (`fan_change_hours`, `fan_test_period_days`, `fan_test_seconds`, `fan_test_min_rpm`, `fan_save_seconds`) come from a private file kept outside the repository; `tests/fan_limits_example.cfg` shows the keys with invented values. Without it hours are counted, no test runs and no notice is given.

## Loads

`load_shed.hpp` switches off, when the input voltage stays low or a supply branch stays busy, first the service USB and then the colour LEDs of the front. They come back one at a time, in the reverse order and as they were, after the supply has been good for a while. The 10 MHz and 1PPS outputs are not among the loads it can name. A missing reading changes nothing, a copy being written to the service USB gets a limited time to finish, and while any load is off the alarm `PWR_LOAD_SHED` is shown. The thresholds come from a private file (`tests/load_shed_limits_example.cfg` shows the keys with invented values); without it nothing is switched. It follows the host model of SYNWAVE-POWER.

## In the simulated supervisor

`synwave-supervisor-sim` takes `--fan-limits FILE` and `--shed-limits FILE`. Its bench orders are `supply MILLIVOLTS LOAD_PERCENT` (or `supply unread`), `usb on|off`, `copy on|off`, `fan NUMBER RPM` (or `unread`), `fan-test` and `fan-reset NUMBER REASON`. `state.get` also gives `load_shed`, `service_usb`, `front_leds`, `fan_hours`, `fan_test`, `fans_saved` and `alarms`. The four fans of the bench are invented.
