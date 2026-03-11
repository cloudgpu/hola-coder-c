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

#include "test_framework.h"
#include "hola/agent_config.h"
#include "hola/hola_dir.h"
#include "hola/profile.h"
#include "hola/project_memory.h"
#include "hola/task_planner.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

static char tmpdir[256];
static char orig_cwd[256];

static int setup(void) {
    if (getcwd(orig_cwd, sizeof(orig_cwd)) == NULL) return -1;
    strcpy(tmpdir, "/tmp/hola-test-pmem-XXXXXX");
    if (!mkdtemp(tmpdir)) return -1;
    if (chdir(tmpdir) != 0) return -1;
    mkdir(".git", 0755);
    hola_dir_ensure(tmpdir);
    return 0;
}

static void teardown(void) {
    if (chdir(orig_cwd) != 0)
        fprintf(stderr, "warning: failed to restore cwd during project memory teardown\n");
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmpdir);
    int rc = system(cmd);
    if (rc == -1)
        fprintf(stderr, "warning: failed to remove project memory test directory\n");
}

static void write_file(const char *path, const char *data) {
    FILE *f = fopen(path, "w");
    ASSERT_NOT_NULL(f);
    fputs(data, f);
    fclose(f);
}

TEST(load_config_and_project_md) {
    write_file(".hola/config/agent.json",
               "{\"model\":\"custom-model\",\"temperature\":0.5,\"auto_plan\":true,"
               "\"enabled_toolsets\":[\"edit\",\"exec\"]}");
    write_file(".hola/project.md", "# Notes\nUse tabs.");

    hola_project_memory_t mem;
    ASSERT_EQ(hola_project_memory_load(tmpdir, &mem), 0);
    ASSERT_STREQ(mem.model, "custom-model");
    ASSERT_TRUE(mem.temperature_set);
    ASSERT_EQ((int)(mem.temperature * 10), 5);
    ASSERT_TRUE(mem.auto_plan);
    ASSERT_NOT_NULL(mem.enabled_toolsets);
    ASSERT_STREQ(mem.enabled_toolsets[0], "edit");
    ASSERT_STREQ(mem.project_md, "# Notes\nUse tabs.");
    hola_project_memory_free(&mem);
}

TEST(apply_to_config) {
    write_file(".hola/config/agent.json",
               "{\"model\":\"proj-model\",\"block_dangerous\":false}");

    hola_agent_config_t *cfg = hola_agent_config_default();
    free(cfg->model);
    cfg->model = NULL;

    hola_project_memory_t mem;
    hola_project_memory_load(tmpdir, &mem);
    hola_project_memory_apply_to_config(&mem, cfg);
    ASSERT_STREQ(cfg->model, "proj-model");
    ASSERT_FALSE(cfg->block_dangerous);
    hola_project_memory_free(&mem);
    hola_agent_config_free(cfg);
}

TEST(profile_applies_toolsets_and_dup_preserves_them) {
    write_file(".hola/profiles.json",
               "{\"profiles\":{\"lag-mini\":{\"model\":\"laguna-xs-2.1:latest\","
               "\"enabled_toolsets\":[\"fs\",\"edit\",\"exec\"],"
               "\"disabled_toolsets\":[\"skills\"],"
               "\"skip_context_files\":true}}}");

    hola_profile_t profile = {0};
    ASSERT_EQ(hola_profile_load("lag-mini", tmpdir, &profile), 0);
    ASSERT_NOT_NULL(profile.enabled_toolsets);
    ASSERT_STREQ(profile.enabled_toolsets[0], "fs");
    ASSERT_STREQ(profile.enabled_toolsets[1], "edit");
    ASSERT_STREQ(profile.enabled_toolsets[2], "exec");
    ASSERT_NOT_NULL(profile.disabled_toolsets);
    ASSERT_STREQ(profile.disabled_toolsets[0], "skills");
    ASSERT_TRUE(profile.has_skip_context_files);
    ASSERT_TRUE(profile.skip_context_files);

    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_profile_apply_to_config(&profile, cfg);
    ASSERT_NOT_NULL(cfg->enabled_toolsets);
    ASSERT_STREQ(cfg->enabled_toolsets[0], "fs");
    ASSERT_TRUE(cfg->skip_context_files);

    hola_agent_config_t *dup = hola_agent_config_dup(cfg);
    ASSERT_NOT_NULL(dup);
    ASSERT_NOT_NULL(dup->enabled_toolsets);
    ASSERT_STREQ(dup->enabled_toolsets[0], "fs");
    ASSERT_STREQ(dup->enabled_toolsets[1], "edit");
    ASSERT_NOT_NULL(dup->disabled_toolsets);
    ASSERT_STREQ(dup->disabled_toolsets[0], "skills");
    ASSERT_TRUE(dup->skip_context_files);

    hola_agent_config_free(dup);
    hola_agent_config_free(cfg);
    hola_profile_free(&profile);
}

TEST(active_plan_text) {
    hola_task_plan_t *plan = hola_task_plan_create("memory integration");
    hola_task_plan_add_task(plan, "Step 1", "do step 1", 0, NULL);
    hola_task_plan_save(tmpdir, plan);
    hola_task_plan_free(plan);

    char *text = hola_project_memory_active_plan_text(tmpdir, NULL);
    ASSERT_NOT_NULL(text);
    ASSERT_TRUE(strstr(text, "memory integration") != NULL);
    ASSERT_TRUE(strstr(text, "Step 1") != NULL);
    free(text);
}

int main(void) {
    if (setup() != 0) { fprintf(stderr, "setup failed\n"); return 1; }
    RUN_TEST(load_config_and_project_md);
    RUN_TEST(apply_to_config);
    RUN_TEST(profile_applies_toolsets_and_dup_preserves_them);
    RUN_TEST(active_plan_text);
    teardown();
    return REPORT();
}
