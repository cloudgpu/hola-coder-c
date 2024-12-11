# Copyright (C) 2026 Siraj Razick <siraj@cloudgpu.io>
# SPDX-License-Identifier: GPL-3.0

HOLA_REPO_ROOT := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
ifndef HOLA_BUILD_ID
HOLA_BUILD_ID := $(shell f="$(HOLA_REPO_ROOT)/.build-id"; [ -s "$$f" ] || printf '%s-%s-%s' "$$(date +%s)" "$$(git rev-parse --short=12 HEAD 2>/dev/null || echo nogit)" "$$PPID" > "$$f"; cat "$$f")
endif
