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

#include "laya/runtime.hpp"
#include "laya/precision.hpp"
#include "ggml.h"
#include "ggml-alloc.h"
#include "ggml-backend.h"
#include "ggml-cpu.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>

namespace laya {
namespace {
using tensor = ggml_tensor;

json read_json(const std::filesystem::path& path) {
    std::ifstream f(path);
    if (!f) throw std::runtime_error("Cannot open " + path.string());
    return json::parse(f);
}

struct graph_state {
    ggml_context* ctx = nullptr;
    ggml_gallocr_t allocator = nullptr;
    ggml_cgraph* graph = nullptr;
    tensor *lengths = nullptr;
    tensor *ids = nullptr, *types = nullptr, *markers = nullptr, *cls = nullptr;
    tensor *global_mask = nullptr, *local_mask = nullptr, *logits = nullptr, *pooled = nullptr;
    tensor *action_input = nullptr, *action_output = nullptr;
    tensor *cosine[2]{}, *sine[2]{};
    int batch = 0, length = 0, options = 0;

    ~graph_state() {
        if (allocator) ggml_gallocr_free(allocator);
        if (ctx) ggml_free(ctx);
    }
};
}

struct runtime::impl {
    json config, encoder;
    ggml_backend_t backend = nullptr;
    ggml_context* weight_context = nullptr;
    ggml_backend_buffer_t weight_buffer = nullptr;
    std::map<std::string, tensor*> weights;
    std::unique_ptr<graph_state> main_graph, action_graph;
    int width = 1024, heads = 16, layers = 28, intermediate = 2624, vocabulary = 50368, n_actions = 0;
    float local_rope = 10000.f;

    ~impl() {
        main_graph.reset();
        action_graph.reset();
        if (weight_buffer) ggml_backend_buffer_free(weight_buffer);
        if (weight_context) ggml_free(weight_context);
        if (backend) ggml_backend_free(backend);
    }

