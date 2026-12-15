// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <bit>

#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "shader_recompiler/backend/spirv/emit_spirv_instructions.h"
#include "shader_recompiler/backend/spirv/spirv_emit_context.h"

namespace Shader::Backend::SPIRV {
namespace {
Id StorageIndex(EmitContext& ctx, const IR::Value& offset, size_t element_size,
                u32 index_offset = 0) {
    if (offset.IsImmediate()) {
        const u32 imm_offset{static_cast<u32>(offset.U32() / element_size) + index_offset};
        return ctx.Const(imm_offset);
    }
    const u32 shift{static_cast<u32>(std::countr_zero(element_size))};
    Id index{ctx.Def(offset)};
    if (shift != 0) {
        const Id shift_id{ctx.Const(shift)};
        index = ctx.OpShiftRightLogical(ctx.U32[1], index, shift_id);
    }
    if (index_offset != 0) {
        index = ctx.OpIAdd(ctx.U32[1], index, ctx.Const(index_offset));
    }
    return index;
}

Id StoragePointer(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                  const StorageTypeDefinition& type_def, size_t element_size,
                  Id StorageDefinitions::*member_ptr, u32 index_offset = 0) {
    if (!binding.IsImmediate()) {
        throw NotImplementedException("Dynamic storage buffer indexing");
    }
    const Id ssbo{ctx.ssbos[binding.U32()].*member_ptr};
    const Id index{StorageIndex(ctx, offset, element_size, index_offset)};
    return ctx.OpAccessChain(type_def.element, ssbo, ctx.u32_zero_value, index);
}

Id LoadStorage(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset, Id result_type,
               const StorageTypeDefinition& type_def, size_t element_size,
               Id StorageDefinitions::*member_ptr, u32 index_offset = 0) {
    const Id pointer{
        StoragePointer(ctx, binding, offset, type_def, element_size, member_ptr, index_offset)};
    return ctx.OpLoad(result_type, pointer);
}

Id LoadStorage32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                 u32 index_offset = 0) {
    return LoadStorage(ctx, binding, offset, ctx.U32[1], ctx.storage_types.U32, sizeof(u32),
                       &StorageDefinitions::U32, index_offset);
}

void WriteStorage(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset, Id value,
                  const StorageTypeDefinition& type_def, size_t element_size,
                  Id StorageDefinitions::*member_ptr, u32 index_offset = 0) {
    const Id pointer{
        StoragePointer(ctx, binding, offset, type_def, element_size, member_ptr, index_offset)};
    ctx.OpStore(pointer, value);
}

void WriteStorage32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset, Id value,
                    u32 index_offset = 0) {
    WriteStorage(ctx, binding, offset, value, ctx.storage_types.U32, sizeof(u32),
                 &StorageDefinitions::U32, index_offset);
}

void WriteStorageByCasLoop(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                           Id value, Id bit_offset, Id bit_count) {
    const Id pointer{StoragePointer(ctx, binding, offset, ctx.storage_types.U32, sizeof(u32),
                                    &StorageDefinitions::U32)};
    ctx.OpFunctionCall(ctx.TypeVoid(), ctx.write_storage_cas_loop_func, pointer, value, bit_offset,
                       bit_count);
}
void WriteGlobalByCasLoop(EmitContext& ctx, Id address, Id value, u32 byte_mask, u32 bit_count) {
    if (!ctx.profile.support_int64) {
        LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring memory operation");
        return;
    }
    if (!Sirit::ValidId(ctx.atomic_cmpxchg_global_func_u32)) {
        LOG_WARNING(Shader_SPIRV, "Global sub-word write has no routable CAS helper");
        return;
    }
    const Id aligned_addr{ctx.OpBitwiseAnd(ctx.U64, address, ctx.Constant(ctx.U64, ~u64{3}))};
    const Id low_addr{ctx.OpUConvert(ctx.U32[1], address)};
    const Id byte_offset{ctx.OpBitwiseAnd(ctx.U32[1], low_addr, ctx.Const(byte_mask))};
    const Id bit_offset{ctx.OpShiftLeftLogical(ctx.U32[1], byte_offset, ctx.Const(3u))};
    const Id count_id{ctx.Const(bit_count)};

    const Id beginloop_label{ctx.OpLabel()};
    const Id body_label{ctx.OpLabel()};
    const Id continue_label{ctx.OpLabel()};
    const Id endloop_label{ctx.OpLabel()};
    ctx.OpBranch(beginloop_label);

    ctx.AddLabel(beginloop_label);
    ctx.OpLoopMerge(endloop_label, continue_label, spv::LoopControlMask::MaskNone);
    ctx.OpBranch(body_label);

    ctx.AddLabel(body_label);
    const Id expected_value{
        ctx.OpFunctionCall(ctx.U32[1], ctx.load_global_func_u32, aligned_addr)};
    const Id desired_value{
        ctx.OpBitFieldInsert(ctx.U32[1], expected_value, value, bit_offset, count_id)};
    const Id actual_value{ctx.OpFunctionCall(ctx.U32[1], ctx.atomic_cmpxchg_global_func_u32,
                                             aligned_addr, expected_value, desired_value)};
    const Id store_successful{ctx.OpIEqual(ctx.U1, expected_value, actual_value)};
    ctx.OpBranchConditional(store_successful, endloop_label, continue_label);

    ctx.AddLabel(continue_label);
    ctx.OpBranch(beginloop_label);

    ctx.AddLabel(endloop_label);
}

