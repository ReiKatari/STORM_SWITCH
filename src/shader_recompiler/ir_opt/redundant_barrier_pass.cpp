// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "shader_recompiler/frontend/ir/program.h"
#include "shader_recompiler/ir_opt/passes.h"

namespace Shader::Optimization {

namespace {

[[nodiscard]] int BarrierStrength(IR::Opcode op) noexcept {
    switch (op) {
    case IR::Opcode::WorkgroupMemoryBarrier:
        return 1;
    case IR::Opcode::DeviceMemoryBarrier:
        return 2;
    case IR::Opcode::Barrier:
        return 3;
    default:
        return 0;
    }
}

[[nodiscard]] bool MayAccessMemoryOrSynchronize(IR::Opcode op) noexcept {
    switch (op) {
    case IR::Opcode::Barrier:
    case IR::Opcode::WorkgroupMemoryBarrier:
    case IR::Opcode::DeviceMemoryBarrier:
        return false;
    case IR::Opcode::LoadGlobalU8:
    case IR::Opcode::LoadGlobalS8:
    case IR::Opcode::LoadGlobalU16:
    case IR::Opcode::LoadGlobalS16:
    case IR::Opcode::LoadGlobal32:
    case IR::Opcode::LoadGlobal64:
    case IR::Opcode::LoadGlobal128:
    case IR::Opcode::WriteGlobalU8:
    case IR::Opcode::WriteGlobalS8:
    case IR::Opcode::WriteGlobalU16:
    case IR::Opcode::WriteGlobalS16:
    case IR::Opcode::WriteGlobal32:
    case IR::Opcode::WriteGlobal64:
    case IR::Opcode::WriteGlobal128:
    case IR::Opcode::LoadStorageU8:
    case IR::Opcode::LoadStorageS8:
    case IR::Opcode::LoadStorageU16:
    case IR::Opcode::LoadStorageS16:
    case IR::Opcode::LoadStorage32:
    case IR::Opcode::LoadStorage64:
    case IR::Opcode::LoadStorage128:
    case IR::Opcode::WriteStorageU8:
    case IR::Opcode::WriteStorageS8:
    case IR::Opcode::WriteStorageU16:
    case IR::Opcode::WriteStorageS16:
    case IR::Opcode::WriteStorage32:
    case IR::Opcode::WriteStorage64:
    case IR::Opcode::WriteStorage128:
    case IR::Opcode::LoadSharedU8:
    case IR::Opcode::LoadSharedS8:
    case IR::Opcode::LoadSharedU16:
    case IR::Opcode::LoadSharedS16:
    case IR::Opcode::LoadSharedU32:
    case IR::Opcode::LoadSharedU64:
    case IR::Opcode::LoadSharedU128:
    case IR::Opcode::WriteSharedU8:
    case IR::Opcode::WriteSharedU16:
    case IR::Opcode::WriteSharedU32:
    case IR::Opcode::WriteSharedU64:
    case IR::Opcode::WriteSharedU128:
    case IR::Opcode::LoadLocal:
    case IR::Opcode::WriteLocal:
        return true;
    default:
        // Conservatively treat unknown opcodes (atomics, images, textures, calls) as memory ops
        // unless they are clearly pure ALU/metadata/identity instructions.
        return op != IR::Opcode::Identity && op != IR::Opcode::Void && op != IR::Opcode::Phi &&
               op != IR::Opcode::SelectU1 && op != IR::Opcode::SelectU8 &&
               op != IR::Opcode::SelectU16 && op != IR::Opcode::SelectU32 &&
               op != IR::Opcode::SelectU64 && op != IR::Opcode::SelectF32 &&
               op != IR::Opcode::SelectF64;
    }
}

} // namespace

void RedundantBarrierPass(IR::Program& program) {
    for (IR::Block* const block : program.blocks) {
        if (!block) {
            continue;
        }
        int last_barrier_strength = 0;
        for (IR::Inst& inst : block->Instructions()) {
            const IR::Opcode op = inst.GetOpcode();
            const int strength = BarrierStrength(op);
            if (strength > 0) {
                if (last_barrier_strength >= strength) {
                    inst.Invalidate();
                    continue;
                }
                last_barrier_strength = strength;
            } else if (MayAccessMemoryOrSynchronize(op)) {
                last_barrier_strength = 0;
            }
        }
    }
}

} // namespace Shader::Optimization
