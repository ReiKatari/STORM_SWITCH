// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <bit>
#include <tuple>
#include <unordered_set>

#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "shader_recompiler/backend/spirv/emit_spirv_instructions.h"
#include "shader_recompiler/backend/spirv/spirv_emit_context.h"

namespace Shader::Backend::SPIRV {
namespace {
Id SharedPointer(EmitContext& ctx, Id offset, u32 index_offset = 0) {
    const Id shift_id{ctx.Const(2U)};
    Id index{ctx.OpShiftRightArithmetic(ctx.U32[1], offset, shift_id)};
    if (index_offset > 0) {
        index = ctx.OpIAdd(ctx.U32[1], index, ctx.Const(index_offset));
    }
    return ctx.uses_explicit_workgroup_layout
               ? ctx.OpAccessChain(ctx.shared_u32, ctx.shared_memory_u32, ctx.u32_zero_value, index)
               : ctx.OpAccessChain(ctx.shared_u32, ctx.shared_memory_u32, index);
}

Id StorageIndex(EmitContext& ctx, const IR::Value& offset, size_t element_size) {
    if (offset.IsImmediate()) {
        const u32 imm_offset{static_cast<u32>(offset.U32() / element_size)};
        return ctx.Const(imm_offset);
    }
    const u32 shift{static_cast<u32>(std::countr_zero(element_size))};
    const Id index{ctx.Def(offset)};
    if (shift == 0) {
        return index;
    }
    const Id shift_id{ctx.Const(shift)};
    return ctx.OpShiftRightLogical(ctx.U32[1], index, shift_id);
}

Id StoragePointer(EmitContext& ctx, const StorageTypeDefinition& type_def,
                  Id StorageDefinitions::*member_ptr, const IR::Value& binding,
                  const IR::Value& offset, size_t element_size) {
    if (!binding.IsImmediate()) {
        throw NotImplementedException("Dynamic storage buffer indexing");
    }
    const Id ssbo{ctx.ssbos[binding.U32()].*member_ptr};
    const Id index{StorageIndex(ctx, offset, element_size)};
    return ctx.OpAccessChain(type_def.element, ssbo, ctx.u32_zero_value, index);
}

std::pair<Id, Id> AtomicArgs(EmitContext& ctx) {
    const Id scope{ctx.Const(static_cast<u32>(spv::Scope::Device))};
    const Id semantics{ctx.u32_zero_value};
    return {scope, semantics};
}

Id SharedAtomicU32(EmitContext& ctx, Id offset, Id value,
                   Id (Sirit::Module::*atomic_func)(Id, Id, Id, Id, Id)) {
    const Id pointer{SharedPointer(ctx, offset)};
    const auto [scope, semantics]{AtomicArgs(ctx)};
    return (ctx.*atomic_func)(ctx.U32[1], pointer, scope, semantics, value);
}

Id StorageAtomicU32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset, Id value,
                    Id (Sirit::Module::*atomic_func)(Id, Id, Id, Id, Id)) {
    const Id pointer{StoragePointer(ctx, ctx.storage_types.U32, &StorageDefinitions::U32, binding,
                                    offset, sizeof(u32))};
    const auto [scope, semantics]{AtomicArgs(ctx)};
    return (ctx.*atomic_func)(ctx.U32[1], pointer, scope, semantics, value);
}

Id StorageAtomicU64(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset, Id value,
                    Id (Sirit::Module::*atomic_func)(Id, Id, Id, Id, Id),
                    Id (Sirit::Module::*non_atomic_func)(Id, Id, Id)) {
    if (!ctx.profile.support_descriptor_aliasing) {
        LOG_WARNING(Shader_SPIRV, "Descriptor aliasing not supported, this cannot be atomic.");
        return ctx.ConstantNull(ctx.U64);
    }

    if (ctx.profile.support_int64_atomics) {
        const Id pointer{StoragePointer(ctx, ctx.storage_types.U64, &StorageDefinitions::U64,
                                        binding, offset, sizeof(u64))};
        const auto [scope, semantics]{AtomicArgs(ctx)};
        return (ctx.*atomic_func)(ctx.U64, pointer, scope, semantics, value);
    }
    LOG_WARNING(Shader_SPIRV, "Int64 atomics not supported, fallback to non-atomic");
    const Id pointer{StoragePointer(ctx, ctx.storage_types.U32x2, &StorageDefinitions::U32x2,
                                    binding, offset, sizeof(u32[2]))};
    const Id original_value{ctx.OpBitcast(ctx.U64, ctx.OpLoad(ctx.U32[2], pointer))};
    const Id result{(ctx.*non_atomic_func)(ctx.U64, value, original_value)};
    ctx.OpStore(pointer, ctx.OpBitcast(ctx.U32[2], result));
    return original_value;
}

Id StorageAtomicU32x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset, Id value,
                      Id (Sirit::Module::*non_atomic_func)(Id, Id, Id)) {
    if (!ctx.profile.support_descriptor_aliasing) {
        LOG_WARNING(Shader_SPIRV, "Descriptor aliasing not supported, this cannot be atomic.");
        return ctx.ConstantNull(ctx.U32[2]);
    }

    LOG_WARNING(Shader_SPIRV, "Int64 atomics not supported, fallback to non-atomic");
    const Id pointer{StoragePointer(ctx, ctx.storage_types.U32x2, &StorageDefinitions::U32x2,
                                    binding, offset, sizeof(u32[2]))};
    const Id original_value{ctx.OpLoad(ctx.U32[2], pointer)};
    const Id result{(ctx.*non_atomic_func)(ctx.U32[2], value, original_value)};
    ctx.OpStore(pointer, result);
    return original_value;
}
Id GlobalAtomic(EmitContext& ctx, IR::Opcode opcode, Id result_type, const IR::Value& address,
                Id value) {
    if (!ctx.profile.support_int64) {
        LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring global atomic");
        return ctx.ConstantNull(result_type);
    }
    const auto it{ctx.global_atomic_funcs.find(opcode)};
    if (it == ctx.global_atomic_funcs.end() || !Sirit::ValidId(it->second)) {
        LOG_WARNING(Shader_SPIRV, "Global atomic {} has no routable storage buffer", opcode);
        return ctx.ConstantNull(result_type);
    }
    return ctx.OpFunctionCall(result_type, it->second, ctx.Def(address), value);
}

