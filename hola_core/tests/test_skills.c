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

#include "hola/skills.h"
#include "hola/fs.h"
#include "test_framework.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int write_file(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(content, 1, strlen(content), f);
    fclose(f);
    return n == strlen(content) ? 0 : -1;
}

TEST(new_free_empty) {
    hola_skills_t *skills = hola_skills_new();
    ASSERT_NOT_NULL(skills);
    ASSERT_EQ(hola_skills_count(skills), 0);
    char *prompt = hola_skills_build_active_prompt(skills);
    ASSERT_NOT_NULL(prompt);
    ASSERT_STREQ(prompt, "");
    free(prompt);
    hola_skills_free(skills);
}

TEST(load_from_directory) {
    char tmp[] = "/tmp/hola_test_skills_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));

    char skill_dir[4096], md[4096], json[4096];
    snprintf(skill_dir, sizeof(skill_dir), "%s/test-skill", tmp);
    snprintf(md, sizeof(md), "%s/test-skill/SKILL.md", tmp);
    snprintf(json, sizeof(json), "%s/test-skill/skill.json", tmp);

    hola_fs_mkdir_p(skill_dir, 0755);
    ASSERT_EQ(write_file(md, "Always answer like a pirate."), 0);
    ASSERT_EQ(write_file(json,
        "{\"name\":\"test-skill\",\"version\":\"1.2.3\",\"description\":\"Pirate mode\",\"toolsets\":[\"fs\"]}"), 0);

    hola_skills_t *skills = hola_skills_new();
    ASSERT_EQ(hola_skills_load_directory(skills, tmp), 1);
    ASSERT_EQ(hola_skills_count(skills), 1);

    const hola_skill_t *s = hola_skills_get(skills, 0);
    ASSERT_NOT_NULL(s);
    ASSERT_STREQ(hola_skill_name(s), "test-skill");
    ASSERT_STREQ(hola_skill_version(s), "1.2.3");
    ASSERT_STREQ(hola_skill_description(s), "Pirate mode");
    ASSERT_STREQ(hola_skill_prompt(s), "Always answer like a pirate.");

    const char *const *ts = hola_skill_toolsets(s);
    ASSERT_NOT_NULL(ts);
    ASSERT_STREQ(ts[0], "fs");
    ASSERT_NULL(ts[1]);

    hola_skills_free(skills);
    remove(md);
    remove(json);
    rmdir(skill_dir);
    rmdir(tmp);
}

TEST(activate_and_build_prompt) {
    char tmp[] = "/tmp/hola_test_skills_active_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));

    char skill_dir[4096], md[4096];
    snprintf(skill_dir, sizeof(skill_dir), "%s/greeting", tmp);
    snprintf(md, sizeof(md), "%s/greeting/SKILL.md", tmp);
    hola_fs_mkdir_p(skill_dir, 0755);
    ASSERT_EQ(write_file(md, "Greet users warmly."), 0);

    hola_skills_t *skills = hola_skills_new();
    ASSERT_EQ(hola_skills_load_directory(skills, tmp), 1);
    ASSERT_FALSE(hola_skill_is_active(skills, "greeting"));

    ASSERT_EQ(hola_skill_activate(skills, "greeting"), 0);
    ASSERT_TRUE(hola_skill_is_active(skills, "greeting"));

    char *prompt = hola_skills_build_active_prompt(skills);
    ASSERT_NOT_NULL(prompt);
    ASSERT_TRUE(strstr(prompt, "## Skill: greeting") != NULL);
    ASSERT_TRUE(strstr(prompt, "Greet users warmly.") != NULL);
    free(prompt);

    hola_skill_deactivate(skills, "greeting");
    ASSERT_FALSE(hola_skill_is_active(skills, "greeting"));

    hola_skills_free(skills);
    remove(md);
    rmdir(skill_dir);
    rmdir(tmp);
}

TEST(index_prompt_is_sorted_and_stateless) {
    char tmp[] = "/tmp/hola_test_skills_index_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));
    const char *names[] = {"zeta", "alpha"};
    char dir[4096], md[4096];
    for (int i = 0; i < 2; i++) {
        snprintf(dir, sizeof(dir), "%s/%s", tmp, names[i]);
        snprintf(md, sizeof(md), "%s/%s/SKILL.md", tmp, names[i]);
        hola_fs_mkdir_p(dir, 0755);
        ASSERT_EQ(write_file(md, "Body."), 0);
    }
    hola_skills_t *skills = hola_skills_new();
    ASSERT_EQ(hola_skills_load_directory(skills, tmp), 2);
    char *before = hola_skills_index_prompt(skills);
    ASSERT_NOT_NULL(before);
    ASSERT_TRUE(strstr(before, "skill_view") != NULL);
    ASSERT_TRUE(strstr(before, "- alpha") < strstr(before, "- zeta"));

    ASSERT_EQ(hola_skill_activate(skills, "zeta"), 0);
    char *after = hola_skills_index_prompt(skills);
    ASSERT_STREQ(before, after);
    free(before);
    free(after);
    hola_skills_free(skills);
    ASSERT_NULL(hola_skills_index_prompt(NULL));
    for (int i = 0; i < 2; i++) {
        snprintf(dir, sizeof(dir), "%s/%s", tmp, names[i]);
        snprintf(md, sizeof(md), "%s/%s/SKILL.md", tmp, names[i]);
        remove(md);
        rmdir(dir);
    }
    rmdir(tmp);
}

