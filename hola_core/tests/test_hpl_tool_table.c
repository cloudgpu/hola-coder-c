/*
 * Copyright (C) 2026 Siraj Razick <siraj@cloudgpu.io>
 * SPDX-License-Identifier: GPL-3.0
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "hola/hpl_tool_table.h"
#include "hola/tool.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int test_count = 0;
static int fail_count = 0;

#define ASSERT_TRUE(cond) do { \
    test_count++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        fail_count++; \
    } \
} while (0)

#define ASSERT_STR_EQ(a, b) ASSERT_TRUE(strcmp((a), (b)) == 0)

static hola_tool_result_t *stub_handler(const char *name, const cJSON *args,
                                        const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("ok");
}

static void register_tool(hola_tool_registry_t *reg, const char *name,
                          const char *desc, const char *params_json) {
    cJSON *params = params_json ? cJSON_Parse(params_json) : NULL;
    hola_tool_schema_t *schema = hola_tool_schema_new(name, desc, params);
    hola_tool_metadata_t meta = HOLA_TOOL_META(
        HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, true, false, false);
    ASSERT_TRUE(hola_tool_registry_register(reg, name, "test", schema, &meta,
                                            stub_handler, NULL, false, NULL,
                                            0) == 0);
    hola_tool_schema_free(schema);
    if (params) cJSON_Delete(params);
}

static const hpl_tool_row_t *find_row(const hpl_tool_table_t *tbl,
                                       const char *name) {
    for (size_t i = 0; i < tbl->count; i++) {
        if (strcmp(tbl->rows[i].name, name) == 0) return &tbl->rows[i];
    }
    return NULL;
}

static void test_table_init_free(void) {
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    ASSERT_TRUE(tbl.rows == NULL);
    ASSERT_TRUE(tbl.count == 0);
    ASSERT_TRUE(tbl.format_guidance == NULL);
    hpl_tool_table_free(&tbl);
    hpl_tool_table_free(NULL);
}

static void test_table_build_empty_registry(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hola_tool_registry_init(&reg);
    hpl_tool_table_init(&tbl);
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "openai") == 0);
    ASSERT_TRUE(tbl.count == 0);
    ASSERT_TRUE(tbl.format_guidance == NULL);
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_build_basic(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    hola_tool_registry_init(&reg);
    register_tool(&reg, "read_file", "Read file contents.",
                  "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}");
    register_tool(&reg, "list_dir", "List directory.",
                  "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}");
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "openai") == 0);
    ASSERT_TRUE(tbl.count == 2);
    {
        const hpl_tool_row_t *rf = find_row(&tbl, "read_file");
        const hpl_tool_row_t *ld = find_row(&tbl, "list_dir");
        ASSERT_TRUE(rf != NULL);
        ASSERT_TRUE(ld != NULL);
        if (rf) ASSERT_STR_EQ(rf->description, "Read file contents.");
        if (ld) ASSERT_STR_EQ(ld->description, "List directory.");
    }
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_build_params_required(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    hola_tool_registry_init(&reg);
    register_tool(&reg, "read_file", "Read.",
                  "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}");
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "openai") == 0);
    ASSERT_STR_EQ(tbl.rows[0].params, "path*s");
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_build_params_optional(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    hola_tool_registry_init(&reg);
    register_tool(&reg, "git_log", "Log.",
                  "{\"type\":\"object\",\"properties\":{\"limit\":{\"type\":\"integer\"}}}");
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "openai") == 0);
    ASSERT_STR_EQ(tbl.rows[0].params, "limit?i");
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_build_params_mixed(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    hola_tool_registry_init(&reg);
    register_tool(&reg, "search_code", "Search.",
                  "{\"type\":\"object\",\"properties\":{\"pattern\":{\"type\":\"string\"},\"path\":{\"type\":\"string\"}},\"required\":[\"pattern\"]}");
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "openai") == 0);
    ASSERT_STR_EQ(tbl.rows[0].params, "pattern*s path?s");
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_build_no_params(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    hola_tool_registry_init(&reg);
    register_tool(&reg, "git_status", "Status.", NULL);
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "openai") == 0);
    ASSERT_STR_EQ(tbl.rows[0].params, "");
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_emit_format(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    char *s;
    hola_tool_registry_init(&reg);
    register_tool(&reg, "read_file", "Read file contents.",
                  "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}");
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "openai") == 0);
    s = hpl_tool_table_emit(&tbl);
    ASSERT_TRUE(s != NULL);
    ASSERT_TRUE(strstr(s, "read_file | RF | Read file contents. | path*s") != NULL);
    free(s);
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_emit_has_section_header(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    char *s;
    hola_tool_registry_init(&reg);
    register_tool(&reg, "read_file", "Read.", NULL);
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "openai") == 0);
    s = hpl_tool_table_emit(&tbl);
    ASSERT_TRUE(s != NULL);
    ASSERT_TRUE(strncmp(s, "\xC2\xA7tools: count=1\n", strlen("\xC2\xA7tools: count=1\n")) == 0);
    free(s);
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_emit_format_guidance_xml(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    char *s;
    hola_tool_registry_init(&reg);
    register_tool(&reg, "read_file", "Read.", NULL);
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "xml") == 0);
    ASSERT_TRUE(tbl.format_guidance != NULL);
    ASSERT_TRUE(strstr(tbl.format_guidance, "XML block") != NULL);
    s = hpl_tool_table_emit(&tbl);
    ASSERT_TRUE(s != NULL);
    ASSERT_TRUE(strstr(s, "XML block") != NULL);
    free(s);
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_emit_format_guidance_openai(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    hola_tool_registry_init(&reg);
    register_tool(&reg, "read_file", "Read.", NULL);
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "openai") == 0);
    ASSERT_TRUE(tbl.format_guidance == NULL);
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_emit_format_guidance_hermes(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    char *s;
    hola_tool_registry_init(&reg);
    register_tool(&reg, "read_file", "Read.", NULL);
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "hermes") == 0);
    ASSERT_TRUE(tbl.format_guidance != NULL);
    s = hpl_tool_table_emit(&tbl);
    ASSERT_TRUE(s != NULL);
    ASSERT_TRUE(strstr(s, "XML block") != NULL);
    free(s);
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_emit_format_guidance_qwen(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    char *s;
    hola_tool_registry_init(&reg);
    register_tool(&reg, "read_file", "Read.", NULL);
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "qwen") == 0);
    ASSERT_TRUE(tbl.format_guidance != NULL);
    s = hpl_tool_table_emit(&tbl);
    ASSERT_TRUE(s != NULL);
    ASSERT_TRUE(strstr(s, "<function=") != NULL);
    free(s);
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_abbrev_unique(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    hola_tool_registry_init(&reg);
    register_tool(&reg, "git_status", "S.", NULL);
    register_tool(&reg, "git_diff", "D.", NULL);
    register_tool(&reg, "git_log", "L.", NULL);
    register_tool(&reg, "git_show", "Sh.", NULL);
    register_tool(&reg, "git_branch", "B.", NULL);
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "openai") == 0);
    ASSERT_TRUE(tbl.count == 5);
    for (size_t i = 0; i < tbl.count; i++) {
        for (size_t j = i + 1; j < tbl.count; j++) {
            ASSERT_TRUE(strcmp(tbl.rows[i].abbrev, tbl.rows[j].abbrev) != 0);
        }
    }
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_estimate_tokens(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    size_t tok;
    hola_tool_registry_init(&reg);
    register_tool(&reg, "read_file", "Read file contents.",
                  "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}");
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_OPENAI, "openai") == 0);
    tok = hpl_tool_table_estimate_tokens(&tbl);
    ASSERT_TRUE(tok > 0);
    ASSERT_TRUE(tok < 1000);
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_build_from_real_registry(void) {
    hola_tool_registry_t reg;
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    hola_tool_registry_init(&reg);
    register_tool(&reg, "search_code", "Search codebase for pattern.",
                  "{\"type\":\"object\",\"properties\":{\"pattern\":{\"type\":\"string\"},\"path\":{\"type\":\"string\"}},\"required\":[\"pattern\"]}");
    register_tool(&reg, "run_command", "Execute shell command.",
                  "{\"type\":\"object\",\"properties\":{\"command\":{\"type\":\"string\"},\"timeout_sec\":{\"type\":\"integer\"}},\"required\":[\"command\"]}");
    ASSERT_TRUE(hpl_tool_table_build(&tbl, &reg, HPL_PROVIDER_VLLM, "openai") == 0);
    ASSERT_TRUE(tbl.count == 2);
    {
        const hpl_tool_row_t *sc = find_row(&tbl, "search_code");
        const hpl_tool_row_t *rc = find_row(&tbl, "run_command");
        ASSERT_TRUE(sc != NULL);
        ASSERT_TRUE(rc != NULL);
        if (sc) {
            ASSERT_STR_EQ(sc->params, "pattern*s path?s");
            ASSERT_TRUE(strlen(sc->abbrev) >= 2);
        }
        if (rc) {
            ASSERT_STR_EQ(rc->params, "command*s timeout_sec?i");
            ASSERT_TRUE(strlen(rc->abbrev) >= 2);
        }
    }
    hpl_tool_table_free(&tbl);
    hola_tool_registry_destroy(&reg);
}

static void test_table_null_safety(void) {
    hpl_tool_table_t tbl;
    hpl_tool_table_init(&tbl);
    ASSERT_TRUE(hpl_tool_table_build(NULL, NULL, HPL_PROVIDER_OPENAI, NULL) == -1);
    ASSERT_TRUE(hpl_tool_table_build(&tbl, NULL, HPL_PROVIDER_OPENAI, NULL) == 0);
    ASSERT_TRUE(tbl.count == 0);
    ASSERT_TRUE(hpl_tool_table_emit(NULL) == NULL);
    ASSERT_TRUE(hpl_tool_table_estimate_tokens(NULL) == 0);
    hpl_tool_table_free(&tbl);
}

int main(void) {
    test_table_init_free();
    test_table_build_empty_registry();
    test_table_build_basic();
    test_table_build_params_required();
    test_table_build_params_optional();
    test_table_build_params_mixed();
    test_table_build_no_params();
    test_table_emit_format();
    test_table_emit_has_section_header();
    test_table_emit_format_guidance_xml();
    test_table_emit_format_guidance_openai();
    test_table_emit_format_guidance_hermes();
    test_table_emit_format_guidance_qwen();
    test_table_abbrev_unique();
    test_table_estimate_tokens();
    test_table_build_from_real_registry();
    test_table_null_safety();
    printf("test_hpl_tool_table: %d checks, %d failures\n", test_count, fail_count);
    return fail_count ? 1 : 0;
}
