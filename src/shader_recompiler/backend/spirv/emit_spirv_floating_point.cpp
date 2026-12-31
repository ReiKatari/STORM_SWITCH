// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>

#include "common/settings.h"
#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "shader_recompiler/backend/spirv/emit_spirv_instructions.h"
#include "shader_recompiler/backend/spirv/spirv_lite_shader_tier.h"
#include "shader_recompiler/backend/spirv/spirv_emit_context.h"
#include "shader_recompiler/frontend/ir/modifiers.h"
#include "shader_recompiler/frontend/ir/opcodes.h"

namespace Shader::Backend::SPIRV {
namespace {
std::atomic<bool> g_prefer_relaxed_precision_fragment{false};

[[nodiscard]] bool IsUnsafeRelaxedSourceOpcode(IR::Opcode op) noexcept {
    switch (op) {
    case IR::Opcode::GetAttribute:
    case IR::Opcode::GetAttributeU32:
    case IR::Opcode::GetAttributeIndexed:
    case IR::Opcode::ImageSampleDrefImplicitLod:
    case IR::Opcode::ImageSampleDrefExplicitLod:
    case IR::Opcode::BindlessImageSampleDrefImplicitLod:
    case IR::Opcode::BindlessImageSampleDrefExplicitLod:
    case IR::Opcode::BoundImageSampleDrefImplicitLod:
    case IR::Opcode::BoundImageSampleDrefExplicitLod:
    case IR::Opcode::FPRecip32:
    case IR::Opcode::FPRecipSqrt32:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] bool IsColorShadingSource(const IR::Inst* src, int depth = 0) noexcept {
    if (src == nullptr || depth > 2) {
        return false;
    }
    const IR::Opcode op = src->GetOpcode();
    if (IsUnsafeRelaxedSourceOpcode(op)) {
        return false;
    }
    switch (op) {
    case IR::Opcode::ImageSampleImplicitLod:
    case IR::Opcode::ImageSampleExplicitLod:
    case IR::Opcode::BindlessImageSampleImplicitLod:
    case IR::Opcode::BindlessImageSampleExplicitLod:
    case IR::Opcode::BoundImageSampleImplicitLod:
    case IR::Opcode::BoundImageSampleExplicitLod:
    case IR::Opcode::ImageFetch:
    case IR::Opcode::BindlessImageFetch:
    case IR::Opcode::BoundImageFetch:
    case IR::Opcode::FPSaturate32:
    case IR::Opcode::FPClamp32:
        return true;
    case IR::Opcode::CompositeExtractF32x2:
    case IR::Opcode::CompositeExtractF32x3:
    case IR::Opcode::CompositeExtractF32x4: {
        if (src->NumArgs() == 0) {
            return false;
        }
        const IR::Value arg0 = src->Arg(0);
        if (arg0.IsImmediate()) {
            return false;
        }
        return IsColorShadingSource(arg0.TryInstRecursive(), depth + 1);
    }
    case IR::Opcode::FPAdd32:
    case IR::Opcode::FPMul32:
    case IR::Opcode::FPFma32:
    case IR::Opcode::FPMax32:
    case IR::Opcode::FPMin32:
    case IR::Opcode::FPAbs32:
    case IR::Opcode::FPNeg32: {
        if (depth >= 2) {
            return false;
        }
        bool has_color_src = false;
        const size_t n = src->NumArgs();
        for (size_t i = 0; i < n; ++i) {
            const IR::Value arg = src->Arg(i);
            if (arg.IsImmediate()) {
                continue;
            }
            const IR::Inst* parent = arg.TryInstRecursive();
            if (parent == nullptr) {
                continue;
            }
            if (IsUnsafeRelaxedSourceOpcode(parent->GetOpcode())) {
                return false;
            }
            if (IsColorShadingSource(parent, depth + 1)) {
                has_color_src = true;
            }
        }
        return has_color_src;
    }
    default:
        return false;
    }
}

[[nodiscard]] bool CanDecorateRelaxedFragmentFp32(const EmitContext& ctx, IR::Inst* inst) noexcept {
    if (inst == nullptr || ctx.stage != Stage::Fragment || ctx.profile.need_fastmath_off ||
        !g_prefer_relaxed_precision_fragment.load(std::memory_order_relaxed)) {
        return false;
    }
    const auto flags{inst->Flags<IR::FpControl>()};
    if (flags.no_contraction || flags.rounding != IR::FpRounding::DontCare) {
        return false;
    }
    // Only relax post-texture-sample / saturated fragment shading ops so UVs, positions,
    // depth, and memory addresses always remain exact FP32.
    bool has_color_src = false;
    const size_t n = inst->NumArgs();
    for (size_t i = 0; i < n; ++i) {
        const IR::Value arg = inst->Arg(i);
        if (arg.IsImmediate()) {
            continue;
        }
        const IR::Inst* parent = arg.TryInstRecursive();
        if (parent == nullptr) {
            continue;
        }
        if (IsUnsafeRelaxedSourceOpcode(parent->GetOpcode())) {
            return false;
        }
        if (IsColorShadingSource(parent, 0)) {
            has_color_src = true;
        }
    }
    return has_color_src;
}

Id Decorate(EmitContext& ctx, IR::Inst* inst, Id op, bool allow_relaxed_fp32 = false) {
    const auto flags{inst->Flags<IR::FpControl>()};
    if (flags.no_contraction) {
        ctx.Decorate(op, spv::Decoration::NoContraction);
    } else if (allow_relaxed_fp32 && CanDecorateRelaxedFragmentFp32(ctx, inst)) {
        ctx.Decorate(op, spv::Decoration::RelaxedPrecision);
    }
    return op;
}

Id Clamp(EmitContext& ctx, Id type, Id value, Id zero, Id one) {
    if (ctx.profile.has_broken_spirv_clamp) {
        // Put finite bounds (zero / one) as the first operand so IEEE-754 fmax/fmin
        // deterministically flushes NaN in 'value' to 'zero' (matching Maxwell .SAT).
        return ctx.OpFMin(type, one, ctx.OpFMax(type, zero, value));
    } else {
        return ctx.OpFClamp(type, value, zero, one);
    }
}

Id FPOrdNotEqual(EmitContext& ctx, Id lhs, Id rhs) {
    if (ctx.profile.ignore_nan_fp_comparisons) {
        const Id comp{ctx.OpFOrdEqual(ctx.U1, lhs, rhs)};
        const Id lhs_not_nan{ctx.OpLogicalNot(ctx.U1, ctx.OpIsNan(ctx.U1, lhs))};
        const Id rhs_not_nan{ctx.OpLogicalNot(ctx.U1, ctx.OpIsNan(ctx.U1, rhs))};
        return ctx.OpLogicalAnd(ctx.U1, ctx.OpLogicalAnd(ctx.U1, comp, lhs_not_nan), rhs_not_nan);
    } else {
        return ctx.OpFOrdNotEqual(ctx.U1, lhs, rhs);
    }
}

Id FPUnordCompare(Id (EmitContext::*comp_func)(Id, Id, Id), EmitContext& ctx, Id lhs, Id rhs) {
    if (ctx.profile.ignore_nan_fp_comparisons) {
        const Id lhs_nan{ctx.OpIsNan(ctx.U1, lhs)};
        const Id rhs_nan{ctx.OpIsNan(ctx.U1, rhs)};
        const Id comp{(ctx.*comp_func)(ctx.U1, lhs, rhs)};
        return ctx.OpLogicalOr(ctx.U1, ctx.OpLogicalOr(ctx.U1, comp, lhs_nan), rhs_nan);
    } else {
        return (ctx.*comp_func)(ctx.U1, lhs, rhs);
    }
}

Id SanitizeFiniteF16(EmitContext& ctx, Id value) {
    const Id as_f32{ctx.OpFConvert(ctx.F32[1], value)};
    return ctx.OpFConvert(ctx.F16[1], SanitizeFiniteF32(ctx, as_f32, 65000.0f));
}
} // Anonymous namespace

void SetPreferRelaxedPrecisionFragment(bool enabled) noexcept {
    g_prefer_relaxed_precision_fragment.store(enabled, std::memory_order_relaxed);
}

Id EmitFPAbs16(EmitContext& ctx, Id value) {
    return ctx.OpFAbs(ctx.F16[1], value);
}

Id EmitFPAbs32(EmitContext& ctx, Id value) {
    return ctx.OpFAbs(ctx.F32[1], value);
}

Id EmitFPAbs64(EmitContext& ctx, Id value) {
    return ctx.OpFAbs(ctx.F64[1], value);
}

Id EmitFPAdd16(EmitContext& ctx, IR::Inst* inst, Id a, Id b) {
    const Id res{Decorate(ctx, inst, ctx.OpFAdd(ctx.F16[1], a, b))};
    return ctx.fix_bloom_effects ? SanitizeFiniteF16(ctx, res) : res;
}

Id EmitFPAdd32(EmitContext& ctx, IR::Inst* inst, Id a, Id b) {
    const Id res{Decorate(ctx, inst, ctx.OpFAdd(ctx.F32[1], a, b), true)};
    return ctx.fix_bloom_effects ? SanitizeFiniteF32(ctx, res) : res;
}

Id EmitFPAdd64(EmitContext& ctx, IR::Inst* inst, Id a, Id b) {
    return Decorate(ctx, inst, ctx.OpFAdd(ctx.F64[1], a, b));
}

Id EmitFPFma16(EmitContext& ctx, IR::Inst* inst, Id a, Id b, Id c) {
    const Id res{Decorate(ctx, inst, ctx.OpFma(ctx.F16[1], a, b, c))};
    return ctx.fix_bloom_effects ? SanitizeFiniteF16(ctx, res) : res;
}

Id EmitFPFma32(EmitContext& ctx, IR::Inst* inst, Id a, Id b, Id c) {
    const Id res{Decorate(ctx, inst, ctx.OpFma(ctx.F32[1], a, b, c), true)};
    return ctx.fix_bloom_effects ? SanitizeFiniteF32(ctx, res) : res;
}

Id EmitFPFma64(EmitContext& ctx, IR::Inst* inst, Id a, Id b, Id c) {
    return Decorate(ctx, inst, ctx.OpFma(ctx.F64[1], a, b, c));
}

Id EmitFPMax32(EmitContext& ctx, Id a, Id b) {
    if (ctx.fix_bloom_effects || ctx.profile.has_broken_fp16_float_controls) {
        return ctx.OpNMax(ctx.F32[1], a, b);
    }
    return ctx.OpFMax(ctx.F32[1], a, b);
}

Id EmitFPMax64(EmitContext& ctx, Id a, Id b) {
    return ctx.OpFMax(ctx.F64[1], a, b);
}

Id EmitFPMin32(EmitContext& ctx, Id a, Id b) {
    if (ctx.fix_bloom_effects || ctx.profile.has_broken_fp16_float_controls) {
        return ctx.OpNMin(ctx.F32[1], a, b);
    }
    return ctx.OpFMin(ctx.F32[1], a, b);
}

Id EmitFPMin64(EmitContext& ctx, Id a, Id b) {
    return ctx.OpFMin(ctx.F64[1], a, b);
}

Id EmitFPMul16(EmitContext& ctx, IR::Inst* inst, Id a, Id b) {
    const Id res{Decorate(ctx, inst, ctx.OpFMul(ctx.F16[1], a, b))};
    return ctx.fix_bloom_effects ? SanitizeFiniteF16(ctx, res) : res;
}

Id EmitFPMul32(EmitContext& ctx, IR::Inst* inst, Id a, Id b) {
    const Id res{Decorate(ctx, inst, ctx.OpFMul(ctx.F32[1], a, b), true)};
    return ctx.fix_bloom_effects ? SanitizeFiniteF32(ctx, res) : res;
}

Id EmitFPMul64(EmitContext& ctx, IR::Inst* inst, Id a, Id b) {
    return Decorate(ctx, inst, ctx.OpFMul(ctx.F64[1], a, b));
}

Id EmitFPNeg16(EmitContext& ctx, Id value) {
    return ctx.OpFNegate(ctx.F16[1], value);
}

Id EmitFPNeg32(EmitContext& ctx, Id value) {
    return ctx.OpFNegate(ctx.F32[1], value);
}

Id EmitFPNeg64(EmitContext& ctx, Id value) {
    return ctx.OpFNegate(ctx.F64[1], value);
}

Id EmitFPSin(EmitContext& ctx, Id value) {
    const Id op{ctx.OpSin(ctx.F32[1], value)};
    DecorateLiteFragmentTranscendental(ctx, op);
    return op;
}

Id EmitFPCos(EmitContext& ctx, Id value) {
    const Id op{ctx.OpCos(ctx.F32[1], value)};
    DecorateLiteFragmentTranscendental(ctx, op);
    return op;
}

Id EmitFPExp2(EmitContext& ctx, Id value) {
    if (ctx.fix_bloom_effects) {
        const Id bits{ctx.OpBitcast(ctx.U32[1], value)};
        const Id abs_bits{ctx.OpBitwiseAnd(ctx.U32[1], bits, ctx.Const(0x7FFFFFFFu))};
        const Id is_finite{ctx.OpULessThan(ctx.U1, abs_bits, ctx.Const(0x7F800000u))};
        const Id clamped{ctx.OpNMin(ctx.F32[1], ctx.Const(126.0f), value)};
        const Id safe_input{ctx.OpSelect(ctx.F32[1], is_finite, clamped, ctx.Const(-150.0f))};
        const Id op{ctx.OpExp2(ctx.F32[1], safe_input)};
        DecorateLiteFragmentTranscendental(ctx, op);
        return SanitizeFiniteF32(ctx, op);
    }
    const Id op{ctx.OpExp2(ctx.F32[1], value)};
    DecorateLiteFragmentTranscendental(ctx, op);
    return op;
}

Id EmitFPTanh(EmitContext& ctx, Id value) {
    const Id type = ctx.F32[1];
    const Id bits = ctx.OpBitcast(ctx.U32[1], value);
    const Id absolute_bits = ctx.OpBitwiseAnd(ctx.U32[1], bits, ctx.Const(0x7fffffffU));
    const Id absolute = ctx.OpBitcast(type, absolute_bits);
    const Id square = ctx.OpFMul(type, absolute, absolute);
    const Id fifth = ctx.OpFAdd(type, ctx.Const(2.0f / 15.0f),
                                ctx.OpFMul(type, square, ctx.Const(-17.0f / 315.0f)));
    const Id third = ctx.OpFAdd(type, ctx.Const(-1.0f / 3.0f), ctx.OpFMul(type, square, fifth));
    const Id polynomial =
        ctx.OpFAdd(type, absolute, ctx.OpFMul(type, ctx.OpFMul(type, absolute, square), third));
    const Id exponential =
        ctx.OpExp2(type, ctx.OpFMul(type, absolute, ctx.Const(-2.8853900817779268f)));
    const Id magnitude = ctx.OpFDiv(type, ctx.OpFSub(type, ctx.Const(1.0f), exponential),
                                    ctx.OpFAdd(type, ctx.Const(1.0f), exponential));
    const Id small = ctx.OpULessThan(ctx.U1, absolute_bits, ctx.Const(0x3d800000U));
    const Id selected =
        ctx.OpBitcast(ctx.U32[1], ctx.OpSelect(type, small, polynomial, magnitude));
    const Id tiny = ctx.OpULessThan(ctx.U1, absolute_bits, ctx.Const(0x39800000U));
    const Id preserved = ctx.OpSelect(ctx.U32[1], tiny, absolute_bits, selected);
    return ctx.OpBitcast(type, ctx.OpBitwiseOr(ctx.U32[1], preserved,
                                               ctx.OpBitwiseAnd(ctx.U32[1], bits,
                                                                ctx.Const(0x80000000U))));
}

Id EmitFPLog2(EmitContext& ctx, Id value) {
    if (ctx.fix_bloom_effects) {
        value = ctx.OpNMax(ctx.F32[1], ctx.Const(1e-6f), value);
        const Id op{ctx.OpLog2(ctx.F32[1], value)};
        DecorateLiteFragmentTranscendental(ctx, op);
        return SanitizeFiniteF32(ctx, op);
    }
    const Id op{ctx.OpLog2(ctx.F32[1], value)};
    DecorateLiteFragmentTranscendental(ctx, op);
    return op;
}

Id EmitFPRecip32(EmitContext& ctx, Id value) {
    return SanitizeFiniteF32(ctx, ctx.OpFDiv(ctx.F32[1], ctx.Const(1.0f), value));
}

Id EmitFPRecip64(EmitContext& ctx, Id value) {
    return ctx.OpFDiv(ctx.F64[1], ctx.Constant(ctx.F64[1], 1.0f), value);
}

Id EmitFPRecipSqrt32(EmitContext& ctx, Id value) {
    if (ctx.fix_bloom_effects) {
        value = ctx.OpNMax(ctx.F32[1], ctx.Const(1e-12f), value);
        return SanitizeFiniteF32(ctx, ctx.OpInverseSqrt(ctx.F32[1], value));
    }
    return ctx.OpInverseSqrt(ctx.F32[1], value);
}

Id EmitFPRecipSqrt64(EmitContext& ctx, Id value) {
    return ctx.OpInverseSqrt(ctx.F64[1], value);
}

Id EmitFPSqrt(EmitContext& ctx, Id value) {
    if (ctx.fix_bloom_effects) {
        value = ctx.OpNMax(ctx.F32[1], ctx.f32_zero_value, value);
        const Id op{ctx.OpSqrt(ctx.F32[1], value)};
        DecorateLiteFragmentTranscendental(ctx, op);
        return SanitizeFiniteF32(ctx, op);
    }
    const Id op{ctx.OpSqrt(ctx.F32[1], value)};
    DecorateLiteFragmentTranscendental(ctx, op);
    return op;
}

Id EmitFPSaturate16(EmitContext& ctx, Id value) {
    const Id zero{ctx.Constant(ctx.F16[1], u16{0})};
    const Id one{ctx.Constant(ctx.F16[1], u16{0x3c00})};
    return Clamp(ctx, ctx.F16[1], value, zero, one);
}

Id EmitFPSaturate32(EmitContext& ctx, Id value) {
    const Id zero{ctx.Const(f32{0.0f})};
    const Id one{ctx.Const(f32{1.0f})};
    return Clamp(ctx, ctx.F32[1], value, zero, one);
}

Id EmitFPSaturate64(EmitContext& ctx, Id value) {
    const Id zero{ctx.Constant(ctx.F64[1], f64{0.0})};
    const Id one{ctx.Constant(ctx.F64[1], f64{1.0})};
    return Clamp(ctx, ctx.F64[1], value, zero, one);
}

Id EmitFPClamp16(EmitContext& ctx, Id value, Id min_value, Id max_value) {
    return Clamp(ctx, ctx.F16[1], value, min_value, max_value);
}

Id EmitFPClamp32(EmitContext& ctx, Id value, Id min_value, Id max_value) {
    return Clamp(ctx, ctx.F32[1], value, min_value, max_value);
}

Id EmitFPClamp64(EmitContext& ctx, Id value, Id min_value, Id max_value) {
    return Clamp(ctx, ctx.F64[1], value, min_value, max_value);
}

Id EmitFPRoundEven16(EmitContext& ctx, Id value) {
    return ctx.OpRoundEven(ctx.F16[1], value);
}

Id EmitFPRoundEven32(EmitContext& ctx, Id value) {
    return ctx.OpRoundEven(ctx.F32[1], value);
}

Id EmitFPRoundEven64(EmitContext& ctx, Id value) {
    return ctx.OpRoundEven(ctx.F64[1], value);
}

Id EmitFPFloor16(EmitContext& ctx, Id value) {
    return ctx.OpFloor(ctx.F16[1], value);
}

Id EmitFPFloor32(EmitContext& ctx, Id value) {
    return ctx.OpFloor(ctx.F32[1], value);
}

Id EmitFPFloor64(EmitContext& ctx, Id value) {
    return ctx.OpFloor(ctx.F64[1], value);
}

Id EmitFPCeil16(EmitContext& ctx, Id value) {
    return ctx.OpCeil(ctx.F16[1], value);
}

Id EmitFPCeil32(EmitContext& ctx, Id value) {
    return ctx.OpCeil(ctx.F32[1], value);
}

Id EmitFPCeil64(EmitContext& ctx, Id value) {
    return ctx.OpCeil(ctx.F64[1], value);
}

Id EmitFPTrunc16(EmitContext& ctx, Id value) {
    return ctx.OpTrunc(ctx.F16[1], value);
}

Id EmitFPTrunc32(EmitContext& ctx, Id value) {
    return ctx.OpTrunc(ctx.F32[1], value);
}

Id EmitFPTrunc64(EmitContext& ctx, Id value) {
    return ctx.OpTrunc(ctx.F64[1], value);
}

Id EmitFPOrdEqual16(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdEqual(ctx.U1, lhs, rhs);
}

Id EmitFPOrdEqual32(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdEqual(ctx.U1, lhs, rhs);
}

Id EmitFPOrdEqual64(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdEqual(ctx.U1, lhs, rhs);
}

Id EmitFPUnordEqual16(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordEqual, ctx, lhs, rhs);
}

Id EmitFPUnordEqual32(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordEqual, ctx, lhs, rhs);
}