Id GlobalAtomic64(EmitContext& ctx, IR::Opcode opcode, const IR::Value& address, Id value) {
    if (!ctx.profile.support_descriptor_aliasing) {
        LOG_WARNING(Shader_SPIRV, "Descriptor aliasing not supported, this cannot be atomic.");
        return ctx.ConstantNull(ctx.U64);
    }
    return GlobalAtomic(ctx, opcode, ctx.U64, address, value);
}
} // Anonymous namespace

void EmitContext::DefineGlobalAtomicFunctions(const IR::Program& program) {
    const Info& info{program.info};
    const Id zero{u32_zero_value};
    const Id scope{Const(static_cast<u32>(spv::Scope::Device))};
    std::unordered_set<IR::Opcode> used_ops;
    for (const IR::Block* block : program.blocks) {
        for (const IR::Inst& inst : block->Instructions()) {
            used_ops.insert(inst.GetOpcode());
        }
    }
    using DefPtr = Id StorageDefinitions::*;
    const auto def_global_fn{[&](Id ret_t, Id val_t, DefPtr mem, Id elem_ptr, u32 shift,
                                 auto&& body) {
        const Id func{
            OpFunction(ret_t, spv::FunctionControlMask::MaskNone, TypeFunction(ret_t, U64, val_t))};
        const Id addr{OpFunctionParameter(U64)};
        const Id val{OpFunctionParameter(val_t)};
        DefineGlobalMemoryMatch(info, mem, addr, elem_ptr, shift, 1,
                                [&](Id ptr, size_t idx, Id off, bool) { body(ptr, idx, off, val); });
        OpReturnValue(ConstantNull(ret_t));
        OpFunctionEnd();
        return func;
    }};
    using AtomicMemFn = Id (Sirit::Module::*)(Id, Id, Id, Id, Id);
    constexpr std::array<std::pair<IR::Opcode, AtomicMemFn>, 9> atomic32_ops{{
        {IR::Opcode::GlobalAtomicIAdd32, &Sirit::Module::OpAtomicIAdd},
        {IR::Opcode::GlobalAtomicSMin32, &Sirit::Module::OpAtomicSMin},
        {IR::Opcode::GlobalAtomicUMin32, &Sirit::Module::OpAtomicUMin},
        {IR::Opcode::GlobalAtomicSMax32, &Sirit::Module::OpAtomicSMax},
        {IR::Opcode::GlobalAtomicUMax32, &Sirit::Module::OpAtomicUMax},
        {IR::Opcode::GlobalAtomicAnd32, &Sirit::Module::OpAtomicAnd},
        {IR::Opcode::GlobalAtomicOr32, &Sirit::Module::OpAtomicOr},
        {IR::Opcode::GlobalAtomicXor32, &Sirit::Module::OpAtomicXor},
        {IR::Opcode::GlobalAtomicExchange32, &Sirit::Module::OpAtomicExchange},
    }};
    for (const auto& [op, spv_op] : atomic32_ops) {
        if (used_ops.contains(op)) {
            global_atomic_funcs.emplace(
                op, def_global_fn(U32[1], U32[1], &StorageDefinitions::U32,
                                  storage_types.U32.element, 2, [&](Id ptr, size_t, Id, Id val) {
                                      OpReturnValue((this->*spv_op)(U32[1], ptr, scope, zero, val));
                                  }));
        }
    }
    enum class CasWrap { None, BitcastU32, PackHalf };
    struct CasGlobalSpec {
        IR::Opcode op;
        Id cas_fn;
        Id arg_t;
        Id ret_t;
        CasWrap wrap;
    };
    const std::array cas_global_ops{
        CasGlobalSpec{IR::Opcode::GlobalAtomicInc32, increment_cas_ssbo, U32[1], U32[1],
                      CasWrap::None},
        CasGlobalSpec{IR::Opcode::GlobalAtomicDec32, decrement_cas_ssbo, U32[1], U32[1],
                      CasWrap::None},
        CasGlobalSpec{IR::Opcode::GlobalAtomicAddF32, f32_add_cas, F32[1], F32[1], CasWrap::None},
        CasGlobalSpec{IR::Opcode::GlobalAtomicAddF16x2, f16x2_add_cas, F16[2], U32[1],
                      CasWrap::BitcastU32},
        CasGlobalSpec{IR::Opcode::GlobalAtomicMinF16x2, f16x2_min_cas, F16[2], U32[1],
                      CasWrap::BitcastU32},
        CasGlobalSpec{IR::Opcode::GlobalAtomicMaxF16x2, f16x2_max_cas, F16[2], U32[1],
                      CasWrap::BitcastU32},
        CasGlobalSpec{IR::Opcode::GlobalAtomicAddF32x2, f32x2_add_cas, F32[2], U32[1],
                      CasWrap::PackHalf},
        CasGlobalSpec{IR::Opcode::GlobalAtomicMinF32x2, f32x2_min_cas, F32[2], U32[1],
                      CasWrap::PackHalf},
        CasGlobalSpec{IR::Opcode::GlobalAtomicMaxF32x2, f32x2_max_cas, F32[2], U32[1],
                      CasWrap::PackHalf},
    };
    for (const CasGlobalSpec& spec : cas_global_ops) {
        if (!used_ops.contains(spec.op) || !Sirit::ValidId(spec.cas_fn)) {
            continue;
        }
        const Id cas_ret{spec.wrap == CasWrap::None ? spec.ret_t : spec.arg_t};
        global_atomic_funcs.emplace(
            spec.op,
            def_global_fn(spec.ret_t, spec.arg_t, &StorageDefinitions::U32,
                          storage_types.U32.element, 2,
                          [&](Id, size_t ssbo_idx, Id ssbo_off, Id val) {
                              const Id base_idx{OpShiftRightLogical(U32[1], ssbo_off, Const(2u))};
                              const Id res{OpFunctionCall(cas_ret, spec.cas_fn, base_idx, val,
                                                          ssbos[ssbo_idx].U32)};
                              OpReturnValue(spec.wrap == CasWrap::BitcastU32
                                                ? OpBitcast(U32[1], res)
                                            : spec.wrap == CasWrap::PackHalf
                                                ? OpPackHalf2x16(U32[1], res)
                                                : res);
                          }));
    }
    if (!profile.support_descriptor_aliasing) {
        return;
    }
    using NonAtomicFn = Id (Sirit::Module::*)(Id, Id, Id);
    constexpr std::array<std::tuple<IR::Opcode, AtomicMemFn, NonAtomicFn>, 9> atomic64_ops{{
        {IR::Opcode::GlobalAtomicIAdd64, &Sirit::Module::OpAtomicIAdd, &Sirit::Module::OpIAdd},
        {IR::Opcode::GlobalAtomicSMin64, &Sirit::Module::OpAtomicSMin, &Sirit::Module::OpSMin},
        {IR::Opcode::GlobalAtomicUMin64, &Sirit::Module::OpAtomicUMin, &Sirit::Module::OpUMin},
        {IR::Opcode::GlobalAtomicSMax64, &Sirit::Module::OpAtomicSMax, &Sirit::Module::OpSMax},
        {IR::Opcode::GlobalAtomicUMax64, &Sirit::Module::OpAtomicUMax, &Sirit::Module::OpUMax},
        {IR::Opcode::GlobalAtomicAnd64, &Sirit::Module::OpAtomicAnd, &Sirit::Module::OpBitwiseAnd},
        {IR::Opcode::GlobalAtomicOr64, &Sirit::Module::OpAtomicOr, &Sirit::Module::OpBitwiseOr},
        {IR::Opcode::GlobalAtomicXor64, &Sirit::Module::OpAtomicXor, &Sirit::Module::OpBitwiseXor},
        {IR::Opcode::GlobalAtomicExchange64, &Sirit::Module::OpAtomicExchange, nullptr},
    }};
    for (const auto& [op, spv_op, non_atomic_op] : atomic64_ops) {
        if (!used_ops.contains(op)) {
            continue;
        }
        if (profile.support_int64_atomics) {
            global_atomic_funcs.emplace(
                op, def_global_fn(U64, U64, &StorageDefinitions::U64, storage_types.U64.element, 3,
                                  [&](Id ptr, size_t, Id, Id val) {
                                      OpReturnValue((this->*spv_op)(U64, ptr, scope, zero, val));
                                  }));
        } else {
            global_atomic_funcs.emplace(
                op, def_global_fn(U64, U64, &StorageDefinitions::U32, storage_types.U32.element, 2,
                                  [&](Id, size_t ssbo_idx, Id ssbo_off, Id val) {
                                      const Id idx{OpShiftRightLogical(U32[1], ssbo_off, Const(2u))};
                                      const Id ssbo{ssbos[ssbo_idx].U32};
                                      const Id p0{
                                          OpAccessChain(storage_types.U32.element, ssbo, zero, idx)};
                                      const Id p1{OpAccessChain(storage_types.U32.element, ssbo,
                                                                zero, OpIAdd(U32[1], idx, Const(1u)))};
                                      const Id orig{OpBitcast(
                                          U64, OpCompositeConstruct(U32[2], OpLoad(U32[1], p0),
                                                                    OpLoad(U32[1], p1)))};
                                      const Id res{non_atomic_op
                                                       ? (this->*non_atomic_op)(U64, val, orig)
                                                       : val};
                                      const Id vec{OpBitcast(U32[2], res)};
                                      OpStore(p0, OpCompositeExtract(U32[1], vec, 0u));
                                      OpStore(p1, OpCompositeExtract(U32[1], vec, 1u));
                                      OpReturnValue(orig);
                                  }));
        }
    }
}

