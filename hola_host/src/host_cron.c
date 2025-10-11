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

#include "host_cron.h"

#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define ZONEINFO "/usr/share/zoneinfo/"
#define HORIZON_SECONDS (40LL * 366 * 86400)

static pthread_mutex_t tz_mu = PTHREAD_MUTEX_INITIALIZER;

static int set_err(char *err, size_t cap, const char *msg) {
    if (err && cap) snprintf(err, cap, "%s", msg);
    return -1;
}

static int digits_value(const char *s, size_t n, int *out) {
    if (n == 0 || n > 4) return -1;
    int v = 0;
    for (size_t i = 0; i < n; i++) {
        if (!isdigit((unsigned char)s[i])) return -1;
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return 0;
}

typedef struct {
    const char *name;
    int min, max;
} field_t;

static int parse_field(const char *src, size_t n, const field_t *f, uint64_t *bits, char *err, size_t cap) {
    char buf[128], field_msg[64];
    snprintf(field_msg, sizeof field_msg, "Invalid cron %s field", f->name);
    if (n == 0 || n >= sizeof buf) return set_err(err, cap, field_msg);
    memcpy(buf, src, n);
    buf[n] = '\0';
    char msg[96];
    snprintf(msg, sizeof msg, "Invalid cron %s step", f->name);
    *bits = 0;
    for (char *part = buf;;) {
        char *comma = strchr(part, ',');
        if (comma) *comma = '\0';
        if (part[0] == '\0') return set_err(err, cap, field_msg);
        char *slash = strchr(part, '/');
        int step = 1;
        if (slash) {
            char *second = strchr(slash + 1, '/');
            if (second) return set_err(err, cap, msg);
            if (digits_value(slash + 1, strlen(slash + 1), &step) != 0 || step <= 0) return set_err(err, cap, msg);
            if (slash[1] == '0') return set_err(err, cap, msg);
            *slash = '\0';
        }
        int lo, hi;
        if (strcmp(part, "*") == 0) {
            lo = f->min;
            hi = f->max;
        } else {
            char *dash = strchr(part, '-');
            if (dash) {
                int a, b;
                if (digits_value(part, (size_t)(dash - part), &a) != 0 || digits_value(dash + 1, strlen(dash + 1), &b) != 0) {
                    snprintf(msg, sizeof msg, "Invalid cron %s value", f->name);
                    return set_err(err, cap, msg);
                }
                if (a > b || a < f->min || b > f->max) {
                    snprintf(msg, sizeof msg, "Invalid cron %s range", f->name);
                    return set_err(err, cap, msg);
                }
                lo = a;
                hi = b;
            } else {
                int v;
                if (digits_value(part, strlen(part), &v) != 0 || v < f->min || v > f->max) {
                    snprintf(msg, sizeof msg, "Invalid cron %s value", f->name);
                    return set_err(err, cap, msg);
                }
                lo = hi = v;
            }
        }
        for (int v = lo; v <= hi; v += step) *bits |= (uint64_t)1 << v;
        if (!comma) break;
        part = comma + 1;
    }
    return 0;
}

int hola_cron_parse(const char *expr, hola_cron_t *out, char *err, size_t errcap) {
    static const field_t fields[5] = {
        {"minute", 0, 59}, {"hour", 0, 23}, {"day-of-month", 1, 31}, {"month", 1, 12}, {"day-of-week", 0, 6}};
    uint64_t bits[5];
    const char *p = expr ? expr : "";
    const char *starts[5], *ends[5];
    int nf = 0;

    while (*p) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;
        if (nf == 5) return set_err(err, errcap, "Cron expressions must have 5 fields");
        starts[nf] = p;
        while (*p && !isspace((unsigned char)*p)) p++;
        ends[nf++] = p;
    }
    if (nf != 5) return set_err(err, errcap, "Cron expressions must have 5 fields");
    for (int i = 0; i < 5; i++)
        if (parse_field(starts[i], (size_t)(ends[i] - starts[i]), &fields[i], &bits[i], err, errcap) != 0) return -1;

    memset(out, 0, sizeof *out);
    out->minutes = bits[0];
    out->hours = (uint32_t)bits[1];
    out->days = (uint32_t)bits[2];
    out->months = (uint16_t)bits[3];
    out->weekdays = (uint8_t)bits[4];
    out->days_any = *starts[2] == '*';
    out->weekdays_any = *starts[4] == '*';
    return 0;
}

int hola_cron_valid_timezone(const char *tz) {
    char path[512];
    if (!tz || !*tz) return 0;
    if (strcmp(tz, "UTC") == 0) return 1;
    if (tz[0] == '/' || strstr(tz, "..") || strlen(tz) > 200) return 0;
    snprintf(path, sizeof path, "%s%s", ZONEINFO, tz);
    return access(path, R_OK) == 0;
}

