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

#ifndef HOLA_HOST_CRON_H
#define HOLA_HOST_CRON_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint64_t minutes;
    uint32_t hours;
    uint32_t days;
    uint16_t months;
    uint8_t weekdays;
    int days_any;
    int weekdays_any;
} hola_cron_t;

int hola_cron_parse(const char *expr, hola_cron_t *out, char *err, size_t errcap);

int hola_cron_valid_timezone(const char *tz);

int hola_cron_next(const hola_cron_t *c, const char *tz, long long after_ms, long long *next_ms);

long long hola_host_now_ms(void);

int hola_host_iso_ms(long long ms, char *out, size_t cap);

int hola_host_parse_iso_ms(const char *s, long long *ms);

#ifdef __cplusplus
}
#endif
#endif
