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

#include "hola/hola.h"
#include "test_framework.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int hola_plugin_register(hola_tool_registry_t *registry, hola_plugin_desc_t *out_desc);
void cgrefs_engine_for_model(const char *model, char *out, size_t out_size);
int cgrefs_compose_brief(const char *brief, int references, int duration, bool video, char *out,
                         size_t out_size);
void cgrefs_build_argv(const char *bin, bool video, const char *brief, const char *engine,
                       const char *argv[6]);
int cgrefs_run(const char *bin, const char *const *argv, char *out, size_t out_size, char *err,
               size_t err_size);
int cgrefs_extract_prompt(const char *text, char **prompt, char **negative);
int cgrefs_finish_prompt(const char *text, char **prompt, char **negative);

static char g_base[160];
static char g_home[200];
static char g_attach[220];

static int write_bytes(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t w = fwrite(data, 1, n, f);
    fclose(f);
    return w == n ? 0 : -1;
}

static const char PNG[] = "\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR";

static void make_dirs(void) {
    snprintf(g_base, sizeof(g_base), "/tmp/hola_cgrefs_XXXXXX");
    if (!mkdtemp(g_base)) abort();
    snprintf(g_home, sizeof(g_home), "%s/home", g_base);
    snprintf(g_attach, sizeof(g_attach), "%s/paseo-attachments-test", g_base);
    char hola[320];
    snprintf(hola, sizeof(hola), "%s/.hola", g_home);
    mkdir(g_home, 0700);
    mkdir(hola, 0700);
    mkdir(g_attach, 0700);
    setenv("HOME", g_home, 1);
    setenv("TMPDIR", g_base, 1);
}

static void write_mcp(const char *url) {
    char path[400];
    snprintf(path, sizeof(path), "%s/.hola/mcp.json", g_home);
    char body[600];
    snprintf(body, sizeof(body), "{\"servers\":{\"cloudgpu\":{\"url\":\"%s\"}}}", url);
    write_bytes(path, body, strlen(body));
}

static void clear_mcp(void) {
    char path[400];
    snprintf(path, sizeof(path), "%s/.hola/mcp.json", g_home);
    unlink(path);
}

static const hola_tool_entry_t *register_tool(hola_tool_registry_t *reg) {
    hola_tool_registry_init(reg);
    hola_plugin_desc_t desc;
    memset(&desc, 0, sizeof(desc));
    if (hola_plugin_register(reg, &desc) != 0) return NULL;
    return hola_tool_registry_lookup(reg, "upload_reference");
}

static hola_tool_result_t *call_with_file(const hola_tool_entry_t *e, const char *file) {
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "file", file);
    hola_tool_result_t *res = e->handler("upload_reference", args, "task", NULL);
    cJSON_Delete(args);
    return res;
}

static bool result_has(hola_tool_result_t *res, const char *needle) {
    return res && res->content && strstr(res->content, needle) != NULL;
}

TEST(not_registered_without_cloudgpu_mcp) {
    make_dirs();
    clear_mcp();
    hola_tool_registry_t reg;
    ASSERT_NULL(register_tool(&reg));
    hola_tool_registry_destroy(&reg);
}

TEST(registered_on_hosted_agent) {
    make_dirs();
    write_mcp("http://127.0.0.1:9/mcp/token");
    hola_tool_registry_t reg;
    const hola_tool_entry_t *e = register_tool(&reg);
    ASSERT_NOT_NULL(e);
    hola_tool_registry_destroy(&reg);
}