    void load(const std::filesystem::path& directory, backend_type selected) {
        if (selected != backend_type::cpu)
            throw std::runtime_error("Hola Laya runtime currently supports the CPU backend only");

        config = read_json(directory / "rl_agent_config.json");
        encoder = read_json(directory / "encoder/config.json");
        width = encoder.at("hidden_size");
        heads = encoder.at("num_attention_heads");
        layers = encoder.at("num_hidden_layers");
        intermediate = encoder.at("intermediate_size");
        vocabulary = encoder.at("vocab_size");

        const bool large = width == 1024 && heads == 16 && layers == 28 &&
                           intermediate == 2624 && vocabulary == 50368;
        const bool multilingual = width == 768 && heads == 12 && layers == 22 &&
                                  intermediate == 1152 && vocabulary == 256000;
        if (!large && !multilingual) throw std::runtime_error("Unsupported encoder architecture");
        local_rope = multilingual ? 160000.f : 10000.f;

        const json supported{
            {"model_type", "modernbert"},
            {"local_attention", 128},
            {"global_attn_every_n_layers", 3},
            {"norm_bias", false},
            {"attention_bias", false},
            {"mlp_bias", false},
            {"hidden_activation", "gelu"}
        };
        for (auto& [key, expected] : supported.items()) {
            if (!encoder.contains(key) || encoder.at(key) != expected)
                throw std::runtime_error("Unsupported encoder field: " + key);
        }
        if (config.at("head_layers") != 2 || config.at("amp_dtype") != "bf16")
            throw std::runtime_error("Expected two head layers and BF16 model configuration");
        if (encoder.value("norm_eps", 1e-5) != 1e-5)
            throw std::runtime_error("Unsupported normalization epsilon");

        const int limit = config.value("max_len", 512);
        const int budget = config.value("head_max_len", 192);
        if ((limit != 512 && limit != 1024) || budget < 1 || budget >= limit)
            throw std::runtime_error("Unsupported serving sequence limits");

        n_actions = int(config.at("act_costs").size()) + 1;
        for (int i = 0; i < layers; ++i) {
            if (encoder.at("layer_types").at(i) != (i % 3 ? "sliding_attention" : "full_attention"))
                throw std::runtime_error("Unsupported attention schedule");
        }
        for (auto& [kind, base] :
             std::map<std::string, double>{{"full_attention", 160000.0},
                                           {"sliding_attention", double(local_rope)}}) {
            auto rope = encoder.at("rope_parameters").at(kind);
            if (rope.at("rope_type") != "default" || rope.at("rope_theta") != base)
                throw std::runtime_error("Unsupported rotary configuration");
        }

        backend = ggml_backend_cpu_init();
        if (!backend) throw std::runtime_error("Cannot initialize CPU backend");

        std::ifstream file(directory / "model.safetensors", std::ios::binary | std::ios::ate);
        if (!file) throw std::runtime_error("Cannot open model.safetensors");
        const auto end_pos = file.tellg();
        if (end_pos < 0) throw std::runtime_error("Cannot determine model.safetensors size");
        const auto file_size = uint64_t(end_pos);
        file.seekg(0);

        uint64_t header_size = 0;
        file.read(reinterpret_cast<char*>(&header_size), sizeof(header_size));
        if (!file || header_size > 16 * 1024 * 1024 || header_size + 8 > file_size)
            throw std::runtime_error("Invalid safetensors header size");

        std::string header(header_size, '\0');
        file.read(header.data(), header.size());
        if (!file) throw std::runtime_error("Truncated safetensors header");
        auto entries = json::parse(header);

        std::set<std::string> required;
        auto expect = [&](const std::string& name, std::initializer_list<int64_t> shape) {
            required.insert(name);
            if (!entries.contains(name) ||
                entries.at(name).at("shape") != std::vector<int64_t>(shape))
                throw std::runtime_error("Missing or incorrectly shaped checkpoint tensor: " + name);
        };

        expect("encoder.embeddings.tok_embeddings.weight", {vocabulary, width});
        expect("encoder.embeddings.norm.weight", {width});
        expect("encoder.final_norm.weight", {width});
        expect("type_emb.weight", {3, width});
        expect("temperature", {3});

        for (int i = 0; i < layers; ++i) {
            auto prefix = "encoder.layers." + std::to_string(i);
            if (i) expect(prefix + ".attn_norm.weight", {width});
            expect(prefix + ".mlp_norm.weight", {width});
            expect(prefix + ".attn.Wqkv.weight", {3 * width, width});
            expect(prefix + ".attn.Wo.weight", {width, width});
            expect(prefix + ".mlp.Wi.weight", {2 * intermediate, width});
            expect(prefix + ".mlp.Wo.weight", {width, intermediate});
        }

        for (int i = 0; i < 2; ++i) {
            auto prefix = "head.layers." + std::to_string(i);
            expect(prefix + ".self_attn.in_proj_weight", {3 * width, width});
            expect(prefix + ".self_attn.in_proj_bias", {3 * width});
            expect(prefix + ".self_attn.out_proj.weight", {width, width});
            expect(prefix + ".self_attn.out_proj.bias", {width});
            expect(prefix + ".linear1.weight", {4 * width, width});
            expect(prefix + ".linear1.bias", {4 * width});
            expect(prefix + ".linear2.weight", {width, 4 * width});
            expect(prefix + ".linear2.bias", {width});
            for (auto suffix : {".norm1.weight", ".norm1.bias", ".norm2.weight", ".norm2.bias"})
                expect(prefix + suffix, {width});
        }

        expect("scorer.0.weight", {width});
        expect("scorer.0.bias", {width});
        expect("scorer.1.weight", {width, width});
        expect("scorer.1.bias", {width});
        expect("scorer.3.weight", {1, width});
        expect("scorer.3.bias", {1});
        expect("act_head.0.weight", {256, width + 4});
        expect("act_head.0.bias", {256});
        expect("act_head.2.weight", {n_actions, 256});
        expect("act_head.2.bias", {n_actions});

        for (auto& [name, ignored] : entries.items()) {
            (void)ignored;
            if (name != "__metadata__" && !required.contains(name))
                throw std::runtime_error("Unexpected checkpoint tensor: " + name);
        }

        weight_context = ggml_init({
            entries.size() * ggml_tensor_overhead() + 1024,
            nullptr,
            true
        });
        if (!weight_context) throw std::runtime_error("Cannot allocate weight metadata");

        for (auto& [name, spec] : entries.items()) {
            if (name == "__metadata__") continue;
            auto shape = spec.at("shape").get<std::vector<int64_t>>();
            if (shape.empty() || shape.size() > 2 ||
                std::any_of(shape.begin(), shape.end(), [](auto x) { return x <= 0; }))
                throw std::runtime_error("Invalid tensor shape: " + name);
            std::reverse(shape.begin(), shape.end());
            auto* value = ggml_new_tensor(weight_context, GGML_TYPE_F32,
                                          int(shape.size()), shape.data());
            ggml_set_name(value, name.c_str());
            weights[name] = value;
        }

        weight_buffer = ggml_backend_alloc_ctx_tensors(weight_context, backend);
        if (!weight_buffer) throw std::runtime_error("Insufficient memory for model weights");
        ggml_backend_buffer_set_usage(weight_buffer, GGML_BACKEND_BUFFER_USAGE_WEIGHTS);

        for (auto& [name, value] : weights) {
            const auto& spec = entries.at(name);
            const auto offsets = spec.at("data_offsets").get<std::vector<uint64_t>>();
            const auto count = ggml_nelements(value);
            const auto dtype = spec.at("dtype").get<std::string>();
            const size_t stride =
                dtype == "F16" || dtype == "BF16" ? 2 :
                dtype == "F32" ? 4 : 0;

            if (offsets.size() != 2 || !stride || offsets[1] < offsets[0] ||
                offsets[1] > file_size - 8 - header_size ||
                offsets[1] - offsets[0] != uint64_t(count) * stride)
                throw std::runtime_error("Invalid safetensors payload: " + name);

            std::vector<char> bytes(size_t(count) * stride);
            file.seekg(std::streamoff(8 + header_size + offsets[0]));
            file.read(bytes.data(), std::streamsize(bytes.size()));
            if (!file) throw std::runtime_error("Truncated tensor payload: " + name);

            std::vector<float> floats(size_t(count));
            if (dtype == "F16") {
                ggml_fp16_to_fp32_row(
                    reinterpret_cast<const ggml_fp16_t*>(bytes.data()),
                    floats.data(), count);
            } else if (dtype == "BF16") {
                ggml_bf16_to_fp32_row(
                    reinterpret_cast<const ggml_bf16_t*>(bytes.data()),
                    floats.data(), count);
            } else {
                std::memcpy(floats.data(), bytes.data(), bytes.size());
            }
            if (std::any_of(floats.begin(), floats.end(),
                            [](float x) { return !std::isfinite(x); }))
                throw std::runtime_error("Nonfinite checkpoint values: " + name);

            ggml_backend_tensor_set(value, floats.data(), 0, ggml_nbytes(value));
        }
    }

