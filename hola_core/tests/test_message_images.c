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

#include "hola/message.h"
#include "hola/provider.h"
#include "hola/session_db.h"
#include "hola/token_estimator.h"
#include "cJSON.h"
#include "test_framework.h"

#include <stdlib.h>
#include <string.h>

#define PNG_B64 "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYAAAAAYAAjCB0C8AAAAASUVORK5CYII="

static hola_message_t *chain_link(hola_message_t *a, hola_message_t *b) {
    a->next = b;
    b->prev = a;
    return a;
}

static hola_message_t *user_with_image(const char *text) {
    hola_message_t *m = hola_message_new(HOLA_ROLE_USER, text);
    if (hola_message_add_image(m, "image/png", PNG_B64) != 0) {
        hola_message_free(m);
        return NULL;
    }
    return m;
}

TEST(add_image_accepts_valid_and_normalizes_mime) {
    hola_message_t *m = hola_message_new(HOLA_ROLE_USER, "look");
    ASSERT_EQ(hola_message_add_image(m, "IMAGE/JPEG", PNG_B64), 0);
    ASSERT_EQ(m->image_count, 1);
    ASSERT_STREQ(m->images[0].mime, "image/jpeg");
    ASSERT_STREQ(m->images[0].data_b64, PNG_B64);
    ASSERT_EQ(hola_message_add_image(m, "image/gif", PNG_B64), 0);
    ASSERT_EQ(hola_message_add_image(m, "image/webp", PNG_B64), 0);
    ASSERT_EQ(m->image_count, 3);
    hola_message_free(m);
}

TEST(add_image_refuses_bad_mime_and_payload) {
    hola_message_t *m = hola_message_new(HOLA_ROLE_USER, "x");
    ASSERT_TRUE(hola_message_add_image(m, "image/svg+xml", PNG_B64) != 0);
    ASSERT_TRUE(hola_message_add_image(m, "text/plain", PNG_B64) != 0);
    ASSERT_TRUE(hola_message_add_image(m, "image/png ", PNG_B64) != 0);
    ASSERT_TRUE(hola_message_add_image(m, NULL, PNG_B64) != 0);
    ASSERT_TRUE(hola_message_add_image(m, "image/png", NULL) != 0);
    ASSERT_TRUE(hola_message_add_image(m, "image/png", "") != 0);
    ASSERT_TRUE(hola_message_add_image(m, "image/png", "data:image/png;base64,AAAA") != 0);
    ASSERT_TRUE(hola_message_add_image(m, "image/png", "AAAA BBBB") != 0);
    ASSERT_EQ(m->image_count, 0);
    ASSERT_TRUE(m->images == NULL);
    hola_message_free(m);
}

TEST(add_image_size_cap) {
    hola_message_t *m = hola_message_new(HOLA_ROLE_USER, "x");
    size_t cap = HOLA_IMAGE_MAX_B64_BYTES;
    char *big = malloc(cap + 2);
    ASSERT_NOT_NULL(big);
    memset(big, 'A', cap + 1);
    big[cap + 1] = '\0';
    ASSERT_TRUE(hola_message_add_image(m, "image/png", big) != 0);
    big[cap] = '\0';
    ASSERT_EQ(hola_message_add_image(m, "image/png", big), 0);
    ASSERT_EQ(m->image_count, 1);
    free(big);
    hola_message_free(m);
}

TEST(add_image_count_cap) {
    hola_message_t *m = hola_message_new(HOLA_ROLE_USER, "x");
    for (int i = 0; i < HOLA_MESSAGE_MAX_IMAGES; i++)
        ASSERT_EQ(hola_message_add_image(m, "image/png", PNG_B64), 0);
    ASSERT_TRUE(hola_message_add_image(m, "image/png", PNG_B64) != 0);
    ASSERT_EQ(m->image_count, HOLA_MESSAGE_MAX_IMAGES);
    hola_message_free(m);
}

TEST(dup_and_chain_dup_deep_copy_images) {
    hola_message_t *a = user_with_image("first");
    ASSERT_NOT_NULL(a);
    ASSERT_EQ(hola_message_add_image(a, "image/webp", PNG_B64), 0);
    hola_message_t *b = hola_message_new(HOLA_ROLE_ASSISTANT, "ok");
    chain_link(a, b);

    hola_message_t *copy = hola_message_chain_dup(a);
    ASSERT_NOT_NULL(copy);
    ASSERT_EQ(copy->image_count, 2);
    ASSERT_STREQ(copy->images[1].mime, "image/webp");
    ASSERT_TRUE(copy->images[0].data_b64 != a->images[0].data_b64);
    ASSERT_EQ(copy->next->image_count, 0);

    hola_message_chain_free(a);
    ASSERT_STREQ(copy->images[0].data_b64, PNG_B64);
    hola_message_chain_free(copy);
}