Id EmitFPUnordEqual64(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordEqual, ctx, lhs, rhs);
}

Id EmitFPOrdNotEqual16(EmitContext& ctx, Id lhs, Id rhs) {
    return FPOrdNotEqual(ctx, lhs, rhs);
}

Id EmitFPOrdNotEqual32(EmitContext& ctx, Id lhs, Id rhs) {
    return FPOrdNotEqual(ctx, lhs, rhs);
}

Id EmitFPOrdNotEqual64(EmitContext& ctx, Id lhs, Id rhs) {
    return FPOrdNotEqual(ctx, lhs, rhs);
}

Id EmitFPUnordNotEqual16(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFUnordNotEqual(ctx.U1, lhs, rhs);
}

Id EmitFPUnordNotEqual32(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFUnordNotEqual(ctx.U1, lhs, rhs);
}

Id EmitFPUnordNotEqual64(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFUnordNotEqual(ctx.U1, lhs, rhs);
}

Id EmitFPOrdLessThan16(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdLessThan(ctx.U1, lhs, rhs);
}

Id EmitFPOrdLessThan32(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdLessThan(ctx.U1, lhs, rhs);
}

Id EmitFPOrdLessThan64(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdLessThan(ctx.U1, lhs, rhs);
}

Id EmitFPUnordLessThan16(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordLessThan, ctx, lhs, rhs);
}