static long zone_offset(const char *tz, time_t t) {
    struct tm tm;
    if (!tz) {
        localtime_r(&t, &tm);
        return (long)tm.tm_gmtoff;
    }
    pthread_mutex_lock(&tz_mu);
    char *old = getenv("TZ") ? strdup(getenv("TZ")) : NULL;
    setenv("TZ", tz, 1);
    tzset();
    localtime_r(&t, &tm);
    if (old) setenv("TZ", old, 1);
    else unsetenv("TZ");
    tzset();
    pthread_mutex_unlock(&tz_mu);
    free(old);
    return (long)tm.tm_gmtoff;
}

static int wall_to_instant(const char *tz, long long w, long long after_ms, long long *u_out) {
    long offs[2];
    offs[0] = zone_offset(tz, (time_t)(w - 86400));
    offs[1] = zone_offset(tz, (time_t)(w + 86400));
    int have = 0;
    long long best = 0;
    for (int k = 0; k < 2; k++) {
        long long u = w - offs[k];
        if (zone_offset(tz, (time_t)u) != offs[k]) continue;
        if (u * 1000 <= after_ms) continue;
        if (!have || u < best) best = u;
        have = 1;
    }
    if (!have) {
        long long u = w - offs[0];
        if (u * 1000 <= after_ms) return -1;
        best = u;
    }
    *u_out = best;
    return 0;
}

static int day_matches(const hola_cron_t *c, const struct tm *tm) {
    int dom = (c->days >> tm->tm_mday) & 1;
    int dow = (c->weekdays >> tm->tm_wday) & 1;
    if (!c->days_any && !c->weekdays_any) return dom || dow;
    return dom && dow;
}

int hola_cron_next(const hola_cron_t *c, const char *tz, long long after_ms, long long *next_ms) {
    if (!c || !next_ms || after_ms < 0) return -1;
    time_t after_s = (time_t)(after_ms / 1000);
    long long wall = (long long)after_s + zone_offset(tz, after_s);
    long long w = (wall / 60 + 1) * 60;
    long long limit = wall + HORIZON_SECONDS;

    for (long guard = 0; w <= limit && guard < 10000000; guard++) {
        time_t tt = (time_t)w;
        struct tm tm;
        gmtime_r(&tt, &tm);
        if (!((c->months >> (tm.tm_mon + 1)) & 1)) {
            struct tm n = tm;
            n.tm_mon += 1;
            n.tm_mday = 1;
            n.tm_hour = n.tm_min = n.tm_sec = 0;
            n.tm_isdst = 0;
            w = (long long)timegm(&n);
            continue;
        }
        if (!day_matches(c, &tm)) {
            w = (w / 86400 + 1) * 86400;
            continue;
        }
        if (!((c->hours >> tm.tm_hour) & 1)) {
            w = (w / 3600 + 1) * 3600;
            continue;
        }
        if (!((c->minutes >> tm.tm_min) & 1)) {
            w += 60;
            continue;
        }
        long long u;
        if (wall_to_instant(tz, w, after_ms, &u) == 0) {
            *next_ms = u * 1000;
            return 0;
        }
        w += 60;
    }
    return -1;
}

long long hola_host_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int hola_host_iso_ms(long long ms, char *out, size_t cap) {
    long long secs = ms >= 0 ? ms / 1000 : -((-ms + 999) / 1000);
    long long frac = ms - secs * 1000;
    time_t t = (time_t)secs;
    struct tm tm;
    if (cap < 25) return -1;
    gmtime_r(&t, &tm);
    if (strftime(out, cap, "%Y-%m-%dT%H:%M:%S", &tm) != 19) return -1;
    snprintf(out + 19, cap - 19, ".%03lldZ", frac);
    return 0;
}

int hola_host_parse_iso_ms(const char *s, long long *ms) {
    int y, mo, d, h, mi, sec, n = 0, oh = 0, om = 0, sign = 0;
    long long frac = 0;
    if (!s || sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d%n", &y, &mo, &d, &h, &mi, &sec, &n) != 6 || n == 0) return -1;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || sec > 60) return -1;
    const char *p = s + n;
    if (*p == '.') {
        int digits = 0;
        p++;
        while (isdigit((unsigned char)*p)) {
            if (digits < 3) frac = frac * 10 + (*p - '0');
            digits++;
            p++;
        }
        if (digits == 0) return -1;
        for (int k = digits < 3 ? digits : 3; k < 3; k++) frac *= 10;
    }
    if (*p == 'Z' && p[1] == '\0') sign = 0;
    else if ((*p == '+' || *p == '-') && sscanf(p + 1, "%2d:%2d%n", &oh, &om, &n) == 2 && p[1 + n] == '\0') sign = *p == '+' ? 1 : -1;
    else return -1;

    struct tm tm;
    memset(&tm, 0, sizeof tm);
    tm.tm_year = y - 1900;
    tm.tm_mon = mo - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_sec = sec;
    long long secs = (long long)timegm(&tm) - sign * (oh * 3600LL + om * 60LL);
    *ms = secs * 1000 + frac;
    return 0;
}