bool VectorViewIsExact(EmitContext& ctx, const IR::Value& offset, u32 size) {
    if (!ctx.profile.support_descriptor_aliasing) {
        return false;
    }
    if (offset.IsImmediate()) {
        return offset.U32() % size == 0;
    }
    return false;
}

} // Anonymous namespace

Id EmitLoadGlobalU8(EmitContext& ctx, Id address) {
    if (!ctx.profile.support_int64) {
        LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring memory operation");
        return ctx.Const(0u);
    }
    const Id aligned_addr{ctx.OpBitwiseAnd(ctx.U64, address, ctx.Constant(ctx.U64, ~u64{3}))};
    const Id word{ctx.OpFunctionCall(ctx.U32[1], ctx.load_global_func_u32, aligned_addr)};
    const Id low_addr{ctx.OpUConvert(ctx.U32[1], address)};
    const Id byte_offset{ctx.OpBitwiseAnd(ctx.U32[1], low_addr, ctx.Const(3u))};
    const Id bit_offset{ctx.OpShiftLeftLogical(ctx.U32[1], byte_offset, ctx.Const(3u))};
    return ctx.OpBitFieldUExtract(ctx.U32[1], word, bit_offset, ctx.Const(8u));
}

Id EmitLoadGlobalS8(EmitContext& ctx, Id address) {
    if (!ctx.profile.support_int64) {
        LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring memory operation");
        return ctx.Const(0u);
    }
    const Id aligned_addr{ctx.OpBitwiseAnd(ctx.U64, address, ctx.Constant(ctx.U64, ~u64{3}))};
    const Id word{ctx.OpFunctionCall(ctx.U32[1], ctx.load_global_func_u32, aligned_addr)};
    const Id low_addr{ctx.OpUConvert(ctx.U32[1], address)};
    const Id byte_offset{ctx.OpBitwiseAnd(ctx.U32[1], low_addr, ctx.Const(3u))};
    const Id bit_offset{ctx.OpShiftLeftLogical(ctx.U32[1], byte_offset, ctx.Const(3u))};
    return ctx.OpBitFieldSExtract(ctx.U32[1], word, bit_offset, ctx.Const(8u));
}

Id EmitLoadGlobalU16(EmitContext& ctx, Id address) {
    if (!ctx.profile.support_int64) {
        LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring memory operation");
        return ctx.Const(0u);
    }
    const Id aligned_addr{ctx.OpBitwiseAnd(ctx.U64, address, ctx.Constant(ctx.U64, ~u64{3}))};
    const Id word{ctx.OpFunctionCall(ctx.U32[1], ctx.load_global_func_u32, aligned_addr)};
    const Id low_addr{ctx.OpUConvert(ctx.U32[1], address)};
    const Id byte_offset{ctx.OpBitwiseAnd(ctx.U32[1], low_addr, ctx.Const(2u))};
    const Id bit_offset{ctx.OpShiftLeftLogical(ctx.U32[1], byte_offset, ctx.Const(3u))};
    return ctx.OpBitFieldUExtract(ctx.U32[1], word, bit_offset, ctx.Const(16u));
}

Id EmitLoadGlobalS16(EmitContext& ctx, Id address) {
    if (!ctx.profile.support_int64) {
        LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring memory operation");
        return ctx.Const(0u);
    }
    const Id aligned_addr{ctx.OpBitwiseAnd(ctx.U64, address, ctx.Constant(ctx.U64, ~u64{3}))};
    const Id word{ctx.OpFunctionCall(ctx.U32[1], ctx.load_global_func_u32, aligned_addr)};
    const Id low_addr{ctx.OpUConvert(ctx.U32[1], address)};
    const Id byte_offset{ctx.OpBitwiseAnd(ctx.U32[1], low_addr, ctx.Const(2u))};
    const Id bit_offset{ctx.OpShiftLeftLogical(ctx.U32[1], byte_offset, ctx.Const(3u))};
    return ctx.OpBitFieldSExtract(ctx.U32[1], word, bit_offset, ctx.Const(16u));
}