Id EmitSharedAtomicIAdd32(EmitContext& ctx, Id offset, Id value) {
    return SharedAtomicU32(ctx, offset, value, &Sirit::Module::OpAtomicIAdd);
}

Id EmitSharedAtomicSMin32(EmitContext& ctx, Id offset, Id value) {
    return SharedAtomicU32(ctx, offset, value, &Sirit::Module::OpAtomicSMin);
}

Id EmitSharedAtomicUMin32(EmitContext& ctx, Id offset, Id value) {
    return SharedAtomicU32(ctx, offset, value, &Sirit::Module::OpAtomicUMin);
}

Id EmitSharedAtomicSMax32(EmitContext& ctx, Id offset, Id value) {
    return SharedAtomicU32(ctx, offset, value, &Sirit::Module::OpAtomicSMax);
}

Id EmitSharedAtomicUMax32(EmitContext& ctx, Id offset, Id value) {
    return SharedAtomicU32(ctx, offset, value, &Sirit::Module::OpAtomicUMax);
}

Id EmitSharedAtomicInc32(EmitContext& ctx, Id offset, Id value) {
    const Id shift_id{ctx.Const(2U)};
    const Id index{ctx.OpShiftRightArithmetic(ctx.U32[1], offset, shift_id)};
    return ctx.OpFunctionCall(ctx.U32[1], ctx.increment_cas_shared, index, value);
}

