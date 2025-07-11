#!/bin/sh
set -eu

# A plain interactive restart must restore the latest coder session before
# sending the next user turn.  This is a real process-boundary regression:
# process 1 writes a distinctive turn, exits, process 2 starts with -i, and
# the second provider request must contain process 1's history.

ROOT=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
CODER="$ROOT/foundation_apps/hola-coder/bin/hola-coder"
MOCK="$(dirname "$0")/mock_openai_server.py"

test -x "$CODER"
command -v python3 >/dev/null || { echo "skip: python3 not found"; exit 0; }

tmp=$(mktemp -d "${TMPDIR:-/tmp}/hola-coder-restart.XXXXXX")
trap 'kill $server_pid 2>/dev/null || true; rm -rf "$tmp"' EXIT HUP INT TERM
mkdir "$tmp/home" "$tmp/work"
export HOME="$tmp/home"
export HOLA_PLUGIN_DIR=""
export OPENAI_API_KEY="mock"
export OPENAI_MODEL="mock-model"
export CALL_LOG_FILE="$tmp/calls.log"
export REQUEST_LOG_FILE="$tmp/requests.log"
: > "$CALL_LOG_FILE"
: > "$REQUEST_LOG_FILE"

python3 "$MOCK" 0 > "$tmp/server.port" 2>"$tmp/server.err" &
server_pid=$!
i=0
while [ ! -s "$tmp/server.port" ]; do
    i=$((i + 1))
    if [ "$i" -gt 100 ]; then
        echo "FAIL: mock server never started"
        cat "$tmp/server.err"
        exit 1
    fi
    sleep 0.1
done
port=$(cat "$tmp/server.port")
export OPENAI_BASE_URL="http://127.0.0.1:$port/v1"

# First process creates and persists the session.
(cd "$tmp/work" && printf 'RESTART_SENTINEL_OLDER_TURN\n' | "$CODER" -i >"$tmp/first.out" 2>&1)

# Second process uses ordinary -i, not explicit --continue.  This is the path
# that used to resolve the old session id but forget to load it.
(cd "$tmp/work" && printf 'SECOND_TURN_AFTER_RESTART\n' | "$CODER" -i >"$tmp/second.out" 2>&1)

calls=$(wc -l < "$CALL_LOG_FILE")
if [ "$calls" -lt 2 ]; then
    echo "FAIL: expected two provider calls, got $calls"
    exit 1
fi

# Inspect only the last request. It must contain both the new turn and the
# distinctive message persisted by the first process.
last=$(tail -n 1 "$REQUEST_LOG_FILE")
printf '%s' "$last" | grep -q 'SECOND_TURN_AFTER_RESTART' || {
    echo "FAIL: second turn missing from restarted request"; exit 1;
}
printf '%s' "$last" | grep -q 'RESTART_SENTINEL_OLDER_TURN' || {
    echo "FAIL: restarted -i did not restore prior session history"
    echo "--- second process ---"
    cat "$tmp/second.out"
    exit 1
}

grep -q 'resumed, ' "$tmp/second.out" || {
    echo "FAIL: restart did not report the resumed session"; exit 1;
}

echo "ok: interactive process restart restores the previous session before the next model call"