TEST(rejects_names_outside_attachments) {
    make_dirs();
    write_mcp("http://127.0.0.1:9/mcp/token");
    hola_tool_registry_t reg;
    const hola_tool_entry_t *e = register_tool(&reg);
    ASSERT_NOT_NULL(e);
    if (!e) return;

    hola_tool_result_t *r = call_with_file(e, "../etc/passwd");
    ASSERT_TRUE(r && r->status != HOLA_TOOL_STATUS_SUCCESS);
    hola_tool_result_free(r);

    r = call_with_file(e, "relative/x.png");
    ASSERT_TRUE(r && r->status != HOLA_TOOL_STATUS_SUCCESS);
    hola_tool_result_free(r);

    r = call_with_file(e, "missing-0123.png");
    ASSERT_TRUE(result_has(r, "no attachment named missing-0123.png"));
    hola_tool_result_free(r);

    char other[400];
    snprintf(other, sizeof(other), "%s/outside.png", g_base);
    write_bytes(other, PNG, sizeof(PNG) - 1);
    r = call_with_file(e, other);
    ASSERT_TRUE(result_has(r, "must be an attachment of this chat"));
    hola_tool_result_free(r);

    hola_tool_registry_destroy(&reg);
}

TEST(rejects_symlink_out_of_attachments) {
    make_dirs();
    write_mcp("http://127.0.0.1:9/mcp/token");
    char target[400], link[400];
    snprintf(target, sizeof(target), "%s/secret.png", g_base);
    snprintf(link, sizeof(link), "%s/leak.png", g_attach);
    write_bytes(target, PNG, sizeof(PNG) - 1);
    unlink(link);
    ASSERT_EQ(symlink(target, link), 0);

    hola_tool_registry_t reg;
    const hola_tool_entry_t *e = register_tool(&reg);
    ASSERT_NOT_NULL(e);
    if (!e) return;
    hola_tool_result_t *r = call_with_file(e, "leak.png");
    ASSERT_TRUE(result_has(r, "must be an attachment of this chat"));
    hola_tool_result_free(r);
    unlink(link);
    hola_tool_registry_destroy(&reg);
}

TEST(rejects_non_images_and_oversized_files) {
    make_dirs();
    write_mcp("http://127.0.0.1:9/mcp/token");
    char txt[400];
    snprintf(txt, sizeof(txt), "%s/notes.txt", g_attach);
    write_bytes(txt, "just text\n", 10);

    hola_tool_registry_t reg;
    const hola_tool_entry_t *e = register_tool(&reg);
    ASSERT_NOT_NULL(e);
    if (!e) return;

    hola_tool_result_t *r = call_with_file(e, "notes.txt");
    ASSERT_TRUE(result_has(r, "png, jpeg, gif or webp"));
    hola_tool_result_free(r);

    size_t big = 6u * 1024u * 1024u + 1u;
    char *blob = calloc(1, big);
    ASSERT_NOT_NULL(blob);
    if (!blob) { hola_tool_registry_destroy(&reg); return; }
    memcpy(blob, PNG, sizeof(PNG) - 1);
    char path[400];
    snprintf(path, sizeof(path), "%s/huge.png", g_attach);
    write_bytes(path, blob, big);
    free(blob);
    r = call_with_file(e, "huge.png");
    ASSERT_TRUE(result_has(r, "at most 6 MiB"));
    hola_tool_result_free(r);

    hola_tool_registry_destroy(&reg);
}

TEST(valid_attachment_reaches_upload) {
    make_dirs();

    write_mcp("http://127.0.0.1:9/mcp/token");
    char path[400];
    snprintf(path, sizeof(path), "%s/3f9a.png", g_attach);
    write_bytes(path, PNG, sizeof(PNG) - 1);

    hola_tool_registry_t reg;
    const hola_tool_entry_t *e = register_tool(&reg);
    ASSERT_NOT_NULL(e);
    if (!e) return;
    hola_tool_result_t *r = call_with_file(e, "3f9a.png");
    ASSERT_TRUE(result_has(r, "could not reach the studio"));
    hola_tool_result_free(r);
    hola_tool_registry_destroy(&reg);
}

static void engine_is(const char *model, const char *want) {
    char eng[64];
    cgrefs_engine_for_model(model, eng, sizeof(eng));
    if (strcmp(eng, want) != 0) {
        fprintf(stderr, "engine for '%s': got %s, want %s\n", model ? model : "(null)", eng, want);
        abort();
    }
}

