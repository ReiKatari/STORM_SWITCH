// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

/* This file is part of the dynarmic project.
 * Copyright (c) 2018 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include "dynarmic/frontend/A64/translate/impl/impl.h"

namespace Dynarmic::A64 {

// Register encodings used by MRS and MSR.
// Order of fields: op0, CRn, op1, op2, CRm.
enum class SystemRegisterEncoding : u32 {
    // Main ID Register & AArch64 ISA Feature ID Registers (Cortex-A57 / Cortex-A78C)
    MIDR_EL1 = 0b11'0000'000'000'0000,
    ID_AA64PFR0_EL1 = 0b11'0000'000'000'0100,
    ID_AA64DFR0_EL1 = 0b11'0000'000'000'0101,
    ID_AA64ISAR0_EL1 = 0b11'0000'000'000'0110,
    ID_AA64ISAR1_EL1 = 0b11'0000'000'001'0110,
    ID_AA64MMFR0_EL1 = 0b11'0000'000'000'0111,
    ID_AA64MMFR1_EL1 = 0b11'0000'000'001'0111,
    ID_AA64MMFR2_EL1 = 0b11'0000'000'010'0111,
    // Random Number Registers (FEAT_RNG)
    RNDR = 0b11'0010'011'000'0100,
    RNDRRS = 0b11'0010'011'001'0100,
    // Counter-timer Frequency register
    CNTFRQ_EL0 = 0b11'1110'011'000'0000,
    // Counter-timer Physical Count register
    CNTPCT_EL0 = 0b11'1110'011'001'0000,
    // Counter-timer Virtual Count register
    CNTVCT_EL0 = 0b11'1110'011'010'0000,
    // Cache Type Register
    CTR_EL0 = 0b11'0000'011'001'0000,
    // Data Cache Zero ID register
    DCZID_EL0 = 0b11'0000'011'111'0000,
    // Floating-point Control Register
    FPCR = 0b11'0100'011'000'0100,
    // Floating-point Status Register
    FPSR = 0b11'0100'011'001'0100,
    // NZCV, Condition Flags
    NZCV = 0b11'0100'011'000'0010,
    // Read/Write Software Thread ID Register
    TPIDR_EL0 = 0b11'1101'011'010'0000,
    // Read-Only Software Thread ID Register
    TPIDRRO_EL0 = 0b11'1101'011'011'0000,
};

bool TranslatorVisitor::HINT([[maybe_unused]] Imm<4> CRm, [[maybe_unused]] Imm<3> op2) {
    return true;
}

bool TranslatorVisitor::NOP() {
    return true;
}

bool TranslatorVisitor::YIELD() {
    if (!options.hook_hint_instructions) {
        return true;
    }
    return RaiseException(Exception::Yield);
}

bool TranslatorVisitor::WFE() {
    if (!options.hook_hint_instructions) {
        return true;
    }
    return RaiseException(Exception::WaitForEvent);
}

bool TranslatorVisitor::WFI() {
    if (!options.hook_hint_instructions) {
        return true;
    }
    return RaiseException(Exception::WaitForInterrupt);
}

bool TranslatorVisitor::SEV() {
    if (!options.hook_hint_instructions) {
        return true;
    }
    return RaiseException(Exception::SendEvent);
}

bool TranslatorVisitor::SEVL() {
    if (!options.hook_hint_instructions) {
        return true;
    }
    return RaiseException(Exception::SendEventLocal);
}

bool TranslatorVisitor::CLREX(Imm<4> /*CRm*/) {
    ir.ClearExclusive();
    return true;
}

bool TranslatorVisitor::DSB(Imm<4> /*CRm*/) {
    ir.DataSynchronizationBarrier();
    return true;
}

bool TranslatorVisitor::DMB(Imm<4> CRm) {
#ifdef ARCHITECTURE_x86_64
    // DMB *LD (loads before later accesses) and DMB *ST (stores before later stores) order what
    // x86 already orders: only a full barrier needs mfence (from Lichii #161).
    const u32 access = CRm.ZeroExtend() & 3U;
    if (access == 1U || access == 2U) {
        return true;
    }
#else
    (void)CRm;
#endif
    ir.DataMemoryBarrier();
    return true;
}

bool TranslatorVisitor::ISB(Imm<4> /*CRm*/) {
    ir.InstructionSynchronizationBarrier();
    ir.SetPC(ir.Imm64(ir.current_location->PC() + 4));
    ir.SetTerm(IR::Term::ReturnToDispatch{});
    return false;
}

bool TranslatorVisitor::MSR_reg(Imm<1> o0, Imm<3> op1, Imm<4> CRn, Imm<4> CRm, Imm<3> op2, Reg Rt) {
    const auto sys_reg = concatenate(Imm<1>{1}, o0, CRn, op1, op2, CRm).ZeroExtend<SystemRegisterEncoding>();
    switch (sys_reg) {
    case SystemRegisterEncoding::FPCR:
        ir.SetFPCR(X(32, Rt));
        ir.SetPC(ir.Imm64(ir.current_location->PC() + 4));
        ir.SetTerm(IR::Term::FastDispatchHint{});
        return false;
    case SystemRegisterEncoding::FPSR:
        ir.SetFPSR(X(32, Rt));
        return true;
    case SystemRegisterEncoding::NZCV:
        ir.SetNZCVRaw(X(32, Rt));
        return true;
    case SystemRegisterEncoding::TPIDR_EL0:
        ir.SetTPIDR(X(64, Rt));
        return true;
    default:
        break;
    }
    UNREACHABLE();
}