TEST(list_markdown) {
    char tmp[] = "/tmp/hola_test_skills_list_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));

    char skill_dir[4096], md[4096];
    snprintf(skill_dir, sizeof(skill_dir), "%s/alpha", tmp);
    snprintf(md, sizeof(md), "%s/alpha/SKILL.md", tmp);
    hola_fs_mkdir_p(skill_dir, 0755);
    ASSERT_EQ(write_file(md, "Alpha skill."), 0);

    hola_skills_t *skills = hola_skills_new();
    ASSERT_EQ(hola_skills_load_directory(skills, tmp), 1);
    char *list = hola_skills_list_markdown(skills);
    ASSERT_NOT_NULL(list);
    ASSERT_TRUE(strstr(list, "alpha") != NULL);
    ASSERT_TRUE(strstr(list, "# Available skills") != NULL);
    free(list);

    hola_skills_free(skills);
    remove(md);
    rmdir(skill_dir);
    rmdir(tmp);
}

TEST(save_skill) {
    char tmp[] = "/tmp/hola_test_skills_save_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));

    hola_skills_t *skills = hola_skills_new();
    ASSERT_EQ(hola_skills_save(tmp, "saved-skill",
                                 "This is a saved skill.",
                                 "{\"version\":\"0.2.0\"}"), 0);
    ASSERT_EQ(hola_skills_load_directory(skills, tmp), 1);

    const hola_skill_t *s = hola_skills_find(skills, "saved-skill");
    ASSERT_NOT_NULL(s);
    ASSERT_STREQ(hola_skill_version(s), "0.2.0");
    ASSERT_STREQ(hola_skill_prompt(s), "This is a saved skill.");

    hola_skills_free(skills);
    char path[4096], skill_dir[4096];
    snprintf(skill_dir, sizeof(skill_dir), "%s/saved-skill", tmp);
    snprintf(path, sizeof(path), "%s/saved-skill/SKILL.md", tmp);
    remove(path);
    snprintf(path, sizeof(path), "%s/saved-skill/skill.json", tmp);
    remove(path);
    rmdir(skill_dir);
    rmdir(tmp);
}

TEST(expand_mentions) {
    char dir[] = "/tmp/hola-skill-mention-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(dir));
    ASSERT_EQ(hola_skills_save(dir, "review", "Check the diff.", NULL), 0);
    ASSERT_EQ(hola_skills_save(dir, "deploy", "Ship it.", NULL), 0);
    hola_skills_t *skills = hola_skills_new();
    ASSERT_EQ(hola_skills_load_directory(skills, dir), 2);

    char *out = hola_skills_expand_mentions(skills, "please $review. then /etc and $nope");
    ASSERT_NOT_NULL(out);
    ASSERT_NOT_NULL(strstr(out, "[skill: review]\nCheck the diff."));
    ASSERT_NULL(strstr(out, "Ship it."));
    free(out);

    out = hola_skills_expand_mentions(skills, "[skill: deploy (hola://skills/deploy)]\ngo");
    ASSERT_NOT_NULL(out);
    ASSERT_NOT_NULL(strstr(out, "Ship it."));
    free(out);

    out = hola_skills_expand_mentions(skills, "/review now");
    ASSERT_NOT_NULL(out);
    free(out);

    ASSERT_NULL(hola_skills_expand_mentions(skills, "cost is $5 in /usr/review"));
    hola_skill_activate(skills, "review");
    ASSERT_NULL(hola_skills_expand_mentions(skills, "$review"));

    hola_skills_free(skills);
}

TEST(many_skills_do_not_inflate_prompt) {
    char dir[] = "/tmp/hola-skill-many-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(dir));
    char big[9500];
    memset(big, 'x', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    char name[32];
    for (int i = 0; i < 30; i++) {
        snprintf(name, sizeof(name), "skill-%d", i);
        ASSERT_EQ(hola_skills_save(dir, name, big, NULL), 0);
    }
    hola_skills_t *skills = hola_skills_new();
    ASSERT_EQ(hola_skills_load_directory(skills, dir), 30);

    char *active = hola_skills_build_active_prompt(skills);
    ASSERT_NOT_NULL(active);
    ASSERT_EQ(strlen(active), 0);
    free(active);

    ASSERT_NULL(hola_skills_expand_mentions(skills, "fix the login bug"));
    char *out = hola_skills_expand_mentions(skills, "$skill-3 go");
    ASSERT_NOT_NULL(out);
    ASSERT_TRUE(strlen(out) < 8600);
    ASSERT_NOT_NULL(strstr(out, "[truncated"));
    ASSERT_NULL(strstr(out, "skill-4"));
    free(out);
    hola_skills_free(skills);
}

int main(void) {
    RUN_TEST(new_free_empty);
    RUN_TEST(load_from_directory);
    RUN_TEST(activate_and_build_prompt);
    RUN_TEST(index_prompt_is_sorted_and_stateless);
    RUN_TEST(list_markdown);
    RUN_TEST(save_skill);
    RUN_TEST(expand_mentions);
    RUN_TEST(many_skills_do_not_inflate_prompt);
    return REPORT();
}