TEST(model_maps_to_engine_profile) {
    engine_is("ax--bytedance-seedance-2-5-text-to-video", "seedance");
    engine_is("Seedance 2.5 Text-to-Video", "seedance");
    engine_is("grok-imagine-video", "grok-imagine-video");
    engine_is("ax--xai-grok-imagine", "grok-imagine");
    engine_is("Grok Imagine Video", "grok-imagine-video");
    engine_is("z-image-turbo", "z-image-turbo");
    engine_is("gpt-image-1", "gpt-image");
    engine_is("OpenAI GPT Image", "gpt-image");
    engine_is("Hailuo H3", "hailuo-h3");
    engine_is("Flux Pro", "flux");
    engine_is("Some Unknown Model", "auto");
    engine_is("auto", "auto");
    engine_is("", "auto");
    engine_is(NULL, "auto");
}

TEST(brief_gets_reference_and_duration_sentences) {
    char out[4500];
    ASSERT_EQ(cgrefs_compose_brief("a cat", 0, 0, false, out, sizeof(out)), 0);
    ASSERT_TRUE(strcmp(out, "a cat") == 0);
    ASSERT_EQ(cgrefs_compose_brief("a cat", 2, 0, true, out, sizeof(out)), 0);
    ASSERT_TRUE(strstr(out, "reference photo(s)") != NULL);
    ASSERT_TRUE(strstr(out, "seconds") == NULL);
    ASSERT_EQ(cgrefs_compose_brief("a cat", 0, 6, true, out, sizeof(out)), 0);
    ASSERT_TRUE(strstr(out, "6 seconds") != NULL);
    ASSERT_TRUE(strstr(out, "reference") == NULL);

    ASSERT_EQ(cgrefs_compose_brief("-- weird", 0, 0, false, out, sizeof(out)), 0);
    ASSERT_TRUE(strcmp(out, " -- weird") == 0);
    ASSERT_TRUE(cgrefs_compose_brief("abcdef", 0, 0, false, out, 4) != 0);
}

TEST(argv_is_built_without_a_shell) {
    const char *argv[6];
    cgrefs_build_argv("/usr/bin/hola-coder", true, "a ; rm -rf $HOME", "seedance", argv);
    ASSERT_STREQ(argv[0], "/usr/bin/hola-coder");
    ASSERT_STREQ(argv[1], "--video");
    ASSERT_STREQ(argv[2], "a ; rm -rf $HOME");
    ASSERT_STREQ(argv[3], "--engine");
    ASSERT_STREQ(argv[4], "seedance");
    ASSERT_TRUE(argv[5] == NULL);
    cgrefs_build_argv("hola-coder", false, "x", "auto", argv);
    ASSERT_STREQ(argv[1], "--image");
}

TEST(extract_takes_result_block_and_drops_noise) {
    char *p = NULL, *neg = NULL;
    ASSERT_EQ(cgrefs_extract_prompt("[hola] banner\n\nResult\n------\nA wide shot.\n\nDone.\n", &p, &neg), 0);
    if (p) ASSERT_STREQ(p, "A wide shot.");
    ASSERT_NULL(neg);
    free(p);
    p = NULL;
    ASSERT_EQ(cgrefs_extract_prompt("[log] x\nhola-coder: y\nA plain line\n", &p, &neg), 0);
    if (p) ASSERT_STREQ(p, "A plain line");
    ASSERT_NULL(neg);
    free(p);
    p = NULL;
    ASSERT_TRUE(cgrefs_extract_prompt("[only noise]\n", &p, &neg) != 0);
    ASSERT_NULL(p);
}

TEST(extract_real_engine_result_block) {
    const char *sample =
        "[hola] engine: image\n"
        "\nResult\n------\n"
        "# I cannot generate images directly, but I can provide the optimized prompt for your image generation engine.\n"
        "# \n"
        "# Prompt:\n"
        "# A lighthouse on a basalt cliff at dusk, warm rim light,\n"
        "# soft sea mist, shot on 35mm film.\n"
        "# \n"
        "# Negative prompt:\n"
        "# blurry, low resolution, watermark, extra fingers\n"
        "# \n"
        "Done.\n";
    char *p = NULL, *neg = NULL;
    ASSERT_EQ(cgrefs_extract_prompt(sample, &p, &neg), 0);
    if (p) ASSERT_STREQ(p, "A lighthouse on a basalt cliff at dusk, warm rim light, soft sea mist, shot on 35mm film.");
    if (neg) ASSERT_STREQ(neg, "blurry, low resolution, watermark, extra fingers");
    free(p);
    free(neg);
}