Id EmitLoadGlobal32(EmitContext& ctx, Id address) {
    if (ctx.profile.support_int64) {
        return ctx.OpFunctionCall(ctx.U32[1], ctx.load_global_func_u32, address);
    }
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring memory operation");
    return ctx.Const(0u);
}

Id EmitLoadGlobal64(EmitContext& ctx, Id address) {
    if (ctx.profile.support_int64) {
        return ctx.OpFunctionCall(ctx.U32[2], ctx.load_global_func_u32x2, address);
    }
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring memory operation");
    return ctx.Const(0u, 0u);
}

Id EmitLoadGlobal128(EmitContext& ctx, Id address) {
    if (ctx.profile.support_int64) {
        return ctx.OpFunctionCall(ctx.U32[4], ctx.load_global_func_u32x4, address);
    }
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring memory operation");
    return ctx.Const(0u, 0u, 0u, 0u);
}

void EmitWriteGlobalU8(EmitContext& ctx, Id address, Id value) {
    WriteGlobalByCasLoop(ctx, address, value, 3u, 8u);
}

void EmitWriteGlobalS8(EmitContext& ctx, Id address, Id value) {
    WriteGlobalByCasLoop(ctx, address, value, 3u, 8u);
}

void EmitWriteGlobalU16(EmitContext& ctx, Id address, Id value) {
    WriteGlobalByCasLoop(ctx, address, value, 2u, 16u);
}

void EmitWriteGlobalS16(EmitContext& ctx, Id address, Id value) {
    WriteGlobalByCasLoop(ctx, address, value, 2u, 16u);
}

void EmitWriteGlobal32(EmitContext& ctx, Id address, Id value) {
    if (ctx.profile.support_int64) {
        ctx.OpFunctionCall(ctx.void_id, ctx.write_global_func_u32, address, value);
        return;
    }
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring memory operation");
}

void EmitWriteGlobal64(EmitContext& ctx, Id address, Id value) {
    if (ctx.profile.support_int64) {
        ctx.OpFunctionCall(ctx.void_id, ctx.write_global_func_u32x2, address, value);
        return;
    }
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring memory operation");
}

void EmitWriteGlobal128(EmitContext& ctx, Id address, Id value) {
    if (ctx.profile.support_int64) {
        ctx.OpFunctionCall(ctx.void_id, ctx.write_global_func_u32x4, address, value);
        return;
    }
    LOG_WARNING(Shader_SPIRV, "Int64 not supported, ignoring memory operation");
}

Id EmitLoadStorageU8(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset) {
    if (ctx.profile.support_int8 && ctx.profile.support_storage_buffer_8bit &&
        ctx.profile.support_descriptor_aliasing) {
        return ctx.OpUConvert(ctx.U32[1],
                              LoadStorage(ctx, binding, offset, ctx.U8, ctx.storage_types.U8,
                                          sizeof(u8), &StorageDefinitions::U8));
    } else {
        return ctx.OpBitFieldUExtract(ctx.U32[1], LoadStorage32(ctx, binding, offset),
                                      ctx.BitOffset8(offset), ctx.Const(8u));
    }
}

Id EmitLoadStorageS8(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset) {
    if (ctx.profile.support_int8 && ctx.profile.support_storage_buffer_8bit &&
        ctx.profile.support_descriptor_aliasing) {
        return ctx.OpSConvert(ctx.U32[1],
                              LoadStorage(ctx, binding, offset, ctx.S8, ctx.storage_types.S8,
                                          sizeof(s8), &StorageDefinitions::S8));
    } else {
        return ctx.OpBitFieldSExtract(ctx.U32[1], LoadStorage32(ctx, binding, offset),
                                      ctx.BitOffset8(offset), ctx.Const(8u));
    }
}

Id EmitLoadStorageU16(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset) {
    if (ctx.profile.support_int16 && ctx.profile.support_storage_buffer_16bit &&
        ctx.profile.support_descriptor_aliasing) {
        return ctx.OpUConvert(ctx.U32[1],
                              LoadStorage(ctx, binding, offset, ctx.U16, ctx.storage_types.U16,
                                          sizeof(u16), &StorageDefinitions::U16));
    } else {
        return ctx.OpBitFieldUExtract(ctx.U32[1], LoadStorage32(ctx, binding, offset),
                                      ctx.BitOffset16(offset), ctx.Const(16u));
    }
}

Id EmitLoadStorageS16(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset) {
    if (ctx.profile.support_int16 && ctx.profile.support_storage_buffer_16bit &&
        ctx.profile.support_descriptor_aliasing) {
        return ctx.OpSConvert(ctx.U32[1],
                              LoadStorage(ctx, binding, offset, ctx.S16, ctx.storage_types.S16,
                                          sizeof(s16), &StorageDefinitions::S16));
    } else {
        return ctx.OpBitFieldSExtract(ctx.U32[1], LoadStorage32(ctx, binding, offset),
                                      ctx.BitOffset16(offset), ctx.Const(16u));
    }
}

