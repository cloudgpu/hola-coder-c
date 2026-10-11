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

#include "hola/error_classifier.h"
#include "test_framework.h"

#include <string.h>

TEST(names) {
    ASSERT_STREQ(hola_error_category_name(HOLA_ERR_OK), "ok");
    ASSERT_STREQ(hola_error_category_name(HOLA_ERR_RATE_LIMIT), "rate_limit");
    ASSERT_STREQ(hola_error_category_name(HOLA_ERR_CONTEXT_OVERFLOW), "context_overflow");
    ASSERT_STREQ(hola_error_category_name(HOLA_ERR_AUTH), "auth");
    ASSERT_STREQ(hola_error_category_name(HOLA_ERR_UNKNOWN), "unknown");
}

TEST(classify_429) {
    hola_error_category_t c = hola_classify_error(429, "rate limited", "openai");
    ASSERT_TRUE(c == HOLA_ERR_RATE_LIMIT);

    c = hola_classify_error(429, "billing quota exceeded", "x");
    ASSERT_TRUE(c == HOLA_ERR_BILLING);

    c = hola_classify_error(429, "context length too long", "x");
    ASSERT_TRUE(c == HOLA_ERR_CONTEXT_OVERFLOW);
}

TEST(classify_context_window_400_as_overflow) {
    const char *meta = "{\"error\":{\"message\":\"The input (1034629 tokens) plus the requested output (32768 tokens) "
                       "exceeds the model's context window of 1048576 tokens. Reduce the input or the maximum output tokens.\"}}";
    ASSERT_TRUE(hola_classify_error(400, meta, "meta") == HOLA_ERR_CONTEXT_OVERFLOW);
    ASSERT_TRUE(hola_classify_error(400, "{\"error\":{\"code\":\"context_length_exceeded\"}}", "openai") == HOLA_ERR_CONTEXT_OVERFLOW);
    ASSERT_TRUE(hola_recommend_recovery(hola_classify_error(400, meta, "meta")) == HOLA_RECOVER_COMPRESS);
}

TEST(classify_402_is_a_billing_stop) {
    ASSERT_TRUE(hola_classify_error(402, "{\"error\":\"Not enough credits\"}", "cloudgpu") == HOLA_ERR_BILLING);
    ASSERT_TRUE(hola_classify_error(402, "", "x") == HOLA_ERR_BILLING);
    ASSERT_TRUE(hola_recommend_recovery(hola_classify_error(402, "", "x")) == HOLA_RECOVER_ABORT);
}

TEST(classify_4xx_auth) {
    ASSERT_TRUE(hola_classify_error(401, "", "p") == HOLA_ERR_AUTH);
    ASSERT_TRUE(hola_classify_error(403, "model not available", "p") == HOLA_ERR_UNAUTHORIZED_MODEL);
}

TEST(classify_network) {
    ASSERT_TRUE(hola_classify_error(0, "connection refused", "p") == HOLA_ERR_NETWORK);

    ASSERT_TRUE(hola_classify_error(504, "timeout", "p") == HOLA_ERR_OVERLOADED);
}

TEST(recovery) {
    ASSERT_TRUE(hola_recommend_recovery(HOLA_ERR_RATE_LIMIT) == HOLA_RECOVER_FALLBACK);
    ASSERT_TRUE(hola_recommend_recovery(HOLA_ERR_CONTEXT_OVERFLOW) == HOLA_RECOVER_COMPRESS);
    ASSERT_TRUE(hola_recommend_recovery(HOLA_ERR_AUTH) == HOLA_RECOVER_REFRESH_AUTH);
    ASSERT_TRUE(hola_recommend_recovery(HOLA_ERR_BILLING) == HOLA_RECOVER_ABORT);
    ASSERT_TRUE(hola_recommend_recovery(HOLA_ERR_NETWORK) == HOLA_RECOVER_RETRY);
    ASSERT_TRUE(hola_recommend_recovery(HOLA_ERR_UNKNOWN) == HOLA_RECOVER_RETRY);
}

TEST(classify_images_unsupported) {

    hola_error_category_t c = hola_classify_error(400,
        "{\"error\":\"this model does not support image input\"}", "openai");
    ASSERT_TRUE(c == HOLA_ERR_IMAGES_UNSUPPORTED);
    ASSERT_TRUE(hola_classify_error(422, "vision is not enabled", "p") == HOLA_ERR_IMAGES_UNSUPPORTED);
    ASSERT_TRUE(hola_classify_error(400, "multimodal input rejected", "p") == HOLA_ERR_IMAGES_UNSUPPORTED);
    ASSERT_TRUE(hola_classify_error(400, "invalid content type", "p") == HOLA_ERR_IMAGES_UNSUPPORTED);
    ASSERT_TRUE(hola_recommend_recovery(HOLA_ERR_IMAGES_UNSUPPORTED) == HOLA_RECOVER_ABORT);
    ASSERT_STREQ(hola_error_category_name(HOLA_ERR_IMAGES_UNSUPPORTED), "images_unsupported");

    ASSERT_TRUE(hola_classify_error(400, "image is too large", "p") == HOLA_ERR_IMAGE_TOO_LARGE);
    ASSERT_TRUE(hola_classify_error(400, "bad json", "p") == HOLA_ERR_UNKNOWN);

    ASSERT_TRUE(hola_classify_error(400, "The image length and width do not meet the model restrictions", "p") == HOLA_ERR_IMAGE_TOO_LARGE);
    ASSERT_TRUE(hola_classify_error(400, "{\"error\":{\"code\":\"invalid_image\",\"message\":\"The image was rejected: it must be larger than 10x10 pixels\"}}", "p") == HOLA_ERR_IMAGE_TOO_LARGE);
    ASSERT_TRUE(hola_classify_error(500, "vision", "p") == HOLA_ERR_OVERLOADED);
}

int main(void) {
    RUN_TEST(names);
    RUN_TEST(classify_images_unsupported);
    RUN_TEST(classify_429);
    RUN_TEST(classify_context_window_400_as_overflow);
    RUN_TEST(classify_402_is_a_billing_stop);
    RUN_TEST(classify_4xx_auth);
    RUN_TEST(classify_network);
    RUN_TEST(recovery);
    return REPORT();
}