    tensor* w(const std::string& name) { return weights.at(name); }

    tensor* norm(ggml_context* ctx, tensor* x, const std::string& name, bool bias = false) {
        auto* value = ggml_mul(ctx, ggml_norm(ctx, x, 1e-5f), w(name + ".weight"));
        return bias ? ggml_add(ctx, value, w(name + ".bias")) : value;
    }

    tensor* linear(ggml_context* ctx, tensor* x, const std::string& name,
                   bool bias = false, bool packed = false) {
        const auto key = name + (packed ? "_weight" : ".weight");
        const int64_t columns = x->ne[1];

        const bool pad_columns = columns <= 16;
        if (pad_columns)
            x = ggml_pad(ctx, x, 0, 17 - columns, 0, 0);

        auto* value = ggml_mul_mat(ctx, w(key), x);
        ggml_prec_set_acc(value, GGML_PREC_F32);

        if (bias)
            value = ggml_add(ctx, value, w(name + (packed ? "_bias" : ".bias")));

        if (pad_columns)
            value = ggml_cont(ctx, ggml_view_2d(
                ctx, value, value->ne[0], columns, value->nb[1], 0));

        return value;
    }

    tensor* gelu(ggml_context* ctx, tensor* x) {
        return ggml_gelu_erf(ctx, x);
    }

