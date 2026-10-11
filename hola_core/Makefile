# Copyright (C) 2026 Siraj Razick <siraj@cloudgpu.io>
# SPDX-License-Identifier: GPL-3.0

CC       ?= gcc
CFLAGS   ?= -O2 -Wall -Wextra -Werror -std=c11 -D_GNU_SOURCE -Iinclude -Ithird_party -fPIC
LDFLAGS  ?= -lcurl -lsqlite3 -lpthread -lm

HOLA_CORE_ABI_VERSION ?= 1
-include $(dir $(lastword $(MAKEFILE_LIST)))../build-id.mk
ifndef HOLA_BUILD_ID
HOLA_BUILD_ID := $(shell printf '%s-%s-%s' "$$(date +%s)" "$$(git rev-parse --short=12 HEAD 2>/dev/null || echo nogit)" "$$PPID")
endif
export HOLA_CORE_ABI_VERSION HOLA_BUILD_ID
override CFLAGS += -DHOLA_BUILD_ID=\"$(HOLA_BUILD_ID)\" -DHOLA_CORE_ABI_VERSION=$(HOLA_CORE_ABI_VERSION)

UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
  SHLIB_FLAGS := -dynamiclib -Wl,-install_name,@rpath/libhola.dylib
  PLUGIN_FLAGS := -dynamiclib -Wl,-undefined,dynamic_lookup
  EXPORT_DYNAMIC := -Wl,-export_dynamic
  WHOLE_ARCHIVE := -Wl,-all_load
  NO_WHOLE_ARCHIVE :=
else ifneq ($(filter MSYS% MINGW% CYGWIN%,$(UNAME_S)),)
  SHLIB_FLAGS := -shared -Wl,-soname,libhola.so
  PLUGIN_FLAGS := -shared
  EXPORT_DYNAMIC := -Wl,--export-dynamic
  WHOLE_ARCHIVE := -Wl,--whole-archive
  NO_WHOLE_ARCHIVE := -Wl,--no-whole-archive
  override LDFLAGS := $(filter-out -lcurl,$(LDFLAGS)) -lwinhttp -ldl
else ifeq ($(UNAME_S),FreeBSD)
  SHLIB_FLAGS := -shared -Wl,-soname,libhola.so
  PLUGIN_FLAGS := -shared
  EXPORT_DYNAMIC := -Wl,--export-dynamic
  WHOLE_ARCHIVE := -Wl,--whole-archive
  NO_WHOLE_ARCHIVE := -Wl,--no-whole-archive
  override CFLAGS += -I/usr/local/include
  LDFLAGS += -L/usr/local/lib
else
  SHLIB_FLAGS := -shared -Wl,-soname,libhola.so
  PLUGIN_FLAGS := -shared
  EXPORT_DYNAMIC := -Wl,--export-dynamic
  WHOLE_ARCHIVE := -Wl,--whole-archive
  NO_WHOLE_ARCHIVE := -Wl,--no-whole-archive
  LDFLAGS += -ldl
endif

SRCDIR   := src
OBJDIR   := build
BINDIR   := bin

