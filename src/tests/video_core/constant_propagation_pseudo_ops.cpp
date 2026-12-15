// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <optional>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

#include "shader_recompiler/environment.h"
#include "shader_recompiler/frontend/ir/attribute.h"
#include "shader_recompiler/frontend/ir/basic_block.h"
#include "shader_recompiler/frontend/ir/ir_emitter.h"
#include "shader_recompiler/frontend/ir/opcodes.h"
#include "shader_recompiler/frontend/ir/program.h"
#include "shader_recompiler/frontend/ir/value.h"
#include "shader_recompiler/ir_opt/passes.h"
#include "shader_recompiler/object_pool.h"

namespace {

namespace IR = Shader::IR;

class StubEnvironment final : public Shader::Environment {
public:
    u64 ReadInstruction(u32) override {
        throw std::logic_error("unexpected instruction read");
    }
    u32 ReadCbufValue(u32, u32) override {
        throw std::logic_error("unexpected cbuf read");
    }
    Shader::TextureType ReadTextureType(u32) override {
        return {};
    }
    Shader::TexturePixelFormat ReadTexturePixelFormat(u32) override {
        return {};
    }
    bool IsTexturePixelFormatInteger(u32) override {
        return false;
    }
    u32 ReadViewportTransformState() override {
        return 1;
    }
    u32 TextureBoundBuffer() const override {
        return 0;
    }
    u32 LocalMemorySize() const override {
        return 0;
    }
    u32 SharedMemorySize() const override {
        return 0;
    }
    std::array<u32, 3> WorkgroupSize() const override {
        return {};
    }
    bool HasHLEMacroState() const override {
        return false;
    }
    std::optional<Shader::ReplaceConstant> GetReplaceConstBuffer(u32, u32) override {
        return std::nullopt;
    }
    void Dump(u64, u64) override {}
};

bool BlockHasOpcode(const IR::Block& block, IR::Opcode opcode) {
    for (const IR::Inst& inst : block) {
        if (inst.GetOpcode() == opcode) {
            return true;
        }
    }
    return false;
}

void RunOptAndVerify(Shader::Environment& env, IR::Program& program) {
    Shader::Optimization::ConstantPropagationPass(env, program);
    Shader::Optimization::IdentityRemovalPass(program);
    Shader::Optimization::DeadCodeEliminationPass(program);
    Shader::Optimization::VerificationPass(program);
}

} // namespace

