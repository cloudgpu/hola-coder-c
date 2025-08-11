hola-coder
==========

A coding agent built on the Hola C core.  It can explore a
codebase, read and edit files, run builds and tests, and handle basic
git operations — all by calling tools in a loop.

The interesting bit is that most of its abilities come from C plugins
(plain .so files).  You can add new tools or even whole new domains
without touching the main binary.

How it works
------------

The core library stays small on purpose.  Everything that feels like
"features" lives in plugins that get loaded at startup.  Right now the
default set gives you file system tools, search/replace editing, a
safe(ish) command runner, git helpers, MCP client hooks, skills, and
local16g (token-capped tools for ~16 GB VRAM local coding agents).

Building
--------

From the top of the hola tree (recommended):

    make

Or inside this directory (once the core library is ready):

    make
    make plugins     # builds the example .so files

The binary ends up in bin/hola-coder.  The plugins land in the
plugins/ subdirectory.

Running
-------

The usual environment variables work:

    # Ollama (no key)
    OLLAMA_BASE_URL=http://localhost:11434/v1 \
    OLLAMA_MODEL=minimax-m3:cloud \
    ./bin/hola-coder "Add a --version flag and update the README"

    # Or the classic OpenAI style
    OPENAI_BASE_URL=... \
    OPENAI_API_KEY=... \
    OPENAI_MODEL=... \
    ./bin/hola-coder "..."

`HOLA_MODEL` also works and overrides any provider-specific model variable.

Plugins are picked up from ./plugins by default, or from whatever
HOLA_PLUGIN_DIR points at.

App Server daemon
-----------------

Run hola-coder as a Codex App Server compatible JSONL daemon:

    ./bin/hola-coder -d

A client owns the foreground process and communicates over stdin/stdout. The
daemon uses the same agent/profile/tools/project configuration as interactive
mode, while threads persist in the existing SQLite session database.

Developer checks:

    make app-server-test
    make app-server-client
    make app-server-smoke

See docs/app-server.md for the protocol mapping and Layer-2 MVC architecture.

Writing your own plugin
-----------------------

See the plugin SDK in hola_core/include/hola/plugin.h.  The interface
is deliberately tiny: one registration function that gets the tool
registry and can add whatever tools it wants.

There are two small examples in the plugins/ directory here.  Start
with one of them, build it as a shared library, drop the .so in the
right place, and the agent will start using the new tools on the next
run.

Safety notes
------------

This thing can read and write files and run arbitrary commands in the
directory you point it at.  Treat it like a very eager junior
developer who has root on the test box.  Review the changes it makes.

Copying
-------

Same license as the rest of the project (GPL-3.0).  See the
LICENSE in hola_core/.

## Building the CLI

```bash
cd hola-coder
make
```

Also builds the core `libhola.{a,so}` if you run `make` from the `hola/` directory first.

## Running (with Ollama)

```bash
cd hola-coder
HOLA_PLUGIN_DIR=./plugins \
OLLAMA_BASE_URL=http://localhost:11434/v1 \
OLLAMA_MODEL=minimax-m3:cloud \
./bin/hola-coder "Implement feature X in the current project. Use search_replace for edits and run tests to verify."
```

The agent has a strong coding persona and will use the tools provided by loaded plugins to explore, edit, build, and iterate.

## Continuing a session

Each run prints a session id on startup:

```
[hola-coder] session: sess-1782028187-1804289383
```

You can continue that conversation later with:

```bash
./bin/hola-coder --continue sess-1782028187-1804289383 "your follow-up task"
```

List recent sessions with:

```bash
./bin/hola-coder --list-sessions
```

## Architecture Notes

- Core (hola/): agent loop, prompt building (with AGENTS.md etc.), providers (Ollama support), tool registry, **plugin loader**.
- Specialization happens in small front-ends (hola-linux-admin, hola-coder) that register or load tools + set a domain-specific system prompt.
- Plugins are the recommended way to add new tools going forward.

See `../hola/include/hola/plugin.h` for the full clean interface.