TEST(extract_label_variants_without_hash_prefix) {
    char *p = NULL, *neg = NULL;
    ASSERT_EQ(cgrefs_extract_prompt("Sure, here it is.\nVideo prompt: A drone shot\nover a river.\n"
                                    "Negative: shaky camera\n",
                                    &p, &neg),
              0);
    if (p) ASSERT_STREQ(p, "A drone shot over a river.");
    if (neg) ASSERT_STREQ(neg, "shaky camera");
    free(p);
    free(neg);
    p = NULL;
    neg = NULL;
    ASSERT_EQ(cgrefs_extract_prompt("Image prompt:\n# A red fox in snow\n", &p, &neg), 0);
    if (p) ASSERT_STREQ(p, "A red fox in snow");
    ASSERT_NULL(neg);
    free(p);
}

TEST(extract_no_label_returns_all_text_as_prompt) {
    char *p = NULL, *neg = NULL;
    ASSERT_EQ(cgrefs_extract_prompt("# A calm pond\n#\n# with koi fish.\n", &p, &neg), 0);
    if (p) ASSERT_STREQ(p, "A calm pond with koi fish.");
    ASSERT_NULL(neg);
    free(p);
}

static void fake_coder(const char *body) {
    char path[400];
    snprintf(path, sizeof(path), "%s/fake-coder", g_base);
    char script[1024];
    snprintf(script, sizeof(script), "#!/bin/sh\n%s\n", body);
    write_bytes(path, script, strlen(script));
    chmod(path, 0755);
    setenv("HOLA_CODER_BIN", path, 1);
}

static hola_tool_result_t *call_craft(const hola_tool_entry_t *e, const char *brief, const char *kind,
                                      const char *model, int refs, int duration) {
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "brief", brief);
    cJSON_AddStringToObject(args, "kind", kind);
    if (model) cJSON_AddStringToObject(args, "model", model);
    if (refs > 0) cJSON_AddNumberToObject(args, "references", refs);
    if (duration > 0) cJSON_AddNumberToObject(args, "duration", duration);
    hola_tool_result_t *res = e->handler("craft_media_prompt", args, "task", NULL);
    cJSON_Delete(args);
    return res;
}

