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

#include "host_relay.h"

#include "host_b64.h"
#include "host_relay_internal.h"
#include "host_ws.h"

#include "cJSON.h"

#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define HANDSHAKE_TIMEOUT_MS 15000
#define POLL_MS 250
#define MAX_BAD_FRAMES 5
#define MAX_QUEUED_BYTES (64u * 1024u * 1024u)

#define DEFAULT_PING_MS 25000
#define DEFAULT_DEAD_MS 70000

typedef struct outmsg {
    struct outmsg *next;
    uint8_t *data;
    size_t len;
    int binary;
} outmsg_t;

struct hola_host_conn {
    hola_host_relay_t *relay;
    char id[96];
    pthread_t thread;
    atomic_int done;
    atomic_int closing;
    atomic_int open;
    int binary;
    uint8_t key[HOLA_HOST_KEY_LEN];
    void *data;
    int wake[2];
    pthread_mutex_t out_mu;
    outmsg_t *out_head, *out_tail;
    size_t out_bytes;
    struct hola_host_conn *next;
};

struct hola_host_relay {
    hola_host_relay_config_t cfg;
    char *endpoint, *server_id;
    pthread_t control;
    atomic_int stop;
    pthread_mutex_t mu;
    struct hola_host_conn *conns;
    int ping_ms, dead_ms;
};

static long long mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void relay_log(const char *fmt, ...) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    time_t t = ts.tv_sec;
    struct tm tm;
    char stamp[32];
    gmtime_r(&t, &tm);
    strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%SZ", &tm);
    fprintf(stderr, "[hola-host] %s ", stamp);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static int env_ms(const char *name, int def) {
    const char *s = getenv(name);
    if (!s || !*s) return def;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || *end || v < 50 || v > INT_MAX) return def;
    return (int)v;
}

static int link_dead(const hola_host_relay_t *r, hola_host_ws_t *ws, long long *last_ping, long long *idle_ms) {
    long long idle = hola_host_ws_idle_ms(ws);
    *idle_ms = idle;
    if (idle > r->dead_ms) return 1;
    long long now = mono_ms();
    if (idle >= r->ping_ms && (*last_ping < 0 || now - *last_ping >= r->ping_ms)) {
        (void)hola_host_ws_ping(ws);
        *last_ping = now;
    }
    return 0;
}

static int sleep_ms_interruptible(atomic_int *stop, int ms) {
    while (ms > 0 && !atomic_load(stop)) {
        int step = ms > 100 ? 100 : ms;
        struct timespec ts = {0, step * 1000000L};
        nanosleep(&ts, NULL);
        ms -= step;
    }
    return atomic_load(stop);
}

static void put_encoded(char *out, size_t *o, const char *s) {
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
            c == '_' || c == '~')
            out[(*o)++] = (char)c;
        else
            *o += (size_t)sprintf(out + *o, "%%%02X", c);
    }
}

char *hola_host_relay_url(const char *endpoint, int use_tls, const char *server_id, const char *connection_id) {
    if (!endpoint || !*endpoint || !server_id || !*server_id) return NULL;
    size_t cap = strlen(endpoint) + 3 * (strlen(server_id) + (connection_id ? strlen(connection_id) : 0)) + 96;
    char *u = malloc(cap);
    if (!u) return NULL;
    size_t o = (size_t)sprintf(u, "%s://%s/ws?serverId=", use_tls ? "wss" : "ws", endpoint);
    put_encoded(u, &o, server_id);
    o += (size_t)sprintf(u + o, "&role=server&v=2");
    if (connection_id && *connection_id) {
        o += (size_t)sprintf(u + o, "&connectionId=");
        put_encoded(u, &o, connection_id);
    }
    u[o] = '\0';
    return u;
}

int hola_host_relay_backoff_ms(int attempt) {
    if (attempt < 1) attempt = 1;
    long ms = 1000L * attempt;
    return ms > 30000 ? 30000 : (int)ms;
}

const char *hola_host_conn_id(hola_host_conn_t *c) { return c ? c->id : NULL; }
void hola_host_conn_set_data(hola_host_conn_t *c, void *data) { if (c) c->data = data; }
void *hola_host_conn_data(hola_host_conn_t *c) { return c ? c->data : NULL; }

