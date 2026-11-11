# Copyright (C) 2026 Siraj Razick <siraj@cloudgpu.io>
# SPDX-License-Identifier: GPL-3.0

VERSION  ?= $(shell bash ../../scripts/version.sh current 2>/dev/null || printf '0.0.0-dev')
CC       ?= gcc
CFLAGS   ?= -O2 -Wall -Wextra -Werror -std=c11 -D_GNU_SOURCE
CFLAGS   += -Iinclude -I../../hola_core/include -I../../hola_core/third_party
CFLAGS   += -DHOLA_CODER_VERSION='"$(VERSION)"'
HOLA_CORE_ABI_VERSION ?= 1
-include $(dir $(lastword $(MAKEFILE_LIST)))../../build-id.mk
ifndef HOLA_BUILD_ID
HOLA_BUILD_ID := $(shell printf '%s-%s-%s' "$$(date +%s)" "$$(git rev-parse --short=12 HEAD 2>/dev/null || echo nogit)" "$$PPID")
endif
export HOLA_CORE_ABI_VERSION HOLA_BUILD_ID
override CFLAGS += -DHOLA_BUILD_ID=\"$(HOLA_BUILD_ID)\" -DHOLA_CORE_ABI_VERSION=$(HOLA_CORE_ABI_VERSION)
LDFLAGS  ?= -lcurl -lsqlite3 -lpthread -lm

UNAME_S := $(shell uname -s)
DLOPEN_LIB :=
ifeq ($(UNAME_S),Darwin)
  EXPORT_DYNAMIC := -Wl,-export_dynamic
  PLUGIN_FLAGS := -dynamiclib -Wl,-undefined,dynamic_lookup
  PLUGIN_LDFLAGS :=
  WHOLE_ARCHIVE := -Xlinker -force_load -Xlinker
  NO_WHOLE_ARCHIVE :=
  LDFLAGS += -Wl,-headerpad_max_install_names
else ifeq ($(findstring MSYS,$(UNAME_S)),MSYS)
  EXPORT_DYNAMIC := -rdynamic
  PLUGIN_FLAGS := -shared
  PLUGIN_LDFLAGS := ../../hola_core/bin/libhola.so
  WHOLE_ARCHIVE := -Wl,--whole-archive
  NO_WHOLE_ARCHIVE := -Wl,--no-whole-archive
  override LDFLAGS := $(filter-out -lcurl,$(LDFLAGS)) -lwinhttp
else ifeq ($(findstring CYGWIN,$(UNAME_S)),CYGWIN)
  EXPORT_DYNAMIC := -rdynamic
  PLUGIN_FLAGS := -shared
  PLUGIN_LDFLAGS := ../../hola_core/bin/libhola.so
  WHOLE_ARCHIVE := -Wl,--whole-archive
  NO_WHOLE_ARCHIVE := -Wl,--no-whole-archive
  override LDFLAGS := $(filter-out -lcurl,$(LDFLAGS)) -lwinhttp
else ifeq ($(UNAME_S),FreeBSD)
  EXPORT_DYNAMIC := -rdynamic
  PLUGIN_FLAGS := -shared
  PLUGIN_LDFLAGS :=
  WHOLE_ARCHIVE := -Wl,--whole-archive
  NO_WHOLE_ARCHIVE := -Wl,--no-whole-archive
  override CFLAGS += -I/usr/local/include
  LDFLAGS += -L/usr/local/lib
  DLOPEN_LIB := -ldl
else
  EXPORT_DYNAMIC := -rdynamic
  PLUGIN_FLAGS := -shared
  PLUGIN_LDFLAGS :=
  WHOLE_ARCHIVE := -Wl,--whole-archive
  NO_WHOLE_ARCHIVE := -Wl,--no-whole-archive
  LDFLAGS += -ldl
  DLOPEN_LIB := -ldl
endif

HOLA_CORE_DIR ?= ../../hola_core
HOLA_LIB      ?= $(HOLA_CORE_DIR)/bin/libhola.a

SRCS := src/main.c src/tool_router.c src/prompt_theme.c src/markdown_render.c src/tool_card.c src/knowledge_hint.c src/app_server.c src/app_server_model.c src/app_server_protocol.c src/workflow.c

HOLA_HOST_DIR ?= ../../hola_host
HOLA_HOST_LIB := $(HOLA_HOST_DIR)/bin/libhola_host.a
HOLA_WITH_HOST ?= $(if $(filter MSYS% CYGWIN%,$(UNAME_S)),0,1)
ifeq ($(HOLA_WITH_HOST),1)
  SRCS += src/cloud_cli.c src/host_service.c
  override CFLAGS += -DHOLA_WITH_HOST=1 -I$(HOLA_HOST_DIR)/include
  HOST_LINK := $(HOLA_HOST_LIB)