Id EmitSharedAtomicDec32(EmitContext& ctx, Id offset, Id value) {
    const Id shift_id{ctx.Const(2U)};
    const Id index{ctx.OpShiftRightArithmetic(ctx.U32[1], offset, shift_id)};
    return ctx.OpFunctionCall(ctx.U32[1], ctx.decrement_cas_shared, index, value);
}

Id EmitSharedAtomicAnd32(EmitContext& ctx, Id offset, Id value) {
    return SharedAtomicU32(ctx, offset, value, &Sirit::Module::OpAtomicAnd);
}

Id EmitSharedAtomicOr32(EmitContext& ctx, Id offset, Id value) {
    return SharedAtomicU32(ctx, offset, value, &Sirit::Module::OpAtomicOr);
}

Id EmitSharedAtomicXor32(EmitContext& ctx, Id offset, Id value) {
    return SharedAtomicU32(ctx, offset, value, &Sirit::Module::OpAtomicXor);
}

Id EmitSharedAtomicExchange32(EmitContext& ctx, Id offset, Id value) {
    return SharedAtomicU32(ctx, offset, value, &Sirit::Module::OpAtomicExchange);
}

Id EmitSharedAtomicCompareExchange32(EmitContext& ctx, Id offset, Id comparator, Id value) {
    const Id pointer{SharedPointer(ctx, offset)};
    const auto [scope, semantics]{AtomicArgs(ctx)};
    return ctx.OpAtomicCompareExchange(ctx.U32[1], pointer, scope, semantics, semantics, value,
                                       comparator);
}

