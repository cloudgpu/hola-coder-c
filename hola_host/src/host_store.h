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

#ifndef HOLA_HOST_STORE_H
#define HOLA_HOST_STORE_H

#include "cJSON.h"

typedef struct hola_host_store hola_host_store_t;

hola_host_store_t *hola_host_store_new(const char *server_id);
void hola_host_store_free(hola_host_store_t *store);

const char *hola_host_store_generation(hola_host_store_t *store);
long long hola_host_store_head_seq(hola_host_store_t *store);

cJSON *hola_host_store_open_project(hola_host_store_t *store, const char *dir, int *created);

cJSON *hola_host_store_projects(hola_host_store_t *store);
cJSON *hola_host_store_workspaces(hola_host_store_t *store);

int hola_host_store_set_workspace_status(hola_host_store_t *store,
                                         const char *workspace_id,
                                         const char *status);

cJSON *hola_host_store_add_workspace(hola_host_store_t *store, const char *dir);

cJSON *hola_host_store_workspace(hola_host_store_t *store, const char *workspace_id);

int hola_host_store_set_workspace_title(hola_host_store_t *store, const char *workspace_id, const char *title);

int hola_host_store_set_pinned(hola_host_store_t *store, const char *workspace_id, int pinned, char *pinned_at_out);

cJSON *hola_host_store_labels(hola_host_store_t *store);
int hola_host_store_label_assign(hola_host_store_t *store, const char *workspace_id, const char *name, const char *color,
                                 int assigned, cJSON **label_out, cJSON **ws_labels_out);
int hola_host_store_label_count(hola_host_store_t *store, const char *name);
int hola_host_store_label_update(hola_host_store_t *store, const char *name, const char *new_name, const char *color,
                                 cJSON **label_out, int *affected);
int hola_host_store_label_delete(hola_host_store_t *store, const char *name, int *affected);
void hola_host_store_import_labels(hola_host_store_t *store, const cJSON *arr);
int hola_host_store_archive_workspace(hola_host_store_t *store, const char *workspace_id);

cJSON *hola_host_store_project_entry(hola_host_store_t *store, const char *dir);

cJSON *hola_host_store_rename_project(hola_host_store_t *store, const char *project_id, const char *custom_name);

cJSON *hola_host_store_remove_project(hola_host_store_t *store, const char *project_id);

cJSON *hola_host_store_export(hola_host_store_t *store);
int hola_host_store_import(hola_host_store_t *store, const cJSON *arr);

int hola_host_store_has_dir(hola_host_store_t *store, const char *dir);

cJSON *hola_host_store_project_summary(hola_host_store_t *store, const char *workspace_id);

const char *hola_host_json_str(const cJSON *obj, const char *key);
char *hola_host_read_text_file(const char *path);
int hola_host_write_private_file(const char *path, const char *text);

#endif