Id EmitFPUnordLessThan32(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordLessThan, ctx, lhs, rhs);
}

Id EmitFPUnordLessThan64(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordLessThan, ctx, lhs, rhs);
}

Id EmitFPOrdGreaterThan16(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdGreaterThan(ctx.U1, lhs, rhs);
}

Id EmitFPOrdGreaterThan32(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdGreaterThan(ctx.U1, lhs, rhs);
}

Id EmitFPOrdGreaterThan64(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdGreaterThan(ctx.U1, lhs, rhs);
}

Id EmitFPUnordGreaterThan16(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordGreaterThan, ctx, lhs, rhs);
}

Id EmitFPUnordGreaterThan32(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordGreaterThan, ctx, lhs, rhs);
}

Id EmitFPUnordGreaterThan64(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordGreaterThan, ctx, lhs, rhs);
}

Id EmitFPOrdLessThanEqual16(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdLessThanEqual(ctx.U1, lhs, rhs);
}

Id EmitFPOrdLessThanEqual32(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdLessThanEqual(ctx.U1, lhs, rhs);
}

Id EmitFPOrdLessThanEqual64(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdLessThanEqual(ctx.U1, lhs, rhs);
}

Id EmitFPUnordLessThanEqual16(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordLessThanEqual, ctx, lhs, rhs);
}