TEST_CASE("ConstantPropagation folds BitwiseOr/Xor/And/IMul/IAdd when CC flags are unused",
          "[shader_recompiler][constprop]") {
    StubEnvironment env;
    Shader::ObjectPool<IR::Inst> inst_pool;
    IR::Block block{inst_pool};
    IR::IREmitter ir{block};

    const IR::U32 src{ir.GetAttributeU32(IR::Attribute::Generic0X)};

    // BitwiseOr32(src, 0) with unused Z and S flags -> folds directly to src.
    const IR::U32 or_zero{ir.BitwiseOr(src, ir.Imm32(0U))};
    (void)ir.GetZeroFromOp(or_zero);
    (void)ir.GetSignFromOp(or_zero);

    // BitwiseXor32(src, 0) with unused Z flag -> folds directly to src.
    const IR::U32 xor_zero{ir.BitwiseXor(src, ir.Imm32(0U))};
    (void)ir.GetZeroFromOp(xor_zero);

    // BitwiseXor32(src, src) with unused S flag -> folds to 0.
    const IR::U32 xor_self{ir.BitwiseXor(src, src)};
    (void)ir.GetSignFromOp(xor_self);

    // BitwiseAnd32(src, ~0U) with unused Z/S flags -> folds to src.
    const IR::U32 and_all{ir.BitwiseAnd(src, ir.Imm32(~0U))};
    (void)ir.GetZeroFromOp(and_all);
    (void)ir.GetSignFromOp(and_all);

    // IMul32(src, 1) and IAdd32(src, 0) with unused C/O flags -> fold to src.
    const IR::U32 mul_one{ir.IMul(src, ir.Imm32(1U))};
    (void)ir.GetCarryFromOp(mul_one);
    (void)ir.GetOverflowFromOp(mul_one);

    const IR::U32 add_zero{ir.IAdd(src, ir.Imm32(0U))};
    (void)ir.GetZeroFromOp(add_zero);

    // Keep all results live via attribute outputs so only constant folding can remove the ops.
    ir.SetAttribute(IR::Attribute::Generic0X, ir.BitCast<IR::F32, IR::U32>(or_zero), ir.Imm32(0U));
    ir.SetAttribute(IR::Attribute::Generic0Y, ir.BitCast<IR::F32, IR::U32>(xor_zero), ir.Imm32(0U));
    ir.SetAttribute(IR::Attribute::Generic0Z, ir.BitCast<IR::F32, IR::U32>(xor_self), ir.Imm32(0U));
    ir.SetAttribute(IR::Attribute::Generic0W, ir.BitCast<IR::F32, IR::U32>(and_all), ir.Imm32(0U));
    ir.SetAttribute(IR::Attribute::Generic1X, ir.BitCast<IR::F32, IR::U32>(mul_one), ir.Imm32(0U));
    ir.SetAttribute(IR::Attribute::Generic1Y, ir.BitCast<IR::F32, IR::U32>(add_zero), ir.Imm32(0U));

    IR::Program program{};
    program.blocks.push_back(&block);
    program.post_order_blocks.push_back(&block);

    RunOptAndVerify(env, program);

    CHECK_FALSE(BlockHasOpcode(block, IR::Opcode::BitwiseOr32));
    CHECK_FALSE(BlockHasOpcode(block, IR::Opcode::BitwiseXor32));
    CHECK_FALSE(BlockHasOpcode(block, IR::Opcode::BitwiseAnd32));
    CHECK_FALSE(BlockHasOpcode(block, IR::Opcode::IMul32));
    CHECK_FALSE(BlockHasOpcode(block, IR::Opcode::IAdd32));
    CHECK_FALSE(BlockHasOpcode(block, IR::Opcode::GetZeroFromOp));
    CHECK_FALSE(BlockHasOpcode(block, IR::Opcode::GetSignFromOp));
    CHECK_FALSE(BlockHasOpcode(block, IR::Opcode::GetCarryFromOp));
    CHECK_FALSE(BlockHasOpcode(block, IR::Opcode::GetOverflowFromOp));
}

