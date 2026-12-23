#!/bin/sh
# Runs a built capman-server for real, as CI does after the unit tests: it must start, and with
# --supervise come back after its child is killed, then stop with the child gone too.
#   tools/test-server.sh path/to/capman-server[.exe] [port]
# On Linux the child is killed with SIGSEGV and the supervisor stopped with SIGINT (a clean stop).
# On Windows (an MSYS2 shell) both are ended with taskkill /F, which also checks that the child
# does not outlive its supervisor; the clean stop through the stop event is not exercised there.
set -eu
EXE=$1
PORT=${2:-26600}
LOG=$(mktemp)
trap 'rm -f "$LOG"' EXIT

fail() {
    echo "test-server: FAILED: $*"
    echo "--- log:"
    cat "$LOG"
    [ -n "${SUP:-}" ] && kill "$SUP" 2>/dev/null
    exit 1
}

# Wait up to $2 seconds for a log line matching $1, the $3th one (default 1).
wait_for() {
    i=0
    while [ "$(grep -c -- "$1" "$LOG" || true)" -lt "${3:-1}" ]; do
        i=$((i + 1))
        [ "$i" -le $(($2 * 10)) ] || fail "no \"$1\" (#${3:-1}) in the log after $2 s"
        sleep 0.1
    done
}

windows=no
case "$(uname -s)" in MINGW* | MSYS* | CYGWIN*) windows=yes ;; esac
child() { grep -o "process [0-9]*" "$LOG" | tail -n 1 | cut -d' ' -f2; }
alive_win() { tasklist //FI "PID eq $1" //NH 2>/dev/null | grep -q "[^0-9]$1[^0-9]"; }

"$EXE" --port "$PORT" --no-discovery --supervise >"$LOG" 2>&1 &
SUP=$!
wait_for "supervising the server" 20
wait_for ", port $PORT" 20
first=$(child)
echo "test-server: started, server process $first"

if [ "$windows" = yes ]; then taskkill //F //PID "$first" >/dev/null
else kill -SEGV "$first"; fi
wait_for "restarting in 1 s" 10
wait_for "supervising the server" 10 2
wait_for ", port $PORT" 10 2
second=$(child)
[ "$second" != "$first" ] || fail "the same server process after the restart"
echo "test-server: restarted after a crash, server process $second"

if [ "$windows" = yes ]; then
    sup_win=$(cat "/proc/$SUP/winpid")
    taskkill //F //PID "$sup_win" >/dev/null
    wait "$SUP" 2>/dev/null || true
    i=0
    while alive_win "$second"; do
        i=$((i + 1))
        [ "$i" -le 50 ] || fail "the server process $second outlived its supervisor"
        sleep 0.1
    done
    echo "test-server: the supervisor killed, the server went with it"
else
    kill -INT "$SUP"
    status=0
    wait "$SUP" || status=$?
    [ "$status" -eq 0 ] || fail "the supervisor exited with status $status after SIGINT"
    grep -q "capman-server: stopping" "$LOG" || fail "the server did not stop cleanly"
    ! kill -0 "$second" 2>/dev/null || fail "the server process $second is still running"
    echo "test-server: stopped cleanly"
fi
SUP=
echo "test-server: ok"