Id EmitSharedAtomicExchange64(EmitContext& ctx, Id offset, Id value) {
    if (ctx.profile.support_shared_int64_atomics && ctx.uses_explicit_workgroup_layout) {
        const Id shift_id{ctx.Const(3U)};
        const Id index{ctx.OpShiftRightArithmetic(ctx.U32[1], offset, shift_id)};
        const Id pointer{
            ctx.OpAccessChain(ctx.shared_u64, ctx.shared_memory_u64, ctx.u32_zero_value, index)};
        const auto [scope, semantics]{AtomicArgs(ctx)};
        return ctx.OpAtomicExchange(ctx.U64, pointer, scope, semantics, value);
    }
    LOG_WARNING(Shader_SPIRV, "Int64 atomics not supported, fallback to non-atomic");
    const Id pointer_1{SharedPointer(ctx, offset, 0)};
    const Id pointer_2{SharedPointer(ctx, offset, 1)};
    const Id value_1{ctx.OpLoad(ctx.U32[1], pointer_1)};
    const Id value_2{ctx.OpLoad(ctx.U32[1], pointer_2)};
    const Id new_vector{ctx.OpBitcast(ctx.U32[2], value)};
    ctx.OpStore(pointer_1, ctx.OpCompositeExtract(ctx.U32[1], new_vector, 0U));
    ctx.OpStore(pointer_2, ctx.OpCompositeExtract(ctx.U32[1], new_vector, 1U));
    return ctx.OpBitcast(ctx.U64, ctx.OpCompositeConstruct(ctx.U32[2], value_1, value_2));
}

Id EmitSharedAtomicExchange32x2(EmitContext& ctx, Id offset, Id value) {
    LOG_WARNING(Shader_SPIRV, "Int64 atomics not supported, fallback to non-atomic");
    const Id pointer_1{SharedPointer(ctx, offset, 0)};
    const Id pointer_2{SharedPointer(ctx, offset, 1)};
    const Id value_1{ctx.OpLoad(ctx.U32[1], pointer_1)};
    const Id value_2{ctx.OpLoad(ctx.U32[1], pointer_2)};
    const Id new_vector{ctx.OpBitcast(ctx.U32[2], value)};
    ctx.OpStore(pointer_1, ctx.OpCompositeExtract(ctx.U32[1], new_vector, 0U));
    ctx.OpStore(pointer_2, ctx.OpCompositeExtract(ctx.U32[1], new_vector, 1U));
    return ctx.OpCompositeConstruct(ctx.U32[2], value_1, value_2);
}

Id EmitStorageAtomicIAdd32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value) {
    return StorageAtomicU32(ctx, binding, offset, value, &Sirit::Module::OpAtomicIAdd);
}

Id EmitStorageAtomicSMin32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value) {
    return StorageAtomicU32(ctx, binding, offset, value, &Sirit::Module::OpAtomicSMin);
}

Id EmitStorageAtomicUMin32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value) {
    return StorageAtomicU32(ctx, binding, offset, value, &Sirit::Module::OpAtomicUMin);
}

Id EmitStorageAtomicSMax32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value) {
    return StorageAtomicU32(ctx, binding, offset, value, &Sirit::Module::OpAtomicSMax);
}

