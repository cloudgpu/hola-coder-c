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
#include "hola/command_safety.h"
#include <stdlib.h>
#include <string.h>

TEST(safe_commands) {
    ASSERT_EQ(hola_command_classify("ls -la"), HOLA_RISK_SAFE);
    ASSERT_EQ(hola_command_classify("pwd"), HOLA_RISK_SAFE);
    ASSERT_EQ(hola_command_classify("cat README.md"), HOLA_RISK_SAFE);
    ASSERT_EQ(hola_command_classify("git status"), HOLA_RISK_SAFE);
    ASSERT_EQ(hola_command_classify("git diff"), HOLA_RISK_SAFE);
    ASSERT_EQ(hola_command_classify("docker ps"), HOLA_RISK_SAFE);
    ASSERT_EQ(hola_command_classify("kubectl get pods"), HOLA_RISK_SAFE);
}

TEST(low_risk_build_commands) {
    ASSERT_EQ(hola_command_classify("make"), HOLA_RISK_LOW);
    ASSERT_EQ(hola_command_classify("npm test"), HOLA_RISK_LOW);
    ASSERT_EQ(hola_command_classify("cargo build"), HOLA_RISK_LOW);
    ASSERT_EQ(hola_command_classify("python script.py"), HOLA_RISK_LOW);
}

TEST(medium_risk_commands) {
    ASSERT_EQ(hola_command_classify("cp a b"), HOLA_RISK_MEDIUM);
    ASSERT_EQ(hola_command_classify("mv a b"), HOLA_RISK_MEDIUM);
    ASSERT_EQ(hola_command_classify("rm file.txt"), HOLA_RISK_MEDIUM);
    ASSERT_EQ(hola_command_classify("chmod +x script.sh"), HOLA_RISK_MEDIUM);
    ASSERT_EQ(hola_command_classify("npm install"), HOLA_RISK_MEDIUM);
}

TEST(high_risk_commands) {
    ASSERT_EQ(hola_command_classify("sudo apt install foo"), HOLA_RISK_HIGH);
    ASSERT_EQ(hola_command_classify("rm -rf /tmp/old"), HOLA_RISK_HIGH);
    ASSERT_EQ(hola_command_classify("fdisk -l"), HOLA_RISK_HIGH);
}

TEST(dangerous_commands) {
    ASSERT_EQ(hola_command_classify("rm -rf /"), HOLA_RISK_DANGEROUS);
    ASSERT_EQ(hola_command_classify("rm -rf /*"), HOLA_RISK_DANGEROUS);
    ASSERT_EQ(hola_command_classify("rm --no-preserve-root -rf /"), HOLA_RISK_DANGEROUS);
    ASSERT_EQ(hola_command_classify("mkfs.ext4 /dev/sda1"), HOLA_RISK_DANGEROUS);
    ASSERT_EQ(hola_command_classify("dd if=/dev/zero of=/dev/sda"), HOLA_RISK_DANGEROUS);
    ASSERT_EQ(hola_command_classify("userdel root"), HOLA_RISK_DANGEROUS);
}

TEST(secret_redaction) {
    char *out = hola_command_redact_secrets("curl -H 'Authorization: Bearer sk-12345secret'");
    ASSERT_NOT_NULL(out);
    ASSERT_TRUE(strstr(out, "sk-12345secret") == NULL);
    ASSERT_TRUE(strstr(out, "[REDACTED]") != NULL);
    free(out);

    out = hola_command_redact_secrets("api_key=ghp_abcdef123");
    ASSERT_NOT_NULL(out);
    ASSERT_TRUE(strstr(out, "ghp_abcdef123") == NULL);
    free(out);
}

TEST(shell_quote) {
    char *q = hola_shell_quote("hello world");
    ASSERT_STREQ(q, "'hello world'");
    free(q);

    q = hola_shell_quote("it's ok");
    ASSERT_TRUE(strstr(q, "'it'\\''s ok'") != NULL);
    free(q);
}

int main(void) {
    RUN_TEST(safe_commands);
    RUN_TEST(low_risk_build_commands);
    RUN_TEST(medium_risk_commands);
    RUN_TEST(high_risk_commands);
    RUN_TEST(dangerous_commands);
    RUN_TEST(secret_redaction);
    RUN_TEST(shell_quote);
    return REPORT();
}