static int enqueue(hola_host_conn_t *c, uint8_t *data, size_t len, int binary) {
    outmsg_t *m = malloc(sizeof *m);
    if (!m) { free(data); return -1; }
    m->next = NULL;
    m->data = data;
    m->len = len;
    m->binary = binary;
    pthread_mutex_lock(&c->out_mu);
    if (c->out_bytes + len > MAX_QUEUED_BYTES) {
        pthread_mutex_unlock(&c->out_mu);
        free(data);
        free(m);
        return -1;
    }
    if (c->out_tail) c->out_tail->next = m; else c->out_head = m;
    c->out_tail = m;
    c->out_bytes += len;
    pthread_mutex_unlock(&c->out_mu);
    char b = 1;
    (void)!write(c->wake[1], &b, 1);
    return 0;
}

static int send_sealed(hola_host_conn_t *c, const uint8_t *data, size_t len) {
    if (!c || (!data && len) || !atomic_load(&c->open) || atomic_load(&c->closing)) return -1;
    uint8_t *sealed = NULL;
    size_t n = 0;
    if (hola_host_seal(c->key, data, len, &sealed, &n) != 0) return -1;
    if (c->binary) return enqueue(c, sealed, n, 1);
    char *b64 = hola_host_b64_encode(sealed, n);
    free(sealed);
    if (!b64) return -1;
    return enqueue(c, (uint8_t *)b64, strlen(b64), 0);
}

int hola_host_conn_send(hola_host_conn_t *c, const char *text, size_t len) {
    return send_sealed(c, (const uint8_t *)text, len);
}

int hola_host_conn_can_binary(hola_host_conn_t *c) { return c && c->binary ? 1 : 0; }

int hola_host_conn_send_binary(hola_host_conn_t *c, const uint8_t *data, size_t len) {
    return c && c->binary ? send_sealed(c, data, len) : -1;
}

static int drain_queue(hola_host_conn_t *c, hola_host_ws_t *ws) {
    for (;;) {
        pthread_mutex_lock(&c->out_mu);
        outmsg_t *m = c->out_head;
        if (m) {
            c->out_head = m->next;
            if (!c->out_head) c->out_tail = NULL;
            c->out_bytes -= m->len;
        }
        pthread_mutex_unlock(&c->out_mu);
        if (!m) return 0;
        int rc = m->binary ? hola_host_ws_send_binary(ws, m->data, m->len)
                           : hola_host_ws_send_text(ws, (const char *)m->data, m->len);
        free(m->data);
        free(m);
        if (rc != 0) return -1;
    }
}

static void free_queue(hola_host_conn_t *c) {
    outmsg_t *m = c->out_head;
    while (m) {
        outmsg_t *n = m->next;
        free(m->data);
        free(m);
        m = n;
    }
    c->out_head = c->out_tail = NULL;
}

static int send_ready(hola_host_ws_t *ws, int binary) {
    const char *plain = "{\"type\":\"e2ee_ready\"}";
    const char *cap = "{\"type\":\"e2ee_ready\",\"capabilities\":{\"binaryCiphertext\":true}}";
    const char *s = binary ? cap : plain;
    return hola_host_ws_send_text(ws, s, strlen(s));
}

static int parse_hello(const char *text, uint8_t key[HOLA_HOST_KEY_LEN], int *binary) {
    cJSON *j = cJSON_Parse(text);
    if (!j) return -1;
    int rc = -1;
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(j, "type");
    const cJSON *k = cJSON_GetObjectItemCaseSensitive(j, "key");
    if (cJSON_IsString(type) && strcmp(type->valuestring, "e2ee_hello") == 0 && cJSON_IsString(k)) {
        size_t n = 0;
        uint8_t *raw = hola_host_b64_decode_strict(k->valuestring, &n);
        if (raw && n == HOLA_HOST_KEY_LEN) {
            memcpy(key, raw, n);
            const cJSON *caps = cJSON_GetObjectItemCaseSensitive(j, "capabilities");
            const cJSON *bc = caps ? cJSON_GetObjectItemCaseSensitive(caps, "binaryCiphertext") : NULL;
            *binary = cJSON_IsTrue(bc) ? 1 : 0;
            rc = 0;
        }
        free(raw);
    }
    cJSON_Delete(j);
    return rc;
}