    tensor* attention(graph_state& s, tensor* x, const std::string& prefix,
                      int layer, bool head) {
        auto* ctx = s.ctx;
        auto* qkv = linear(
            ctx, x,
            prefix + (head ? ".self_attn.in_proj" : ".attn.Wqkv"),
            head, head);

        tensor* split[3];
        const int kind = layer % 3 == 0 ? 0 : 1;
        auto* packed_qkv = pack_qkv(
            ctx, qkv,
            head ? nullptr : s.cosine[kind],
            head ? nullptr : s.sine[kind],
            s.length, s.batch, false);

        for (int i = 0; i < 3; ++i) {
            split[i] = ggml_view_4d(
                ctx, packed_qkv,
                64, s.length, heads, s.batch,
                packed_qkv->nb[1], packed_qkv->nb[2], packed_qkv->nb[3],
                i * s.batch * packed_qkv->nb[3]);
        }

        auto* mask = head || layer % 3 == 0 ? s.global_mask : s.local_mask;
        auto* scores = ggml_mul_mat(ctx, split[1], split[0]);
        ggml_prec_set_acc(scores, GGML_PREC_F32);

        auto* probabilities = ggml_soft_max_ext(
            ctx, scores, mask, 1.0f / 8.0f, 0);

        auto* v = ggml_cont(ctx, ggml_transpose(ctx, split[2]));
        auto* value = ggml_mul_mat(ctx, v, probabilities);
        ggml_prec_set_acc(value, GGML_PREC_F32);
        value = ggml_reshape_2d(
            ctx,
            ggml_cont(ctx, ggml_permute(ctx, value, 0, 2, 1, 3)),
            width, s.length * s.batch);

        return linear(
            ctx, value,
            prefix + (head ? ".self_attn.out_proj" : ".attn.Wo"),
            head, false);
    }

