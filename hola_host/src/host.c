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

#include "hola/host.h"

#include "host_b64.h"
#include "host_crypto.h"
#include "host_fs.h"
#include "host_home.h"
#include "host_policy.h"
#include "host_relay.h"
#include "host_session.h"
#include "host_agents.h"
#include "host_schedules.h"
#include "host_session_internal.h"
#include "host_store.h"

#include "cJSON.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define HOLA_HOST_DEFAULT_RELAY "relay.cloudgpu.io:443"
#define HOLA_HOST_DEFAULT_APP "https://workspace.cloudgpu.io"
#define HOLA_HOST_DEFAULT_VERSION "0.0.0"
#define HOLA_HOST_SID_LEN 12

static const char SID_ALPHABET[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

struct hola_host {
    char *home_dir;
    char *relay_endpoint;
    int relay_use_tls;
    char *app_base_url;
    char *hostname;
    char *version;
    char *server_id;
    char *pairing_url;
    char *pub_b64;
    hola_host_keypair_t keypair;
    hola_host_relay_t *relay;
    hola_host_store_t *store;
    hola_host_agents_t *agents;
    const char *const *agent_argv;
    char **agent_env;
    hola_host_policy_t *policy;
    char state_path[1100], agent_dir[1100];
    pthread_mutex_t lock;
};

typedef struct {
    hola_host_session_t *session;
    hola_host_conn_t *conn;
    int dead;
} hola_host_binding_t;

static char *hola_host_dup(const char *v, const char *dflt)
{
    const char *s = v ? v : dflt;
    size_t n = strlen(s) + 1;
    char *c = malloc(n);

    if (c)
        memcpy(c, s, n);
    return c;
}

static int hola_host_write_file(const char *dir, const char *name, const char *content)
{
    char dst[PATH_MAX];

    if (snprintf(dst, sizeof dst, "%s/%s", dir, name) >= (int)sizeof dst)
        return -1;
    return hola_host_fs_write_atomic(dst, content, strlen(content), 0600);
}

static char *hola_host_read_file(const char *dir, const char *name)
{
    char dst[PATH_MAX];

    if (snprintf(dst, sizeof dst, "%s/%s", dir, name) >= (int)sizeof dst)
        return NULL;
    return hola_host_fs_read_path(dst);
}

static int hola_host_sid_valid(const char *s)
{
    size_t i;

    if (!s || strncmp(s, "srv_", 4) != 0)
        return 0;
    if (strlen(s) != 4 + HOLA_HOST_SID_LEN)
        return 0;
    for (i = 0; i < HOLA_HOST_SID_LEN; i++) {
        char c = s[4 + i];

        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
              || (c >= '0' && c <= '9') || c == '-' || c == '_'))
            return 0;
    }
    return 1;
}

static char *hola_host_make_sid(void)
{
    unsigned char r[HOLA_HOST_SID_LEN];
    char *s;
    size_t i;

    if (hola_host_random(r, sizeof r) != 0)
        return NULL;
    s = malloc(4 + HOLA_HOST_SID_LEN + 2);
    if (!s)
        return NULL;
    memcpy(s, "srv_", 4);
    for (i = 0; i < HOLA_HOST_SID_LEN; i++)
        s[4 + i] = SID_ALPHABET[r[i] & 63];
    s[4 + HOLA_HOST_SID_LEN] = '\n';
    s[4 + HOLA_HOST_SID_LEN + 1] = '\0';
    return s;
}

static char *hola_host_load_sid(const char *home)
{
    char *raw = hola_host_read_file(home, "server-id");
    char *sid, *made;

    if (raw) {
        size_t n = strlen(raw);

        while (n > 0 && (raw[n - 1] == '\n' || raw[n - 1] == '\r'))
            raw[--n] = '\0';
        if (hola_host_sid_valid(raw))
            return raw;
        free(raw);
        return NULL;
    }
    made = hola_host_make_sid();
    if (!made)
        return NULL;
    if (hola_host_write_file(home, "server-id", made) != 0) {
        free(made);
        return NULL;
    }
    sid = hola_host_dup(made, "");
    free(made);
    if (!sid)
        return NULL;

    sid[strcspn(sid, "\r\n")] = '\0';
    if (!hola_host_sid_valid(sid)) {
        free(sid);
        return NULL;
    }
    return sid;
}