static int handshake(hola_host_conn_t *c, hola_host_ws_t *ws) {
    hola_host_relay_t *r = c->relay;
    int waited = 0;
    while (waited < HANDSHAKE_TIMEOUT_MS && !atomic_load(&c->closing) && !atomic_load(&r->stop)) {
        hola_host_ws_msg_t m;
        hola_host_ws_recv(ws, POLL_MS, &m);
        if (m.kind == HOLA_HOST_WS_TIMEOUT) { waited += POLL_MS; continue; }
        if (m.kind != HOLA_HOST_WS_TEXT) { free(m.data); return -1; }
        uint8_t peer[HOLA_HOST_KEY_LEN];
        int binary = 0;
        int ok = parse_hello((const char *)m.data, peer, &binary) == 0;
        free(m.data);
        if (!ok) return -1;
        uint8_t shared[HOLA_HOST_KEY_LEN];
        if (hola_host_shared_key(shared, r->cfg.keypair.sec, peer) != 0) return -1;
        memcpy(c->key, shared, sizeof shared);
        c->binary = binary;
        return send_ready(ws, binary);
    }
    return -1;
}

static int on_frame(hola_host_conn_t *c, hola_host_ws_t *ws, const hola_host_ws_msg_t *m) {
    hola_host_relay_t *r = c->relay;
    const uint8_t *cipher = m->data;
    size_t clen = m->len;
    uint8_t *decoded = NULL;
    if (m->kind == HOLA_HOST_WS_TEXT) {
        if (m->len && m->data[0] == '{') {
            uint8_t peer[HOLA_HOST_KEY_LEN];
            int binary = 0;
            if (parse_hello((const char *)m->data, peer, &binary) == 0) {
                uint8_t again[HOLA_HOST_KEY_LEN];
                if (hola_host_shared_key(again, r->cfg.keypair.sec, peer) == 0 && memcmp(again, c->key, sizeof again) == 0)
                    send_ready(ws, c->binary);
            }
            return 0;
        }
        decoded = hola_host_b64_decode((const char *)m->data, &clen);
        if (!decoded) return -1;
        cipher = decoded;
    }
    uint8_t *plain = NULL;
    size_t plen = 0;
    int rc = hola_host_open(c->key, cipher, clen, &plain, &plen);
    free(decoded);
    if (rc != 0) return -1;
    if (m->kind == HOLA_HOST_WS_BINARY) {
        if (r->cfg.on_binary) r->cfg.on_binary(c, plain, plen, r->cfg.user);
    } else if (r->cfg.on_message) {
        r->cfg.on_message(c, (const char *)plain, plen, r->cfg.user);
    }
    free(plain);
    return 1;
}

static void *conn_thread(void *arg) {
    hola_host_conn_t *c = arg;
    hola_host_relay_t *r = c->relay;
    char *url = hola_host_relay_url(r->endpoint, r->cfg.use_tls, r->server_id, c->id);
    hola_host_ws_t *ws = url ? hola_host_ws_connect(url, 15000) : NULL;
    free(url);
    int opened = 0;
    char why[48] = "closing";
    if (ws && handshake(c, ws) == 0) {
        atomic_store(&c->open, 1);
        opened = 1;
        relay_log("client %.8s connected", c->id);
        if (r->cfg.on_open) r->cfg.on_open(c, r->cfg.user);

        int bad = 0, alive = 1;
        long long last_ping = -1;
        while (alive && !atomic_load(&c->closing) && !atomic_load(&r->stop)) {
            struct pollfd p[2] = {{.fd = hola_host_ws_fd(ws), .events = POLLIN}, {.fd = c->wake[0], .events = POLLIN}};
            poll(p, 2, POLL_MS);
            if (p[1].revents & POLLIN) {
                char sink[64];
                (void)!read(c->wake[0], sink, sizeof sink);
            }
            if (drain_queue(c, ws) != 0) { snprintf(why, sizeof why, "error"); break; }

            for (;;) {
                hola_host_ws_msg_t m;
                hola_host_ws_recv(ws, 0, &m);
                if (m.kind == HOLA_HOST_WS_TIMEOUT) break;
                if (m.kind == HOLA_HOST_WS_TEXT || m.kind == HOLA_HOST_WS_BINARY) {
                    int f = on_frame(c, ws, &m);
                    free(m.data);
                    if (f < 0 && ++bad >= MAX_BAD_FRAMES) { snprintf(why, sizeof why, "error"); alive = 0; break; }
                    if (f > 0) bad = 0;
                    if (drain_queue(c, ws) != 0) { snprintf(why, sizeof why, "error"); alive = 0; break; }
                    continue;
                }
                if (m.kind == HOLA_HOST_WS_CLOSE) snprintf(why, sizeof why, "close %d", m.close_code);
                else snprintf(why, sizeof why, "error");
                free(m.data);
                alive = 0;
                break;
            }
            if (alive) {
                long long idle = 0;
                if (link_dead(r, ws, &last_ping, &idle)) {
                    snprintf(why, sizeof why, "silent for %llds", idle / 1000);
                    alive = 0;
                }
            }
        }
    }
    atomic_store(&c->open, 0);
    if (opened) relay_log("client %.8s disconnected (%s)", c->id, why);
    if (opened && r->cfg.on_close) r->cfg.on_close(c, r->cfg.user);
    hola_host_ws_close(ws);
    atomic_store(&c->done, 1);
    return NULL;
}