Id EmitStorageAtomicUMax32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value) {
    return StorageAtomicU32(ctx, binding, offset, value, &Sirit::Module::OpAtomicUMax);
}

Id EmitStorageAtomicInc32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                          Id value) {
    const Id ssbo{ctx.ssbos[binding.U32()].U32};
    const Id base_index{StorageIndex(ctx, offset, sizeof(u32))};
    return ctx.OpFunctionCall(ctx.U32[1], ctx.increment_cas_ssbo, base_index, value, ssbo);
}

Id EmitStorageAtomicDec32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                          Id value) {
    const Id ssbo{ctx.ssbos[binding.U32()].U32};
    const Id base_index{StorageIndex(ctx, offset, sizeof(u32))};
    return ctx.OpFunctionCall(ctx.U32[1], ctx.decrement_cas_ssbo, base_index, value, ssbo);
}

Id EmitStorageAtomicAnd32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                          Id value) {
    return StorageAtomicU32(ctx, binding, offset, value, &Sirit::Module::OpAtomicAnd);
}

Id EmitStorageAtomicOr32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                         Id value) {
    return StorageAtomicU32(ctx, binding, offset, value, &Sirit::Module::OpAtomicOr);
}

Id EmitStorageAtomicXor32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                          Id value) {
    return StorageAtomicU32(ctx, binding, offset, value, &Sirit::Module::OpAtomicXor);
}

Id EmitStorageAtomicExchange32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                               Id value) {
    return StorageAtomicU32(ctx, binding, offset, value, &Sirit::Module::OpAtomicExchange);
}

Id EmitStorageAtomicIAdd64(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value) {
    return StorageAtomicU64(ctx, binding, offset, value, &Sirit::Module::OpAtomicIAdd,
                            &Sirit::Module::OpIAdd);
}

Id EmitStorageAtomicSMin64(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value) {
    return StorageAtomicU64(ctx, binding, offset, value, &Sirit::Module::OpAtomicSMin,
                            &Sirit::Module::OpSMin);
}

Id EmitStorageAtomicUMin64(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value) {
    return StorageAtomicU64(ctx, binding, offset, value, &Sirit::Module::OpAtomicUMin,
                            &Sirit::Module::OpUMin);
}

Id EmitStorageAtomicSMax64(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value) {
    return StorageAtomicU64(ctx, binding, offset, value, &Sirit::Module::OpAtomicSMax,
                            &Sirit::Module::OpSMax);
}

Id EmitStorageAtomicUMax64(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value) {
    return StorageAtomicU64(ctx, binding, offset, value, &Sirit::Module::OpAtomicUMax,
                            &Sirit::Module::OpUMax);
}

Id EmitStorageAtomicAnd64(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                          Id value) {
    return StorageAtomicU64(ctx, binding, offset, value, &Sirit::Module::OpAtomicAnd,
                            &Sirit::Module::OpBitwiseAnd);
}

Id EmitStorageAtomicOr64(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                         Id value) {
    return StorageAtomicU64(ctx, binding, offset, value, &Sirit::Module::OpAtomicOr,
                            &Sirit::Module::OpBitwiseOr);
}

Id EmitStorageAtomicXor64(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                          Id value) {
    return StorageAtomicU64(ctx, binding, offset, value, &Sirit::Module::OpAtomicXor,
                            &Sirit::Module::OpBitwiseXor);
}

Id EmitStorageAtomicExchange64(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                               Id value) {
    if (ctx.profile.support_int64_atomics) {
        const Id pointer{StoragePointer(ctx, ctx.storage_types.U64, &StorageDefinitions::U64,
                                        binding, offset, sizeof(u64))};
        const auto [scope, semantics]{AtomicArgs(ctx)};
        return ctx.OpAtomicExchange(ctx.U64, pointer, scope, semantics, value);
    }
    LOG_WARNING(Shader_SPIRV, "Int64 atomics not supported, fallback to non-atomic");
    const Id pointer{StoragePointer(ctx, ctx.storage_types.U32x2, &StorageDefinitions::U32x2,
                                    binding, offset, sizeof(u32[2]))};
    const Id original{ctx.OpBitcast(ctx.U64, ctx.OpLoad(ctx.U32[2], pointer))};
    ctx.OpStore(pointer, value);
    return original;
}

Id EmitStorageAtomicIAdd32x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                             Id value) {
    return StorageAtomicU32x2(ctx, binding, offset, value, &Sirit::Module::OpIAdd);
}