TEST(text_for_store_marks_images_without_base64) {
    hola_message_t *plain = hola_message_new(HOLA_ROLE_USER, "hi");
    ASSERT_TRUE(hola_message_text_for_store(plain) == NULL);
    hola_message_free(plain);

    hola_message_t *m = user_with_image("what is this");
    ASSERT_EQ(hola_message_add_image(m, "image/png", PNG_B64), 0);
    char *text = hola_message_text_for_store(m);
    ASSERT_NOT_NULL(text);
    ASSERT_STREQ(text, "what is this\n[2 images attached]");
    ASSERT_TRUE(strstr(text, "iVBOR") == NULL);
    free(text);
    hola_message_free(m);

    hola_message_t *bare = user_with_image("");
    text = hola_message_text_for_store(bare);
    ASSERT_STREQ(text, "[1 image attached]");
    free(text);
    hola_message_free(bare);
}

TEST(session_db_persists_marker_not_base64) {
    hola_session_db_t *db = hola_session_db_open(":memory:");
    ASSERT_NOT_NULL(db);
    ASSERT_EQ(hola_session_db_create_session(db, "img-sess", "cli", "mock", "sys"), 0);
    hola_message_t *m = user_with_image("see attached");
    ASSERT_EQ(hola_session_db_append_message(db, "img-sess", m), 0);
    hola_message_free(m);

    hola_message_t *loaded = hola_session_db_load_messages(db, "img-sess", false);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ(loaded->image_count, 0);
    ASSERT_STREQ(loaded->content, "see attached\n[1 image attached]");
    ASSERT_TRUE(strstr(loaded->content, "iVBOR") == NULL);
    hola_message_chain_free(loaded);
    hola_session_db_close(db);
}

TEST(token_estimate_flat_per_image) {
    hola_message_t *plain = hola_message_new(HOLA_ROLE_USER, "describe");
    unsigned base = hola_estimate_message_tokens(plain);
    hola_message_free(plain);

    hola_message_t *m = user_with_image("describe");
    ASSERT_EQ(hola_estimate_message_tokens(m), base + HOLA_IMAGE_TOKEN_ESTIMATE);
    ASSERT_EQ(HOLA_IMAGE_TOKEN_ESTIMATE, 1000);

    size_t n = 200000;
    char *big = malloc(n + 1);
    ASSERT_NOT_NULL(big);
    memset(big, 'Q', n);
    big[n] = '\0';
    hola_message_t *huge = hola_message_new(HOLA_ROLE_USER, "describe");
    ASSERT_EQ(hola_message_add_image(huge, "image/png", big), 0);
    ASSERT_EQ(hola_estimate_message_tokens(huge), base + HOLA_IMAGE_TOKEN_ESTIMATE);
    free(big);
    hola_message_free(huge);
    hola_message_free(m);
}

TEST(image_data_url_format) {
    hola_message_t *m = user_with_image("x");
    char *url = hola_image_data_url(&m->images[0]);
    ASSERT_NOT_NULL(url);
    char want_buf[256];
    const char *want = want_buf;
    snprintf(want_buf, sizeof(want_buf), "data:image/png;base64,%s", PNG_B64);
    ASSERT_STREQ(url, want);
    free(url);
    hola_message_free(m);
}

TEST(chat_body_user_images) {
    hola_message_t *sys = hola_message_new(HOLA_ROLE_SYSTEM, "be brief");
    hola_message_t *user = user_with_image("what is this?");
    chain_link(sys, user);

    cJSON *body = hola_provider_build_chat_body("m", sys, NULL, 0.0f, 0, false, false, NULL);
    ASSERT_NOT_NULL(body);
    cJSON *msgs = cJSON_GetObjectItemCaseSensitive(body, "messages");
    cJSON *um = cJSON_GetArrayItem(msgs, 1);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(um, "content");
    ASSERT_TRUE(cJSON_IsArray(content));
    ASSERT_EQ(cJSON_GetArraySize(content), 2);
    cJSON *text = cJSON_GetArrayItem(content, 0);
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(text, "type")), "text");
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(text, "text")), "what is this?");
    cJSON *img = cJSON_GetArrayItem(content, 1);
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(img, "type")), "image_url");
    cJSON *iu = cJSON_GetObjectItemCaseSensitive(img, "image_url");
    char want_buf[256];
    const char *want = want_buf;
    snprintf(want_buf, sizeof(want_buf), "data:image/png;base64,%s", PNG_B64);
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(iu, "url")), want);

    ASSERT_TRUE(cJSON_IsString(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(msgs, 0), "content")));
    cJSON_Delete(body);

    body = hola_provider_build_chat_body("m", sys, NULL, 0.0f, 0, false, true, NULL);
    msgs = cJSON_GetObjectItemCaseSensitive(body, "messages");
    content = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(msgs, 1), "content");
    cJSON *last = cJSON_GetArrayItem(content, cJSON_GetArraySize(content) - 1);
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(last, "cache_control"), "type")), "ephemeral");
    cJSON_Delete(body);
    hola_message_chain_free(sys);
}