static void reap_locked(hola_host_relay_t *r) {
    hola_host_conn_t **pp = &r->conns;
    while (*pp) {
        hola_host_conn_t *c = *pp;
        if (atomic_load(&c->done)) {
            *pp = c->next;
            pthread_join(c->thread, NULL);
            free_queue(c);
            pthread_mutex_destroy(&c->out_mu);
            close(c->wake[0]);
            close(c->wake[1]);
            free(c);
        } else {
            pp = &c->next;
        }
    }
}

static void ensure_conn(hola_host_relay_t *r, const char *id) {
    if (!id || !*id || strlen(id) >= sizeof(((hola_host_conn_t *)0)->id)) return;
    pthread_mutex_lock(&r->mu);
    reap_locked(r);
    for (hola_host_conn_t *c = r->conns; c; c = c->next)
        if (strcmp(c->id, id) == 0) { pthread_mutex_unlock(&r->mu); return; }
    hola_host_conn_t *c = calloc(1, sizeof *c);
    if (c && pipe(c->wake) != 0) { free(c); c = NULL; }
    if (c) {
        c->relay = r;
        snprintf(c->id, sizeof c->id, "%s", id);
        pthread_mutex_init(&c->out_mu, NULL);
        if (pthread_create(&c->thread, NULL, conn_thread, c) == 0) {
            c->next = r->conns;
            r->conns = c;
        } else {
            pthread_mutex_destroy(&c->out_mu);
            close(c->wake[0]);
            close(c->wake[1]);
            free(c);
        }
    }
    pthread_mutex_unlock(&r->mu);
}

static void close_conn(hola_host_relay_t *r, const char *id) {
    pthread_mutex_lock(&r->mu);
    for (hola_host_conn_t *c = r->conns; c; c = c->next)
        if (strcmp(c->id, id) == 0) {
            atomic_store(&c->closing, 1);
            char b = 1;
            (void)!write(c->wake[1], &b, 1);
        }
    pthread_mutex_unlock(&r->mu);
}

static void handle_control(hola_host_relay_t *r, hola_host_ws_t *ws, const char *text) {
    cJSON *j = cJSON_Parse(text);
    if (!j) return;
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(j, "type");
    const char *t = cJSON_IsString(type) ? type->valuestring : "";
    if (strcmp(t, "ping") == 0) {
        char pong[64];
        snprintf(pong, sizeof pong, "{\"type\":\"pong\",\"ts\":%lld}", (long long)time(NULL) * 1000);
        hola_host_ws_send_text(ws, pong, strlen(pong));
    } else if (strcmp(t, "sync") == 0) {
        const cJSON *ids = cJSON_GetObjectItemCaseSensitive(j, "connectionIds");
        const cJSON *e;
        cJSON_ArrayForEach(e, ids) if (cJSON_IsString(e)) ensure_conn(r, e->valuestring);
    } else if (strcmp(t, "connected") == 0 || strcmp(t, "disconnected") == 0) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(j, "connectionId");
        if (cJSON_IsString(id)) {
            if (t[0] == 'c') ensure_conn(r, id->valuestring);
            else close_conn(r, id->valuestring);
        }
    }
    cJSON_Delete(j);
}