Id EmitLoadStorage32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset) {
    return LoadStorage32(ctx, binding, offset);
}

Id EmitLoadStorage64(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset) {
    if (VectorViewIsExact(ctx, offset, sizeof(u32[2]))) {
        return LoadStorage(ctx, binding, offset, ctx.U32[2], ctx.storage_types.U32x2,
                           sizeof(u32[2]), &StorageDefinitions::U32x2);
    } else {
        return ctx.OpCompositeConstruct(ctx.U32[2], LoadStorage32(ctx, binding, offset, 0),
                                        LoadStorage32(ctx, binding, offset, 1));
    }
}

Id EmitLoadStorage128(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset) {
    if (VectorViewIsExact(ctx, offset, sizeof(u32[4]))) {
        return LoadStorage(ctx, binding, offset, ctx.U32[4], ctx.storage_types.U32x4,
                           sizeof(u32[4]), &StorageDefinitions::U32x4);
    } else {
        return ctx.OpCompositeConstruct(ctx.U32[4], LoadStorage32(ctx, binding, offset, 0),
                                        LoadStorage32(ctx, binding, offset, 1),
                                        LoadStorage32(ctx, binding, offset, 2),
                                        LoadStorage32(ctx, binding, offset, 3));
    }
}

void EmitWriteStorageU8(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                        Id value) {
    if (ctx.profile.support_int8 && ctx.profile.support_storage_buffer_8bit &&
        ctx.profile.support_descriptor_aliasing) {
        WriteStorage(ctx, binding, offset, ctx.OpSConvert(ctx.U8, value), ctx.storage_types.U8,
                     sizeof(u8), &StorageDefinitions::U8);
    } else {
        WriteStorageByCasLoop(ctx, binding, offset, value, ctx.BitOffset8(offset), ctx.Const(8u));
    }
}

void EmitWriteStorageS8(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                        Id value) {
    if (ctx.profile.support_int8 && ctx.profile.support_storage_buffer_8bit &&
        ctx.profile.support_descriptor_aliasing) {
        WriteStorage(ctx, binding, offset, ctx.OpSConvert(ctx.S8, value), ctx.storage_types.S8,
                     sizeof(s8), &StorageDefinitions::S8);
    } else {
        WriteStorageByCasLoop(ctx, binding, offset, value, ctx.BitOffset8(offset), ctx.Const(8u));
    }
}

void EmitWriteStorageU16(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                         Id value) {
    if (ctx.profile.support_int16 && ctx.profile.support_storage_buffer_16bit &&
        ctx.profile.support_descriptor_aliasing) {
        WriteStorage(ctx, binding, offset, ctx.OpSConvert(ctx.U16, value), ctx.storage_types.U16,
                     sizeof(u16), &StorageDefinitions::U16);
    } else {
        WriteStorageByCasLoop(ctx, binding, offset, value, ctx.BitOffset16(offset), ctx.Const(16u));
    }
}

void EmitWriteStorageS16(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                         Id value) {
    if (ctx.profile.support_int16 && ctx.profile.support_storage_buffer_16bit &&
        ctx.profile.support_descriptor_aliasing) {
        WriteStorage(ctx, binding, offset, ctx.OpSConvert(ctx.S16, value), ctx.storage_types.S16,
                     sizeof(s16), &StorageDefinitions::S16);
    } else {
        WriteStorageByCasLoop(ctx, binding, offset, value, ctx.BitOffset16(offset), ctx.Const(16u));
    }
}

void EmitWriteStorage32(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                        Id value) {
    WriteStorage32(ctx, binding, offset, value);
}

void EmitWriteStorage64(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                        Id value) {
    if (VectorViewIsExact(ctx, offset, sizeof(u32[2]))) {
        WriteStorage(ctx, binding, offset, value, ctx.storage_types.U32x2, sizeof(u32[2]),
                     &StorageDefinitions::U32x2);
    } else {
        for (u32 index = 0; index < 2; ++index) {
            const Id element{ctx.OpCompositeExtract(ctx.U32[1], value, index)};
            WriteStorage32(ctx, binding, offset, element, index);
        }
    }
}

void EmitWriteStorage128(EmitContext& ctx, const IR::Value& binding, const IR::Value& offset,
                         Id value) {
    if (VectorViewIsExact(ctx, offset, sizeof(u32[4]))) {
        WriteStorage(ctx, binding, offset, value, ctx.storage_types.U32x4, sizeof(u32[4]),
                     &StorageDefinitions::U32x4);
    } else {
        for (u32 index = 0; index < 4; ++index) {
            const Id element{ctx.OpCompositeExtract(ctx.U32[1], value, index)};
            WriteStorage32(ctx, binding, offset, element, index);
        }
    }
}

} // namespace Shader::Backend::SPIRV