TEST(chat_body_plain_user_unchanged) {
    hola_message_t *user = hola_message_new(HOLA_ROLE_USER, "just text");
    cJSON *body = hola_provider_build_chat_body("m", user, NULL, 0.0f, 0, false, false, NULL);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(body, "messages"), 0), "content");
    ASSERT_TRUE(cJSON_IsString(content));
    ASSERT_STREQ(content->valuestring, "just text");
    cJSON_Delete(body);
    hola_message_free(user);
}

TEST(chat_body_image_only_user_has_no_text_part) {
    hola_message_t *user = user_with_image("");
    cJSON *body = hola_provider_build_chat_body("m", user, NULL, 0.0f, 0, false, false, NULL);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(body, "messages"), 0), "content");
    ASSERT_EQ(cJSON_GetArraySize(content), 1);
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetArrayItem(content, 0), "type")), "image_url");
    cJSON_Delete(body);
    hola_message_free(user);
}

TEST(responses_input_user_images) {
    hola_message_t *user = user_with_image("describe");
    hola_message_t *asst = hola_message_new(HOLA_ROLE_ASSISTANT, "sure");
    hola_message_t *tool_less = hola_message_new(HOLA_ROLE_USER, "plain");
    chain_link(user, asst);
    chain_link(asst, tool_less);

    char *instructions = NULL;
    cJSON *input = hola_provider_build_responses_input(user, &instructions);
    ASSERT_NOT_NULL(input);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(input, 0), "content");
    ASSERT_EQ(cJSON_GetArraySize(content), 2);
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetArrayItem(content, 0), "type")), "input_text");
    cJSON *img = cJSON_GetArrayItem(content, 1);
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(img, "type")), "input_image");
    char want_buf[256];
    const char *want = want_buf;
    snprintf(want_buf, sizeof(want_buf), "data:image/png;base64,%s", PNG_B64);
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(img, "image_url")), want);

    cJSON *asst_content = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(input, 1), "content");
    ASSERT_EQ(cJSON_GetArraySize(asst_content), 1);
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetArrayItem(asst_content, 0), "type")), "output_text");

    cJSON_Delete(input);
    free(instructions);
    hola_message_chain_free(user);
}

TEST(anthropic_body_user_images) {
    hola_message_t *user = user_with_image("what is this?");
    hola_message_t *asst = hola_message_new(HOLA_ROLE_ASSISTANT, "a cat");
    chain_link(user, asst);

    cJSON *body = hola_provider_build_anthropic_body("m", user, NULL, -1.0f, 100);
    ASSERT_NOT_NULL(body);
    cJSON *msgs = cJSON_GetObjectItemCaseSensitive(body, "messages");
    cJSON *content = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(msgs, 0), "content");
    ASSERT_EQ(cJSON_GetArraySize(content), 2);
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetArrayItem(content, 0), "type")), "text");
    cJSON *img = cJSON_GetArrayItem(content, 1);
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(img, "type")), "image");
    cJSON *src = cJSON_GetObjectItemCaseSensitive(img, "source");
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(src, "type")), "base64");
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(src, "media_type")), "image/png");
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(src, "data")), PNG_B64);

    cJSON *asst_content = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(msgs, 1), "content");
    ASSERT_EQ(cJSON_GetArraySize(asst_content), 1);
    cJSON_Delete(body);
    hola_message_chain_free(user);
}

TEST(anthropic_body_image_only_user) {
    hola_message_t *user = user_with_image("");
    cJSON *body = hola_provider_build_anthropic_body("m", user, NULL, -1.0f, 100);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(body, "messages"), 0), "content");
    ASSERT_EQ(cJSON_GetArraySize(content), 1);
    ASSERT_STREQ(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetArrayItem(content, 0), "type")), "image");
    cJSON_Delete(body);
    hola_message_free(user);
}

int main(void) {
    RUN_TEST(add_image_accepts_valid_and_normalizes_mime);
    RUN_TEST(add_image_refuses_bad_mime_and_payload);
    RUN_TEST(add_image_size_cap);
    RUN_TEST(add_image_count_cap);
    RUN_TEST(dup_and_chain_dup_deep_copy_images);
    RUN_TEST(text_for_store_marks_images_without_base64);
    RUN_TEST(session_db_persists_marker_not_base64);
    RUN_TEST(token_estimate_flat_per_image);
    RUN_TEST(image_data_url_format);
    RUN_TEST(chat_body_user_images);
    RUN_TEST(chat_body_plain_user_unchanged);
    RUN_TEST(chat_body_image_only_user_has_no_text_part);
    RUN_TEST(responses_input_user_images);
    RUN_TEST(anthropic_body_user_images);
    RUN_TEST(anthropic_body_image_only_user);
    return REPORT();
}
