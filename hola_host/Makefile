# Copyright (C) 2026 Siraj Razick <siraj@cloudgpu.io>
# SPDX-License-Identifier: GPL-3.0

CC       ?= gcc
CFLAGS   ?= -O2 -Wall -Wextra -Werror -std=c11 -D_GNU_SOURCE -Iinclude -I../hola_core/third_party -fPIC
LDFLAGS  ?= -lcurl -lpthread -lm -lutil

SRCS     := $(wildcard src/*.c)
OBJS     := $(patsubst src/%.c,build/%.o,$(SRCS)) build/tweetnacl.o build/cJSON.o
LIB      := bin/libhola_host.a
DEV      := bin/hola-host-dev
TESTS_ALWAYS := bin/test_crypto bin/test_session bin/test_host bin/test_replay bin/test_backend bin/test_store bin/test_timeline_map bin/test_files bin/test_edit bin/test_terminal bin/test_terminal_proto bin/test_git bin/test_ui bin/test_cron bin/test_schedules bin/test_policy bin/test_home bin/test_policy_proto bin/test_open_project
TESTS_NODE   := bin/test_ws bin/test_relay bin/test_agents bin/test_cloud bin/test_schedule_proto
HAVE_NODE    := $(shell command -v node >/dev/null 2>&1 && echo yes)
TESTS        := $(TESTS_ALWAYS) $(if $(HAVE_NODE),$(TESTS_NODE))

.PHONY: all clean test asan conformance conformance-agents conformance-git conformance-ui conformance-edit conformance-terminal conformance-schedule check e2e-agent
all: $(LIB) $(DEV)

build bin:
	@mkdir -p $@

build/%.o: src/%.c Makefile | build
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

build/tweetnacl.o: third_party/tweetnacl.c | build
	$(CC) -O2 -fPIC -w -c $< -o $@

build/cJSON.o: ../hola_core/third_party/cJSON.c | build
	$(CC) -O2 -fPIC -w -c $< -o $@

$(LIB): $(OBJS) | bin
	ar rcs $@ $(OBJS)

$(DEV): tools/hola_host_dev.c $(LIB) | bin
	$(CC) $(CFLAGS) $< $(LIB) -o $@ $(LDFLAGS)

bin/test_%: tests/test_%.c $(LIB) | bin
	$(CC) $(CFLAGS) -Wno-error=unused-result $< $(LIB) -o $@ $(LDFLAGS)

test: $(TESTS)
	@[ -n "$(HAVE_NODE)" ] || echo "note: node not found; skipped $(TESTS_NODE)"
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done

asan:
	$(MAKE) clean
	$(MAKE) test CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Werror -std=c11 -D_GNU_SOURCE -Iinclude -I../hola_core/third_party -fPIC" LDFLAGS="-lcurl -lpthread -lm -lutil -fsanitize=address,undefined"

FIXTURES := startup_frames ui_open_agent_frames ui_new_chat_frames agent_turn_frames ui_populated_frames agent_events_frames agent_tools_frames
conformance: $(LIB) | bin
	$(CC) $(CFLAGS) tests/dump_session.c $(LIB) -o bin/dump_session $(LDFLAGS)
	@for f in $(FIXTURES); do echo "== $$f"; ./bin/dump_session tests/fixtures/$$f.json > bin/$$f.jsonl && node tests/conformance.mjs bin/$$f.jsonl | tail -n +1 | grep -E "FAIL|valid" ; done

conformance-agents: bin/test_agents
	rm -f bin/agent_frames.jsonl
	HOLA_HOST_DUMP_FRAMES=bin/agent_frames.jsonl ./bin/test_agents > /dev/null 2>&1
	node tests/conformance.mjs bin/agent_frames.jsonl | grep -E "FAIL|valid"

CODER_DIR ?= ../foundation_apps/hola-coder
e2e-agent: bin/test_real_agent
	HOLA_CODER_BIN=$(abspath $(CODER_DIR))/bin/hola-coder HOLA_PLUGIN_DIR=$(abspath $(CODER_DIR))/plugins ./bin/test_real_agent

clean:
	rm -rf build bin

-include $(wildcard build/*.d)

conformance-git: bin/test_git
	@rm -f bin/git_frames.jsonl; HOLA_TEST_DUMP=bin/git_frames.jsonl ./bin/test_git >/dev/null && node tests/conformance.mjs bin/git_frames.jsonl | grep -E "FAIL|valid"

conformance-ui: bin/test_ui
	@rm -f bin/ui_frames.jsonl; HOLA_TEST_DUMP=bin/ui_frames.jsonl ./bin/test_ui >/dev/null && node tests/conformance.mjs bin/ui_frames.jsonl | grep -E "FAIL|valid"

conformance-edit: bin/test_edit
	@rm -f bin/edit_frames.jsonl; HOLA_TEST_DUMP=bin/edit_frames.jsonl ./bin/test_edit >/dev/null && node tests/conformance.mjs bin/edit_frames.jsonl | grep -E "FAIL|valid"

conformance-terminal: bin/test_terminal_proto
	@rm -f bin/terminal_frames.jsonl; HOLA_TEST_DUMP=bin/terminal_frames.jsonl ./bin/test_terminal_proto >/dev/null && node tests/conformance.mjs bin/terminal_frames.jsonl | grep -E "FAIL|valid"

conformance-schedule: bin/test_schedule_proto
	@rm -f bin/schedule_frames.jsonl; HOLA_TEST_DUMP=bin/schedule_frames.jsonl ./bin/test_schedule_proto >/dev/null && node tests/conformance.mjs bin/schedule_frames.jsonl | grep -E "FAIL|valid"

check: test conformance conformance-agents conformance-git conformance-ui conformance-edit conformance-terminal conformance-schedule