Id EmitStorageAtomicSMin32x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                             Id value) {
    return StorageAtomicU32x2(ctx, binding, offset, value, &Sirit::Module::OpSMin);
}

Id EmitStorageAtomicUMin32x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                             Id value) {
    return StorageAtomicU32x2(ctx, binding, offset, value, &Sirit::Module::OpUMin);
}

Id EmitStorageAtomicSMax32x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                             Id value) {
    return StorageAtomicU32x2(ctx, binding, offset, value, &Sirit::Module::OpSMax);
}

Id EmitStorageAtomicUMax32x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                             Id value) {
    return StorageAtomicU32x2(ctx, binding, offset, value, &Sirit::Module::OpUMax);
}

Id EmitStorageAtomicAnd32x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                            Id value) {
    return StorageAtomicU32x2(ctx, binding, offset, value, &Sirit::Module::OpBitwiseAnd);
}

Id EmitStorageAtomicOr32x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value) {
    return StorageAtomicU32x2(ctx, binding, offset, value, &Sirit::Module::OpBitwiseOr);
}

Id EmitStorageAtomicXor32x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                            Id value) {
    return StorageAtomicU32x2(ctx, binding, offset, value, &Sirit::Module::OpBitwiseXor);
}

Id EmitStorageAtomicExchange32x2(EmitContext& ctx, const IR::Value& binding,
                                 const IR::Value& offset, Id value) {
    LOG_WARNING(Shader_SPIRV, "Int64 atomics not supported, fallback to non-atomic");
    const Id pointer{StoragePointer(ctx, ctx.storage_types.U32x2, &StorageDefinitions::U32x2,
                                    binding, offset, sizeof(u32[2]))};
    const Id original{ctx.OpLoad(ctx.U32[2], pointer)};
    ctx.OpStore(pointer, value);
    return original;
}

Id EmitStorageAtomicAddF32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value) {
    const Id ssbo{ctx.ssbos[binding.U32()].U32};
    const Id base_index{StorageIndex(ctx, offset, sizeof(u32))};
    return ctx.OpFunctionCall(ctx.F32[1], ctx.f32_add_cas, base_index, value, ssbo);
}

Id EmitStorageAtomicAddF16x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                             Id value) {
    const Id ssbo{ctx.ssbos[binding.U32()].U32};
    const Id base_index{StorageIndex(ctx, offset, sizeof(u32))};
    const Id result{ctx.OpFunctionCall(ctx.F16[2], ctx.f16x2_add_cas, base_index, value, ssbo)};
    return ctx.OpBitcast(ctx.U32[1], result);
}

Id EmitStorageAtomicAddF32x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                             Id value) {
    const Id ssbo{ctx.ssbos[binding.U32()].U32};
    const Id base_index{StorageIndex(ctx, offset, sizeof(u32))};
    const Id result{ctx.OpFunctionCall(ctx.F32[2], ctx.f32x2_add_cas, base_index, value, ssbo)};
    return ctx.OpPackHalf2x16(ctx.U32[1], result);
}

Id EmitStorageAtomicMinF16x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                             Id value) {
    const Id ssbo{ctx.ssbos[binding.U32()].U32};
    const Id base_index{StorageIndex(ctx, offset, sizeof(u32))};
    const Id result{ctx.OpFunctionCall(ctx.F16[2], ctx.f16x2_min_cas, base_index, value, ssbo)};
    return ctx.OpBitcast(ctx.U32[1], result);
}

Id EmitStorageAtomicMinF32x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                             Id value) {
    const Id ssbo{ctx.ssbos[binding.U32()].U32};
    const Id base_index{StorageIndex(ctx, offset, sizeof(u32))};
    const Id result{ctx.OpFunctionCall(ctx.F32[2], ctx.f32x2_min_cas, base_index, value, ssbo)};
    return ctx.OpPackHalf2x16(ctx.U32[1], result);
}

Id EmitStorageAtomicMaxF16x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                             Id value) {
    const Id ssbo{ctx.ssbos[binding.U32()].U32};
    const Id base_index{StorageIndex(ctx, offset, sizeof(u32))};
    const Id result{ctx.OpFunctionCall(ctx.F16[2], ctx.f16x2_max_cas, base_index, value, ssbo)};
    return ctx.OpBitcast(ctx.U32[1], result);
}

Id EmitStorageAtomicMaxF32x2(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                             Id value) {
    const Id ssbo{ctx.ssbos[binding.U32()].U32};
    const Id base_index{StorageIndex(ctx, offset, sizeof(u32))};
    const Id result{ctx.OpFunctionCall(ctx.F32[2], ctx.f32x2_max_cas, base_index, value, ssbo)};
    return ctx.OpPackHalf2x16(ctx.U32[1], result);
}

