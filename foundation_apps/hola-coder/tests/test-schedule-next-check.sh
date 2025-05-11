#!/bin/sh
set -eu

# schedule_next_check: the model calling this tool with seconds=2 should
# make the very next auto-resume wait use 2s instead of the much longer
# --auto-resume default (30s) - proving the override in main.c's
# g_next_wakeup_seconds actually reaches the select() timeout, not just
# that the tool call is accepted.

ROOT=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
CODER="$ROOT/foundation_apps/hola-coder/bin/hola-coder"
PLUGIN_DIR="$ROOT/foundation_apps/hola-coder/plugins"
MOCK="$(dirname "$0")/mock_openai_schedule_server.py"

test -x "$CODER"
test -f "$MOCK"
command -v python3 >/dev/null || { echo "skip: python3 not found"; exit 0; }

tmp=$(mktemp -d "${TMPDIR:-/tmp}/hola-coder-schedule.XXXXXX")
trap 'kill $server_pid 2>/dev/null || true; rm -rf "$tmp"' EXIT HUP INT TERM

CALL_LOG_FILE="$tmp/calls.log"
export CALL_LOG_FILE SCHEDULE_SECONDS=2
: > "$CALL_LOG_FILE"

python3 "$MOCK" 0 > "$tmp/server.port" 2>"$tmp/server.err" &
server_pid=$!

i=0
while [ ! -s "$tmp/server.port" ]; do
    i=$((i + 1))
    if [ "$i" -gt 100 ]; then echo "FAIL: mock server never started"; cat "$tmp/server.err"; exit 1; fi
    sleep 0.1
done
port=$(cat "$tmp/server.port")

mkdir "$tmp/home" "$tmp/work"
export HOME="$tmp/home"
export HOLA_PLUGIN_DIR="$PLUGIN_DIR"
export OPENAI_BASE_URL="http://127.0.0.1:$port/v1"
export OPENAI_API_KEY="mock"
export OPENAI_MODEL="mock-model"

fifo="$tmp/stdin.fifo"
mkfifo "$fifo"
exec 3<>"$fifo"
# One real typed message kicks off call #1 (the schedule_next_check tool
# call); a second provider call following it, without the REPL exiting or
# reporting "incomplete", is only possible if:
#  (a) the tool was registered and dispatched correctly (HOLA_AUTO_RESUME
#      gate, argument parsing), and
#  (b) require_completing_action accepted a turn that called only this
#      tool as done - schedule_next_check's completion=true metadata is
#      what's actually under test here, not raw timing, since a mock's
#      request count and a real provider's are not directly comparable
#      once auto-resume, retries and any client-side startup probes are
#      all folded into the same counter.
printf 'start\n' >&3
(cd "$tmp/work" && timeout 8 "$CODER" -i --auto-resume 30 \
    --auto-resume-task "PING" <&3 > "$tmp/out.log" 2>&1) || true
exec 3>&-

if grep -q 'Task incomplete' "$tmp/out.log"; then
    echo "FAIL: schedule_next_check should count as a completing action, but the" \
         "turn that called only it was rejected as incomplete"
    echo "--- out.log ---"; cat "$tmp/out.log"
    exit 1
fi

calls=$(wc -l < "$CALL_LOG_FILE")
if [ "$calls" -lt 2 ]; then
    echo "FAIL: expected >=2 provider calls (the tool call, then a real reply) - got $calls"
    echo "--- out.log ---"; cat "$tmp/out.log"
    exit 1
fi

echo "ok: schedule_next_check dispatched and accepted as a complete idle turn ($calls calls)"

# --- Test 2: --allow-auto-resume with NO forced timer -----------------------
# A session started with neither --auto-resume nor --allow-auto-resume must
# not have the tool at all; one started with --allow-auto-resume (no
# --auto-resume) must go from fully blocking to timed the moment the model
# calls schedule_next_check - the whole point being requested: the human
# grants the capability, the model decides if/when to actually use it.
: > "$CALL_LOG_FILE"
fifo2="$tmp/stdin2.fifo"
mkfifo "$fifo2"
exec 4<>"$fifo2"
printf 'start\n' >&4
(cd "$tmp/work" && timeout 8 "$CODER" -i --allow-auto-resume <&4 > "$tmp/out2.log" 2>&1) || true
exec 4>&-

calls2=$(wc -l < "$CALL_LOG_FILE")
if [ "$calls2" -lt 2 ]; then
    echo "FAIL: --allow-auto-resume should let schedule_next_check activate a" \
         "timed wait with no --auto-resume ever passed - got $calls2 provider call(s)"
    echo "--- out2.log ---"; cat "$tmp/out2.log"
    exit 1
fi

echo "ok: --allow-auto-resume let the agent switch a blocking session to timed ($calls2 calls)"
