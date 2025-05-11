#!/bin/sh
set -eu

# --auto-resume: with no stdin input for <secs>, the REPL must send the
# auto-resume task itself and keep going, instead of blocking forever on
# fgets(stdin). Also verifies that real input arriving before the timeout
# still wins (auto-resume must not fire on top of a live human).
#
# Reproduces the /tmp/qwen-debug-4-trade.log gap: a trading session told to
# "keep monitoring" went idle at the REPL prompt the moment the model
# produced one turn with no tool call, and nothing resumed it until a human
# typed something - hours later, with open leveraged positions.

ROOT=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
CODER="$ROOT/foundation_apps/hola-coder/bin/hola-coder"
MOCK="$(dirname "$0")/mock_openai_server.py"

test -x "$CODER"
test -f "$MOCK"
command -v python3 >/dev/null || { echo "skip: python3 not found"; exit 0; }

tmp=$(mktemp -d "${TMPDIR:-/tmp}/hola-coder-autoresume.XXXXXX")
trap 'kill $server_pid 2>/dev/null || true; rm -rf "$tmp"' EXIT HUP INT TERM

CALL_LOG_FILE="$tmp/calls.log"
export CALL_LOG_FILE
: > "$CALL_LOG_FILE"

python3 "$MOCK" 0 > "$tmp/server.port" 2>"$tmp/server.err" &
server_pid=$!

# Wait for the mock to print its bound port (first stdout line).
i=0
while [ ! -s "$tmp/server.port" ]; do
    i=$((i + 1))
    if [ "$i" -gt 100 ]; then echo "FAIL: mock server never started"; cat "$tmp/server.err"; exit 1; fi
    sleep 0.1
done
port=$(cat "$tmp/server.port")

mkdir "$tmp/home" "$tmp/work"
export HOME="$tmp/home"
export HOLA_PLUGIN_DIR=""
export OPENAI_BASE_URL="http://127.0.0.1:$port/v1"
export OPENAI_API_KEY="mock"
export OPENAI_MODEL="mock-model"

# --- Test 1: no input at all -> must auto-resume on its own ----------------
# A closed/empty pipe hits EOF immediately, which would end the REPL right
# away rather than exercising the timeout path - we need stdin to stay open
# with nothing written to it, exactly like a real terminal nobody is typing
# into. Opening the FIFO read-write on one fd does that without blocking.
fifo="$tmp/stdin.fifo"
mkfifo "$fifo"
exec 3<>"$fifo"
(cd "$tmp/work" && timeout 6 "$CODER" -i --auto-resume 2 \
    --auto-resume-task "PING" <&3 > "$tmp/out1.log" 2>&1) || true
exec 3>&-

calls=$(wc -l < "$CALL_LOG_FILE")
if [ "$calls" -lt 2 ]; then
    echo "FAIL: expected at least 2 provider calls (initial state has none," \
         "since nothing was typed, so both calls must come from auto-resume" \
         "firing more than once within 6s at a 2s interval), got $calls"
    echo "--- out1.log ---"; cat "$tmp/out1.log"
    exit 1
fi

if ! grep -q 'auto-resume' "$tmp/out1.log"; then
    echo "FAIL: no [auto-resume] marker in output - the timeout path never fired"
    echo "--- out1.log ---"; cat "$tmp/out1.log"
    exit 1
fi

echo "ok: idle -i session with --auto-resume kept going on its own ($calls turns)"

# --- Test 2: real input before the timeout must win, not be pre-empted -----
: > "$CALL_LOG_FILE"
(cd "$tmp/work" && printf 'hello\n' | timeout 6 "$CODER" -i --auto-resume 5 \
    --auto-resume-task "PING" > "$tmp/out2.log" 2>&1) || true

if grep -q 'auto-resume' "$tmp/out2.log"; then
    echo "FAIL: real input was typed immediately, but auto-resume still fired" \
         "- it must not pre-empt a live human"
    echo "--- out2.log ---"; cat "$tmp/out2.log"
    exit 1
fi

calls2=$(wc -l < "$CALL_LOG_FILE")
if [ "$calls2" -lt 1 ]; then
    echo "FAIL: the real typed input never reached the provider"
    exit 1
fi

echo "ok: real stdin input pre-empts auto-resume, does not get overridden"
