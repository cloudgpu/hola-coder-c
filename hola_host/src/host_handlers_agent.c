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

#include "host_agents.h"
#include "host_session_internal.h"

static void h_agent(hola_host_session_t *s, const cJSON *msg, const char *request_id)
{
    hola_host_agents_t *a = hola_host_session_agents(s);
    hola_host_client_t *c = hola_host_session_client(s);

    (void)request_id;
    if (a && c)
        hola_host_agents_handle(a, c, msg);
}

const hola_host_handler_t HOLA_HOST_AGENT_HANDLERS[] = {
    {"agent.create.request", h_agent},
    {"workspace.create.request", h_agent},
    {"send_agent_message_request", h_agent},
    {"agent.timeline.set_subscription.request", h_agent},
    {"fetch_agent_timeline_request", h_agent},
    {"fetch_recent_provider_sessions_request", h_agent},
    {"import_agent_request", h_agent},
    {"fetch_agent_request", h_agent},
    {"cancel_agent_request", h_agent},
    {"wait_for_finish_request", h_agent},
    {"clear_agent_attention", h_agent},
    {"workspace.clear_attention.request", h_agent},
    {"archive_agent_request", h_agent},
    {"delete_agent_request", h_agent},
    {"update_agent_request", h_agent},
    {"archive_workspace_request", h_agent},
    {"workspace.title.set.request", h_agent},
    {"workspace.pin.set.request", h_agent},
    {"workspace.label.assignment.set.request", h_agent},
    {"workspace.label.update.request", h_agent},
    {"workspace.label.delete.request", h_agent},
    {"workspace.label.delete.inspect.request", h_agent},
    {"workspace.mark_unread.request", h_agent},
    {"agent_permission_response", h_agent},
    {"project.rename.request", h_agent},
    {"project.remove.request", h_agent},
    {"project.icon.set.request", h_agent},
    {"set_agent_mode_request", h_agent},
    {"set_agent_model_request", h_agent},
    {NULL, NULL},
};
