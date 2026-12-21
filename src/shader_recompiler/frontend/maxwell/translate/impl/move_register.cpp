// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>

#include "common/bit_field.h"
#include "common/common_types.h"
#include "shader_recompiler/exception.h"
#include "shader_recompiler/frontend/maxwell/translate/impl/impl.h"

namespace Shader::Maxwell {
namespace {
void MOV(TranslatorVisitor& v, u64 insn, const IR::U32& src, bool is_mov32i = false,
         bool banked = false) {
    union {
        u64 raw;
        BitField<0, 8, u64> dest_reg;
        BitField<8, 2, u64> dest_bank;
        BitField<10, 2, u64> src_bank;
        BitField<12, 4, u64> unused_high;
        BitField<39, 4, u64> mask;
        BitField<12, 4, u64> mov32i_mask;
    } const mov{insn};

    u64 mask = is_mov32i ? mov.mov32i_mask : mov.mask;
    if (mask != 0xf && mask != 0x1) {
        static std::atomic<bool> logged{false};
        if (!logged.exchange(true, std::memory_order_relaxed)) {
            LOG_WARNING(Shader, "(STUBBED) Masked Mov");
        }
        return;
    }
    const u32 bank = (banked && mov.unused_high == 0 && mov.dest_bank < 3 && mov.src_bank < 3)
                         ? static_cast<u32>(mov.dest_bank)
                         : 0U;
    v.X(v.ResolveBankedReg(bank, static_cast<u32>(mov.dest_reg)), src);
}
} // Anonymous namespace

void TranslatorVisitor::MOV_reg(u64 insn) {
    MOV(*this, insn, GetBankedReg20(insn), false, true);
}

void TranslatorVisitor::MOV_cbuf(u64 insn) {
    MOV(*this, insn, GetCbuf(insn));
}

void TranslatorVisitor::MOV_imm(u64 insn) {
    MOV(*this, insn, GetImm20(insn));
}

void TranslatorVisitor::MOV32I(u64 insn) {
    MOV(*this, insn, GetImm32(insn), true);
}

} // namespace Shader::Maxwell