endif
OBJS := $(SRCS:.c=.o)
DEPS := $(OBJS:.o=.d)

TARGET := bin/hola-coder
PLUGIN_META := ../../hola_core/plugin_build_meta.c

LAYA_BUILD_DIR := build-laya
HOLA_LAYA ?= 1
HOLA_LAYA_PLUGIN ?= 0
LAYA_AUTO_TARGET :=
ifeq ($(HOLA_LAYA_PLUGIN),1)
  LAYA_AUTO_TARGET := laya-plugin
else ifeq ($(HOLA_LAYA),1)
  LAYA_AUTO_TARGET := laya-auto
endif

LAYA_STALE_TARGET :=
ifeq ($(LAYA_AUTO_TARGET),)
  LAYA_STALE_TARGET := laya-drop-stale
endif

.PHONY: all clean dirs plugins prompt-theme-test markdown-test tool-card-test tool-router-test remote-decider-test knowledge-hint-test laya laya-auto laya-bridge laya-plugin laya-setup-tool laya-drop-stale app-server-test app-server-client app-server-smoke app-server-images cloudgpu-refs-test

all: dirs $(TARGET) plugins $(LAYA_AUTO_TARGET) $(LAYA_STALE_TARGET)

laya-drop-stale:
	@rm -f plugins/laya.so bin/hola-laya-setup

laya-auto:
	@$(MAKE) laya || { echo "WARNING: Laya build failed (needs cmake, a C++20 compiler and network for ggml); continuing without it" >&2; rm -f plugins/laya.so; }

dirs:
	@mkdir -p bin plugins

$(TARGET): $(OBJS) $(HOLA_LIB) $(HOST_LINK)
	$(CC) $(CFLAGS) $(OBJS) $(WHOLE_ARCHIVE) $(HOLA_LIB) $(NO_WHOLE_ARCHIVE) $(HOST_LINK) -o $@ $(LDFLAGS) $(EXPORT_DYNAMIC)

$(HOLA_HOST_LIB):
	$(MAKE) -C $(HOLA_HOST_DIR) bin/libhola_host.a

src/%.o: src/%.c Makefile
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

FORCE:
bin/.hola-coder-version: FORCE | dirs
	@printf '%s\n' '$(VERSION)' | cmp -s - $@ || printf '%s\n' '$(VERSION)' > $@
src/main.o src/app_server.o src/cloud_cli.o: bin/.hola-coder-version

PROMPT_THEME_TEST := bin/test-prompt-theme

$(PROMPT_THEME_TEST): tests/test_prompt_theme.c src/prompt_theme.c src/prompt_theme.h | dirs
	$(CC) $(CFLAGS) -Isrc tests/test_prompt_theme.c src/prompt_theme.c -o $@

prompt-theme-test: $(PROMPT_THEME_TEST)
	./$(PROMPT_THEME_TEST)

MARKDOWN_TEST := bin/test-markdown-render

$(MARKDOWN_TEST): tests/test_markdown_render.c src/markdown_render.c src/markdown_render.h src/prompt_theme.c src/prompt_theme.h $(HOLA_LIB) | dirs
	$(CC) $(CFLAGS) -Isrc tests/test_markdown_render.c src/markdown_render.c src/prompt_theme.c \
		$(WHOLE_ARCHIVE) $(HOLA_LIB) $(NO_WHOLE_ARCHIVE) -o $@ $(LDFLAGS)

markdown-test: $(MARKDOWN_TEST)
	./$(MARKDOWN_TEST)

TOOL_CARD_TEST := bin/test-tool-card

$(TOOL_CARD_TEST): tests/test_tool_card.c src/tool_card.c src/tool_card.h src/prompt_theme.c src/prompt_theme.h $(HOLA_LIB) | dirs
	$(CC) $(CFLAGS) -Isrc tests/test_tool_card.c src/tool_card.c src/prompt_theme.c \
		$(WHOLE_ARCHIVE) $(HOLA_LIB) $(NO_WHOLE_ARCHIVE) -o $@ $(LDFLAGS)

tool-card-test: $(TOOL_CARD_TEST)
	./$(TOOL_CARD_TEST)

TOOL_ROUTER_TEST := bin/test-tool-router

$(TOOL_ROUTER_TEST): tests/test_tool_router.c src/tool_router.c src/tool_router.h $(HOLA_LIB) | dirs
	$(CC) $(CFLAGS) -Isrc tests/test_tool_router.c src/tool_router.c \
		$(WHOLE_ARCHIVE) $(HOLA_LIB) $(NO_WHOLE_ARCHIVE) -o $@ $(LDFLAGS)

