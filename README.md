# hola-coder

A coding agent for the terminal, written in C. It runs on any OpenAI-compatible,
Responses or Anthropic endpoint, or on a local model, and works through plugins for
files, search, git, skills, MCP servers and delegation to cheaper worker models.

Version 1.37.1-dev.5.g33351edbbd86, built from commit 33351edbbd86.

## Build

Needs a C11 compiler, make, libcurl and sqlite3 (with development headers). cmake, a C++20
compiler and network access are optional: they add the local Laya decision model.

    make
    make install PREFIX=/usr/local

## Use

    hola-coder -i                 interactive session
    hola-coder -i -w              interactive, architect and PM workflow
    hola-coder "task"             one task
    hola-coder -h                 all options

Profiles live in ~/.hola/profiles.json. Workflow roles take their profile from
.hola/acl.json (project) or ~/.hola/acl.json.

## Layout

    hola_core/                    agent loop, tools, providers, sessions, plugin loader
    hola_host/                    CloudGPU workspace host library
    foundation_apps/hola-coder/   the application and its plugins

## License

GPL-3.0. See COPYING. Copyright (C) 2026 Siraj Razick <siraj@cloudgpu.io>.
cJSON (MIT) and tweetnacl (public domain) keep their own terms under the third_party
directories; the Laya model files carry the Apache-2.0 license in laya/.
