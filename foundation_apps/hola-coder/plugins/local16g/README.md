# local16g — Hola plugin for 16 GB VRAM frontier coding

Optimizes **local** coding-agent loops (Qwen3-Coder MoE + llama.cpp on ~16 GB VRAM) **without changing Hola core**.

It only registers extra tools. Default Hola tools and behavior stay intact.

## Why

Frontier-style agent tasks (multi-bug fixes, refactors, mini systems) blow up context when tools return unbounded dumps. On 16 GB:

- Context is scarcer than weights (hybrid offload already helps compute).
- Tool *result size* and *scout strategy* dominate success more than raw TPU.

This plugin adds **short-schema, hard-capped** tools plus a playbook.

## Tools

| Tool | Purpose |
|------|---------|
| `l16_playbook` | Operating manual for 16 GB local coding (call once at start) |
| `l16_status` | GPU VRAM + local server health |
| `l16_outline` | File structure (defs/classes) with line numbers |
| `l16_read` | Line-range read with char cap |
| `l16_rg` | Search with max matches (default 20) |
| `l16_run` | Shell with timeout + output cap |
| `l16_verify` | PASS/FAIL + short tail (tests) |
| `l16_checkpoint` | Durable progress in `.hola/l16_checkpoint.md` |

## Install

```bash
cd plugins/local16g
make install
```

Loads automatically from `~/.hola/plugins` on next `hola-coder` start.

## Use with super-local

```bash
hola-coder -p super-local "..."
```

Recommended first tool call (or rely on the skill):

```text
l16_playbook
```

## Skill

`~/.hola/skills/local16g-frontier` — activate with `skill_view(name='local16g-frontier')` when doing hard local coding.

## Non-goals

- Does not patch Hola convergence / tool-filter bugs.
- Does not replace `coder_tools`; it complements them.
- Does not manage Docker/llama.cpp (see repo `docker-compose.yml`).
