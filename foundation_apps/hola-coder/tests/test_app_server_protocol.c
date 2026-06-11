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

#include "../src/app_server_protocol.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) {     fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int test_parse_request(void) {
    hola_app_request_t req;
    char err[128];
    CHECK(hola_app_request_parse(
        "{\"id\":7,\"method\":\"thread/start\",\"params\":{}}",
        &req, err, sizeof(err)) == 0);
    CHECK(strcmp(req.method, "thread/start") == 0);
    CHECK(cJSON_IsNumber(req.id) && req.id->valueint == 7);
    CHECK(cJSON_IsObject(req.params));
    hola_app_request_clear(&req);

    CHECK(hola_app_request_parse(
        "{\"jsonrpc\":\"2.0\",\"id\":\"abc\",\"method\":\"model/list\",\"params\":null}",
        &req, err, sizeof(err)) == 0);
    CHECK(strcmp(req.method, "model/list") == 0);
    CHECK(cJSON_IsString(req.id) && strcmp(req.id->valuestring, "abc") == 0);
    CHECK(req.params == NULL);
    hola_app_request_clear(&req);

    CHECK(hola_app_request_parse(
        "{\"id\":1,\"params\":{}}", &req, err, sizeof(err)) != 0);
    CHECK(hola_app_request_parse(
        "{\"id\":1,\"method\":\"x\",\"params\":[]}",
        &req, err, sizeof(err)) != 0);
    return 0;
}

static int test_input_projection(void) {
    cJSON *params = cJSON_Parse(
        "{\"input\":["
        "{\"type\":\"text\",\"text\":\"first\"},"
        "{\"type\":\"skill\",\"name\":\"review\",\"path\":\"hola://skills/review\"},"
        "{\"type\":\"localImage\",\"path\":\"/tmp/a.png\"},"
        "{\"type\":\"text\",\"text\":\"second\"}"
        "]}");
    CHECK(params != NULL);
    char *text = hola_app_extract_input_text(params);
    CHECK(text != NULL);
    CHECK(strcmp(text, "first\n[skill: review (hola://skills/review)]\n[image attached: a.png]\nsecond") == 0);
    free(text);
    cJSON_Delete(params);
    return 0;
}

static const char PNG_B64[] =
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==";

static int write_file(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t put = fwrite(data, 1, n, f);
    fclose(f);
    return put == n ? 0 : -1;
}

static int test_input_images(void) {
    char url[512];
    snprintf(url, sizeof(url), "{\"type\":\"image\",\"url\":\"data:image/png;base64,%s\"}", PNG_B64);
    char json[1024];
    snprintf(json, sizeof(json), "{\"input\":[{\"type\":\"text\",\"text\":\"look\"},%s]}", url);
    cJSON *params = cJSON_Parse(json);
    CHECK(params != NULL);

    char *text = hola_app_extract_input_text(params);
    CHECK(text != NULL);
    CHECK(strcmp(text, "look\n[image attached: pasted image]") == 0);
    free(text);

    hola_message_t *msg = hola_message_new(HOLA_ROLE_USER, NULL);
    char err[160] = "";
    CHECK(msg != NULL);
    CHECK(hola_app_extract_input_images(params, msg, err, sizeof(err)) == 0);
    CHECK(msg->image_count == 1);
    CHECK(strcmp(msg->images[0].mime, "image/png") == 0);
    CHECK(strcmp(msg->images[0].data_b64, PNG_B64) == 0);
    hola_message_free(msg);
    cJSON_Delete(params);

    params = cJSON_Parse("{\"input\":[{\"type\":\"image\",\"url\":\"https://example.com/a.png\"}]}");
    text = hola_app_extract_input_text(params);
    CHECK(strcmp(text, "[image not loaded: remote URLs are not fetched]") == 0);
    free(text);
    msg = hola_message_new(HOLA_ROLE_USER, NULL);
    CHECK(hola_app_extract_input_images(params, msg, err, sizeof(err)) == 0);
    CHECK(msg->image_count == 0);
    hola_message_free(msg);
    cJSON_Delete(params);

    char png_path[] = "/tmp/hola-app-test-XXXXXX.png";
    int fd = mkstemps(png_path, 4);
    CHECK(fd >= 0);
    close(fd);
    unsigned char png[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 0};
    CHECK(write_file(png_path, png, sizeof(png)) == 0);
    snprintf(json, sizeof(json), "{\"input\":[{\"type\":\"localImage\",\"path\":\"%s\"}]}", png_path);
    params = cJSON_Parse(json);
    msg = hola_message_new(HOLA_ROLE_USER, NULL);
    CHECK(hola_app_extract_input_images(params, msg, err, sizeof(err)) == 0);
    CHECK(msg->image_count == 1);
    CHECK(strcmp(msg->images[0].mime, "image/png") == 0);
    CHECK(strncmp(msg->images[0].data_b64, "iVBORw0KGgo", 11) == 0);
    hola_message_free(msg);
    cJSON_Delete(params);

    char txt_path[] = "/tmp/hola-app-test-XXXXXX.txt";
    fd = mkstemps(txt_path, 4);
    CHECK(fd >= 0);
    close(fd);
    CHECK(write_file(txt_path, "not an image\n", 13) == 0);
    snprintf(json, sizeof(json), "{\"input\":[{\"type\":\"localImage\",\"path\":\"%s\"}]}", txt_path);
    params = cJSON_Parse(json);
    msg = hola_message_new(HOLA_ROLE_USER, NULL);
    CHECK(hola_app_extract_input_images(params, msg, err, sizeof(err)) != 0);
    CHECK(strstr(err, "png, jpeg, gif or webp") != NULL);
    hola_message_free(msg);
    cJSON_Delete(params);

    params = cJSON_Parse("{\"input\":[{\"type\":\"localImage\",\"path\":\"a.png\"}]}");
    msg = hola_message_new(HOLA_ROLE_USER, NULL);
    CHECK(hola_app_extract_input_images(params, msg, err, sizeof(err)) != 0);
    hola_message_free(msg);
    cJSON_Delete(params);

    unlink(png_path);
    unlink(txt_path);
    return 0;
}