SRCS := $(wildcard $(SRCDIR)/*.c) third_party/cJSON.c
OBJS := $(patsubst %.c,$(OBJDIR)/%.o,$(notdir $(SRCS)))
DEPS := $(OBJS:.o=.d)

LIB      := $(BINDIR)/libhola.a
SHLIB    := $(BINDIR)/libhola.so
TARGET   := $(BINDIR)/hola-agent

.PHONY: all clean test run-tests dirs lib test-plugin-so asan asan-build FORCE

all: dirs lib $(TARGET)

dirs:
	@mkdir -p $(OBJDIR) $(BINDIR)

FORCE:

$(OBJDIR)/build_info.o: FORCE

lib: dirs $(LIB) $(SHLIB)

$(LIB): $(OBJS)
	ar rcs $@ $(OBJS)

$(SHLIB): $(OBJS)
	$(CC) $(SHLIB_FLAGS) -o $@ $(OBJS) $(LDFLAGS)

$(TARGET): $(LIB) examples/main.c
	$(CC) $(CFLAGS) examples/main.c $(LIB) -o $@ $(LDFLAGS)

$(OBJDIR)/%.o: $(SRCDIR)/%.c Makefile | dirs
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(OBJDIR)/%.o: third_party/%.c Makefile | dirs
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(DEPS)

clean:
	rm -rf $(OBJDIR) $(BINDIR)

TESTDIR := tests
TEST_CFLAGS := $(CFLAGS) -Wno-error=unused-result
TEST_BINS := $(BINDIR)/test_message \
             $(BINDIR)/test_tool_registry \
             $(BINDIR)/test_tool_name_canonicalization \
             $(BINDIR)/test_error_classifier \
             $(BINDIR)/test_token_estimator \
             $(BINDIR)/test_context_store \
             $(BINDIR)/test_prompt_builder \
             $(BINDIR)/test_plugin \
             $(BINDIR)/test_agent \
             $(BINDIR)/test_command_safety \
             $(BINDIR)/test_command_runner \
             $(BINDIR)/test_approval_callbacks \
             $(BINDIR)/test_path_safety \
             $(BINDIR)/test_toolset_filter \
             $(BINDIR)/test_snapshot \
             $(BINDIR)/test_file_editor \
             $(BINDIR)/test_hola_dir \
             $(BINDIR)/test_decision \
             $(BINDIR)/test_task_planner \
             $(BINDIR)/test_project_memory \
             $(BINDIR)/test_provider_capabilities \
             $(BINDIR)/test_skills \
             $(BINDIR)/test_skills_plugin \
             $(BINDIR)/test_laya_reasoning \
             $(BINDIR)/test_mcp_client \
             $(BINDIR)/test_mcp_client_plugin \
             $(BINDIR)/test_coder_plugins \
             $(BINDIR)/test_convergence \
             $(BINDIR)/test_profile \
             $(BINDIR)/test_prompt_engine \
             $(BINDIR)/test_cli_helpers \
             $(BINDIR)/test_vtterm \
             $(BINDIR)/test_provider_responses \
             $(BINDIR)/test_provider_streaming \
             $(BINDIR)/test_knowledge_graph \
             $(BINDIR)/test_hpl_types \
             $(BINDIR)/test_hpl_scanner \
             $(BINDIR)/test_hpl_dict \
             $(BINDIR)/test_hpl_tool_table \
             $(BINDIR)/test_hpl_graph \
             $(BINDIR)/test_hpl_compress \
             $(BINDIR)/test_hpl_budget \
             $(BINDIR)/test_hpl_frame \
             $(BINDIR)/test_hpl_compiler \
             $(BINDIR)/test_hpl_provider_adapter \
             $(BINDIR)/test_hpl_integration \
             $(BINDIR)/test_rag \
             $(BINDIR)/test_rag_optimizer \
             $(BINDIR)/test_local16g_plugin \
             $(BINDIR)/test_knowledge_plugin \
             $(BINDIR)/test_session_db_faults \
             $(BINDIR)/test_retry_engine_faults \
             $(BINDIR)/test_agent_loop_faults \
             $(BINDIR)/test_prompt_faults \
             $(BINDIR)/test_session_isolation \
             $(BINDIR)/test_agent_lifecycle \
             $(BINDIR)/test_message_images \
             $(BINDIR)/test_subagent \
             $(BINDIR)/test_user_input

PLUGIN_META_SRC := plugin_build_meta.c
TEST_PLUGIN_SO := $(BINDIR)/test_minimal_plugin.so
TEST_V1_PLUGIN_SO := $(BINDIR)/test_v1_plugin.so
TEST_STALE_PLUGIN_SO := $(BINDIR)/test_stale_build_plugin.so

$(TEST_PLUGIN_SO): $(TESTDIR)/test_minimal_plugin.c $(PLUGIN_META_SRC) | dirs
	$(CC) -fPIC $(PLUGIN_FLAGS) -o $@ $^ $(TEST_CFLAGS) -Iinclude -Ithird_party

$(TEST_V1_PLUGIN_SO): $(TESTDIR)/test_v1_plugin.c $(PLUGIN_META_SRC) | dirs
	$(CC) -fPIC $(PLUGIN_FLAGS) -o $@ $^ $(TEST_CFLAGS) -Iinclude -Ithird_party

$(TEST_STALE_PLUGIN_SO): $(TESTDIR)/test_minimal_plugin.c $(PLUGIN_META_SRC) | dirs
	$(CC) -fPIC $(PLUGIN_FLAGS) -o $@ $^ $(TEST_CFLAGS) -UHOLA_BUILD_ID -DHOLA_BUILD_ID=\"stale-test-build\" -Iinclude -Ithird_party

$(BINDIR)/test_local16g_plugin: \
    ../foundation_apps/hola-coder/plugins/local16g.so

$(BINDIR)/test_knowledge_plugin: \
    ../foundation_apps/hola-coder/plugins/local16g.so

../foundation_apps/hola-coder/plugins/local16g.so:
	$(MAKE) -C ../foundation_apps/hola-coder plugins \
	    CFLAGS="$(CFLAGS) -Iinclude -I../../hola_core/include -I../../hola_core/third_party"

$(BINDIR)/test_%: $(TESTDIR)/test_%.c $(LIB) | dirs
	$(CC) $(TEST_CFLAGS) -Iinclude -Ithird_party $< $(WHOLE_ARCHIVE) $(LIB) $(NO_WHOLE_ARCHIVE) -o $@ $(LDFLAGS) $(EXPORT_DYNAMIC)

test-plugin-so: $(TEST_PLUGIN_SO) $(TEST_V1_PLUGIN_SO) $(TEST_STALE_PLUGIN_SO)

run-tests: export HOLA_REPEAT_BACKOFF_S = 0
run-tests:
	@echo "==> Running unit tests"
	@set -e; \
	failed=0; \
	for t in $(TEST_BINS); do \
		echo "RUN $$t"; \
		$$t || failed=1; \
	done; \
	if [ $$failed -eq 0 ]; then \
		echo "All tests passed."; \
	else \
		echo "Some tests FAILED."; \
		exit 1; \
	fi

test: all test-plugin-so $(TEST_BINS) $(TEST_PLUGIN_SO) $(TEST_V1_PLUGIN_SO) $(TEST_STALE_PLUGIN_SO) run-tests

ASAN_CFLAGS := -O1 -g -fsanitize=address -fno-omit-frame-pointer

asan-build: all $(TEST_BINS) $(TEST_PLUGIN_SO) $(TEST_V1_PLUGIN_SO) $(TEST_STALE_PLUGIN_SO)

asan:
	$(MAKE) OBJDIR=build-asan BINDIR=bin-asan clean
	$(MAKE) CFLAGS="$(filter-out -DHOLA_BUILD_ID=% -DHOLA_CORE_ABI_VERSION=%,$(CFLAGS)) $(ASAN_CFLAGS)" OBJDIR=build-asan BINDIR=bin-asan asan-build
	@echo "ASan build complete. Run: make OBJDIR=build-asan BINDIR=bin-asan -C hola_core run-tests"