Id EmitFPUnordLessThanEqual32(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordLessThanEqual, ctx, lhs, rhs);
}

Id EmitFPUnordLessThanEqual64(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordLessThanEqual, ctx, lhs, rhs);
}

Id EmitFPOrdGreaterThanEqual16(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdGreaterThanEqual(ctx.U1, lhs, rhs);
}

Id EmitFPOrdGreaterThanEqual32(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdGreaterThanEqual(ctx.U1, lhs, rhs);
}

Id EmitFPOrdGreaterThanEqual64(EmitContext& ctx, Id lhs, Id rhs) {
    return ctx.OpFOrdGreaterThanEqual(ctx.U1, lhs, rhs);
}

Id EmitFPUnordGreaterThanEqual16(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordGreaterThanEqual, ctx, lhs, rhs);
}

Id EmitFPUnordGreaterThanEqual32(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordGreaterThanEqual, ctx, lhs, rhs);
}

Id EmitFPUnordGreaterThanEqual64(EmitContext& ctx, Id lhs, Id rhs) {
    return FPUnordCompare(&EmitContext::OpFUnordGreaterThanEqual, ctx, lhs, rhs);
}

Id EmitFPIsNan16(EmitContext& ctx, Id value) {
    return ctx.OpIsNan(ctx.U1, value);
}

Id EmitFPIsNan32(EmitContext& ctx, Id value) {
    return ctx.OpIsNan(ctx.U1, value);
}

Id EmitFPIsNan64(EmitContext& ctx, Id value) {
    return ctx.OpIsNan(ctx.U1, value);
}

} // namespace Shader::Backend::SPIRV
