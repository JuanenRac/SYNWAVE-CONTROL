#!/bin/sh
# SYNWAVE. SIMULATED programs over their sockets. Usage: check_can_pair.sh CAN PAIR SUPERVISOR TESTS_DIR
# With the modules of the profile the supervisor arms; without them it does not. Two pairs of units hear each other.
set -eu
can="$1"
pair="$2"
supervisor="$3"
tests="$4"
work=$(mktemp -d /tmp/synwave-canpair-XXXXXX)
mkdir "$work/a" "$work/b"
pids=""
trap 'for p in $pids; do kill "$p" 2>/dev/null || true; done; wait 2>/dev/null || true; rm -rf "$work"' EXIT

arm_with() {
    "$can" "$work" --expect 1:1 --expect 23:48 --cooling-required "$@" < /dev/null > "$work/can.log" &
    can_pid=$!
    pids="$pids $can_pid"
    sleep 0.3
    { sleep 3.6; echo arm; sleep 0.3; echo state; echo quit; } |
        "$supervisor" "$tests/transmitter_limits_example.cfg" --can "$work" --no-require-ceiling > "$work/supervisor.log"
    kill "$can_pid"
    wait "$can_pid" || true
    cat "$work/supervisor.log"
}

arm_with --node 23:48
grep -q "PA_READY" "$work/supervisor.log"
if grep -q "state=ARMED_MUTED" "$work/supervisor.log"; then
    echo "armed without the amplifier"
    exit 1
fi
arm_with --node 1:1 --node 23:48
grep -q "state=ARMED_MUTED" "$work/supervisor.log"

# Two units: each supervisor hears the other through its pair program.
for unit in a b; do
    sleep 8 | "$supervisor" "$tests/transmitter_limits_example.cfg" "$work/$unit/sup.sock" > "$work/$unit/sup.log" &
    pids="$pids $!"
done
sleep 0.3
"$pair" --id site --serial A1 --listen "$work/a/pair.sock" --peer "$work/b/pair.sock" --supervisor "$work/a/sup.sock" > "$work/a/pair.log" &
pids="$pids $!"
"$pair" --id site --serial B2 --listen "$work/b/pair.sock" --peer "$work/a/pair.sock" --supervisor "$work/b/sup.sock" > "$work/b/pair.log" &
pids="$pids $!"
sleep 2.5
grep -q "PEER_HEARD" "$work/a/pair.log"
grep -q "PEER_HEARD" "$work/b/pair.log"
echo "programs ok"
