#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
CODER="$ROOT/foundation_apps/hola-coder/bin/hola-coder"

test -x "$CODER"

# Record whether the repo-root session DB exists before the run. A concurrent
# hola-coder session may legitimately write to it at any time (WAL checkpoints
# change both mtime and size), so never compare timestamps or sizes across
# the run -- only creation/removal is attributable to this invocation.
if [ -e "$ROOT/.hola/hola-coder.db" ]; then
    root_db_existed=yes
else
    root_db_existed=no
fi

tmp=$(mktemp -d "${TMPDIR:-/tmp}/hola-coder-cwd.XXXXXX")
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
mkdir "$tmp/work"

# --list-sessions needs no provider, but exercises the production DB open path.
# Run against an isolated HOME so the test stays hermetic: no user profiles,
# no user plugins, no MCP servers (a remote MCP endpoint can add seconds of
# network latency -- or hang indefinitely -- and turn this test flaky).
mkdir "$tmp/home"
(cd "$tmp/work" && HOME="$tmp/home" HOLA_PLUGIN_DIR="" "$CODER" --list-sessions >/dev/null)

# The invocation must keep its session DB inside the working directory,
# under .hola/ so the context scanner never indexes it as project source.
test -f "$tmp/work/.hola/hola-coder.db"
test ! -e "$tmp/work/hola-coder.db"
test ! -e "$tmp/hola-coder.db"

# And it must not create or remove the repo-root DB. Creating it here would
# mean the DB path fell back to the project root -- the regression this test
# guards against (and which the tmp/work assertion above already catches
# deterministically, since a fallback would leave tmp/work without a DB).
# Concurrent writes to an existing root DB are not ours to judge and must not
# fail the test. Likewise, a root DB that APPEARS mid-run belongs to a
# concurrent session: our own fallback would have failed the tmp/work check
# above, so treat it as benign rather than flaking.
if [ "$root_db_existed" = yes ]; then
    test -e "$ROOT/.hola/hola-coder.db"
elif [ -e "$ROOT/.hola/hola-coder.db" ]; then
    printf '%s\n' "note: repo-root session DB appeared mid-run (concurrent session); not a failure" >&2
fi

printf '%s\n' "session DB stays inside the invocation directory"