static void *control_thread(void *arg) {
    hola_host_relay_t *r = arg;
    int attempt = 0;
    int fails = 0;
    while (!atomic_load(&r->stop)) {
        char *url = hola_host_relay_url(r->endpoint, r->cfg.use_tls, r->server_id, NULL);
        hola_host_ws_t *ws = url ? hola_host_ws_connect(url, 15000) : NULL;
        free(url);
        if (!ws) {
            attempt++;
            fails++;
            int wait = hola_host_relay_backoff_ms(attempt);
            if (fails == 1 || fails % 10 == 0)
                relay_log("relay unreachable (attempt %d); retrying in %ds", fails, wait / 1000);
            if (sleep_ms_interruptible(&r->stop, wait)) break;
            continue;
        }
        if (fails) relay_log("relay connected (attempt %d)", fails + 1);
        else relay_log("relay connected");
        attempt = 0;
        fails = 0;
        char why[48] = "stopped";
        long long last_ping = -1;
        for (;;) {
            if (atomic_load(&r->stop)) break;
            hola_host_ws_msg_t m;
            hola_host_ws_recv(ws, POLL_MS, &m);
            if (m.kind == HOLA_HOST_WS_TIMEOUT) {
                long long idle = 0;
                if (link_dead(r, ws, &last_ping, &idle)) {
                    snprintf(why, sizeof why, "silent for %llds", idle / 1000);
                    break;
                }
                continue;
            }
            if (m.kind == HOLA_HOST_WS_TEXT) { handle_control(r, ws, (const char *)m.data); free(m.data); continue; }
            if (m.kind == HOLA_HOST_WS_CLOSE) snprintf(why, sizeof why, "close %d", m.close_code);
            else snprintf(why, sizeof why, "error");
            free(m.data);
            if (m.kind != HOLA_HOST_WS_BINARY) break;
        }
        hola_host_ws_close(ws);
        if (!atomic_load(&r->stop)) {
            attempt = 1;
            int wait = hola_host_relay_backoff_ms(attempt);
            relay_log("relay disconnected (%s); reconnecting in %ds", why, wait / 1000);
            if (sleep_ms_interruptible(&r->stop, wait)) break;
        }
    }
    return NULL;
}

hola_host_relay_t *hola_host_relay_start(const hola_host_relay_config_t *cfg) {
    if (!cfg || !cfg->endpoint || !cfg->server_id) return NULL;
    hola_host_relay_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->cfg = *cfg;
    r->endpoint = strdup(cfg->endpoint);
    r->server_id = strdup(cfg->server_id);
    r->cfg.endpoint = r->endpoint;
    r->cfg.server_id = r->server_id;
    r->ping_ms = env_ms("HOLA_HOST_PING_MS", DEFAULT_PING_MS);
    r->dead_ms = env_ms("HOLA_HOST_DEAD_MS", DEFAULT_DEAD_MS);
    if (r->dead_ms <= r->ping_ms) { r->ping_ms = DEFAULT_PING_MS; r->dead_ms = DEFAULT_DEAD_MS; }
    pthread_mutex_init(&r->mu, NULL);
    if (!r->endpoint || !r->server_id || pthread_create(&r->control, NULL, control_thread, r) != 0) {
        free(r->endpoint);
        free(r->server_id);
        pthread_mutex_destroy(&r->mu);
        free(r);
        return NULL;
    }
    return r;
}

void hola_host_relay_stop(hola_host_relay_t *r) {
    if (!r) return;
    atomic_store(&r->stop, 1);
    pthread_join(r->control, NULL);
    pthread_mutex_lock(&r->mu);
    for (hola_host_conn_t *c = r->conns; c; c = c->next) {
        atomic_store(&c->closing, 1);
        char b = 1;
        (void)!write(c->wake[1], &b, 1);
    }
    pthread_mutex_unlock(&r->mu);
    for (;;) {
        pthread_mutex_lock(&r->mu);
        reap_locked(r);
        int left = r->conns != NULL;
        pthread_mutex_unlock(&r->mu);
        if (!left) break;
        struct timespec ts = {0, 20 * 1000000L};
        nanosleep(&ts, NULL);
    }
    pthread_mutex_destroy(&r->mu);
    free(r->endpoint);
    free(r->server_id);
    free(r);
}