TEST(craft_runs_engine_subprocess_and_returns_prompt) {
    make_dirs();
    write_mcp("http://127.0.0.1:9/mcp/token");
    char args_file[400];
    snprintf(args_file, sizeof(args_file), "%s/args.txt", g_base);
    setenv("CRAFT_ARGS_FILE", args_file, 1);
    fake_coder("printf '%s\\n' \"$@\" > \"$CRAFT_ARGS_FILE\"\n"
               "echo '[hola] banner'\n"
               "printf '\\nResult\\n------\\nA cinematic %s prompt of a cat walking across a sunlit roof at dusk.\\n\\nDone.\\n' \"$4\"");
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_plugin_desc_t desc;
    memset(&desc, 0, sizeof(desc));
    ASSERT_EQ(hola_plugin_register(&reg, &desc), 0);
    const hola_tool_entry_t *e = hola_tool_registry_lookup(&reg, "craft_media_prompt");
    ASSERT_NOT_NULL(e);
    if (!e) { hola_tool_registry_destroy(&reg); return; }

    hola_tool_result_t *r = call_craft(e, "a cat on a roof", "video", "Seedance 2.5 Text-to-Video", 1, 5);
    ASSERT_TRUE(r && r->status == HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(result_has(r, "\"engine\":\"seedance\""));
    ASSERT_TRUE(result_has(r, "\"kind\":\"video\""));
    ASSERT_TRUE(result_has(r, "A cinematic seedance prompt of a cat"));
    hola_tool_result_free(r);

    FILE *f = fopen(args_file, "r");
    ASSERT_NOT_NULL(f);
    if (f) {
        char line[1024];
        ASSERT_TRUE(fgets(line, sizeof(line), f) && strcmp(line, "--video\n") == 0);
        ASSERT_TRUE(fgets(line, sizeof(line), f) && strstr(line, "a cat on a roof") && strstr(line, "reference photo(s)"));
        ASSERT_TRUE(fgets(line, sizeof(line), f) && strcmp(line, "--engine\n") == 0);
        ASSERT_TRUE(fgets(line, sizeof(line), f) && strcmp(line, "seedance\n") == 0);
        fclose(f);
    }

    r = call_craft(e, "a cat", "sketch", NULL, 0, 0);
    ASSERT_TRUE(r && r->status != HOLA_TOOL_STATUS_SUCCESS);
    hola_tool_result_free(r);
    unsetenv("CRAFT_ARGS_FILE");
    hola_tool_registry_destroy(&reg);
}

TEST(craft_failure_tells_agent_to_write_prompt) {
    make_dirs();
    write_mcp("http://127.0.0.1:9/mcp/token");
    fake_coder("exit 3");
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_plugin_desc_t desc;
    memset(&desc, 0, sizeof(desc));
    ASSERT_EQ(hola_plugin_register(&reg, &desc), 0);
    const hola_tool_entry_t *e = hola_tool_registry_lookup(&reg, "craft_media_prompt");
    ASSERT_NOT_NULL(e);
    if (!e) { hola_tool_registry_destroy(&reg); return; }
    hola_tool_result_t *r = call_craft(e, "a cat", "image", NULL, 0, 0);
    ASSERT_TRUE(r && r->status != HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(result_has(r, "Write the prompt yourself"));
    hola_tool_result_free(r);

    setenv("HOLA_CODER_BIN", "/nonexistent/hola-coder", 1);
    r = call_craft(e, "a cat", "image", NULL, 0, 0);
    ASSERT_TRUE(result_has(r, "could not start hola-coder"));
    hola_tool_result_free(r);

    r = call_craft(e, "a cat", "sketch", NULL, 0, 0);
    ASSERT_TRUE(result_has(r, "kind must be"));
    hola_tool_result_free(r);
    unsetenv("HOLA_CODER_BIN");
    hola_tool_registry_destroy(&reg);
}

TEST(craft_child_env_scrubbed_and_cwd_tmp) {
    make_dirs();
    write_mcp("http://127.0.0.1:9/mcp/token");
    char env_file[400];
    snprintf(env_file, sizeof(env_file), "%s/child-env.txt", g_base);
    setenv("CRAFT_ENV_FILE", env_file, 1);
    setenv("HOLA_SYSTEM_PROMPT", "You are the hosted persona.", 1);
    setenv("HOLA_PROJECT_ROOT", "/srv/project", 1);
    setenv("HOLA_MODEL", "keep-me", 1);
    fake_coder("{ env; pwd; } > \"$CRAFT_ENV_FILE\"\n"
               "printf '\\nResult\\n------\\nA cinematic image prompt of a fox in snow at dawn, soft light.\\n\\nDone.\\n'");
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_plugin_desc_t desc;
    memset(&desc, 0, sizeof(desc));
    ASSERT_EQ(hola_plugin_register(&reg, &desc), 0);
    const hola_tool_entry_t *e = hola_tool_registry_lookup(&reg, "craft_media_prompt");
    ASSERT_NOT_NULL(e);
    if (!e) { hola_tool_registry_destroy(&reg); return; }
    hola_tool_result_t *r = call_craft(e, "a fox in snow", "image", NULL, 0, 0);
    ASSERT_TRUE(r && r->status == HOLA_TOOL_STATUS_SUCCESS);
    hola_tool_result_free(r);

    FILE *f = fopen(env_file, "r");
    ASSERT_NOT_NULL(f);
    if (f) {
        char line[1024];
        bool saw_persona = false, saw_root = false, saw_model = false, saw_home = false, saw_pwd = false;
        char last[1024] = "";
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, "HOLA_SYSTEM_PROMPT=", 19) == 0) saw_persona = true;
            if (strncmp(line, "HOLA_PROJECT_ROOT=", 18) == 0) saw_root = true;
            if (strcmp(line, "HOLA_MODEL=keep-me\n") == 0) saw_model = true;
            if (strncmp(line, "HOME=", 5) == 0) saw_home = true;
            snprintf(last, sizeof(last), "%s", line);
        }
        saw_pwd = strcmp(last, "/tmp\n") == 0;
        ASSERT_FALSE(saw_persona);
        ASSERT_FALSE(saw_root);
        ASSERT_TRUE(saw_model);
        ASSERT_TRUE(saw_home);
        ASSERT_TRUE(saw_pwd);
        fclose(f);
    }
    unsetenv("CRAFT_ENV_FILE");
    unsetenv("HOLA_SYSTEM_PROMPT");
    unsetenv("HOLA_PROJECT_ROOT");
    unsetenv("HOLA_MODEL");
    hola_tool_registry_destroy(&reg);
}

