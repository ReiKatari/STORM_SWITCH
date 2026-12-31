// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "shader_recompiler/backend/spirv/spirv_lite_shader_tier.h"

#include <atomic>

#include "shader_recompiler/backend/spirv/spirv_emit_context.h"
#include "shader_recompiler/frontend/ir/modifiers.h"
#include "shader_recompiler/frontend/ir/value.h"

namespace Shader::Backend::SPIRV {
namespace {
std::atomic<bool> g_lite_shader_tier_active{false};
} // namespace

void SetLiteShaderTierActive(bool enabled) noexcept {
    g_lite_shader_tier_active.store(enabled, std::memory_order_relaxed);
}

bool IsLiteShaderTierActive() noexcept {
    return g_lite_shader_tier_active.load(std::memory_order_relaxed);
}

void DecorateLiteFragmentOp(EmitContext& ctx, IR::Inst* inst, Sirit::Id op) noexcept {
    if (!IsLiteShaderTierActive() || ctx.stage != Stage::Fragment ||
        ctx.profile.need_fastmath_off || inst == nullptr) {
        return;
    }
    const auto flags = inst->Flags<IR::FpControl>();
    if (flags.no_contraction || flags.rounding != IR::FpRounding::DontCare) {
        return;
    }
    ctx.Decorate(op, spv::Decoration::RelaxedPrecision);
}

void DecorateLiteFragmentTranscendental(EmitContext& ctx, Sirit::Id op) noexcept {
    if (!IsLiteShaderTierActive() || ctx.stage != Stage::Fragment ||
        ctx.profile.need_fastmath_off) {
        return;
    }
    ctx.Decorate(op, spv::Decoration::RelaxedPrecision);
}

} // namespace Shader::Backend::SPIRV