Id EmitGlobalAtomicIAdd32(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicIAdd32, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicSMin32(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicSMin32, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicUMin32(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicUMin32, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicSMax32(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicSMax32, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicUMax32(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicUMax32, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicInc32(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicInc32, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicDec32(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicDec32, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicAnd32(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicAnd32, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicOr32(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicOr32, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicXor32(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicXor32, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicExchange32(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicExchange32, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicIAdd64(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic64(ctx, IR::Opcode::GlobalAtomicIAdd64, address, value);
}

Id EmitGlobalAtomicSMin64(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic64(ctx, IR::Opcode::GlobalAtomicSMin64, address, value);
}

Id EmitGlobalAtomicUMin64(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic64(ctx, IR::Opcode::GlobalAtomicUMin64, address, value);
}

Id EmitGlobalAtomicSMax64(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic64(ctx, IR::Opcode::GlobalAtomicSMax64, address, value);
}

Id EmitGlobalAtomicUMax64(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic64(ctx, IR::Opcode::GlobalAtomicUMax64, address, value);
}

Id EmitGlobalAtomicInc64(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "GlobalAtomicInc64 is unsupported");
    return ctx.profile.support_int64 ? ctx.ConstantNull(ctx.U64) : Id{};
}

Id EmitGlobalAtomicDec64(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "GlobalAtomicDec64 is unsupported");
    return ctx.profile.support_int64 ? ctx.ConstantNull(ctx.U64) : Id{};
}

Id EmitGlobalAtomicAnd64(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic64(ctx, IR::Opcode::GlobalAtomicAnd64, address, value);
}

Id EmitGlobalAtomicOr64(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic64(ctx, IR::Opcode::GlobalAtomicOr64, address, value);
}

Id EmitGlobalAtomicXor64(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic64(ctx, IR::Opcode::GlobalAtomicXor64, address, value);
}

Id EmitGlobalAtomicExchange64(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic64(ctx, IR::Opcode::GlobalAtomicExchange64, address, value);
}

Id EmitGlobalAtomicIAdd32x2(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring global atomic");
    return ctx.ConstantNull(ctx.U32[2]);
}

Id EmitGlobalAtomicSMin32x2(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring global atomic");
    return ctx.ConstantNull(ctx.U32[2]);
}

Id EmitGlobalAtomicUMin32x2(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring global atomic");
    return ctx.ConstantNull(ctx.U32[2]);
}

Id EmitGlobalAtomicSMax32x2(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring global atomic");
    return ctx.ConstantNull(ctx.U32[2]);
}

Id EmitGlobalAtomicUMax32x2(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring global atomic");
    return ctx.ConstantNull(ctx.U32[2]);
}

Id EmitGlobalAtomicInc32x2(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring global atomic");
    return ctx.ConstantNull(ctx.U32[2]);
}

Id EmitGlobalAtomicDec32x2(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring global atomic");
    return ctx.ConstantNull(ctx.U32[2]);
}

Id EmitGlobalAtomicAnd32x2(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring global atomic");
    return ctx.ConstantNull(ctx.U32[2]);
}

Id EmitGlobalAtomicOr32x2(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring global atomic");
    return ctx.ConstantNull(ctx.U32[2]);
}

Id EmitGlobalAtomicXor32x2(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring global atomic");
    return ctx.ConstantNull(ctx.U32[2]);
}

Id EmitGlobalAtomicExchange32x2(EmitContext& ctx) {
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring global atomic");
    return ctx.ConstantNull(ctx.U32[2]);
}

Id EmitGlobalAtomicAddF32(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicAddF32, ctx.F32[1], address, value);
}

Id EmitGlobalAtomicAddF16x2(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicAddF16x2, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicAddF32x2(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicAddF32x2, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicMinF16x2(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicMinF16x2, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicMinF32x2(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicMinF32x2, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicMaxF16x2(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicMaxF16x2, ctx.U32[1], address, value);
}

Id EmitGlobalAtomicMaxF32x2(EmitContext& ctx, const IR::Value& address, Id value) {
    return GlobalAtomic(ctx, IR::Opcode::GlobalAtomicMaxF32x2, ctx.U32[1], address, value);
}

} // namespace Shader::Backend::SPIRV