tool-router-test: $(TOOL_ROUTER_TEST)
	./$(TOOL_ROUTER_TEST)

REMOTE_DECIDER_TEST := bin/test-remote-decider

$(REMOTE_DECIDER_TEST): tests/test_remote_decider.c $(HOLA_LIB) | dirs
	$(CC) $(CFLAGS) tests/test_remote_decider.c \
		$(WHOLE_ARCHIVE) $(HOLA_LIB) $(NO_WHOLE_ARCHIVE) -o $@ $(EXPORT_DYNAMIC) $(LDFLAGS) $(DLOPEN_LIB)

remote-decider-test: $(REMOTE_DECIDER_TEST) plugins
	./$(REMOTE_DECIDER_TEST) plugins/remote_decider.so remote
	./$(REMOTE_DECIDER_TEST) plugins/remote_decider.so bykey
	./$(REMOTE_DECIDER_TEST) plugins/remote_decider.so missing
	./$(REMOTE_DECIDER_TEST) plugins/remote_decider.so laya

KNOWLEDGE_HINT_TEST := bin/test-knowledge-hint

$(KNOWLEDGE_HINT_TEST): tests/test_knowledge_hint.c src/knowledge_hint.c src/knowledge_hint.h | dirs
	$(CC) $(CFLAGS) -Isrc tests/test_knowledge_hint.c src/knowledge_hint.c -o $@

knowledge-hint-test: $(KNOWLEDGE_HINT_TEST)
	./$(KNOWLEDGE_HINT_TEST)

CLOUDGPU_REFS_TEST := bin/test-cloudgpu-refs

$(CLOUDGPU_REFS_TEST): tests/test_cloudgpu_refs.c plugins/cloudgpu_refs/plugin.c $(HOLA_LIB) | dirs
	$(CC) $(CFLAGS) -I../../hola_core/tests tests/test_cloudgpu_refs.c plugins/cloudgpu_refs/plugin.c \
		$(WHOLE_ARCHIVE) $(HOLA_LIB) $(NO_WHOLE_ARCHIVE) -o $@ $(LDFLAGS)

cloudgpu-refs-test: $(CLOUDGPU_REFS_TEST)
	./$(CLOUDGPU_REFS_TEST)

APP_SERVER_TEST   := bin/test-app-server-protocol
APP_SERVER_CLIENT := bin/hola-app-client

$(APP_SERVER_TEST): tests/test_app_server_protocol.c src/app_server_protocol.c $(HOLA_LIB) | dirs
	$(CC) $(CFLAGS) -Isrc tests/test_app_server_protocol.c src/app_server_protocol.c \
		$(WHOLE_ARCHIVE) $(HOLA_LIB) $(NO_WHOLE_ARCHIVE) -o $@ $(LDFLAGS)

$(APP_SERVER_CLIENT): tools/hola_app_server_client.c $(HOLA_LIB) | dirs
	$(CC) $(CFLAGS) tools/hola_app_server_client.c \
		$(WHOLE_ARCHIVE) $(HOLA_LIB) $(NO_WHOLE_ARCHIVE) -o $@ $(LDFLAGS)

APP_SERVER_MODEL_TEST := bin/test-app-server-model

$(APP_SERVER_MODEL_TEST): tests/test_app_server_model.c src/app_server_model.c $(HOLA_LIB) | dirs
	$(CC) $(CFLAGS) -Isrc tests/test_app_server_model.c src/app_server_model.c \
		$(WHOLE_ARCHIVE) $(HOLA_LIB) $(NO_WHOLE_ARCHIVE) -o $@ $(LDFLAGS)

app-server-test: $(APP_SERVER_TEST) $(APP_SERVER_MODEL_TEST) $(KNOWLEDGE_HINT_TEST)
	./$(APP_SERVER_TEST)
	./$(APP_SERVER_MODEL_TEST)
	./$(KNOWLEDGE_HINT_TEST)

app-server-client: $(APP_SERVER_CLIENT)

app-server-images: $(TARGET)
	@command -v node >/dev/null 2>&1 || { echo "app-server-images: node not found; skipped"; exit 0; }
	node tests/app_server_images.mjs ./$(TARGET) ../../hola_host/tests/fake_llm.mjs

app-server-smoke: $(TARGET) $(APP_SERVER_CLIENT)
	./$(APP_SERVER_CLIENT) ./$(TARGET)
	@printf '{"servers":{"hw-test":{"command":"/bin/false"}}}' > /tmp/hw-mcp.json
	@HOLA_MCP_CONFIG=/tmp/hw-mcp.json ./$(TARGET) --list-mcp-servers 2>&1 | grep -q hw-test || { echo "HOLA_MCP_CONFIG not merged into --list-mcp-servers" >&2; exit 1; }
	@rm -f /tmp/hw-mcp.json