static int test_envelopes(void) {
    cJSON *id = cJSON_CreateString("req-1");
    cJSON *payload = cJSON_CreateObject();
    cJSON_AddBoolToObject(payload, "ok", 1);
    cJSON *response = hola_app_rpc_result(id, payload);
    CHECK(response != NULL);
    cJSON *rid = cJSON_GetObjectItemCaseSensitive(response, "id");
    cJSON *result = cJSON_GetObjectItemCaseSensitive(response, "result");
    CHECK(cJSON_IsString(rid) && strcmp(rid->valuestring, "req-1") == 0);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(result, "ok")));
    cJSON_Delete(response);

    cJSON *error = hola_app_rpc_error(id, -32601, "missing");
    CHECK(cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(error, "error")));
    CHECK(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(error, "error"), "code")->valueint == -32601);
    cJSON_Delete(error);

    cJSON *notification = hola_app_notification("turn/started", cJSON_CreateObject());
    CHECK(strcmp(cJSON_GetObjectItemCaseSensitive(
        notification, "method")->valuestring, "turn/started") == 0);
    cJSON_Delete(notification);
    cJSON_Delete(id);
    return 0;
}

static int test_token_usage_params(void) {
    cJSON *params = hola_app_token_usage_params("thread-1", 1000, 700, 50,
                                                400, 250, 10, 200000, 3);
    CHECK(params != NULL);
    cJSON *usage = cJSON_GetObjectItemCaseSensitive(params, "tokenUsage");
    CHECK(cJSON_IsObject(usage));
    cJSON *total = cJSON_GetObjectItemCaseSensitive(usage, "total");
    cJSON *last = cJSON_GetObjectItemCaseSensitive(usage, "last");
    CHECK(cJSON_IsObject(total) && cJSON_IsObject(last));

    CHECK(cJSON_GetObjectItemCaseSensitive(total, "cachedInputTokens")->valuedouble == 700);
    CHECK(cJSON_GetObjectItemCaseSensitive(last, "cachedInputTokens")->valuedouble == 250);
    CHECK(cJSON_GetObjectItemCaseSensitive(total, "inputTokens")->valuedouble == 1000);
    CHECK(cJSON_GetObjectItemCaseSensitive(last, "inputTokens")->valuedouble == 400);
    CHECK(cJSON_GetObjectItemCaseSensitive(usage, "providerCalls")->valuedouble == 3);
    cJSON_Delete(params);
    return 0;
}

int main(void) {
    if (test_parse_request() != 0) return 1;
    if (test_input_projection() != 0) return 1;
    if (test_input_images() != 0) return 1;
    if (test_envelopes() != 0) return 1;
    if (test_token_usage_params() != 0) return 1;
    puts("app_server_protocol: ok");
    return 0;
}
