# I2C rules, output level and oscillator record

Simulation only; the parts and figures are proposals.

- **One channel at a time** (`ChannelMux`, `carrier_i2c.hpp`): write the channel, read it back, do the access, close all. After an error and at start everything is closed first.
- **Two limits of the output level.** With a calibration file (`full_scale_tenths_dbm`) the ceiling becomes a lowest attenuation (steps of 0.5 dB) and a highest digital gain. A request past either is refused, not clipped. Without limits, or after a failed write, the attenuator stays at its highest attenuation. `synwave-supervisor-sim --level-calibration FILE`; console `attenuator STEPS CUT_TENTHS_DB` and `i2c fail|ok`.
- **Converter temperature**: see `TRANSMITTER_STATES.md`.
- **Oscillator record** (`ocxo_memory.hpp`): while the discipline is locked, the adjustment, drift, temperature and date are written every ten minutes in two checked copies. What cannot be read starts from the middle of the travel. Above 68 degrees, or a swing of more than 5 degrees in ten minutes, the learned drift is flagged as not reliable. It is a library; no program runs the discipline yet.