-include $(DEPS)

laya: laya-bridge laya-plugin laya-setup-tool
	@echo "Laya inference built: bridge in bin/, plugin at plugins/laya.so"

laya-setup-tool: dirs
	@test -f ../../hola_core/bin/libhola.so || { echo "Build hola_core before hola-coder Laya tools" >&2; exit 1; }
	$(CC) $(CFLAGS) -o bin/hola-laya-setup src/laya_setup.c src/laya_model.c src/laya_default_model.c \
		$(WHOLE_ARCHIVE) $(HOLA_LIB) $(NO_WHOLE_ARCHIVE) $(LDFLAGS)

laya-bridge: dirs
	cmake -S laya -B $(LAYA_BUILD_DIR) -DCMAKE_BUILD_TYPE=Release $(LAYA_CMAKE_ARGS)
	cmake --build $(LAYA_BUILD_DIR) --target hola-laya --parallel

LAYA_PLUGIN_EXTRA :=
ifeq ($(shell uname -o 2>/dev/null),Android)
  LAYA_PLUGIN_EXTRA := -lcurl
endif

laya-plugin: dirs
	@test -f ../../hola_core/bin/libhola.so || { echo "Build hola_core before hola-coder Laya plugin" >&2; exit 1; }
	$(CC) -fPIC $(PLUGIN_FLAGS) $(CFLAGS) -o plugins/laya.so \
		plugins/laya/plugin.c src/laya_model.c src/laya_default_model.c \
		$(PLUGIN_META) $(PLUGIN_LDFLAGS) $(DLOPEN_LIB) $(LAYA_PLUGIN_EXTRA)

clean:
	rm -f src/*.o src/*.d $(TARGET) plugins/laya.so plugins/remote_decider.so bin/hola-laya-setup
	rm -rf bin/ $(LAYA_BUILD_DIR)

plugins:
	@mkdir -p plugins
	$(CC) -fPIC $(PLUGIN_FLAGS) $(CFLAGS) -o plugins/coder_tools.so \
		plugins/coder_tools/plugin.c $(PLUGIN_META) $(PLUGIN_LDFLAGS)
	$(CC) -fPIC $(PLUGIN_FLAGS) $(CFLAGS) -o plugins/git.so \
		plugins/git/plugin.c $(PLUGIN_META) $(PLUGIN_LDFLAGS)
	$(CC) -fPIC $(PLUGIN_FLAGS) $(CFLAGS) -o plugins/knowledge.so \
		plugins/knowledge/plugin.c $(PLUGIN_META) $(PLUGIN_LDFLAGS)
	$(CC) -fPIC $(PLUGIN_FLAGS) $(CFLAGS) -o plugins/skills.so \
		plugins/skills/plugin.c $(PLUGIN_META) $(PLUGIN_LDFLAGS)
	$(CC) -fPIC $(PLUGIN_FLAGS) $(CFLAGS) -o plugins/mcp_client.so \
		plugins/mcp_client/plugin.c $(PLUGIN_META) $(PLUGIN_LDFLAGS)
	$(CC) -fPIC $(PLUGIN_FLAGS) $(CFLAGS) -o plugins/local16g.so \
		plugins/local16g/plugin.c $(PLUGIN_META) $(PLUGIN_LDFLAGS)
	$(CC) -fPIC $(PLUGIN_FLAGS) $(CFLAGS) -o plugins/delegate.so \
		plugins/delegate/plugin.c $(PLUGIN_META) $(PLUGIN_LDFLAGS)
	$(CC) -fPIC $(PLUGIN_FLAGS) $(CFLAGS) -o plugins/scheduler.so \
		plugins/scheduler/plugin.c $(PLUGIN_META) $(PLUGIN_LDFLAGS)
	$(CC) -fPIC $(PLUGIN_FLAGS) $(CFLAGS) -o plugins/cloudgpu_refs.so \
		plugins/cloudgpu_refs/plugin.c $(PLUGIN_META) $(PLUGIN_LDFLAGS)
	$(CC) -fPIC $(PLUGIN_FLAGS) $(CFLAGS) -o plugins/remote_decider.so \
		plugins/remote_decider/plugin.c $(PLUGIN_META) $(PLUGIN_LDFLAGS) $(DLOPEN_LIB) $(LAYA_PLUGIN_EXTRA)
	@echo "Plugins built: coder_tools.so git.so knowledge.so skills.so mcp_client.so local16g.so delegate.so scheduler.so cloudgpu_refs.so remote_decider.so"
