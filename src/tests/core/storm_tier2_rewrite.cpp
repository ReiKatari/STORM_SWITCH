// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <span>

#include <catch2/catch_test_macros.hpp>

#include "common/scope_exit.h"
#include "common/settings.h"
#include "core/arm/dynarmic/storm_tier2_compiler.h"

namespace {

using Compiler = Core::StormTier2Compiler;

constexpr u32 EncodeMrsCntvct(u32 rt) {
    return 0xD53BE040U | (rt & 0x1FU);
}

constexpr u32 EncodeMrsCntpct(u32 rt) {
    return 0xD53BE020U | (rt & 0x1FU);
}

constexpr u32 EncodeMovReg(u32 rd, u32 rm) {
    return 0xAA0003E0U | ((rm & 0x1FU) << 16) | (rd & 0x1FU);
}

constexpr u32 A64_PACIASP = 0xD503233FU;
constexpr u32 A64_AUTIASP = 0xD50323BFU;
constexpr u32 A64_BTI     = 0xD503241FU;
constexpr u32 A64_BTI_C   = 0xD503245FU;
constexpr u32 A64_BTI_J   = 0xD503249FU;
constexpr u32 A64_BTI_JC  = 0xD50324DFU;
constexpr u32 A64_ADD_X0  = 0x91000400U; // ADD X0, X0, #1
constexpr u32 A64_RET     = 0xD65F03C0U;

} // namespace

TEST_CASE("StormTier2Compiler::OptimizePage64 rewrites safe patterns and preserves sync ops",
          "[dynarmic][tier2][g13]") {
    const bool prev_tier2 = Settings::values.use_storm_tier2_compiler.GetValue();
    const bool prev_switch2 = Settings::IsCurrentProgramSwitch2();
    SCOPE_EXIT {
        Settings::values.use_storm_tier2_compiler.SetValue(prev_tier2);
        Settings::SetCurrentProgramIsSwitch2(prev_switch2);
    };

    Settings::values.use_storm_tier2_compiler.SetValue(true);
    Settings::SetCurrentProgramIsSwitch2(false);

    std::array<u32, 18> page{
        EncodeMrsCntvct(0),       // 0 -> CNTPCT X0
        EncodeMrsCntvct(19),      // 1 -> CNTPCT X19
        Compiler::A64_SEV,        // 2 -> preserved (spinlock wake!)
        Compiler::A64_SEVL,       // 3 -> preserved
        Compiler::A64_WFE,        // 4 -> preserved
        Compiler::A64_WFI,        // 5 -> preserved
        A64_BTI,                  // 6 -> NOP
        A64_BTI_C,                // 7 -> NOP
        A64_BTI_J,                // 8 -> NOP
        A64_BTI_JC,               // 9 -> NOP
        EncodeMovReg(5, 5),       // 10 -> NOP (self-MOV)
        EncodeMovReg(5, 6),       // 11 -> preserved (distinct regs)
        EncodeMovReg(31, 31),     // 12 -> preserved (XZR)
        Compiler::A64_YIELD,      // 13 -> preserved (first YIELD)
        Compiler::A64_YIELD,      // 14 -> NOP (back-to-back YIELD)
        A64_PACIASP,              // 15 -> NOP on Switch 1
        A64_ADD_X0,               // 16 -> preserved ALU
        A64_RET,                  // 17 -> preserved branch
    };

    Compiler::OptimizePage64(page);

    CHECK(page[0] == EncodeMrsCntpct(0));
    CHECK(page[1] == EncodeMrsCntpct(19));
    CHECK(page[2] == Compiler::A64_SEV);
    CHECK(page[3] == Compiler::A64_SEVL);
    CHECK(page[4] == Compiler::A64_WFE);
    CHECK(page[5] == Compiler::A64_WFI);
    CHECK(page[6] == Compiler::A64_NOP);
    CHECK(page[7] == Compiler::A64_NOP);
    CHECK(page[8] == Compiler::A64_NOP);
    CHECK(page[9] == Compiler::A64_NOP);
    CHECK(page[10] == Compiler::A64_NOP);
    CHECK(page[11] == EncodeMovReg(5, 6));
    CHECK(page[12] == EncodeMovReg(31, 31));
    CHECK(page[13] == Compiler::A64_YIELD);
    CHECK(page[14] == Compiler::A64_NOP);
    CHECK(page[15] == Compiler::A64_NOP);
    CHECK(page[16] == A64_ADD_X0);
    CHECK(page[17] == A64_RET);
}

TEST_CASE("StormTier2Compiler::OptimizePage64 preserves ARMv8.3 PAC hints on Switch 2",
          "[dynarmic][tier2][g13]") {
    const bool prev_tier2 = Settings::values.use_storm_tier2_compiler.GetValue();
    const bool prev_switch2 = Settings::IsCurrentProgramSwitch2();
    SCOPE_EXIT {
        Settings::values.use_storm_tier2_compiler.SetValue(prev_tier2);
        Settings::SetCurrentProgramIsSwitch2(prev_switch2);
    };

    Settings::values.use_storm_tier2_compiler.SetValue(true);
    Settings::SetCurrentProgramIsSwitch2(true);

    std::array<u32, 3> page{A64_PACIASP, A64_AUTIASP, A64_BTI_C};
    Compiler::OptimizePage64(page);

    CHECK(page[0] == A64_PACIASP);
    CHECK(page[1] == A64_AUTIASP);
    CHECK(page[2] == Compiler::A64_NOP);
}

TEST_CASE("StormTier2Compiler::OptimizePage64 is a no-op when Tier-2 compiler is disabled",
          "[dynarmic][tier2][g13]") {
    const bool prev_tier2 = Settings::values.use_storm_tier2_compiler.GetValue();
    SCOPE_EXIT {
        Settings::values.use_storm_tier2_compiler.SetValue(prev_tier2);
    };

    Settings::values.use_storm_tier2_compiler.SetValue(false);

    const std::array<u32, 4> original{
        EncodeMrsCntvct(1),
        A64_BTI,
        EncodeMovReg(3, 3),
        Compiler::A64_YIELD,
    };
    auto page = original;
    Compiler::OptimizePage64(page);

    CHECK(page == original);
}

TEST_CASE("Debugging setting storm_tier2_rewrite defaults off and resolves STORM_TIER2_REWRITE",
          "[dynarmic][tier2][g13]") {
    const bool prev_rewrite = Settings::values.storm_tier2_rewrite.GetValue();
    SCOPE_EXIT {
        Settings::values.storm_tier2_rewrite.SetValue(prev_rewrite);
    };

    CHECK_FALSE(Settings::values.storm_tier2_rewrite.GetDefault());

    Settings::values.storm_tier2_rewrite.SetValue(true);
    const char* resolved = Settings::GetDebugOverride("STORM_TIER2_REWRITE");
    REQUIRE(resolved != nullptr);
    CHECK(std::string_view{resolved} == "1");
}
