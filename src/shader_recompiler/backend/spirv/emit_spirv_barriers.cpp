// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "shader_recompiler/backend/spirv/emit_spirv_instructions.h"
#include "shader_recompiler/backend/spirv/spirv_emit_context.h"

namespace Shader::Backend::SPIRV {
namespace {
void MemoryBarrier(EmitContext& ctx, spv::Scope scope) {
    const auto semantics{
        spv::MemorySemanticsMask::AcquireRelease | spv::MemorySemanticsMask::UniformMemory |
        spv::MemorySemanticsMask::WorkgroupMemory | spv::MemorySemanticsMask::AtomicCounterMemory |
        spv::MemorySemanticsMask::ImageMemory};
    ctx.OpMemoryBarrier(ctx.Const(static_cast<u32>(scope)), ctx.Const(static_cast<u32>(semantics)));
}
spv::Scope WorkgroupMemoryScope(const EmitContext& ctx) {
    switch (ctx.stage) {
    case Stage::Compute:
    case Stage::Task:
    case Stage::Mesh:
        return spv::Scope::Workgroup;
    default:
        return spv::Scope::Device;
    }
}
} // Anonymous namespace

void EmitBarrier(EmitContext& ctx) {
    const Id workgroup{ctx.Const(static_cast<u32>(spv::Scope::Workgroup))};
    if (ctx.stage == Stage::TessellationControl) {
        const Id invocation{ctx.Const(static_cast<u32>(spv::Scope::Invocation))};
        ctx.OpControlBarrier(workgroup, invocation, ctx.u32_zero_value);
        return;
    }
    const auto memory_semantics{spv::MemorySemanticsMask::AcquireRelease |
                                spv::MemorySemanticsMask::WorkgroupMemory};
    ctx.OpControlBarrier(workgroup, ctx.Const(static_cast<u32>(WorkgroupMemoryScope(ctx))),
                         ctx.Const(static_cast<u32>(memory_semantics)));
}

void EmitWorkgroupMemoryBarrier(EmitContext& ctx) {
    MemoryBarrier(ctx, WorkgroupMemoryScope(ctx));
}

void EmitDeviceMemoryBarrier(EmitContext& ctx) {
    MemoryBarrier(ctx, spv::Scope::Device);
}

} // namespace Shader::Backend::SPIRV