static char *hola_host_load_keypair(const char *home, hola_host_keypair_t *kp)
{
    char *raw = hola_host_read_file(home, "daemon-keypair.json");
    cJSON *o = NULL;
    cJSON *v, *p, *s;
    uint8_t *pub = NULL, *sec = NULL;
    size_t pub_len = 0, sec_len = 0;
    hola_host_keypair_t check;
    char *pub_copy = NULL;

    if (!raw) {
        hola_host_keypair_t nk;
        char *pb, *sb, *json;
        size_t n;

        if (hola_host_keypair_generate(&nk) != 0)
            return NULL;
        pb = hola_host_b64_encode(nk.pub, HOLA_HOST_KEY_LEN);
        sb = hola_host_b64_encode(nk.sec, HOLA_HOST_KEY_LEN);
        if (!pb || !sb) {
            free(pb);
            free(sb);
            return NULL;
        }
        n = strlen(pb) + strlen(sb) + 64;
        json = malloc(n);
        if (!json) {
            free(pb);
            free(sb);
            return NULL;
        }
        snprintf(json, n, "{\"v\":2,\"publicKeyB64\":\"%s\",\"secretKeyB64\":\"%s\"}", pb, sb);
        if (hola_host_write_file(home, "daemon-keypair.json", json) != 0) {
            free(pb);
            free(sb);
            free(json);
            return NULL;
        }
        *kp = nk;
        free(sb);
        free(json);
        return pb;
    }
    o = cJSON_Parse(raw);
    free(raw);
    if (!o)
        return NULL;
    v = cJSON_GetObjectItemCaseSensitive(o, "v");
    p = cJSON_GetObjectItemCaseSensitive(o, "publicKeyB64");
    s = cJSON_GetObjectItemCaseSensitive(o, "secretKeyB64");
    if (!cJSON_IsNumber(v) || v->valuedouble != 2 || !cJSON_IsString(p) || !p->valuestring
        || !cJSON_IsString(s) || !s->valuestring) {
        cJSON_Delete(o);
        return NULL;
    }
    pub = hola_host_b64_decode_strict(p->valuestring, &pub_len);
    sec = hola_host_b64_decode_strict(s->valuestring, &sec_len);
    if (!pub || !sec || pub_len != HOLA_HOST_KEY_LEN || sec_len != HOLA_HOST_KEY_LEN) {
        goto fail;
    }
    if (hola_host_keypair_from_secret(&check, sec) != 0)
        goto fail;
    if (memcmp(check.pub, pub, HOLA_HOST_KEY_LEN) != 0)
        goto fail;
    memcpy(kp->pub, pub, HOLA_HOST_KEY_LEN);
    memcpy(kp->sec, sec, HOLA_HOST_KEY_LEN);
    pub_copy = hola_host_dup(p->valuestring, "");
    free(pub);
    free(sec);
    cJSON_Delete(o);
    return pub_copy;
fail:
    free(pub);
    free(sec);
    cJSON_Delete(o);
    return NULL;
}

static char *hola_host_build_pairing(const char *app_base, const char *server_id,
                                     const char *pub_b64, const char *endpoint, int use_tls)
{
    cJSON *o = cJSON_CreateObject();
    cJSON *relay;
    char *json, *enc, *url;
    size_t base_len;

    if (!o)
        return NULL;
    cJSON_AddNumberToObject(o, "v", 2);
    cJSON_AddStringToObject(o, "serverId", server_id);
    cJSON_AddStringToObject(o, "daemonPublicKeyB64", pub_b64);
    relay = cJSON_AddObjectToObject(o, "relay");
    if (!relay) {
        cJSON_Delete(o);
        return NULL;
    }
    cJSON_AddStringToObject(relay, "endpoint", endpoint);
    if (use_tls)
        cJSON_AddTrueToObject(relay, "useTls");
    else
        cJSON_AddFalseToObject(relay, "useTls");
    json = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (!json)
        return NULL;
    enc = hola_host_b64url_encode((const uint8_t *)json, strlen(json));
    cJSON_free(json);
    if (!enc)
        return NULL;
    base_len = strlen(app_base);
    while (base_len > 0 && app_base[base_len - 1] == '/')
        base_len--;
    url = malloc(base_len + strlen("/#offer=") + strlen(enc) + 1);
    if (!url) {
        free(enc);
        return NULL;
    }
    memcpy(url, app_base, base_len);
    memcpy(url + base_len, "/#offer=", strlen("/#offer="));
    strcpy(url + base_len + strlen("/#offer="), enc);
    free(enc);
    return url;
}

static int hola_host_send_cb(void *ctx, const char *text, size_t len)
{
    hola_host_binding_t *b = ctx;

    if (!b || b->dead || !b->conn)
        return -1;
    return hola_host_conn_send(b->conn, text, len);
}

static int hola_host_send_binary_cb(void *ctx, const uint8_t *data, size_t len)
{
    hola_host_binding_t *b = ctx;

    if (!b || b->dead || !b->conn)
        return -1;
    return hola_host_conn_send_binary(b->conn, data, len);
}

static int hola_host_can_binary_cb(void *ctx)
{
    hola_host_binding_t *b = ctx;

    return b && !b->dead && b->conn && hola_host_conn_can_binary(b->conn);
}