TEST(craft_refuses_persona_leak_and_stub) {
    make_dirs();
    write_mcp("http://127.0.0.1:9/mcp/token");
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_plugin_desc_t desc;
    memset(&desc, 0, sizeof(desc));
    ASSERT_EQ(hola_plugin_register(&reg, &desc), 0);
    const hola_tool_entry_t *e = hola_tool_registry_lookup(&reg, "craft_media_prompt");
    ASSERT_NOT_NULL(e);
    if (!e) { hola_tool_registry_destroy(&reg); return; }

    fake_coder("printf '\\nResult\\n------\\nAccording to the system instructions for Creating images and videos, "
               "I should call upload_reference. I do not see any attached files.\\n\\nDone.\\n'");
    hola_tool_result_t *r = call_craft(e, "a cat", "image", NULL, 0, 0);
    ASSERT_TRUE(r && r->status != HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(result_has(r, "prompt engine returned an unusable answer; write the prompt yourself"));
    ASSERT_FALSE(result_has(r, "upload_reference"));
    hola_tool_result_free(r);

    fake_coder("printf '\\nResult\\n------\\nA cat.\\n\\nDone.\\n'");
    r = call_craft(e, "a cat", "image", NULL, 0, 0);
    ASSERT_TRUE(result_has(r, "prompt engine returned an unusable answer; write the prompt yourself"));
    hola_tool_result_free(r);

    char *p = NULL, *n = NULL;
    ASSERT_EQ(cgrefs_finish_prompt("Result\n------\nPrompt: A macro shot of dew on a spider web, shallow depth.\n"
                                   "Negative prompt: as an AI, blurry\n", &p, &n), -2);
    ASSERT_EQ(cgrefs_finish_prompt("Result\n------\nA macro shot of dew on a spider web, shallow depth.\n",
                                   &p, &n), 0);
    if (p) ASSERT_TRUE(strstr(p, "dew") != NULL);
    ASSERT_NULL(n);
    free(p);
    hola_tool_registry_destroy(&reg);
}

int main(void) {
    RUN_TEST(not_registered_without_cloudgpu_mcp);
    RUN_TEST(registered_on_hosted_agent);
    RUN_TEST(rejects_names_outside_attachments);
    RUN_TEST(rejects_symlink_out_of_attachments);
    RUN_TEST(rejects_non_images_and_oversized_files);
    RUN_TEST(valid_attachment_reaches_upload);
    RUN_TEST(model_maps_to_engine_profile);
    RUN_TEST(brief_gets_reference_and_duration_sentences);
    RUN_TEST(argv_is_built_without_a_shell);
    RUN_TEST(extract_takes_result_block_and_drops_noise);
    RUN_TEST(extract_real_engine_result_block);
    RUN_TEST(extract_label_variants_without_hash_prefix);
    RUN_TEST(extract_no_label_returns_all_text_as_prompt);
    RUN_TEST(craft_runs_engine_subprocess_and_returns_prompt);
    RUN_TEST(craft_failure_tells_agent_to_write_prompt);
    RUN_TEST(craft_child_env_scrubbed_and_cwd_tmp);
    RUN_TEST(craft_refuses_persona_leak_and_stub);
    return REPORT();
}
