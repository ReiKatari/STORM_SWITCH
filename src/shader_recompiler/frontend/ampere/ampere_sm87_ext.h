// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <span>
#include <string_view>
#include <vector>

#include "common/common_types.h"
#include "common/settings.h"
#include "shader_recompiler/frontend/ampere/instruction.h"
#include "shader_recompiler/frontend/ampere/register_pressure.h"
#include "shader_recompiler/program_header.h"

namespace Shader::Ampere {

/// 128-byte SM 8.7 (Ampere) Shader Program Header (bytes 0x00..0x7F).
struct AmpereProgramHeader {
    std::array<u32, 32> words{};

    [[nodiscard]] u32 SphType() const noexcept { return words[0] & 0x1fU; }
    [[nodiscard]] u32 Version() const noexcept { return (words[0] >> 5) & 0x1fU; }
    [[nodiscard]] u32 ShaderType() const noexcept { return (words[0] >> 10) & 0xfU; }
    [[nodiscard]] u32 SassVersion() const noexcept { return (words[0] >> 17) & 0xfU; }
    [[nodiscard]] u64 LocalMemorySize() const noexcept {
        return static_cast<u64>(words[1] & 0xffffffU) |
               (static_cast<u64>(words[2] & 0xffffffU) << 24);
    }
    [[nodiscard]] u64 CrsSize() const noexcept { return static_cast<u64>(words[3] & 0xffffffU); }
    [[nodiscard]] u32 MeshMaxVertices() const noexcept { return words[24] & 0xfffU; }
    [[nodiscard]] u32 MeshMaxPrimitives() const noexcept { return words[25] & 0xfffU; }
    [[nodiscard]] u32 MeshPayloadWords() const noexcept { return words[26] & 0xffffU; }
    [[nodiscard]] u32 OutputAttributeMaskLo() const noexcept { return words[20]; }
    [[nodiscard]] u32 OutputAttributeMaskHi() const noexcept { return words[21]; }
};
static_assert(sizeof(AmpereProgramHeader) == 128);

/// Decodes a 128-byte SM 8.7 SPH into the base 80-byte Shader::ProgramHeader and clamped local memory size.
inline void ParseAmpereProgramHeader(const AmpereProgramHeader& amp_sph,
                                     Shader::ProgramHeader& out_sph,
                                     u32& out_local_memory_size) noexcept {
    std::memcpy(&out_sph, amp_sph.words.data(), sizeof(out_sph));
    const u64 local_size = amp_sph.LocalMemorySize();
    const u64 crs_size = amp_sph.CrsSize();
    const u64 max_allowed = static_cast<u64>((std::numeric_limits<u32>::max)()) - crs_size;
    out_local_memory_size = static_cast<u32>((std::min)(local_size, max_allowed)) +
                            static_cast<u32>(crs_size);
}

/// Exact uniform-bank detection matching proven 20.0.1 SM87 lowering without false-positive bank shrink.
[[nodiscard]] inline bool InstructionUsesUniformBank(const Instruction& instruction) noexcept {
    const u32 op = instruction.Bits(0, 12);
    bool uses = false;
    uses |= op == 0xf66 || op == 0xf6c || op == 0xf6f;
    uses |= op == 0xc3e || op == 0x499 || op == 0x2bf || op == 0x4a4;
    uses |= op == 0x987 || ((op == 0x387 || op == 0x983) && instruction.Bits(91, 1));
    uses |= op == 0x3c4 || op == 0x2bd || op == 0x896 || op == 0xf60 || op == 0xc11 || op == 0xd08 ||
            op == 0xc0c || op == 0x986 || op == 0x9a8 || op == 0xc12 || op == 0xc17 || op == 0xe24 ||
            op == 0xc24 || op == 0xd00 || op == 0xd09 || op == 0x9c3 || op == 0xc45 || op == 0x2a4 ||
            op == 0x891 || op == 0x890 || op == 0x290 || op == 0x28c || op == 0x88c || op == 0x287 ||
            op == 0x887 || op == 0x958 || op == 0xab9 || op == 0xabb || op == 0x899 || op == 0xc20 ||
            op == 0xe21 || op == 0xe23 || op == 0xc02 || op == 0x886 || op == 0x3c2 || op == 0xc82 ||
            op == 0x882 || op == 0x292 || op == 0x892 || op == 0x291 || op == 0x981 || op == 0xc13 ||
            op == 0xc10 || op == 0xc23 || op == 0x526 || op == 0x2be || op == 0x8a4 || op == 0xd05 ||
            (op == 0x984 && instruction.Bits(91, 1)) || (op == 0x988 && instruction.Bits(91, 1)) ||
            op == 0x89c || op == 0x883 || op == 0x2a5 || op == 0xd06 || op == 0xf63 || op == 0xf66 ||
            op == 0xf69 || op == 0xc0b || op == 0x8a5 || op == 0x299 || op == 0xc09 || op == 0xc07 ||
            (op == 0x81c && instruction.Bits(67, 1)) || op == 0xc0a ||
            (op == 0x83b && instruction.Bits(91, 1));
    return uses;
}

/// Returns bitmask of GPR operand positions (bit0=16, bit1=24, bit2=32, bit3=64) actually used as GPRs (S2-GPU-17).
[[nodiscard]] inline u32 InstructionGprOperandMask(const Instruction& insn) noexcept {
    const u32 op = insn.Bits(0, 12);
    const u32 form = op >> 9;
    const u32 base = op & 0x1ffU;
    // Control, barriers, NOP, uniform-only datapath (0x080..0x0ff except mixed-GPR ops): no GPR fields.
    if (op == 0x918 || op == 0x91a || op == 0x91f || op == 0x31f || op == 0x941 || op == 0x942 ||
        op == 0x944 || op == 0x945 || op == 0x947 || op == 0x948 || op == 0x949 || op == 0x94d ||
        op == 0x950 || op == 0x958 || op == 0x95b || op == 0x95c || op == 0x992 || op == 0x9ab ||
        op == 0x9af || op == 0xb1d || op == 0xf55 || op == 0xf56 || op == 0x80d || op == 0x81c ||
        (base & 0x180U) == 0x080U) {
        return 0U;
    }
    if (op == 0x3c2 || op == 0x3c4 || op == 0x804) {
        return 2U; // Ra only (Rd is uniform UR or predicate PR)
    }
    if (op == 0x805 || op == 0x919 || op == 0x34e || op == 0x802 || op == 0xa02 || op == 0xc02 ||
        op == 0x908 || op == 0xb08 || op == 0xd08 || op == 0xc3e || op == 0x845 || op == 0x906 ||
        op == 0xb05 || op == 0xd05 || op == 0xd00 || op == 0xd06 || op == 0xd09) {
        return 1U; // Rd only
    }
    if (op == 0x202 || op == 0x300 || op == 0x301 || op == 0x304 || op == 0x305 || op == 0x306 ||
        op == 0x307 || op == 0x308 || op == 0x309 || op == 0x311 || op == 0x312 || op == 0x213 ||
        op == 0xa13 || op == 0xc13 || op == 0x243 || op == 0x245) {
        return (form == 1) ? (1U | 4U) : 1U; // Rd, Rb (if register form)
    }
    if (op == 0x806) {
        return 1U; // VOTE Rd
    }
    if (op == 0x3a2) {
        return 1U; // ELECT Rd
    }
    if (op == 0x381 || op == 0x981 || op == 0x983 || op == 0x984 || op == 0xb82 || op == 0x83b ||
        op == 0xfae || op == 0x923 || op == 0x989 || op == 0x621) {
        return 1U | 2U; // Rd, Ra
    }
    if (op == 0x386 || op == 0x387 || op == 0x388 || op == 0x986 || op == 0x987 || op == 0x988 ||
        op == 0x927 || op == 0x59f || op == 0x98e) {
        return 2U | 4U; // Ra, Rb/data (no Rd, no Rc)
    }
    if (op == 0x589 || op == 0x321) {
        return 1U | 2U | 4U; // Rd, Ra, Rb
    }
    if (op == 0x322) {
        return 2U | 4U | 8U; // Ra, Rb, Rc
    }
    if (base == 0x00b || base == 0x00c || base == 0x02a) {
        return (form == 1) ? (2U | 4U) : 2U; // FSETP/ISETP/DSETP: Ra (+ Rb if reg form)
    }
    if (base == 0x00a || base == 0x009 || base == 0x007 || base == 0x008 || base == 0x017 ||
        base == 0x01b || base == 0x020 || base == 0x028 || base == 0x02a || base == 0x02c ||
        op == 0x81a || op == 0x822) {
        u32 mask = 1U | 2U; // Rd, Ra
        if (form == 1 || form == 7) {
            mask |= 4U; // Rb
        }
        return mask;
    }
    if (op == 0x9a8) {
        return 1U | 4U; // ATOMG uniform addr: Rd (16), data Rb (32); bits 64..69 are URc, not GPR
    }
    u32 mask = 1U | 2U | 8U; // Rd, Ra, Rc
    if (form == 1 || op == 0xb60 || op == 0xf60 || op == 0xb63 || op == 0xf63 || op == 0xb66 ||
        op == 0xf66 || op == 0xb69 || op == 0xf69 || op == 0xb6c || op == 0xf6c || op == 0xb6f ||
        op == 0xf6f || op == 0x38d || op == 0x38c || op == 0x3a8) {
        mask |= 4U;
    }
    return mask;
}

[[nodiscard]] inline bool InstructionRequiresHighRegShadow(const Instruction& insn,
                                                           u32 limit) noexcept {
    const u32 mask = InstructionGprOperandMask(insn);
    static constexpr std::array<u32, 4> kBits{16U, 24U, 32U, 64U};
    for (size_t i = 0; i < kBits.size(); ++i) {
        if ((mask & (1U << i)) == 0U) {
            continue;
        }
        const u32 reg = insn.Bits(kBits[i], 8);
        if (reg >= limit && reg < 255U) {
            return true;
        }
    }
    return false;
}

/// Extended register-pressure shadowing wrapper covering SM 8.7 instructions omitted from register_pressure.h.
inline RegisterPressure PrepareExtendedRegisterPressure(const Instruction& input, u32 reserved) {
    RegisterPressure base = PrepareRegisterPressure(input, reserved);
    if (base.valid) {
        return base;
    }
    RegisterPressure result{input};
    if (reserved < 4 || reserved > 246 || (reserved & 3)) {
        result.valid = false;
        return result;
    }
    const u32 mask = InstructionGprOperandMask(input);
    const u32 op = input.Bits(0, 12);
    const u32 op_base = op & 0x1ffU;
    const bool pair_fp64 = (op_base >= 0x028U && op_base <= 0x02cU);
    struct OpField {
        u32 bit;
        u32 count;
    };
    std::vector<OpField> fields;
    static constexpr std::array<u32, 4> kBits{16U, 24U, 32U, 64U};
    if (op == 0x23cU) {
        const u32 dc_count = input.Bits(76, 1) ? 4U : 2U;
        const u32 a_count = input.Bits(75, 1) ? 4U : 2U;
        const u32 b_count = input.Bits(75, 1) ? 2U : 1U;
        fields.push_back({16U, dc_count});
        fields.push_back({24U, a_count});
        fields.push_back({32U, b_count});
        fields.push_back({64U, dc_count});
    } else if (op >= 0x235U && op <= 0x239U) {
        fields.push_back({16U, 4U});
        fields.push_back({24U, 2U});
        fields.push_back({32U, 1U});
        fields.push_back({64U, 4U});
    } else for (size_t i = 0; i < kBits.size(); ++i) {
        if ((mask & (1U << i)) != 0) {
            const u32 bit = kBits[i];
            if (op_base == 0x00b || op_base == 0x00c) {
                if (bit == 16U || bit == 64U) continue;
            }
            const u32 count = pair_fp64 ? 2U : 1U;
            fields.push_back({bit, count});
        }
    }
    std::array<bool, 256> used{};
    std::array<bool, 64> groups{};
    for (const auto [bit, count] : fields) {
        const u32 reg = input.Bits(bit, 8);
        if (reg == 255U) {
            continue;
        }
        if (reg + count > 255U || (reg < reserved && reg + count > reserved) ||
            (reg >= reserved && reg / 4 != (reg + count - 1) / 4)) {
            result.valid = false;
            return result;
        }
        for (u32 c = 0; c < count; ++c) {
            used[reg + c] = true;
            if (reg + c >= reserved) {
                groups[(reg + c) / 4] = true;
            }
        }
    }
    std::array<u32, 64> mapped{};
    for (u32 g = 0; g < groups.size(); ++g) {
        if (!groups[g]) continue;
        u32 borrow = reserved;
        while (borrow >= 4) {
            borrow -= 4;
            if (!used[borrow] && !used[borrow + 1] && !used[borrow + 2] && !used[borrow + 3]) {
                break;
            }
        }
        if (used[borrow] || used[borrow + 1] || used[borrow + 2] || used[borrow + 3]) {
            result.valid = false;
            return result;
        }
        mapped[g] = borrow;
        for (u32 c = 0; c < 4; ++c) {
            const u32 low = borrow + c, high = g * 4 + c;
            used[low] = true;
            result.prefix.push_back(NativeRegisterCopy(2, low, 0, low));
            result.prefix.push_back(NativeRegisterCopy(0, low, 1, high));
            result.suffix.push_back(NativeRegisterCopy(1, high, 0, low));
            result.suffix.push_back(NativeRegisterCopy(0, low, 2, low));
        }
    }
    for (const auto [bit, count] : fields) {
        const u32 reg = input.Bits(bit, 8);
        if (reg == 255U || reg < reserved) continue;
        const u32 rep = mapped[reg / 4] + (reg % 4);
        result.instruction.words[bit / 32] =
            (result.instruction.words[bit / 32] & ~(0xffU << (bit % 32))) | (rep << (bit % 32));
    }
    result.valid = true;
    return result;
}

/// S2-GPU-28: returns true if a lower-address CALL target inside the captured span is isolated from main flow.
[[nodiscard]] inline bool IsNonOverlappingLowerCall(std::span<const Instruction> code, u32 target,
                                                    u32 exit_index) noexcept {
    if (target == 0 || target >= exit_index || target >= code.size()) {
        return false;
    }
    // Check that the instruction immediately before `target` terminates control flow (BRA/EXIT/RET)
    // so linear execution cannot fall into the library subroutine.
    for (u32 p = target; p-- > 0;) {
        const auto& prev = code[p];
        if (prev.Bits(12, 4) == 15) {
            continue; // @!PT padding
        }
        const u32 op = prev.Bits(0, 12);
        const bool uncond = prev.Bits(12, 4) == 7 && prev.Bits(87, 4) == 7;
        if (!uncond) {
            return false;
        }
        return op == 0x947 || op == 0x94d || op == 0x950;
    }
    return false;
}

/// S2-GPU-20: promotes an out-of-range Maxwell BRA (s24) into an absolute JMP (u32) when target fits 32 bits.
[[nodiscard]] inline bool PromoteOutOfRangeBranch(u64& instruction, u32 target_byte_offset) noexcept {
    if ((instruction & 0xfff0000000000000ULL) != 0xe240000000000000ULL) {
        return false;
    }
    const u64 low_control = instruction & 0x00000000000fffffULL;
    instruction = 0xe210000000000000ULL | low_control | (static_cast<u64>(target_byte_offset) << 20);
    return true;
}

/// Context callbacks passed into SM 8.7 modular lowering helpers.
struct Sm87EmitContext {
    const Instruction& insn;
    u32 index;
    u32 opcode;
    u32 native_predicate;
    u64 predicate;
    u64 dest;
    u32 limit;
    bool uses_uniform_bank;
    std::vector<u64>& out;
    std::string_view& error;