static void hola_host_on_open(hola_host_conn_t *c, void *user)
{
    hola_host_t *h = user;
    hola_host_binding_t *b;
    hola_host_info_t info = {0};

    if (!h)
        return;
    b = calloc(1, sizeof *b);
    if (!b)
        return;
    b->conn = c;
    info.server_id = h->server_id;
    info.hostname = h->hostname;
    info.version = h->version;
    info.relay_endpoint = h->relay_endpoint;
    info.relay_use_tls = h->relay_use_tls;
    info.pairing_url = h->pairing_url;
    b->session = hola_host_session_new(&info, hola_host_send_cb, b);
    if (!b->session) {
        free(b);
        return;
    }
    hola_host_session_attach_store(b->session, h->store);
    hola_host_session_attach_agents(b->session, h->agents);
    hola_host_session_set_binary_sink(b->session, hola_host_send_binary_cb, hola_host_can_binary_cb, b);
    hola_host_conn_set_data(c, b);
}

static void hola_host_on_message(hola_host_conn_t *c, const char *text, size_t len, void *user)
{
    hola_host_binding_t *b;

    (void)user;
    b = hola_host_conn_data(c);
    if (!b || !b->session || b->dead)
        return;
    if (hola_host_session_handle(b->session, text, len) != 0)
        b->dead = 1;
}

static void hola_host_on_binary(hola_host_conn_t *c, const uint8_t *data, size_t len, void *user)
{
    hola_host_binding_t *b;

    (void)user;
    b = hola_host_conn_data(c);
    if (!b || !b->session || b->dead)
        return;
    (void)hola_host_session_handle_binary(b->session, data, len);
}

static void hola_host_on_close(hola_host_conn_t *c, void *user)
{
    hola_host_binding_t *b;

    (void)user;
    b = hola_host_conn_data(c);
    if (!b)
        return;
    hola_host_session_free(b->session);
    free(b);
}

static char *hola_host_default_hostname(void)
{
    char buf[256];

    if (gethostname(buf, sizeof buf) != 0)
        return hola_host_dup("localhost", NULL);
    buf[sizeof buf - 1] = '\0';
    return hola_host_dup(buf, "localhost");
}

hola_host_t *hola_host_create(const hola_host_config_t *cfg)
{
    hola_host_t *h;
    const char *home;
    char *pub = NULL;

    if (!cfg || !cfg->home_dir || !*cfg->home_dir)
        return NULL;
    home = cfg->home_dir;
    h = calloc(1, sizeof *h);
    if (!h)
        return NULL;
    if (pthread_mutex_init(&h->lock, NULL) != 0) {
        free(h);
        return NULL;
    }
    h->home_dir = hola_host_dup(home, "");
    h->relay_endpoint = hola_host_dup(cfg->relay_endpoint, HOLA_HOST_DEFAULT_RELAY);
    h->relay_use_tls = cfg->relay_use_tls == -1 ? 1 : (cfg->relay_use_tls ? 1 : 0);
    h->app_base_url = hola_host_dup(cfg->app_base_url, HOLA_HOST_DEFAULT_APP);
    h->hostname = cfg->hostname ? hola_host_dup(cfg->hostname, "") : hola_host_default_hostname();
    h->version = hola_host_dup(cfg->version, HOLA_HOST_DEFAULT_VERSION);
    if (!h->home_dir || !h->relay_endpoint || !h->app_base_url || !h->hostname || !h->version)
        goto fail;
    if (hola_host_fs_mkdir_p(h->home_dir) != 0)
        goto fail;
    chmod(h->home_dir, 0700);
    h->server_id = hola_host_load_sid(h->home_dir);
    if (!h->server_id)
        goto fail;
    pub = hola_host_load_keypair(h->home_dir, &h->keypair);
    if (!pub)
        goto fail;
    h->store = hola_host_store_new(h->server_id);
    if (!h->store)
        goto fail;
    {
        hola_host_agents_config_t ac;
        char hola_home[PATH_MAX];

        memset(&ac, 0, sizeof ac);
        ac.agent_argv = cfg->agent_argv;
        ac.version = h->version;
        snprintf(h->state_path, sizeof h->state_path, "%s/state.json", h->home_dir);
        snprintf(h->agent_dir, sizeof h->agent_dir, "%s/agent", h->home_dir);
        mkdir(h->agent_dir, 0700);
        ac.state_path = h->state_path;
        ac.agent_cwd = h->agent_dir;
        ac.project_readers = 1;
        if (cfg->sandboxed) {
            if (hola_host_home_for_host_dir(h->home_dir, hola_home, sizeof hola_home) != 0) goto fail;
            h->agent_env = hola_host_home_sandbox_env(hola_home);
            h->policy = hola_host_policy_open(h->home_dir, hola_home);
            if (!h->agent_env || !h->policy) goto fail;
            ac.agent_env = (const char *const *)h->agent_env;
            ac.agent_env_replace = 1;
            ac.policy = h->policy;
        }
        h->agents = hola_host_agents_new(h->store, &ac);
        if (!h->agents)
            goto fail;
        hola_host_schedules_get(h->agents);
    }
    h->pub_b64 = pub;
    pub = NULL;
    h->pairing_url = hola_host_build_pairing(h->app_base_url, h->server_id, h->pub_b64,
                                             h->relay_endpoint, h->relay_use_tls);
    if (!h->pairing_url)
        goto fail;
    return h;
fail:
    free(pub);
    hola_host_destroy(h);
    return NULL;
}

