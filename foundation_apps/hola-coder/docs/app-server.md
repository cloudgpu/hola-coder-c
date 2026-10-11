hola-coder App Server
=====================

`hola-coder -d` runs the normal hola-coder agent as a foreground JSONL app-server on stdin/stdout.
The wire contract follows the Codex App Server v2 method/event vocabulary closely enough for
Codex-oriented UIs such as Paseo to use Hola without terminal scraping.

Architecture
------------

This is a Layer-2 adapter. No app-server or JSON-RPC concern is implemented in `hola_core`.

    client / IDE / Paseo
            |
            | JSONL stdin/stdout
            v
    app_server_protocol.c     view/wire parsing + envelopes
            |
            v
    app_server.c              controller, dispatch, workers, approvals
            |
            v
    app_server_model.c        thread <-> Hola session mapping
            |
            v
    public hola_core APIs     agent, callbacks, session DB, tools

The mapping is direct:

- App Server `threadId` == Hola SQLite `session_id`.
- `turn/start` == one `hola_agent_run()`.
- `turn/interrupt` == `hola_agent_interrupt()`.
- assistant/reasoning/tool streaming comes from `hola_agent_callbacks_t`.
- command approval is the bidirectional server request `item/commandExecution/requestApproval`.
- persisted thread history is reconstructed from the existing session DB.

Questions to the user (`item/tool/requestUserInput`)
----------------------------------------------------

The server request carries `params.threadId`, `turnId`, `itemId` and `questions`, a list of
`{id, header, question, options:[{label, description?}], multiSelect, isOther, isSecret}`. The
client answers with the same request id and `{"answers":{"<question id>":{"answers":["..."]}}}`.
Plain `ask_user` questions use only those fields.

An MCP studio tool that needs approval (`needs_approval` in its result) adds two extension fields
for a structured approval card. Clients that ignore them still get the plain question.

- `questions[0].plan` (optional object): the studio plan in camelCase: `kind`, `mode`, `prompt`,
  `modelId`, `modelName`, `credits`, `size`, `references`, `duration`, `slotLabel`, and
  `alternatives:[{modelId, modelName, credits}]`. Missing fields are left out.
- `questions[1]`: an editable prompt, `{id:"q2", header:"Prompt", question:"Prompt", options:[],
  multiSelect:false, isOther:true, isSecret:false, default:"<plan.prompt>"}`. Its `default` string
  (optional on any question) is the text the client pre-fills.

Question `q1` answers as before (Generate, an alternative, or Cancel). A non-empty `q2` answer that
differs from `plan.prompt` (after trimming) becomes the prompt of the approved call. A Cancel ignores
`q2`. A client that answers only `q1` gets the original prompt.

Transport and lifecycle
-----------------------

The daemon stays in the foreground. A client owns the process, writes one JSON object per line
to stdin, and reads one JSON object per line from stdout. Human diagnostics remain on stderr.
On stdin EOF the daemon interrupts active turns, denies outstanding approval waits, waits for
turn workers to finish, and exits cleanly.

Working directory
-----------------

`thread/start` and `thread/resume` accept an optional `cwd`. The server binds **one** project
root per process, from the first `cwd` it receives: it `chdir`s there and uses it for tools, path
confinement and `.hola/` project state. A later `cwd` that resolves to a different directory is
refused with invalid-params, and so is a `cwd` that does not exist. Without a `cwd` the launch
directory is used, as before.

This is per process rather than per thread because tools find the root through process globals
(`getcwd`, `HOLA_PROJECT_ROOT`) and turns run concurrently. Paseo starts one app-server per agent
session, so the binding matches how it is used. The session database is opened at startup, before
any `cwd` is known, so it stays in the launch directory.

Models
------

`model/list` returns one entry per profile in `profiles.json` (project file first, then
`~/.hola`). The model id is the **profile name**, not the underlying model string, because
profile names are unique and carry the endpoint and key. The profile the server launched with
is marked `isDefault`. Without a profiles file it falls back to the single configured model.

`thread/start`, `thread/resume` and `turn/start` accept an optional `model` naming a profile.
The thread then gets its own config and provider, and its agent is rebuilt on the same session,
so the conversation carries over. The shared provider and process environment are never
modified, so other threads keep their model. An unknown name is refused with invalid-params,
as is a switch while a turn is running. A thread reports its profile name as its `model`.

Supported v2 client methods
---------------------------

`initialize`, `initialized`, `model/list`, `skills/list`, `collaborationMode/list`,
`config/read`, `getUserSavedConfig`, `thread/start`, `thread/resume`, `thread/read`,
`thread/list`, `thread/loaded/list`, `thread/name/set`, `thread/fork`, `thread/archive`,
`thread/unarchive`, `thread/delete`, `turn/start`, and `turn/interrupt`.

Codex-account/cloud-specific methods are intentionally not emulated. Unknown methods return
JSON-RPC `-32601` rather than silently succeeding.

Turn notifications include `thread/started`, `turn/started`, `item/started`, `item/completed`,
`item/agentMessage/delta`, `item/reasoning/summaryTextDelta`, `thread/tokenUsage/updated`,
and `turn/completed`.

Authentication
--------------

Like Codex App Server local stdio mode, this layer does not add client authentication. The
process boundary is the trust boundary. Any future socket/network transport must add
authentication outside this wire adapter before exposing it remotely.

Testing
-------

    make app-server-test
    make app-server-client
    make app-server-smoke

The smoke path performs `initialize`, `model/list`, `thread/start`, and `thread/read` without
making an LLM call. `tools/hola_app_server_client.c` is a small reference C integration client.

Design constraints
------------------

- Keep `hola_core` protocol-neutral.
- Keep stdout strictly machine-readable in daemon mode.
- Reuse the existing session store instead of adding a second persistence system.
- Do not fake unsupported Codex cloud/account capabilities.
- Prefer small compatibility adapters over changes to the agent loop.

Items and usage reported to clients
-----------------------------------

- File edits made by `write_file`, `edit_file`, `search_replace` and `apply_patch` are emitted as `fileChange` items
  (`changes: [{path, kind: "add"|"modify", diff}]`, status `inProgress` then `completed`/`failed`) instead of `mcpToolCall`.
- `item/completed` for an `agentMessage` carries exactly the text that was streamed as deltas.
- `thread/tokenUsage/updated` carries `tokenUsage.total` (summed over the run), `tokenUsage.last` (the most recent provider
  call: `inputTokens` is the live context size, `cachedInputTokens` its cached part), `modelContextWindow` (profile
  `context_length`, 0 when unknown) and `providerCalls`. It is sent after every tool call and when the turn ends.
- `HOLA_SYSTEM_PROMPT`, or `hola-coder --system-prompt <file>` (which wins over it), replaces the default coder persona for the app server. `HOLA_SYSTEM_PROMPT_APPEND`, or `hola-coder --append-system-prompt <file>` (which wins over it), appends text to the end of the persona instead of replacing it.