bool TranslatorVisitor::MRS(Imm<1> o0, Imm<3> op1, Imm<4> CRn, Imm<4> CRm, Imm<3> op2, Reg Rt) {
    const auto sys_reg = concatenate(Imm<1>{1}, o0, CRn, op1, op2, CRm).ZeroExtend<SystemRegisterEncoding>();
    switch (sys_reg) {
    case SystemRegisterEncoding::MIDR_EL1:
        X(64, Rt, ir.Imm64(options.enable_pauth_returns ? 0x00000000410FD4B0ULL : 0x00000000411FD073ULL));
        return true;
    case SystemRegisterEncoding::ID_AA64PFR0_EL1:
        // Cortex-A78C ARMv8.2-A (FP16 + AdvSIMD FP16 + EL0-EL3 AArch64) vs Cortex-A57
        X(64, Rt, ir.Imm64(options.enable_pauth_returns ? 0x0000000101112222ULL : 0x0000000000002222ULL));
        return true;
    case SystemRegisterEncoding::ID_AA64DFR0_EL1:
        X(64, Rt, ir.Imm64(options.enable_pauth_returns ? 0x0000000010305408ULL : 0x0000000010305106ULL));
        return true;
    case SystemRegisterEncoding::ID_AA64ISAR0_EL1:
        // Cortex-A78C: AES+PMULL, SHA1, SHA2+SHA512, CRC32, LSE, RDM, SHA3, DotProd, FHM, TS
        X(64, Rt, ir.Imm64(options.enable_pauth_returns ? 0x0001101010211120ULL : 0x0000000000011120ULL));
        return true;
    case SystemRegisterEncoding::ID_AA64ISAR1_EL1:
        // Cortex-A78C: DPB, APA/API(PAuth), JSCVT, FCMA, LRCPC, FRINTTS
        X(64, Rt, ir.Imm64(options.enable_pauth_returns ? 0x0000000000111051ULL : 0x0000000000000000ULL));
        return true;
    case SystemRegisterEncoding::ID_AA64MMFR0_EL1:
        X(64, Rt, ir.Imm64(options.enable_pauth_returns ? 0x0000000000101122ULL : 0x0000000000001122ULL));
        return true;
    case SystemRegisterEncoding::ID_AA64MMFR1_EL1:
        X(64, Rt, ir.Imm64(options.enable_pauth_returns ? 0x0000000010212122ULL : 0x0000000000000000ULL));
        return true;
    case SystemRegisterEncoding::ID_AA64MMFR2_EL1:
        X(64, Rt, ir.Imm64(options.enable_pauth_returns ? 0x0000000000001011ULL : 0x0000000000000000ULL));
        return true;
    case SystemRegisterEncoding::RNDR:
    case SystemRegisterEncoding::RNDRRS:
        X(64, Rt, ir.Eor(ir.GetCNTPCT(), ir.Imm64(0x9E3779B97F4A7C15ULL)));
        return true;
    case SystemRegisterEncoding::CNTFRQ_EL0:
        X(32, Rt, ir.GetCNTFRQ());
        return true;
    case SystemRegisterEncoding::CNTPCT_EL0:
    case SystemRegisterEncoding::CNTVCT_EL0:
        // HACK: Ensure that this is the first instruction in the block it's emitted in, so the cycle count is most up-to-date.
        if (!ir.block.instructions.empty() && !options.wall_clock_cntpct) {
            ir.block.CycleCount()--;
            ir.SetTerm(IR::Term::LinkBlock{*ir.current_location});
            return false;
        }
        X(64, Rt, ir.GetCNTPCT());
        return true;
    case SystemRegisterEncoding::CTR_EL0:
        X(32, Rt, ir.GetCTR());
        return true;
    case SystemRegisterEncoding::DCZID_EL0:
        X(32, Rt, ir.GetDCZID());
        return true;
    case SystemRegisterEncoding::FPCR:
        X(32, Rt, ir.GetFPCR());
        return true;
    case SystemRegisterEncoding::FPSR:
        X(32, Rt, ir.GetFPSR());
        return true;
    case SystemRegisterEncoding::NZCV:
        X(32, Rt, ir.GetNZCVRaw());
        return true;
    case SystemRegisterEncoding::TPIDR_EL0:
        X(64, Rt, ir.GetTPIDR());
        return true;
    case SystemRegisterEncoding::TPIDRRO_EL0:
        X(64, Rt, ir.GetTPIDRRO());
        return true;
    }
    UNREACHABLE();
}

}  // namespace Dynarmic::A64
