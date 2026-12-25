#!/bin/sh
# SYNWAVE. The two SIMULATED programs together over their sockets. Usage: check_sim_programs.sh LINK SUPERVISOR TESTS_DIR
# Without --enable-engine the link never lets the supervisor arm; with it, arm and activate reach the simulated FPGA.
set -eu
link="$1"
supervisor="$2"
tests="$3"
work=$(mktemp -d /tmp/synwave-programs-XXXXXX)
pid=""
trap 'if [ -n "$pid" ]; then kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null; fi; rm -rf "$work"' EXIT

run() {
    "$link" "$tests/sim_fpga_example.cfg" "$work" "$@" > "$work/link.log" &
    pid=$!
    sleep 0.3
    { sleep 0.3; echo "ceiling -20 raise"; sleep 0.2; echo arm; sleep 0.3; echo activate; sleep 0.3; echo state; echo quit; } |
        "$supervisor" "$tests/transmitter_limits_example.cfg" --link "$work" > "$work/supervisor.log"
    kill "$pid"
    wait "$pid" || true
    pid=""
    cat "$work/supervisor.log"
}

run --loaded-generation 1
if grep -q "state=TX_ACTIVE\|state=ARMED_MUTED" "$work/supervisor.log"; then
    echo "a factory link let the supervisor arm"
    exit 1
fi
run --loaded-generation 1 --enable-engine
grep -q "state=TX_ACTIVE" "$work/supervisor.log"
echo "programs ok"