    std::unique_ptr<graph_state> make_graph(const batch& input, bool action) {
        auto state = std::make_unique<graph_state>();
        auto& s = *state;
        s.batch = input.size;
        s.length = input.length;
        s.options = input.options;

        s.ctx = ggml_init({
            ggml_tensor_overhead() * 8192 +
                ggml_graph_overhead_custom(8192, false),
            nullptr,
            true
        });
        if (!s.ctx) throw std::runtime_error("Cannot allocate graph metadata");

        auto* ctx = s.ctx;
        s.graph = ggml_new_graph_custom(ctx, 8192, false);

        auto input_tensor = [&](ggml_type type,
                                std::initializer_list<int64_t> dimensions) {
            auto* t = ggml_new_tensor(
                ctx, type, int(dimensions.size()), dimensions.begin());
            ggml_set_input(t);
            return t;
        };

        if (action) {
            s.action_input = input_tensor(
                GGML_TYPE_F32, {width + 4, s.batch});
            s.action_output = linear(
                ctx,
                gelu(ctx, linear(ctx, s.action_input, "act_head.0", true)),
                "act_head.2", true);
            ggml_set_output(s.action_output);
            ggml_build_forward_expand(s.graph, s.action_output);
        } else {
            const int tokens = s.length * s.batch;
            s.ids = input_tensor(GGML_TYPE_I32, {tokens});
            s.types = input_tensor(GGML_TYPE_I32, {tokens});

            for (int kind = 0; kind < 2; ++kind) {
                s.cosine[kind] = input_tensor(
                    GGML_TYPE_F32, {64, 1, s.length, 1});
                s.sine[kind] = input_tensor(
                    GGML_TYPE_F32, {64, 1, s.length, 1});
                ggml_set_output(s.cosine[kind]);
                ggml_set_output(s.sine[kind]);
            }

            s.markers = input_tensor(
                GGML_TYPE_I32, {s.options * s.batch});
            s.cls = input_tensor(GGML_TYPE_I32, {s.batch});
            s.lengths = input_tensor(GGML_TYPE_I32, {s.batch});
            s.global_mask = attention_mask(
                ctx, s.lengths, s.length, s.length, false, false);
            s.local_mask = attention_mask(
                ctx, s.lengths, s.length, s.length, true, false);

            auto* h = norm(
                ctx,
                ggml_get_rows(
                    ctx, w("encoder.embeddings.tok_embeddings.weight"), s.ids),
                "encoder.embeddings.norm");

            for (int layer = 0; layer < layers; ++layer) {
                auto prefix = "encoder.layers." + std::to_string(layer);
                auto* attended = attention(
                    s,
                    layer == 0 ? h : norm(ctx, h, prefix + ".attn_norm"),
                    prefix, layer, false);
                h = ggml_add(ctx, h, attended);

                auto* normalized = norm(ctx, h, prefix + ".mlp_norm");
                auto* gated = linear(
                    ctx, normalized, prefix + ".mlp.Wi");

                auto* first = ggml_cont(
                    ctx, ggml_view_2d(
                        ctx, gated, intermediate, tokens, gated->nb[1], 0));
                auto* second = ggml_cont(
                    ctx, ggml_view_2d(
                        ctx, gated, intermediate, tokens, gated->nb[1],
                        intermediate * sizeof(float)));

                auto* activation = ggml_mul(
                    ctx, gelu(ctx, first), second);
                auto* projected = linear(
                    ctx, activation, prefix + ".mlp.Wo");
                h = ggml_add(ctx, h, projected);
            }

            h = norm(ctx, h, "encoder.final_norm");
            h = ggml_add(
                ctx, h, ggml_get_rows(ctx, w("type_emb.weight"), s.types));

            for (int layer = 0; layer < 2; ++layer) {
                auto prefix = "head.layers." + std::to_string(layer);
                auto* attended = attention(
                    s, norm(ctx, h, prefix + ".norm1", true),
                    prefix, layer, true);
                h = ggml_add(ctx, h, attended);

                auto* first = linear(
                    ctx, norm(ctx, h, prefix + ".norm2", true),
                    prefix + ".linear1", true);
                auto* activation = ggml_relu(ctx, first);
                auto* second = linear(
                    ctx, activation, prefix + ".linear2", true);
                h = ggml_add(ctx, h, second);
            }

            s.pooled = ggml_get_rows(ctx, h, s.cls);
            auto* selected = norm(
                ctx, ggml_get_rows(ctx, h, s.markers),
                "scorer.0", true);
            s.logits = linear(
                ctx,
                gelu(ctx, linear(ctx, selected, "scorer.1", true)),
                "scorer.3", true);

            ggml_set_output(s.pooled);
            ggml_set_output(s.logits);
            ggml_build_forward_expand(s.graph, s.pooled);
            ggml_build_forward_expand(s.graph, s.logits);
        }

        for (int i = 0; i < ggml_graph_n_nodes(s.graph); ++i) {
            auto* node = ggml_graph_node(s.graph, i);
            if (!ggml_backend_supports_op(backend, node))
                throw std::runtime_error(
                    std::string("CPU backend does not support ") +
                    ggml_op_name(node->op));
        }

        s.allocator = ggml_gallocr_new(
            ggml_backend_get_default_buffer_type(backend));
        if (!ggml_gallocr_alloc_graph(s.allocator, s.graph))
            throw std::runtime_error("Insufficient memory for this batch");

        if (!action) {
            for (int kind = 0; kind < 2; ++kind) {
                std::vector<float> cosine(64 * s.length);
                std::vector<float> sine(64 * s.length);

                for (int i = 0; i < 32; ++i) {
                    const float inverse =
                        1.0f / std::pow(
                            kind == 0 ? 160000.0f : local_rope,
                            float(2 * i) / 64.0f);
                    for (int position = 0; position < s.length; ++position) {
                        const float angle = float(position) * inverse;
                        const float c = std::cos(angle);
                        const float si = std::sin(angle);
                        cosine[position * 64 + i] = c;
                        cosine[position * 64 + i + 32] = c;
                        sine[position * 64 + i] = si;
                        sine[position * 64 + i + 32] = si;
                    }
                }

                ggml_backend_tensor_set(
                    s.cosine[kind], cosine.data(), 0,
                    ggml_nbytes(s.cosine[kind]));
                ggml_backend_tensor_set(
                    s.sine[kind], sine.data(), 0,
                    ggml_nbytes(s.sine[kind]));
            }
        }

        return state;
    }

