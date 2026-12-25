# Two units (`synwave-pair`)

Simulation only. It informs; the supervisor of each unit decides with its own conditions (`CONTINUITY.md`, off by default). No message orders "go on air".

`pair.hpp` has the messages; `synwave-pair-sim` (Linux) runs one end between two simulated supervisors over local datagram sockets, so nothing reaches a network. The pair exists only when the program is started.

- A beat every second: `pair.beat` with `pair_id`, `serial`, `boot`, `seq`, `state`, `rf_measured_mute`, `serving`, `local_only` and `config_revision`.
- Dropped: another pair, the own serial, a third serial, an old or repeated number (also the copy that came by a second network) and a replay of an earlier start.
- Lost after 10 s without a beat (`--lost-s`, 5 to 120). A supervisor that does not answer is not beaten for.
- What is heard becomes the `peer` report of the supervisor socket.

Not here: TLS between two computers (the transport planned for real units), eligibility and switch position in the beat, and the transfer orders (`transfer.request`, `transfer.ready`, `transfer.done`).
