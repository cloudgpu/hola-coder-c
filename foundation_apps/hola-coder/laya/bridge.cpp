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

#include "laya_bridge.h"
#include <laya/runtime.hpp>

#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>

struct hola_laya_runtime {
    std::unique_ptr<laya::agent> agent;
    std::mutex lock;
    std::string backend;
    std::string device;
};

static void set_error(char *error, size_t error_size, const std::string& message) {
    if (!error || error_size == 0) return;
    size_t n = message.size();
    if (n >= error_size) n = error_size - 1;
    std::memcpy(error, message.data(), n);
    error[n] = '\0';
}

static void clear_error(char *error, size_t error_size) {
    if (error && error_size) error[0] = '\0';
}

extern "C" HOLA_LAYA_API hola_laya_runtime_t *hola_laya_create(const char *model_dir,
                                                                  char *error,
                                                                  size_t error_size) {
    clear_error(error, error_size);
    if (!model_dir || !*model_dir) {
        set_error(error, error_size, "Laya model directory is empty");
        return nullptr;
    }

    try {
        auto runtime = std::make_unique<hola_laya_runtime>();
        runtime->agent = std::make_unique<laya::agent>(
            model_dir,
            laya::backend_type::cpu,
            laya::precision_type::fp32,
            false,
            false,
            false);
        runtime->backend = runtime->agent->backend_name();
        runtime->device = runtime->agent->device_name();
        return runtime.release();
    } catch (const std::exception& e) {
        set_error(error, error_size, e.what());
    } catch (...) {
        set_error(error, error_size, "unknown Laya initialization error");
    }
    return nullptr;
}

extern "C" HOLA_LAYA_API int hola_laya_predict(hola_laya_runtime_t *runtime,
                                                  const char *request_json,
                                                  char **result_json,
                                                  char *error,
                                                  size_t error_size) {
    clear_error(error, error_size);
    if (result_json) *result_json = nullptr;
    if (!runtime || !runtime->agent) {
        set_error(error, error_size, "Laya runtime is not initialized");
        return -1;
    }
    if (!request_json || !*request_json || !result_json) {
        set_error(error, error_size, "Laya request JSON is empty");
        return -1;
    }

    try {
        laya::json request = laya::json::parse(request_json);
        if (request.is_object()) {
            laya::json requests = laya::json::array();
            requests.push_back(std::move(request));
            request = std::move(requests);
        } else if (!request.is_array()) {
            set_error(error, error_size,
                      "Laya request JSON must be an object or array of objects");
            return -1;
        }

        laya::json response;
        {
            std::lock_guard<std::mutex> guard(runtime->lock);
            response = runtime->agent->predict(request, false);
        }
        std::string encoded = response.dump();
        char *copy = static_cast<char *>(std::malloc(encoded.size() + 1));
        if (!copy) {
            set_error(error, error_size, "out of memory copying Laya result");
            return -1;
        }
        std::memcpy(copy, encoded.c_str(), encoded.size() + 1);
        *result_json = copy;
        return 0;
    } catch (const std::exception& e) {
        set_error(error, error_size, e.what());
    } catch (...) {
        set_error(error, error_size, "unknown Laya inference error");
    }
    return -1;
}

extern "C" HOLA_LAYA_API const char *hola_laya_backend_name(hola_laya_runtime_t *runtime) {
    return runtime ? runtime->backend.c_str() : nullptr;
}

extern "C" HOLA_LAYA_API const char *hola_laya_device_name(hola_laya_runtime_t *runtime) {
    return runtime ? runtime->device.c_str() : nullptr;
}

extern "C" HOLA_LAYA_API void hola_laya_free_result(char *result_json) {
    std::free(result_json);
}

extern "C" HOLA_LAYA_API void hola_laya_destroy(hola_laya_runtime_t *runtime) {
    delete runtime;
}
