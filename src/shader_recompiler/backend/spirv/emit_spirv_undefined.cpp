// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdlib>

#include "shader_recompiler/backend/spirv/emit_spirv_instructions.h"
#include "shader_recompiler/backend/spirv/spirv_emit_context.h"
#include "common/settings.h"

namespace Shader::Backend::SPIRV {
namespace {
// Registers read before any write are zero rather than OpUndef, as NVIDIA hardware and drivers
// give them; AMD's OpUndef is whatever the register held. Title 1's glow pass exits before
// writing its colour on some pixels, which AMD blended in as green patches on the road.
// EDEN_NX2_UNDEF_ZERO=0 emits OpUndef again.
bool UndefIsZero() {
    static const char* const value = Settings::GetDebugOverride("EDEN_NX2_UNDEF_ZERO");
    if (value != nullptr) {
        return value[0] != '0';
    }
    return Settings::IsCurrentProgramSwitch2();
}
} // Anonymous namespace

Id EmitUndefU1(EmitContext& ctx) {
    return UndefIsZero() ? ctx.false_value : ctx.OpUndef(ctx.U1);
}

Id EmitUndefU8(EmitContext& ctx) {
    if (!Sirit::ValidId(ctx.U8)) {
        return UndefIsZero() ? ctx.u32_zero_value : ctx.OpUndef(ctx.U32[1]);
    }
    return UndefIsZero() ? ctx.Constant(ctx.U8, u32{0}) : ctx.OpUndef(ctx.U8);
}

Id EmitUndefU16(EmitContext& ctx) {
    if (!Sirit::ValidId(ctx.U16)) {
        return UndefIsZero() ? ctx.u32_zero_value : ctx.OpUndef(ctx.U32[1]);
    }
    return UndefIsZero() ? ctx.Constant(ctx.U16, u32{0}) : ctx.OpUndef(ctx.U16);
}

Id EmitUndefU32(EmitContext& ctx) {
    return UndefIsZero() ? ctx.u32_zero_value : ctx.OpUndef(ctx.U32[1]);
}

Id EmitUndefU64(EmitContext& ctx) {
    if (!Sirit::ValidId(ctx.U64)) {
        return UndefIsZero() ? ctx.u32_zero_value : ctx.OpUndef(ctx.U32[1]);
    }
    return UndefIsZero() ? ctx.Constant(ctx.U64, u64{0}) : ctx.OpUndef(ctx.U64);
}

} // namespace Shader::Backend::SPIRV