TEST_CASE("ConstantPropagation preserves BitwiseOr/Xor/And when CC flags are live",
          "[shader_recompiler][constprop]") {
    StubEnvironment env;
    Shader::ObjectPool<IR::Inst> inst_pool;
    IR::Block block{inst_pool};
    IR::IREmitter ir{block};

    const IR::U32 src{ir.GetAttributeU32(IR::Attribute::Generic0X)};

    // Live Z flag + dead S flag on BitwiseOr32(src, 0): must keep BitwiseOr32 and drop dead S.
    const IR::U32 or_zero{ir.BitwiseOr(src, ir.Imm32(0U))};
    const IR::U1 or_z{ir.GetZeroFromOp(or_zero)};
    (void)ir.GetSignFromOp(or_zero);

    // Live S flag on BitwiseXor32(src, 0): must keep BitwiseXor32 so GetSignFromOp has valid parent.
    const IR::U32 xor_zero{ir.BitwiseXor(src, ir.Imm32(0U))};
    const IR::U1 xor_s{ir.GetSignFromOp(xor_zero)};

    // Live Z flag on BitwiseAnd32(src, ~0U): must keep BitwiseAnd32.
    const IR::U32 and_all{ir.BitwiseAnd(src, ir.Imm32(~0U))};
    const IR::U1 and_z{ir.GetZeroFromOp(and_all)};

    const IR::U32 out_or{ir.Select(or_z, ir.Imm32(1U), or_zero)};
    const IR::U32 out_xor{ir.Select(xor_s, ir.Imm32(2U), xor_zero)};
    const IR::U32 out_and{ir.Select(and_z, ir.Imm32(3U), and_all)};

    ir.SetAttribute(IR::Attribute::Generic0X, ir.BitCast<IR::F32, IR::U32>(out_or), ir.Imm32(0U));
    ir.SetAttribute(IR::Attribute::Generic0Y, ir.BitCast<IR::F32, IR::U32>(out_xor), ir.Imm32(0U));
    ir.SetAttribute(IR::Attribute::Generic0Z, ir.BitCast<IR::F32, IR::U32>(out_and), ir.Imm32(0U));

    IR::Program program{};
    program.blocks.push_back(&block);
    program.post_order_blocks.push_back(&block);

    RunOptAndVerify(env, program);

    CHECK(BlockHasOpcode(block, IR::Opcode::BitwiseOr32));
    CHECK(BlockHasOpcode(block, IR::Opcode::BitwiseXor32));
    CHECK(BlockHasOpcode(block, IR::Opcode::BitwiseAnd32));
    CHECK(BlockHasOpcode(block, IR::Opcode::GetZeroFromOp));
    CHECK(BlockHasOpcode(block, IR::Opcode::GetSignFromOp));

    // Verify every surviving flag pseudo-op still points to a real ALU instruction, not Identity.
    for (const IR::Inst& inst : block) {
        if (inst.GetOpcode() == IR::Opcode::GetZeroFromOp ||
            inst.GetOpcode() == IR::Opcode::GetSignFromOp) {
            REQUIRE_FALSE(inst.Arg(0).IsImmediate());
            CHECK(inst.Arg(0).Inst()->GetOpcode() != IR::Opcode::Identity);
            CHECK(inst.Arg(0).Inst()->GetOpcode() != IR::Opcode::Void);
        }
    }
}

TEST_CASE("DeadCodeElimination releases associated_insts so subsequent ConstantPropagation folds",
          "[shader_recompiler][constprop]") {
    StubEnvironment env;
    Shader::ObjectPool<IR::Inst> inst_pool;
    IR::Block block{inst_pool};
    IR::IREmitter ir{block};

    const IR::U32 src{ir.GetAttributeU32(IR::Attribute::Generic0X)};
    const IR::U32 or_zero{ir.BitwiseOr(src, ir.Imm32(0U))};
    const IR::U1 z_flag{ir.GetZeroFromOp(or_zero)};
    // Dead consumer of z_flag: keeps z_flag alive until DCE deletes the dead Select chain.
    (void)ir.Select(z_flag, ir.Imm32(1U), ir.Imm32(0U));

    ir.SetAttribute(IR::Attribute::Generic0X, ir.BitCast<IR::F32, IR::U32>(or_zero), ir.Imm32(0U));

    IR::Program program{};
    program.blocks.push_back(&block);
    program.post_order_blocks.push_back(&block);

    // Pass 1: z_flag still has a use (the dead Select), so BitwiseOr32 cannot fold yet.
    Shader::Optimization::ConstantPropagationPass(env, program);
    CHECK(BlockHasOpcode(block, IR::Opcode::BitwiseOr32));
    CHECK(or_zero.Inst()->HasAssociatedPseudoOperation());

    // DCE removes the dead Select and then z_flag, which must reset associated_insts.
    Shader::Optimization::DeadCodeEliminationPass(program);
    CHECK_FALSE(or_zero.Inst()->HasAssociatedPseudoOperation());

    // Pass 2: now ConstantPropagation folds BitwiseOr32(src, 0) -> src.
    RunOptAndVerify(env, program);
    CHECK_FALSE(BlockHasOpcode(block, IR::Opcode::BitwiseOr32));
}
