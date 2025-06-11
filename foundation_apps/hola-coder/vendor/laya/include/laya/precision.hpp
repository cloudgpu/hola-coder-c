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

#pragma once
#include "ggml.h"
namespace laya {
ggml_tensor* linear_bf16(ggml_context* ctx,ggml_tensor* input,ggml_tensor* weight,ggml_tensor* bias, bool compact=false, ggml_tensor* residual=nullptr);
ggml_tensor* gelu_bf16(ggml_context* ctx, ggml_tensor* input);
ggml_tensor* norm_bf16(ggml_context* ctx, ggml_tensor* input, ggml_tensor* weight, ggml_tensor* bias, bool compact=false);
ggml_tensor* mlp_bf16(ggml_context* ctx, ggml_tensor* products);
ggml_tensor* mlp_split_f16(ggml_context* ctx, ggml_tensor* products);
ggml_tensor* attention_mask(ggml_context* ctx, ggml_tensor* lengths, int length, int padded, bool local, bool half);
ggml_tensor* pack_qkv(ggml_context* ctx, ggml_tensor* input, ggml_tensor* cosine, ggml_tensor* sine, int length, int batch, bool bf16=false);
ggml_tensor* split_f16(ggml_context* ctx, ggml_tensor* input);
ggml_tensor* merge_f16(ggml_context* ctx, ggml_tensor* products);
}