    void Emit(u64 word) const { out.push_back(word); }
    u64 Base(u64 op_bits) const { return op_bits | predicate | dest; }
    void MovImm(u32 reg, u32 value) const {
        Emit(0x0100000000000000ULL | predicate | reg | (u64{15} << 12) | (u64{value} << 20));
    }
    void MovReg(u32 dst_reg, u32 src_reg) const {
        Emit(0x5c98000000000000ULL | predicate | dst_reg | (u64{15} << 39) | (u64{src_reg} << 20));
    }
    bool Fail(std::string_view reason) const {
        error = reason;
        return true;
    }
};

/// S2-GPU-19: Tensor Core lowering (HMMA.F16, HMMA.F32, BF16, IMMA/BMMA/DMMA safe hooks + reject_tensor guard).
template <typename UniformRegFn>
[[nodiscard]] inline bool TryLowerTensorOp(const Sm87EmitContext& ctx, bool reject_tensor,
                                           UniformRegFn&& /*uniform_register*/,
                                           bool force_emulate_option = false) {
    const u32 op = ctx.opcode;
    const bool is_hmma = op == 0x23c;
    const bool is_imma = op == 0x235 || op == 0x237;
    const bool is_dmma = op == 0x236;
    const bool is_bmma = op == 0x238 || op == 0x239;
    if (!is_hmma && !is_imma && !is_dmma && !is_bmma) {
        return false;
    }
    // Emulation is the default mode unless the per-title flag or EDEN_NX2_TENSOR=reject requests rejection.
    const char* const tensor_mode = Settings::GetDebugOverride("EDEN_NX2_TENSOR");
    const bool force_emulate =
        force_emulate_option || (tensor_mode != nullptr && std::string_view{tensor_mode} == "emulate");
    const bool force_reject = (tensor_mode != nullptr && std::string_view{tensor_mode} == "reject");
    if (force_reject || (!force_emulate && reject_tensor)) {
        return ctx.Fail("native matrix multiply");
    }
    const auto& insn = ctx.insn;
    const u32 a = insn.Bits(24, 8);
    const u32 b = insn.Bits(32, 8);
    const u32 c = insn.Bits(64, 8);
    const auto shuffle = [&](u32 target, u32 source, u32 lane) {
        ctx.Emit(0xef10000000000000ULL | ctx.predicate | target | (u64{source} << 8) |
                 (u64{lane} << 20) | (u64{1} << 29) | (u64{0x1f} << 34) | (u64{7} << 48));
    };
    const auto extract_fp16 = [&](u32 src_reg, u32 lane, u32 target) {
        ctx.Emit(0x5ca8000000000000ULL | ctx.predicate | target | (u64{2} << 8) |
                 (u64{1} << 10) | (u64{src_reg} << 20) | (u64{lane == 1} << 41));
    };
    const auto extract_bf16 = [&](u32 src_reg, u32 lane, u32 target) {
        if (lane == 0) {
            ctx.Emit(0x3848000000000000ULL | ctx.predicate | target | (u64{src_reg} << 8) |
                     (u64{16} << 20));
        } else {
            ctx.Emit(0x0400000000000000ULL | ctx.predicate | target | (u64{src_reg} << 8) |
                     (u64{0xffff0000U} << 20));
        }
    };

    const auto iadd_imm = [&](u32 dst_reg, u32 src_reg, u32 imm32) {
        ctx.Emit(0x1c00000000000000ULL | ctx.predicate | dst_reg | (u64{src_reg} << 8) |
                 (u64{imm32} << 20));
    };

    if (is_hmma) {
        const u32 mode = insn.words[2] & ~0xffU;
        // SM80/87 HMMA bits:
        // mode == 0x000: 1688.F16, mode == 0x800: 16816.F16
        // bit 76 (0x1000): F32 accumulate (0x1000 / 0x1800)
        // bits 77..78 / 80: BF16 variant (0x2000 / 0x2800 / 0x3000 / 0x3800 / 0x10000+)
        const bool fp32_acc = (mode & 0x1000U) != 0;
        const bool bf16 = (mode & 0x2000U) != 0 || (mode & 0x10000U) != 0;
        const bool depth16 = (mode & 0x800U) != 0;
        const u32 known_mask = 0x3800U | 0x10000U;
        if (ctx.native_predicate != 7 || (mode & ~known_mask) != 0 ||
            (insn.words[1] & ~0xffU) || (insn.words[3] & 0xc00001ffU)) {
            return ctx.Fail("native half matrix multiply mode");
        }
        const u32 depth = depth16 ? 16U : 8U;
        const u32 a_count = depth / 4U;
        const u32 b_count = depth / 8U;
        const u32 dc_count = fp32_acc ? 4U : 2U;
        if (ctx.dest % dc_count || ctx.dest + dc_count > ctx.limit ||
            a % a_count || a + a_count > ctx.limit ||
            b % b_count || b + b_count > ctx.limit ||
            (c != 255 && (c % dc_count || c + dc_count > ctx.limit))) {
            return ctx.Fail("native half matrix multiply register alignment");
        }
        if (fp32_acc) {
            for (u32 i = 0; i < 4; ++i) {
                if (c == 255) {
                    ctx.MovImm(246 + i, 0);
                } else {
                    ctx.MovReg(246 + i, c + i);
                }
            }
        } else {
            for (u32 row = 0; row < 2; ++row) {
                for (u32 col = 0; col < 2; ++col) {
                    extract_fp16(c == 255 ? 255U : c + row, col, 246 + row * 2 + col);
                }
            }
        }
        const auto extract_val = [&](u32 src_reg, u32 half, u32 dst_reg) {
            if (bf16) {
                extract_bf16(src_reg, half, dst_reg);
            } else {
                extract_fp16(src_reg, half, dst_reg);
            }
        };
        const auto emit_ffma = [&](u32 acc_reg, u32 a_reg, u32 b_reg) {
            ctx.Emit(0x5980000000000000ULL | ctx.predicate | acc_reg | (u64{a_reg} << 8) |
                     (u64{b_reg} << 20) | (u64{acc_reg} << 39));
        };
        // Optimized HMMA warp expansion strictly within scratch R246..R254:
        // Deduplicates A shuffles across half (2x) and B shuffles across row*half (4x),
        // cutting SHFL.IDX from 96 -> 32 per HMMA.16816 with bit-exact FFMA ordering.
        for (u32 pair = 0; pair < depth / 2; ++pair) {
            const u32 p = pair & 3U;
            const u32 a_base = a + (pair >= 4 ? 2U : 0U);
            const u32 b_reg = b + (pair / 4U);
            // Compute lane_a = (laneid & 0x1c) + p and shuffle packed A[row=0..1] into R252, R253.
            ctx.Emit(0xf0c8000000000000ULL | ctx.predicate | 250);
            ctx.Emit(0x0400000000000000ULL | ctx.predicate | 251 | (u64{250} << 8) | (u64{0x1c} << 20));
            if (p != 0) {
                iadd_imm(251, 251, p);
            }
            shuffle(252, a_base, 251);
            shuffle(253, a_base + 1U, 251);

            // Column 0: lane_b0 = ((laneid & 3) << 3) + p; shuffle packed B[col=0] into R251.
            ctx.Emit(0x0400000000000000ULL | ctx.predicate | 251 | (u64{250} << 8) | (u64{3} << 20));
            ctx.Emit(0x3848000000000000ULL | ctx.predicate | 251 | (u64{251} << 8) | (u64{3} << 20));
            if (p != 0) {
                iadd_imm(251, 251, p);
            }
            shuffle(251, b_reg, 251);
            // R250 and R254 are now free while R252=a0_p, R253=a1_p, R251=b0_p.
            extract_val(251, 0, 254);
            extract_val(252, 0, 250);
            emit_ffma(246, 250, 254);
            extract_val(253, 0, 250);
            emit_ffma(248, 250, 254);
            extract_val(251, 1, 251);
            extract_val(252, 1, 250);
            emit_ffma(246, 250, 251);
            extract_val(253, 1, 250);
            emit_ffma(248, 250, 251);

            // Column 1: lane_b1 = ((laneid & 3) << 3) + p + 4; shuffle packed B[col=1] into R251.
            ctx.Emit(0xf0c8000000000000ULL | ctx.predicate | 250);
            ctx.Emit(0x0400000000000000ULL | ctx.predicate | 251 | (u64{250} << 8) | (u64{3} << 20));
            ctx.Emit(0x3848000000000000ULL | ctx.predicate | 251 | (u64{251} << 8) | (u64{3} << 20));
            iadd_imm(251, 251, p + 4U);
            shuffle(251, b_reg, 251);
            extract_val(251, 0, 254);
            extract_val(252, 0, 250);
            emit_ffma(247, 250, 254);
            extract_val(253, 0, 250);
            emit_ffma(249, 250, 254);
            extract_val(251, 1, 251);
            extract_val(252, 1, 252);
            emit_ffma(247, 252, 251);
            extract_val(253, 1, 253);
            emit_ffma(249, 253, 251);

            if (!fp32_acc && p == 3U) {
                for (u32 reg = 246; reg < 250; ++reg) {
                    ctx.Emit(0x5ca8000000000000ULL | ctx.predicate | reg | (u64{1} << 8) |
                             (u64{2} << 10) | (u64{reg} << 20));
                    if (pair + 1 < depth / 2) {
                        extract_fp16(reg, 0, reg);
                    }
                }
            }
        }
        if (fp32_acc) {
            for (u32 i = 0; i < 4; ++i) {
                ctx.MovReg(static_cast<u32>(ctx.dest) + i, 246 + i);
            }
        } else {
            for (u32 row = 0; row < 2; ++row) {
                ctx.Emit(0x5c18000000000000ULL | ctx.predicate | (ctx.dest + row) |
                         (u64{247 + row * 2} << 8) | (u64{246 + row * 2} << 20) | (u64{16} << 39));
            }
        }
        return true;
    }

    if (is_imma) {
        // IMMA.16816 / IMMA.8816: 4x INT32 accumulators (D = A * B + C) using IDP.4A warp expansion.
        if (ctx.native_predicate != 7 || (insn.words[3] & 0xc00001ffU) ||
            (ctx.dest & 3) || ctx.dest + 4 > ctx.limit || a + 2 > ctx.limit || b >= ctx.limit ||
            (c != 255 && ((c & 3) || c + 4 > ctx.limit))) {
            return ctx.Fail("native integer matrix multiply mode");
        }
        const bool signed_a = insn.Bits(72, 1) != 0;
        const bool signed_b = insn.Bits(73, 1) != 0;
        for (u32 i = 0; i < 4; ++i) {
            if (c == 255) ctx.MovImm(246 + i, 0);
            else ctx.MovReg(246 + i, c + i);
        }
        // Hoist base_a = (laneid & 0x1c) in R250 and base_b = (laneid & 3) << 3 in R251 once.
        ctx.Emit(0xf0c8000000000000ULL | ctx.predicate | 250);
        ctx.Emit(0x0400000000000000ULL | ctx.predicate | 251 | (u64{250} << 8) | (u64{3} << 20));
        ctx.Emit(0x3848000000000000ULL | ctx.predicate | 251 | (u64{251} << 8) | (u64{3} << 20));
        ctx.Emit(0x0400000000000000ULL | ctx.predicate | 250 | (u64{250} << 8) | (u64{0x1c} << 20));
        for (u32 k = 0; k < 4; ++k) {
            if (k != 0) {
                iadd_imm(250, 250, 1U);
                iadd_imm(251, 251, 1U);
            }
            shuffle(252, a, 250);
            shuffle(253, a + 1U, 250);
            for (u32 col = 0; col < 2; ++col) {
                u32 lane_b = 251;
                if (col != 0) {
                    iadd_imm(254, 251, 4U);
                    lane_b = 254;
                }
                shuffle(254, b, lane_b);
                // Maxwell IDP.4A (0x53f8...): bits 47=signed_a, 48=signed_b.
                for (u32 row = 0; row < 2; ++row) {
                    const u32 acc = 246 + row * 2 + col;
                    const u32 a_shfl = 252 + row;
                    ctx.Emit(0x53f8000000000000ULL | ctx.predicate | acc | (u64{a_shfl} << 8) |
                             (u64{254} << 20) | (u64{acc} << 39) |
                             (u64{signed_a} << 47) | (u64{signed_b} << 48));
                }
            }
        }
        for (u32 i = 0; i < 4; ++i) {
            ctx.MovReg(static_cast<u32>(ctx.dest) + i, 246 + i);
        }
        return true;
    }

    if (is_bmma) {
        // BMMA (1-bit POPC(XOR/AND) matrix accumulate): D = popc(a op b) + c into 4 INT32 regs.
        if (ctx.native_predicate != 7 || (insn.words[3] & 0xc00001ffU) ||
            (ctx.dest & 3) || ctx.dest + 4 > ctx.limit || a + 2 > ctx.limit || b >= ctx.limit ||
            (c != 255 && ((c & 3) || c + 4 > ctx.limit))) {
            return ctx.Fail("native binary matrix multiply mode");
        }
        const bool is_and = insn.Bits(72, 1) != 0;
        for (u32 i = 0; i < 4; ++i) {
            if (c == 255) ctx.MovImm(246 + i, 0);
            else ctx.MovReg(246 + i, c + i);
        }
        // Hoist base_a in R250 and base_b in R251 once.
        ctx.Emit(0xf0c8000000000000ULL | ctx.predicate | 250);
        ctx.Emit(0x0400000000000000ULL | ctx.predicate | 251 | (u64{250} << 8) | (u64{3} << 20));
        ctx.Emit(0x3848000000000000ULL | ctx.predicate | 251 | (u64{251} << 8) | (u64{3} << 20));
        ctx.Emit(0x0400000000000000ULL | ctx.predicate | 250 | (u64{250} << 8) | (u64{0x1c} << 20));
        for (u32 k = 0; k < 4; ++k) {
            if (k != 0) {
                iadd_imm(250, 250, 1U);
                iadd_imm(251, 251, 1U);
            }
            for (u32 col = 0; col < 2; ++col) {
                u32 lane_b = 251;
                if (col != 0) {
                    iadd_imm(252, 251, 4U);
                    lane_b = 252;
                }
                shuffle(252, b, lane_b);
                for (u32 row = 0; row < 2; ++row) {
                    shuffle(253, a + row, 250);
                    ctx.Emit(0x5c40000000000000ULL | ctx.predicate | 253 | (u64{253} << 8) |
                             (u64{252} << 20) | (u64{is_and ? 0U : 2U} << 41) | (u64{7} << 48));
                    ctx.Emit(0x5c08000000000000ULL | ctx.predicate | 253 | (u64{253} << 20));
                    const u32 acc = 246 + row * 2 + col;
                    ctx.Emit(0x5c10000000000000ULL | ctx.predicate | acc | (u64{acc} << 8) |
                             (u64{253} << 20));
                }
            }
        }
        for (u32 i = 0; i < 4; ++i) {
            ctx.MovReg(static_cast<u32>(ctx.dest) + i, 246 + i);
        }
        return true;
    }

    // DMMA (FP64 884 matrix multiply): guard cleanly without crashing unhandled tensor variants.
    return ctx.Fail("native double matrix multiply mode");
}

/// S2-GPU-20: SM 8.7 FP64 (DADD/DMUL/DFMA/DSETP/DMNMX), ELECT, NANOSLEEP, BMMSK, LDGSTS, ATOMG, ATOMS.
template <typename UniformRegFn, typename ValidCbufFn, typename CbufFn>
[[nodiscard]] inline bool TryLowerSm87ExtOp(const Sm87EmitContext& ctx,
                                            UniformRegFn&& uniform_register,
                                            ValidCbufFn&& valid_cbuf, CbufFn&& cbuf) {
    const auto& insn = ctx.insn;
    const u32 op = ctx.opcode;
    const u32 op_base = op & 0x1ffU;
    const u32 form = op >> 9;

    // 1. NANOSLEEP (0x91f / 0x31f) -> Maxwell NOP
    if (op == 0x91f || op == 0x31f) {
        ctx.Emit(0x50b0000000000f00ULL | ctx.predicate);
        return true;
    }

    // 2. ELECT (0x3a2) -> lowest active lane leader in Rd + predicate Pd = (laneid == leader)
    if (op == 0x3a2) {
        const u32 pd = insn.Bits(81, 3);
        ctx.Emit(0x50d8000000070000ULL | 250 | (u64{7} << 39) | (u64{7} << 45) | (u64{1} << 48));
        ctx.Emit(0x5c10000000070000ULL | 251 | (u64{255} << 8) | (u64{250} << 20) | (u64{1} << 48));
        ctx.Emit(0x5c40000000070000ULL | 250 | (u64{250} << 8) | (u64{251} << 20) | (u64{7} << 48));
        ctx.Emit(0x5c30000000070000ULL | 250 | (u64{250} << 20));
        if (ctx.dest != 255) {
            ctx.MovReg(static_cast<u32>(ctx.dest), 250);
        }
        if (pd != 7) {
            ctx.Emit(0xf0c8000000070000ULL | 251);
            ctx.Emit(0x5b60000000070000ULL | 7 | (u64{pd} << 3) | (u64{251} << 8) |
                     (u64{250} << 20) | (u64{7} << 39) | (u64{2} << 49));
        }
        return true;
    }

    // 3. BMMSK / BMSK (0x21b, 0x81b, 0xa1b, 0xc1b)
    if (op_base == 0x01bU && (form == 1 || form == 4 || form == 5 || form == 6)) {
        const u32 a = insn.Bits(24, 8);
        u32 b_reg = 252;
        if (form == 1) {
            b_reg = insn.Bits(32, 8);
        } else if (form == 4) {
            ctx.MovImm(252, insn.words[1]);
        } else if (form == 5) {
            if (!valid_cbuf()) return ctx.Fail("native BMMSK constant buffer");
            ctx.Emit(0x4c98000000000000ULL | ctx.predicate | 252 | (u64{15} << 39) | cbuf());
        } else {
            b_reg = uniform_register(insn.Bits(32, 8));
            if (b_reg == ~0U) return ctx.Fail("native BMMSK uniform register");
        }
        const u64 wrap = insn.Bits(75, 1);
        ctx.MovImm(250, 1);
        ctx.Emit(0x5c48000000000000ULL | ctx.predicate | 251 | (u64{250} << 8) |
                 (u64{b_reg} << 20) | (wrap << 39));
        ctx.Emit(0x1c00000000000000ULL | ctx.predicate | 251 | (u64{251} << 8) |
                 (u64{0xffffffffU} << 20));
        ctx.Emit(ctx.Base(0x5c48000000000000ULL) | (u64{251} << 8) | (u64{a} << 20) | (wrap << 39));
        return true;
    }

    // 4. LDGSTS (0xfae): support .32/.64/.128 and BYPASS/non-BYPASS in promoted and descriptor forms
    if (op == 0xfae) {
        const u32 shared = static_cast<u32>(ctx.dest);
        const u32 global = insn.Bits(24, 8);
        const u32 size_code = (insn.words[2] >> 9) & 7U;
        const bool promoted_copy = (insn.words[2] & ~0x07800f3fU) == 0x08101040U;
        const u32 descriptor = insn.Bits(64, 6);
        const bool descriptor_copy = (insn.words[2] & ~0x03800f7fU) == 0x0c101000U &&
                                     descriptor < 63 && !(descriptor & 1);
        if ((insn.words[1] & 0x0000f000U) || (!promoted_copy && !descriptor_copy) ||
            size_code < 4 || size_code > 6 || shared >= ctx.limit || (global & 1) ||
            global + 1 >= ctx.limit) {
            return ctx.Fail("native global-to-shared copy mode");
        }
        const u32 words = size_code == 6 ? 4U : size_code == 5 ? 2U : 1U;
        const s32 global_offset = static_cast<s32>(insn.Bits(32, 12) << 20) >> 20;
        const s32 shared_offset = static_cast<s32>(insn.Bits(48, 16) << 16) >> 12;
        for (u32 component = 0; component < words; ++component) {
            ctx.MovImm(248 + component, 0);
        }
        const u32 enable = insn.Bits(87, 3) | (insn.Bits(promoted_copy ? 90 : 70, 1) << 3);
        const u32 skip_idx = static_cast<u32>(ctx.out.size());
        ctx.Emit(0);
        ctx.Emit(0xeed0000000000000ULL | ctx.predicate | 248 | (u64{global} << 8) |
                 (u64{static_cast<u32>(global_offset) & 0xffffffU} << 20) |
                 (u64{1} << 45) | (u64{size_code} << 48));
        const u32 target_idx = static_cast<u32>(ctx.out.size());
        const auto addr_of = [](u32 i) { return 0x50U + i * 8 + ((i + 1) / 3) * 8; };
        const u32 distance = addr_of(target_idx) - addr_of(skip_idx) - 8;
        ctx.out[skip_idx] = 0xe24000000000000fULL | (u64{enable ^ 8U} << 16) |
                            (u64{distance} << 20);
        ctx.Emit(0xef58000000000000ULL | ctx.predicate | 248 | (u64{shared} << 8) |
                 (u64{static_cast<u32>(shared_offset) & 0xffffffU} << 20) | (u64{size_code} << 48));
        return true;
    }

    // 5. ATOMG (0x3a8 / 0x9a8): U32(0), S32(1), U64(2), F32(3), F16x2(4), S64(5)
    if (op == 0x3a8 || op == 0x9a8) {
        const bool uniform_addr = op == 0x9a8;
        const u32 address = uniform_addr ? uniform_register(insn.Bits(64, 6)) : insn.Bits(24, 8);
        const u32 operation = insn.Bits(87, 4);
        const u32 type = insn.Bits(73, 3);
        const s32 offset = static_cast<s32>(insn.Bits(40, 24) << 8) >> 8;
        const bool ok_type = type <= 5;
        const bool ok_op = (type == 3) ? (operation == 0)
                         : (type == 4) ? (operation <= 2)
                                       : (operation <= 8);
        const bool ok_encoding = uniform_addr
            ? (insn.Bits(24, 8) == 255 && (insn.words[2] & ~0x07800e3fU) == 0x081ee140U)
            : ((insn.words[2] & ~0x07800e00U) == 0x001ee100U);
        const bool is_64 = (type == 2 || type == 5);
        const u32 data = insn.Bits(32, 8);
        const bool ok_address = uniform_addr
            ? (address != ~0U && (address == 255U || (address & 1) == 0))
            : (address != ~0U && (address & 1) == 0 && address < ctx.limit);
        if (!ok_encoding || !ok_type || !ok_op || !ok_address ||
            offset < -0x80000 || offset > 0x7ffff ||
            (is_64 && ((data != 255 && ((data & 1) || data + 1 >= ctx.limit)) ||
                       (ctx.dest != 255 && ((ctx.dest & 1) || ctx.dest + 1 >= ctx.limit))))) {
            return ctx.Fail("native global atomic mode");
        }
        ctx.Emit(0xed00000000000000ULL | ctx.predicate | ctx.dest | (u64{address} << 8) |
                 (u64{data} << 20) | (u64{static_cast<u32>(offset) & 0xfffffU} << 28) |
                 (u64{1} << 48) | (u64{type} << 49) | (u64{operation} << 52));
        return true;
    }

    // 6. ATOMS (0x38c): U32(0), S32(1), U64(2, EXCH) + stride scaling
    if (op == 0x38c) {
        const u32 offset = insn.Bits(40, 24);
        const u32 operation = insn.Bits(87, 4);
        const u32 size = insn.Bits(73, 2);
        const u32 stride = insn.Bits(78, 2);
        if ((insn.words[2] & ~0x0780c600U) || operation > 8 || (offset & 3) || size > 2 ||
            (size == 2 && operation != 8)) {
            return ctx.Fail("native shared atomic mode");
        }
        u32 address = insn.Bits(24, 8);
        if (stride != 0 && address != 255) {
            ctx.Emit(0x3848000000000000ULL | ctx.predicate | 252 | (u64{address} << 8) |
                     (u64{stride + 1} << 20));
            address = 252;
        }
        ctx.Emit(0xec00000000000000ULL | ctx.predicate | ctx.dest | (u64{address} << 8) |
                 (u64{insn.Bits(32, 8)} << 20) | (u64{size} << 28) |
                 (u64{offset >> 2} << 30) | (u64{operation} << 52));
        return true;
    }

    // 7. FP64: DMUL(0x028), DADD(0x029), DSETP(0x02a), DFMA(0x02b), DMNMX(0x02c)
    if (op_base >= 0x028U && op_base <= 0x02cU) {
        const auto load_f64 = [&](u32 which, u32 scratch_lo) -> u32 {
            u32 reg = 255, kind = 0; // 0=reg, 1=imm32_hi, 2=cbuf64, 3=uniform
            bool abs = false, neg = false;
            if (which == 0) {
                reg = insn.Bits(24, 8);
                abs = insn.Bits(73, 1) != 0;
                neg = insn.Bits(72, 1) != 0;
            } else {
                const bool wide = (which == 1) ? (form == 4 || form == 5 || form == 6)
                                               : (form == 2 || form == 3 || form == 7);
                if (wide) {
                    kind = (form == 6 || form == 7) ? 3U : (form == 4 || form == 2) ? 1U : 2U;
                    if (kind == 3U) reg = insn.Bits(32, 8);
                    if (kind == 2U || kind == 3U) {
                        abs = insn.Bits(62, 1) != 0;
                        neg = insn.Bits(63, 1) != 0;
                    }
                } else {
                    const bool upper = (which == 1) ? (form == 2 || form == 3 || form == 7) : true;
                    reg = insn.Bits(upper ? 64U : 32U, 8);
                    abs = insn.Bits(upper ? 74U : 62U, 1) != 0;
                    neg = insn.Bits(upper ? 75U : 63U, 1) != 0;
                }
            }
            if (kind == 1U) {
                ctx.MovImm(scratch_lo, 0);
                ctx.MovImm(scratch_lo + 1, insn.words[1]);
                reg = scratch_lo;
            } else if (kind == 2U) {
                if (!valid_cbuf() || insn.Bits(38, 16) > 0xfff8U) {
                    ctx.Fail("native FP64 constant buffer address");
                    return 255U;
                }
                ctx.Emit(0x4c98000000000000ULL | ctx.predicate | scratch_lo |
                         (u64{15} << 39) | cbuf());
                ctx.Emit(0x4c98000000000000ULL | ctx.predicate | (scratch_lo + 1) |
                         (u64{15} << 39) | (cbuf() + (u64{1} << 20)));
                reg = scratch_lo;
            } else if (kind == 3U) {
                const u32 lo = uniform_register(reg);
                const u32 hi = (reg == 63U) ? 255U : uniform_register(reg + 1);
                if (lo == ~0U || hi == ~0U) {
                    ctx.Fail("native FP64 uniform register");
                    return 255U;
                }
                if ((lo & 1) == 0 && hi == lo + 1 && lo < 254 && !abs && !neg) {
                    return lo;
                }
                ctx.MovReg(scratch_lo, lo);
                ctx.MovReg(scratch_lo + 1, hi);
                reg = scratch_lo;
            } else if (reg != 255U && ((reg & 1) != 0 || abs || neg)) {
                ctx.MovReg(scratch_lo, reg);
                ctx.MovReg(scratch_lo + 1, reg + 1);
                reg = scratch_lo;
            }
            if ((abs || neg) && reg != 255U) {
                if (abs) {
                    ctx.Emit(0x0400000000000000ULL | ctx.predicate | (reg + 1) |
                             (u64{reg + 1} << 8) | (u64{0x7fffffffU} << 20));
                }
                if (neg) {
                    ctx.Emit(0x0400000000000000ULL | ctx.predicate | (reg + 1) |
                             (u64{reg + 1} << 8) | (u64{0x80000000U} << 20) | (u64{2} << 53));
                }
            }
            return reg;
        };
        const u32 a = load_f64(0, 246);
        const u32 b = load_f64(1, 248);
        if (!ctx.error.empty()) return true;

        if (op_base == 0x02aU) { // DSETP
            const u32 combine = insn.Bits(74, 2);
            if (combine > 2) return ctx.Fail("native DSETP combine mode");
            ctx.Emit(0x5b80000000000000ULL | ctx.predicate | insn.Bits(84, 3) |
                     (u64{insn.Bits(81, 3)} << 3) | (u64{a} << 8) | (u64{b} << 20) |
                     (u64{insn.Bits(87, 3)} << 39) | (u64{insn.Bits(90, 1)} << 42) |
                     (u64{combine} << 45) | (u64{insn.Bits(76, 4)} << 48));
            return true;
        }

        const bool unaligned_dst = ctx.dest != 255U && ((ctx.dest & 1) != 0 || ctx.dest >= 254U);
        const u32 d = unaligned_dst ? 252U : static_cast<u32>(ctx.dest);
        if (op_base == 0x029U) { // DADD
            ctx.Emit(0x5c70000000000000ULL | ctx.predicate | d | (u64{a} << 8) | (u64{b} << 20) |
                     (u64{insn.Bits(78, 2)} << 39));
        } else if (op_base == 0x028U) { // DMUL
            ctx.Emit(0x5c80000000000000ULL | ctx.predicate | d | (u64{a} << 8) | (u64{b} << 20) |
                     (u64{insn.Bits(78, 2)} << 39));
        } else if (op_base == 0x02bU) { // DFMA
            const u32 c = load_f64(2, 250);
            if (!ctx.error.empty()) return true;
            ctx.Emit(0x5b70000000000000ULL | ctx.predicate | d | (u64{a} << 8) | (u64{b} << 20) |
                     (u64{c} << 39) | (u64{insn.Bits(78, 2)} << 50));
        } else { // DMNMX (0x02c)
            ctx.Emit(0x5c50000000000000ULL | ctx.predicate | d | (u64{a} << 8) | (u64{b} << 20) |
                     (u64{insn.Bits(87, 3)} << 39) | (u64{insn.Bits(90, 1)} << 42));
        }
        if (unaligned_dst) {
            ctx.MovReg(static_cast<u32>(ctx.dest), 252);
            ctx.MovReg(static_cast<u32>(ctx.dest) + 1, 253);
        }
        return true;
    }

    return false;
}

} // namespace Shader::Ampere