    raw_result run(const batch& input) {
        if (input.size < 1 || input.length < 1 ||
            input.length > config.value("max_len", 512) ||
            input.options < 2 ||
            input.ids.size() != size_t(input.size * input.length))
            throw std::runtime_error("Invalid model batch");

        if (input.lengths.size() != size_t(input.size) ||
            input.types.size() != size_t(input.size) ||
            input.counts.size() != size_t(input.size) ||
            input.markers.size() != size_t(input.size * input.options))
            throw std::runtime_error("Invalid batch metadata sizes");

        for (int row = 0; row < input.size; ++row) {
            if (input.lengths[row] < 1 ||
                input.lengths[row] > input.length ||
                input.types[row] < 0 || input.types[row] > 2 ||
                input.counts[row] < 2 || input.counts[row] > input.options)
                throw std::runtime_error("Invalid batch row metadata");

            for (int k = 0; k < input.options; ++k) {
                const auto marker =
                    input.markers[row * input.options + k] -
                    row * input.length;
                if (marker < 0 || marker >= input.lengths[row])
                    throw std::runtime_error(
                        "Option marker outside its sequence");
            }
        }

        if (std::any_of(
                input.ids.begin(), input.ids.end(),
                [&](int id) { return id < 0 || id >= vocabulary; }))
            throw std::runtime_error("Token ID outside the vocabulary");

        if (!main_graph ||
            main_graph->batch != input.size ||
            main_graph->length != input.length ||
            main_graph->options != input.options) {
            main_graph.reset();
            main_graph = make_graph(input, false);
        }

        if (!action_graph || action_graph->batch != input.size) {
            action_graph.reset();
            action_graph = make_graph(input, true);
        }

        auto& s = *main_graph;
        auto put = [](tensor* t, const auto& data) {
            ggml_backend_tensor_set(
                t, data.data(), 0, ggml_nbytes(t));
        };

        put(s.ids, input.ids);
        put(s.markers, input.markers);

        std::vector<int32_t> types(input.ids.size());
        std::vector<int32_t> cls(input.size);
        for (int row = 0; row < input.size; ++row) {
            cls[row] = row * input.length;
            std::fill_n(
                types.begin() + cls[row],
                input.length,
                input.types[row]);
        }

        put(s.types, types);
        put(s.cls, cls);
        put(s.lengths, input.lengths);

        const auto start = std::chrono::steady_clock::now();
        if (ggml_backend_graph_compute(backend, s.graph) != GGML_STATUS_SUCCESS)
            throw std::runtime_error("Encoder computation failed");

        raw_result result;
        result.action_count = n_actions;
        result.logits.resize(size_t(input.size) * input.options);

        std::vector<float> pooled(size_t(width) * input.size);
        std::vector<float> features(size_t(width + 4) * input.size);

        ggml_backend_tensor_get(
            s.logits, result.logits.data(), 0, ggml_nbytes(s.logits));
        ggml_backend_tensor_get(
            s.pooled, pooled.data(), 0, ggml_nbytes(s.pooled));

        for (int row = 0; row < input.size; ++row) {
            auto* out = features.data() + size_t(row) * (width + 4);
            std::copy_n(
                pooled.data() + size_t(row) * width,
                width, out);

            auto* scores =
                result.logits.data() + size_t(row) * input.options;
            std::fill(
                scores + input.counts[row],
                scores + input.options,
                -1e4f);

            const float maximum =
                *std::max_element(scores, scores + input.options);
            float total = 0;
            std::vector<float> probabilities(input.options);

            for (int j = 0; j < input.options; ++j)
                total += probabilities[j] =
                    std::exp(scores[j] - maximum);

            float entropy = 0;
            for (auto& v : probabilities) {
                v /= total;
                entropy -= v * std::log(std::max(v, 1e-9f));
            }

            std::partial_sort(
                probabilities.begin(),
                probabilities.begin() + 2,
                probabilities.end(),
                std::greater<float>());

            out[width] = probabilities[0];
            out[width + 1] =
                probabilities[0] - probabilities[1];
            out[width + 2] =
                entropy / std::log(float(std::max(2, input.counts[row])));
            out[width + 3] =
                float(std::max(2, input.counts[row])) / 255.0f;
        }

        put(action_graph->action_input, features);
        if (ggml_backend_graph_compute(
                backend, action_graph->graph) != GGML_STATUS_SUCCESS)
            throw std::runtime_error("Action computation failed");

        result.actions.resize(size_t(input.size) * n_actions);
        ggml_backend_tensor_get(
            action_graph->action_output,
            result.actions.data(),
            0,
            ggml_nbytes(action_graph->action_output));

        result.compute_ms =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start)
                .count();