int hola_host_start(hola_host_t *h)
{
    hola_host_relay_config_t rc;

    if (!h)
        return -1;
    pthread_mutex_lock(&h->lock);
    if (h->relay) {
        pthread_mutex_unlock(&h->lock);
        return 0;
    }
    memset(&rc, 0, sizeof rc);
    rc.endpoint = h->relay_endpoint;
    rc.use_tls = h->relay_use_tls;
    rc.server_id = h->server_id;
    rc.keypair = h->keypair;
    rc.on_open = hola_host_on_open;
    rc.on_message = hola_host_on_message;
    rc.on_close = hola_host_on_close;
    rc.user = h;
    rc.on_binary = hola_host_on_binary;
    h->relay = hola_host_relay_start(&rc);
    pthread_mutex_unlock(&h->lock);
    return h->relay ? 0 : -1;
}

void hola_host_stop(hola_host_t *h)
{
    hola_host_relay_t *r = NULL;

    if (!h)
        return;
    pthread_mutex_lock(&h->lock);
    r = h->relay;
    h->relay = NULL;
    pthread_mutex_unlock(&h->lock);
    hola_host_relay_stop(r);
}

#define HOLA_HOST_OPEN_REQUESTS_MAX (64 * 1024)

int hola_host_open_project(hola_host_t *h, const char *dir)
{
    if (!h || !h->agents)
        return -1;
    return hola_host_agents_open_project(h->agents, dir);
}

static void drop_open_requests(const char *path)
{
    char done[PATH_MAX + 8];

    snprintf(done, sizeof done, "%s.done", path);
    if (rename(path, done) == 0)
        unlink(done);
    else
        unlink(path);
}

int hola_host_process_open_requests(hola_host_t *h)
{
    char path[PATH_MAX];
    struct stat st;
    char *text;
    cJSON *arr, *item;
    int opened = 0;

    if (!h || !h->agents || !h->policy)
        return 0;
    if (snprintf(path, sizeof path, "%s/open-requests.json", h->home_dir) >= (int)sizeof path)
        return 0;
    if (stat(path, &st) != 0)
        return 0;
    if (st.st_size > HOLA_HOST_OPEN_REQUESTS_MAX) {
        drop_open_requests(path);
        return 0;
    }
    text = hola_host_fs_read_path(path);
    arr = text ? cJSON_Parse(text) : NULL;
    free(text);
    if (cJSON_IsArray(arr)) {
        cJSON_ArrayForEach(item, arr) {
            if (!cJSON_IsString(item) || !item->valuestring || item->valuestring[0] != '/')
                continue;
            if (!hola_host_policy_allows(h->policy, item->valuestring))
                continue;
            if (hola_host_open_project(h, item->valuestring) == 0)
                opened++;
        }
    }
    cJSON_Delete(arr);
    drop_open_requests(path);
    return opened;
}

void hola_host_destroy(hola_host_t *h)
{
    if (!h)
        return;
    hola_host_stop(h);
    pthread_mutex_destroy(&h->lock);
    free(h->home_dir);
    free(h->relay_endpoint);
    free(h->app_base_url);
    free(h->hostname);
    free(h->version);
    free(h->server_id);
    free(h->pairing_url);
    free(h->pub_b64);
    hola_host_agents_free(h->agents);
    hola_host_policy_free(h->policy);
    hola_host_home_env_free(h->agent_env);
    hola_host_store_free(h->store);
    memset(&h->keypair, 0, sizeof h->keypair);
    free(h);
}

const char *hola_host_server_id(const hola_host_t *h)
{
    return h ? h->server_id : NULL;
}

const char *hola_host_public_key_b64(const hola_host_t *h) { return h ? h->pub_b64 : NULL; }
const char *hola_host_hostname(const hola_host_t *h) { return h ? h->hostname : NULL; }
const char *hola_host_relay_endpoint(const hola_host_t *h) { return h ? h->relay_endpoint : NULL; }
int hola_host_relay_use_tls(const hola_host_t *h) { return h ? h->relay_use_tls : 1; }

const char *hola_host_pairing_url(const hola_host_t *h)
{
    return h ? h->pairing_url : NULL;
}