        return result;
    }
};

runtime::runtime(const std::filesystem::path& path,
                 bool cuda,
                 bool low_precision,
                 bool flash,
                 bool tensor_core)
    : runtime(path,
              cuda ? backend_type::cuda : backend_type::cpu,
              low_precision,
              flash,
              tensor_core) {}

runtime::runtime(const std::filesystem::path& path,
                 backend_type selected,
                 bool low_precision,
                 bool flash,
                 bool tensor_core)
    : runtime(path,
              selected,
              low_precision ? precision_type::bf16 : precision_type::fp32,
              flash,
              tensor_core) {}

runtime::runtime(const std::filesystem::path& path,
                 backend_type selected,
                 precision_type precision,
                 bool flash,
                 bool tensor_core)
    : p(std::make_unique<impl>()) {
    if (selected != backend_type::cpu)
        throw std::runtime_error(
            "Hola Laya inference build supports CPU only");
    if (precision != precision_type::fp32)
        throw std::invalid_argument(
            "Hola Laya inference build supports FP32 only");
    if (flash)
        throw std::invalid_argument(
            "Hola Laya CPU build does not enable fused attention");
    if (tensor_core)
        throw std::invalid_argument(
            "Tensor Core compensation requires a GPU");

    p->load(path, selected);
}

runtime::~runtime() = default;

raw_result runtime::forward(const batch& input) {
    return p->run(input);
}

const json& runtime::config() const {
    return p->config;
}

std::string runtime::backend_name() const {
    return ggml_backend_name(p->backend);
}

std::string runtime::device_name() const {
    return ggml_backend_dev_description(
        ggml_backend_get_device(p->backend));
}

}
