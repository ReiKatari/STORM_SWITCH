// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-FileCopyrightText: Copyright 2023 merryhime <https://mary.rs>
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <cstring>
#include <numeric>
#include "core/arm/nce/interpreter_visitor.h"

namespace Core {

namespace {
// Prefetch tuning parameters
[[maybe_unused]] constexpr size_t CACHE_LINE_SIZE = 64;
[[maybe_unused]] constexpr size_t PREFETCH_STRIDE = 128; // 2 cache lines ahead
[[maybe_unused]] constexpr size_t SIMD_PREFETCH_THRESHOLD = 32; // Bytes
} // namespace

template <u32 BitSize>
u64 SignExtendToLong(u64 value) {
    u64 mask = 1ULL << (BitSize - 1);
    value &= (1ULL << BitSize) - 1;
    return (value ^ mask) - mask;
}

static u64 SignExtendToLong(u64 value, u64 bitsize) {
    switch (bitsize) {
    case 8:
        return SignExtendToLong<8>(value);
    case 16:
        return SignExtendToLong<16>(value);
    case 32:
        return SignExtendToLong<32>(value);
    default:
        return value;
    }
}

template <u64 BitSize>
u32 SignExtendToWord(u32 value) {
    u32 mask = 1ULL << (BitSize - 1);
    value &= (1ULL << BitSize) - 1;
    return (value ^ mask) - mask;
}

static u32 SignExtendToWord(u32 value, u64 bitsize) {
    switch (bitsize) {
    case 8:
        return SignExtendToWord<8>(value);
    case 16:
        return SignExtendToWord<16>(value);
    default:
        return value;
    }
}

static u64 SignExtend(u64 value, u64 bitsize, u64 regsize) {
    if (regsize == 64) {
        return SignExtendToLong(value, bitsize);
    } else {
        return SignExtendToWord(static_cast<u32>(value), bitsize);
    }
}

static u128 VectorGetElement(u128 value, u64 bitsize) {
    switch (bitsize) {
    case 8:
        return {value[0] & ((1ULL << 8) - 1), 0};
    case 16:
        return {value[0] & ((1ULL << 16) - 1), 0};
    case 32:
        return {value[0] & ((1ULL << 32) - 1), 0};
    case 64:
        return {value[0], 0};
    default:
        return value;
    }
}

u64 InterpreterVisitor::ExtendReg(size_t bitsize, Reg reg, Imm<3> option, u8 shift) {
    ASSERT(shift <= 4);
    ASSERT(bitsize == 32 || bitsize == 64);
    u64 val = this->GetReg(reg);
    size_t len;
    u64 extended;
    bool signed_extend;

    switch (option.ZeroExtend()) {
    case 0b000: { // UXTB
        val &= ((1ULL << 8) - 1);
        len = 8;
        signed_extend = false;
        break;
    }
    case 0b001: { // UXTH
        val &= ((1ULL << 16) - 1);
        len = 16;
        signed_extend = false;
        break;
    }
    case 0b010: { // UXTW
        val &= ((1ULL << 32) - 1);
        len = 32;
        signed_extend = false;
        break;
    }
    case 0b011: { // UXTX
        len = 64;
        signed_extend = false;
        break;
    }
    case 0b100: { // SXTB
        val &= ((1ULL << 8) - 1);
        len = 8;
        signed_extend = true;
        break;
    }
    case 0b101: { // SXTH
        val &= ((1ULL << 16) - 1);
        len = 16;
        signed_extend = true;
        break;
    }
    case 0b110: { // SXTW
        val &= ((1ULL << 32) - 1);
        len = 32;
        signed_extend = true;
        break;
    }
    case 0b111: { // SXTX
        len = 64;
        signed_extend = true;
        break;
    }
    default:
        len = bitsize;
        signed_extend = false;
        break;
    }

    if (len < bitsize && signed_extend) {
        extended = SignExtend(val, len, bitsize);
    } else {
        extended = val;
    }

    return extended << shift;
}

u128 InterpreterVisitor::GetVec(Vec v) {
    return m_fpsimd_regs[static_cast<u32>(v)];
}

u64 InterpreterVisitor::GetReg(Reg r) {
    // R31 is the zero register here; the stack pointer is accessed through GetSp.
    if (r == Reg::ZR) {
        return 0;
    }
    return m_regs[static_cast<u32>(r)];
}

u64 InterpreterVisitor::GetSp() {
    return m_sp;
}

u64 InterpreterVisitor::GetPc() {
    return m_pc;
}

void InterpreterVisitor::SetVec(Vec v, u128 value) {
    m_fpsimd_regs[static_cast<u32>(v)] = value;
}

void InterpreterVisitor::SetReg(Reg r, u64 value) {
    if (r == Reg::ZR) {
        return;
    }
    m_regs[static_cast<u32>(r)] = value;
}

void InterpreterVisitor::SetSp(u64 value) {
    m_sp = value;
}

bool InterpreterVisitor::STx_mult_1(bool Q, Imm<4> opcode, Imm<2> size, Reg Rn, Vec Vt) {
    return StoreMultipleStructures(Q, opcode, size, Rn, Vt) != 0;
}

bool InterpreterVisitor::STx_mult_2(bool Q, Reg Rm, Imm<4> opcode, Imm<2> size, Reg Rn, Vec Vt) {
    const u64 address = Rn == Reg::SP ? this->GetSp() : this->GetReg(Rn);
    const u64 increment = Rm == Reg::SP ? 0 : this->GetReg(Rm);
    const size_t written = StoreMultipleStructures(Q, opcode, size, Rn, Vt);
    if (written == 0) {
        return false;
    }
    const u64 next_address = address + (Rm == Reg::SP ? written : increment);
    if (Rn == Reg::SP) {
        this->SetSp(next_address);
    } else {
        this->SetReg(Rn, next_address);
    }
    return true;
}

size_t InterpreterVisitor::StoreMultipleStructures(bool Q, Imm<4> opcode, Imm<2> size, Reg Rn, Vec Vt) {
    static constexpr std::array<u8, 16> register_counts{4, 0, 4, 0, 3, 0, 3, 1,
                                                        2, 0, 2, 0, 0, 0, 0, 0};
    static constexpr std::array<u8, 16> structure_counts{4, 0, 1, 0, 3, 0, 1, 1,
                                                         2, 0, 1, 0, 0, 0, 0, 0};
    const size_t registers = register_counts[opcode.ZeroExtend()];
    const size_t structures = structure_counts[opcode.ZeroExtend()];
    if (registers == 0 || (size == 0b11 && !Q && structures != 1)) {
        return 0;
    }
    const size_t vector_bytes = Q ? 16 : 8;
    const size_t element_bytes = size_t{1} << size.ZeroExtend();
    std::array<u8, 64> data;
    size_t offset = 0;
    for (size_t r = 0; r < registers / structures; ++r) {
        for (size_t e = 0; e < vector_bytes / element_bytes; ++e) {
            for (size_t s = 0; s < structures; ++s) {
                const Vec reg = static_cast<Vec>((static_cast<size_t>(Vt) + r * structures + s) % 32);
                const u128 value = this->GetVec(reg);
                std::memcpy(data.data() + offset,
                            reinterpret_cast<const u8*>(&value) + e * element_bytes, element_bytes);
                offset += element_bytes;
            }
        }
    }
    const u64 address = Rn == Reg::SP ? this->GetSp() : this->GetReg(Rn);
    m_memory.WriteBlock(address, data.data(), offset);
    return offset;
}

bool InterpreterVisitor::Ordered(size_t size, bool L, bool o0, Reg Rn, Reg Rt) {
    const auto memop = L ? MemOp::Load : MemOp::Store;
    const size_t elsize = 8 << size;
    const size_t datasize = elsize;
    const size_t dbytes = datasize / 8;

    u64 address = (Rn == Reg::SP) ? this->GetSp() : this->GetReg(Rn);
    switch (memop) {
    case MemOp::Store: {
        std::atomic_thread_fence(std::memory_order_seq_cst);
        u64 value = this->GetReg(Rt);
        m_memory.WriteBlock(address, &value, dbytes);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        break;
    }
    case MemOp::Load: {
        u64 value = 0;
        m_memory.ReadBlock(address, &value, dbytes);
        this->SetReg(Rt, value);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        break;
    }
    default:
        return false;
    }
    return true;
}

bool InterpreterVisitor::STLLR(Imm<2> sz, Reg Rn, Reg Rt) {
    const size_t size = sz.ZeroExtend<size_t>();
    const bool L = 0;
    const bool o0 = 0;
    return this->Ordered(size, L, o0, Rn, Rt);
}

bool InterpreterVisitor::STLR(Imm<2> sz, Reg Rn, Reg Rt) {
    const size_t size = sz.ZeroExtend<size_t>();
    const bool L = 0;
    const bool o0 = 1;
    return this->Ordered(size, L, o0, Rn, Rt);
}

bool InterpreterVisitor::LDLAR(Imm<2> sz, Reg Rn, Reg Rt) {
    const size_t size = sz.ZeroExtend<size_t>();
    const bool L = 1;
    const bool o0 = 0;
    return this->Ordered(size, L, o0, Rn, Rt);
}

bool InterpreterVisitor::LDAR(Imm<2> sz, Reg Rn, Reg Rt) {
    const size_t size = sz.ZeroExtend<size_t>();
    const bool L = 1;
    const bool o0 = 1;
    return this->Ordered(size, L, o0, Rn, Rt);
}

bool InterpreterVisitor::LDR_lit_gen(bool opc_0, Imm<19> imm19, Reg Rt) {
    const size_t size = opc_0 == 0 ? 4 : 8;
    const s64 offset = Dynarmic::concatenate(imm19, Imm<2>{0}).SignExtend<s64>();
    const u64 address = this->GetPc() + offset;

    u64 data = 0;
    m_memory.ReadBlock(address, &data, size);

    this->SetReg(Rt, data);
    return true;
}

bool InterpreterVisitor::LDR_lit_fpsimd(Imm<2> opc, Imm<19> imm19, Vec Vt) {
    if (opc == 0b11) {
        // Unallocated encoding
        return false;
    }

    // Size in bytes
    const u64 size = 4 << opc.ZeroExtend();
    const u64 offset = imm19.SignExtend<u64>() << 2;
    const u64 address = this->GetPc() + offset;

    u128 data{};
    m_memory.ReadBlock(address, &data, size);
    this->SetVec(Vt, data);
    return true;
}

bool InterpreterVisitor::STP_LDP_gen(Imm<2> opc, bool not_postindex, bool wback, Imm<1> L,
                                     Imm<7> imm7, Reg Rt2, Reg Rn, Reg Rt) {
    if ((L == 0 && opc.Bit<0>() == 1) || opc == 0b11) {
        // Unallocated encoding
        return false;
    }

    const auto memop = L == 1 ? MemOp::Load : MemOp::Store;
    if (memop == MemOp::Load && wback && (Rt == Rn || Rt2 == Rn) && Rn != Reg::R31) {
        // Unpredictable instruction
        return false;
    }
    if (memop == MemOp::Store && wback && (Rt == Rn || Rt2 == Rn) && Rn != Reg::R31) {
        // Unpredictable instruction
        return false;
    }
    if (memop == MemOp::Load && Rt == Rt2) {
        // Unpredictable instruction
        return false;
    }

    u64 address;
    if (Rn == Reg::SP) {
        address = this->GetSp();
    } else {
        address = this->GetReg(Rn);
    }

    const bool postindex = !not_postindex;
    const bool signed_ = opc.Bit<0>() != 0;
    const size_t scale = 2 + opc.Bit<1>();
    const size_t datasize = 8 << scale;
    const u64 offset = imm7.SignExtend<u64>() << scale;

    if (!postindex) {
        address += offset;
    }

    const size_t dbytes = datasize / 8;
    switch (memop) {
    case MemOp::Store: {
        u64 data1 = this->GetReg(Rt);
        u64 data2 = this->GetReg(Rt2);
        m_memory.WriteBlock(address, &data1, dbytes);
        m_memory.WriteBlock(address + dbytes, &data2, dbytes);
        break;
    }
    case MemOp::Load: {
        u64 data1 = 0, data2 = 0;
        m_memory.ReadBlock(address, &data1, dbytes);
        m_memory.ReadBlock(address + dbytes, &data2, dbytes);
        if (signed_) {
            this->SetReg(Rt, SignExtend(data1, datasize, 64));
            this->SetReg(Rt2, SignExtend(data2, datasize, 64));
        } else {
            this->SetReg(Rt, data1);
            this->SetReg(Rt2, data2);
        }
        break;
    }
    default:
        return false;
    }

    if (wback) {
        if (postindex) {
            address += offset;
        }

        if (Rn == Reg::SP) {
            this->SetSp(address);
        } else {
            this->SetReg(Rn, address);
        }
    }

    return true;
}

bool InterpreterVisitor::STP_LDP_fpsimd(Imm<2> opc, bool not_postindex, bool wback, Imm<1> L,
                                        Imm<7> imm7, Vec Vt2, Reg Rn, Vec Vt) {
    if (opc == 0b11) {
        // Unallocated encoding
        return false;
    }

    const auto memop = L == 1 ? MemOp::Load : MemOp::Store;
    if (memop == MemOp::Load && Vt == Vt2) {
        // Unpredictable instruction
        return false;
    }

    u64 address;
    if (Rn == Reg::SP) {
        address = this->GetSp();
    } else {
        address = this->GetReg(Rn);
    }

    const bool postindex = !not_postindex;
    const size_t scale = 2 + opc.ZeroExtend<size_t>();
    const size_t datasize = 8 << scale;
    const u64 offset = imm7.SignExtend<u64>() << scale;
    const size_t dbytes = datasize / 8;

    if (!postindex) {
        address += offset;
    }

    switch (memop) {
    case MemOp::Store: {
        u128 data1 = VectorGetElement(this->GetVec(Vt), datasize);
        u128 data2 = VectorGetElement(this->GetVec(Vt2), datasize);
        m_memory.WriteBlock(address, &data1, dbytes);
        m_memory.WriteBlock(address + dbytes, &data2, dbytes);
        break;
    }
    case MemOp::Load: {
        u128 data1{}, data2{};
        m_memory.ReadBlock(address, &data1, dbytes);
        m_memory.ReadBlock(address + dbytes, &data2, dbytes);
        this->SetVec(Vt, data1);
        this->SetVec(Vt2, data2);
        break;
    }
    default:
        return false;
    }

    if (wback) {
        if (postindex) {
            address += offset;
        }

        if (Rn == Reg::SP) {
            this->SetSp(address);
        } else {
            this->SetReg(Rn, address);
        }
    }

    return true;
}

bool InterpreterVisitor::RegisterImmediate(bool wback, bool postindex, size_t scale, u64 offset,
                                           Imm<2> size, Imm<2> opc, Reg Rn, Reg Rt) {
    MemOp memop;
    bool signed_ = false;
    size_t regsize = 0;
    const size_t datasize = 8 << scale;

    if (opc.Bit<1>() == 0) {
        memop = opc.Bit<0>() ? MemOp::Load : MemOp::Store;
        regsize = size == 0b11 ? 64 : 32;
    } else if (size == 0b11) {
        memop = MemOp::Prefetch;
        ASSERT(!opc.Bit<0>());
    } else {
        memop = MemOp::Load;
        ASSERT(!(size == 0b10 && opc.Bit<0>() == 1));
        regsize = opc.Bit<0>() ? 32 : 64;
        signed_ = true;
    }

    u64 address = (Rn == Reg::SP) ? this->GetSp() : this->GetReg(Rn);
    if (!postindex)
        address += offset;

    switch (memop) {
    case MemOp::Store: {
        u64 data = this->GetReg(Rt);
        m_memory.WriteBlock(address, &data, datasize / 8);
        break;
    }
    case MemOp::Load: {
        u64 data = 0;
        m_memory.ReadBlock(address, &data, datasize / 8);
        if (signed_) {
            this->SetReg(Rt, SignExtend(data, datasize, regsize));
        } else {
            this->SetReg(Rt, data);
        }
        break;
    }
    case MemOp::Prefetch:
        break;
    }

    if (wback) {
        if (postindex)
            address += offset;
        if (Rn == Reg::SP)
            this->SetSp(address);
        else
            this->SetReg(Rn, address);
    }
    return true;
}

bool InterpreterVisitor::STRx_LDRx_imm_1(Imm<2> size, Imm<2> opc, Imm<9> imm9, bool not_postindex,
                                         Reg Rn, Reg Rt) {
    const bool wback = true;
    const bool postindex = !not_postindex;
    const size_t scale = size.ZeroExtend<size_t>();
    const u64 offset = imm9.SignExtend<u64>();

    return this->RegisterImmediate(wback, postindex, scale, offset, size, opc, Rn, Rt);
}

bool InterpreterVisitor::STRx_LDRx_imm_2(Imm<2> size, Imm<2> opc, Imm<12> imm12, Reg Rn, Reg Rt) {
    const bool wback = false;
    const bool postindex = false;
    const size_t scale = size.ZeroExtend<size_t>();
    const u64 offset = imm12.ZeroExtend<u64>() << scale;

    return this->RegisterImmediate(wback, postindex, scale, offset, size, opc, Rn, Rt);
}

bool InterpreterVisitor::STURx_LDURx(Imm<2> size, Imm<2> opc, Imm<9> imm9, Reg Rn, Reg Rt) {
    const bool wback = false;
    const bool postindex = false;
    const size_t scale = size.ZeroExtend<size_t>();
    const u64 offset = imm9.SignExtend<u64>();

    return this->RegisterImmediate(wback, postindex, scale, offset, size, opc, Rn, Rt);
}

bool InterpreterVisitor::SIMDImmediate(bool wback, bool postindex, size_t scale, u64 offset,
                                       MemOp memop, Reg Rn, Vec Vt) {
    const size_t datasize = 8 << scale;
    u64 address = (Rn == Reg::SP) ? this->GetSp() : this->GetReg(Rn);
    if (!postindex)
        address += offset;

    switch (memop) {
    case MemOp::Store: {
        u128 data = VectorGetElement(this->GetVec(Vt), datasize);
        m_memory.WriteBlock(address, &data, datasize / 8);
        break;
    }
    case MemOp::Load: {
        u128 data{};
        m_memory.ReadBlock(address, &data, datasize / 8);
        this->SetVec(Vt, data);
        break;
    }
    default:
        return false;
    }

    if (wback) {
        if (postindex)
            address += offset;
        if (Rn == Reg::SP)
            this->SetSp(address);
        else
            this->SetReg(Rn, address);
    }
    return true;
}

bool InterpreterVisitor::STR_imm_fpsimd_1(Imm<2> size, Imm<1> opc_1, Imm<9> imm9,
                                          bool not_postindex, Reg Rn, Vec Vt) {
    const size_t scale = Dynarmic::concatenate(opc_1, size).ZeroExtend<size_t>();
    if (scale > 4) {
        // Unallocated encoding
        return false;
    }

    const bool wback = true;
    const bool postindex = !not_postindex;
    const u64 offset = imm9.SignExtend<u64>();

    return this->SIMDImmediate(wback, postindex, scale, offset, MemOp::Store, Rn, Vt);
}

bool InterpreterVisitor::STR_imm_fpsimd_2(Imm<2> size, Imm<1> opc_1, Imm<12> imm12, Reg Rn,
                                          Vec Vt) {
    const size_t scale = Dynarmic::concatenate(opc_1, size).ZeroExtend<size_t>();
    if (scale > 4) {
        // Unallocated encoding
        return false;
    }

    const bool wback = false;
    const bool postindex = false;
    const u64 offset = imm12.ZeroExtend<u64>() << scale;

    return this->SIMDImmediate(wback, postindex, scale, offset, MemOp::Store, Rn, Vt);
}

bool InterpreterVisitor::LDR_imm_fpsimd_1(Imm<2> size, Imm<1> opc_1, Imm<9> imm9,
                                          bool not_postindex, Reg Rn, Vec Vt) {
    const size_t scale = Dynarmic::concatenate(opc_1, size).ZeroExtend<size_t>();
    if (scale > 4) {
        // Unallocated encoding
        return false;
    }

    const bool wback = true;
    const bool postindex = !not_postindex;
    const u64 offset = imm9.SignExtend<u64>();

    return this->SIMDImmediate(wback, postindex, scale, offset, MemOp::Load, Rn, Vt);
}

bool InterpreterVisitor::LDR_imm_fpsimd_2(Imm<2> size, Imm<1> opc_1, Imm<12> imm12, Reg Rn,
                                          Vec Vt) {
    const size_t scale = Dynarmic::concatenate(opc_1, size).ZeroExtend<size_t>();
    if (scale > 4) {
        // Unallocated encoding
        return false;
    }

    const bool wback = false;
    const bool postindex = false;
    const u64 offset = imm12.ZeroExtend<u64>() << scale;

    return this->SIMDImmediate(wback, postindex, scale, offset, MemOp::Load, Rn, Vt);
}

bool InterpreterVisitor::STUR_fpsimd(Imm<2> size, Imm<1> opc_1, Imm<9> imm9, Reg Rn, Vec Vt) {
    const size_t scale = Dynarmic::concatenate(opc_1, size).ZeroExtend<size_t>();
    if (scale > 4) {
        // Unallocated encoding
        return false;
    }

    const bool wback = false;
    const bool postindex = false;
    const u64 offset = imm9.SignExtend<u64>();

    return this->SIMDImmediate(wback, postindex, scale, offset, MemOp::Store, Rn, Vt);
}

bool InterpreterVisitor::LDUR_fpsimd(Imm<2> size, Imm<1> opc_1, Imm<9> imm9, Reg Rn, Vec Vt) {
    const size_t scale = Dynarmic::concatenate(opc_1, size).ZeroExtend<size_t>();
    if (scale > 4) {
        // Unallocated encoding
        return false;
    }

    const bool wback = false;
    const bool postindex = false;
    const u64 offset = imm9.SignExtend<u64>();

    return this->SIMDImmediate(wback, postindex, scale, offset, MemOp::Load, Rn, Vt);
}

bool InterpreterVisitor::RegisterOffset(size_t scale, u8 shift, Imm<2> size, Imm<1> opc_1,
                                        Imm<1> opc_0, Reg Rm, Imm<3> option, Reg Rn, Reg Rt) {
    MemOp memop;
    size_t regsize = 64;
    bool signed_ = false;

    if (opc_1 == 0) {
        memop = opc_0 == 1 ? MemOp::Load : MemOp::Store;
        regsize = size == 0b11 ? 64 : 32;
        signed_ = false;
    } else if (size == 0b11) {
        memop = MemOp::Prefetch;
        if (opc_0 == 1) {
            // Unallocated encoding
            return false;
        }
    } else {
        memop = MemOp::Load;
        if (size == 0b10 && opc_0 == 1) {
            // Unallocated encoding
            return false;
        }
        regsize = opc_0 == 1 ? 32 : 64;
        signed_ = true;
    }

    const size_t datasize = 8 << scale;

    // Operation
    const u64 offset = this->ExtendReg(64, Rm, option, shift);

    u64 address;
    if (Rn == Reg::SP) {
        address = this->GetSp();
    } else {
        address = this->GetReg(Rn);
    }
    address += offset;

    switch (memop) {
    case MemOp::Store: {
        u64 data = this->GetReg(Rt);
        m_memory.WriteBlock(address, &data, datasize / 8);
        break;
    }
    case MemOp::Load: {
        u64 data = 0;
        m_memory.ReadBlock(address, &data, datasize / 8);
        if (signed_) {
            this->SetReg(Rt, SignExtend(data, datasize, regsize));
        } else {
            this->SetReg(Rt, data);
        }
        break;
    }
    case MemOp::Prefetch:
        break;
    }

    return true;
}

bool InterpreterVisitor::STRx_reg(Imm<2> size, Imm<1> opc_1, Reg Rm, Imm<3> option, bool S, Reg Rn,
                                  Reg Rt) {
    const Imm<1> opc_0{0};
    const size_t scale = size.ZeroExtend<size_t>();
    const u8 shift = S ? static_cast<u8>(scale) : 0;
    if (!option.Bit<1>()) {
        // Unallocated encoding
        return false;
    }
    return this->RegisterOffset(scale, shift, size, opc_1, opc_0, Rm, option, Rn, Rt);
}

bool InterpreterVisitor::LDRx_reg(Imm<2> size, Imm<1> opc_1, Reg Rm, Imm<3> option, bool S, Reg Rn,
                                  Reg Rt) {
    const Imm<1> opc_0{1};
    const size_t scale = size.ZeroExtend<size_t>();
    const u8 shift = S ? static_cast<u8>(scale) : 0;
    if (!option.Bit<1>()) {
        // Unallocated encoding
        return false;
    }
    return this->RegisterOffset(scale, shift, size, opc_1, opc_0, Rm, option, Rn, Rt);
}

bool InterpreterVisitor::SIMDOffset(size_t scale, u8 shift, Imm<1> opc_0, Reg Rm, Imm<3> option,
                                    Reg Rn, Vec Vt) {
    const auto memop = opc_0 == 1 ? MemOp::Load : MemOp::Store;
    const size_t datasize = 8 << scale;

    // Operation
    const u64 offset = this->ExtendReg(64, Rm, option, shift);

    u64 address;
    if (Rn == Reg::SP) {
        address = this->GetSp();
    } else {
        address = this->GetReg(Rn);
    }
    address += offset;

    switch (memop) {
    case MemOp::Store: {
        u128 data = VectorGetElement(this->GetVec(Vt), datasize);
        m_memory.WriteBlock(address, &data, datasize / 8);
        break;
    }
    case MemOp::Load: {
        u128 data{};
        m_memory.ReadBlock(address, &data, datasize / 8);
        this->SetVec(Vt, data);
        break;
    }
    default:
        return false;
    }

    return true;
}

bool InterpreterVisitor::STR_reg_fpsimd(Imm<2> size, Imm<1> opc_1, Reg Rm, Imm<3> option, bool S,
                                        Reg Rn, Vec Vt) {
    const Imm<1> opc_0{0};
    const size_t scale = Dynarmic::concatenate(opc_1, size).ZeroExtend<size_t>();
    if (scale > 4) {
        // Unallocated encoding
        return false;
    }
    const u8 shift = S ? static_cast<u8>(scale) : 0;
    if (!option.Bit<1>()) {
        // Unallocated encoding
        return false;
    }
    return this->SIMDOffset(scale, shift, opc_0, Rm, option, Rn, Vt);
}

bool InterpreterVisitor::LDR_reg_fpsimd(Imm<2> size, Imm<1> opc_1, Reg Rm, Imm<3> option, bool S,
                                        Reg Rn, Vec Vt) {
    const Imm<1> opc_0{1};
    const size_t scale = Dynarmic::concatenate(opc_1, size).ZeroExtend<size_t>();
    if (scale > 4) {
        // Unallocated encoding
        return false;
    }
    const u8 shift = S ? static_cast<u8>(scale) : 0;
    if (!option.Bit<1>()) {
        // Unallocated encoding
        return false;
    }
    return this->SIMDOffset(scale, shift, opc_0, Rm, option, Rn, Vt);
}

bool InterpreterVisitor::LDAPR(Imm<2> size, Reg Rn, Reg Rt) {
    return this->Ordered(size.ZeroExtend<size_t>(), true, true, Rn, Rt);
}

bool InterpreterVisitor::EmulateCAS(size_t bytes, Reg Rs, Reg Rn, Reg Rt) {
    const u64 address = (Rn == Reg::SP) ? this->GetSp() : this->GetReg(Rn);
    const u64 compare_val = this->GetReg(Rs);
    const u64 new_val = this->GetReg(Rt);
    u64 old_val = 0;
    std::atomic_thread_fence(std::memory_order_seq_cst);
    switch (bytes) {
    case 1: {
        const u8 cur = m_memory.Read8(address);
        old_val = cur;
        if (cur == static_cast<u8>(compare_val)) {
            m_memory.WriteExclusive8(address, static_cast<u8>(new_val), cur);
        }
        break;
    }
    case 2: {
        const u16 cur = m_memory.Read16(address);
        old_val = cur;
        if (cur == static_cast<u16>(compare_val)) {
            m_memory.WriteExclusive16(address, static_cast<u16>(new_val), cur);
        }
        break;
    }
    case 4: {
        const u32 cur = m_memory.Read32(address);
        old_val = cur;
        if (cur == static_cast<u32>(compare_val)) {
            m_memory.WriteExclusive32(address, static_cast<u32>(new_val), cur);
        }
        break;
    }
    case 8: {
        const u64 cur = m_memory.Read64(address);
        old_val = cur;
        if (cur == compare_val) {
            m_memory.WriteExclusive64(address, new_val, cur);
        }
        break;
    }
    default:
        return false;
    }
    std::atomic_thread_fence(std::memory_order_seq_cst);
    this->SetReg(Rs, old_val);
    return true;
}

bool InterpreterVisitor::CASB(bool, Reg Rs, bool, Reg Rn, Reg Rt) { return EmulateCAS(1, Rs, Rn, Rt); }
bool InterpreterVisitor::CASH(bool, Reg Rs, bool, Reg Rn, Reg Rt) { return EmulateCAS(2, Rs, Rn, Rt); }
bool InterpreterVisitor::CAS(bool sz, bool, Reg Rs, bool, Reg Rn, Reg Rt) { return EmulateCAS(sz ? 8 : 4, Rs, Rn, Rt); }

bool InterpreterVisitor::CASP(bool sz, bool, Reg Rs, bool, Reg Rn, Reg Rt) {
    const auto rs_idx = static_cast<size_t>(Rs);
    const auto rt_idx = static_cast<size_t>(Rt);
    if ((rs_idx & 1U) != 0 || (rt_idx & 1U) != 0) {
        return false;
    }
    const Reg rs2 = static_cast<Reg>(rs_idx + 1);
    const Reg rt2 = static_cast<Reg>(rt_idx + 1);
    const u64 address = (Rn == Reg::SP) ? this->GetSp() : this->GetReg(Rn);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (!sz) {
        const u64 cur = m_memory.Read64(address);
        const u32 cur_lo = static_cast<u32>(cur);
        const u32 cur_hi = static_cast<u32>(cur >> 32);
        const u64 exp = (this->GetReg(Rs) & 0xFFFFFFFFULL) | (this->GetReg(rs2) << 32);
        const u64 val = (this->GetReg(Rt) & 0xFFFFFFFFULL) | (this->GetReg(rt2) << 32);
        if (cur == exp) {
            m_memory.WriteExclusive64(address, val, cur);
        }
        this->SetReg(Rs, cur_lo);
        this->SetReg(rs2, cur_hi);
    } else {
        const u128 cur{m_memory.Read64(address), m_memory.Read64(address + 8)};
        const u128 exp{this->GetReg(Rs), this->GetReg(rs2)};
        const u128 val{this->GetReg(Rt), this->GetReg(rt2)};
        if (cur == exp) {
            m_memory.WriteExclusive128(address, val, cur);
        }
        this->SetReg(Rs, cur[0]);
        this->SetReg(rs2, cur[1]);
    }
    std::atomic_thread_fence(std::memory_order_seq_cst);
    return true;
}

bool InterpreterVisitor::EmulateAtomicRMW(size_t bytes, AtomicOp op, Reg Rs, Reg Rn, Reg Rt) {
    const u64 address = (Rn == Reg::SP) ? this->GetSp() : this->GetReg(Rn);
    const u64 operand = this->GetReg(Rs);
    auto compute = [&](u64 cur) -> u64 {
        switch (op) {
        case AtomicOp::Add: return cur + operand;
        case AtomicOp::Clr: return cur & ~operand;
        case AtomicOp::Set: return cur | operand;
        case AtomicOp::Swp: return operand;
        }
        return cur;
    };
    u64 old_val = 0;
    std::atomic_thread_fence(std::memory_order_seq_cst);
    for (int attempt = 0; attempt < 64; ++attempt) {
        if (bytes == 1) {
            const u8 cur = m_memory.Read8(address);
            old_val = cur;
            if (m_memory.WriteExclusive8(address, static_cast<u8>(compute(cur)), cur)) break;
        } else if (bytes == 2) {
            const u16 cur = m_memory.Read16(address);
            old_val = cur;
            if (m_memory.WriteExclusive16(address, static_cast<u16>(compute(cur)), cur)) break;
        } else if (bytes == 4) {
            const u32 cur = m_memory.Read32(address);
            old_val = cur;
            if (m_memory.WriteExclusive32(address, static_cast<u32>(compute(cur)), cur)) break;
        } else if (bytes == 8) {
            const u64 cur = m_memory.Read64(address);
            old_val = cur;
            if (m_memory.WriteExclusive64(address, compute(cur), cur)) break;
        } else {
            return false;
        }
    }
    std::atomic_thread_fence(std::memory_order_seq_cst);
    this->SetReg(Rt, old_val);
    return true;
}

bool InterpreterVisitor::LDADDB(bool, bool, Reg Rs, Reg Rn, Reg Rt) { return EmulateAtomicRMW(1, AtomicOp::Add, Rs, Rn, Rt); }
bool InterpreterVisitor::LDADDH(bool, bool, Reg Rs, Reg Rn, Reg Rt) { return EmulateAtomicRMW(2, AtomicOp::Add, Rs, Rn, Rt); }
bool InterpreterVisitor::LDADD(bool sz, bool, bool, Reg Rs, Reg Rn, Reg Rt) { return EmulateAtomicRMW(sz ? 8 : 4, AtomicOp::Add, Rs, Rn, Rt); }
bool InterpreterVisitor::LDCLRB(bool, bool, Reg Rs, Reg Rn, Reg Rt) { return EmulateAtomicRMW(1, AtomicOp::Clr, Rs, Rn, Rt); }
bool InterpreterVisitor::LDCLRH(bool, bool, Reg Rs, Reg Rn, Reg Rt) { return EmulateAtomicRMW(2, AtomicOp::Clr, Rs, Rn, Rt); }
bool InterpreterVisitor::LDCLR(bool sz, bool, bool, Reg Rs, Reg Rn, Reg Rt) { return EmulateAtomicRMW(sz ? 8 : 4, AtomicOp::Clr, Rs, Rn, Rt); }
bool InterpreterVisitor::LDSETB(bool, bool, Reg Rs, Reg Rn, Reg Rt) { return EmulateAtomicRMW(1, AtomicOp::Set, Rs, Rn, Rt); }
bool InterpreterVisitor::LDSETH(bool, bool, Reg Rs, Reg Rn, Reg Rt) { return EmulateAtomicRMW(2, AtomicOp::Set, Rs, Rn, Rt); }
bool InterpreterVisitor::LDSET(bool sz, bool, bool, Reg Rs, Reg Rn, Reg Rt) { return EmulateAtomicRMW(sz ? 8 : 4, AtomicOp::Set, Rs, Rn, Rt); }
bool InterpreterVisitor::SWPB(bool, bool, Reg Rs, Reg Rn, Reg Rt) { return EmulateAtomicRMW(1, AtomicOp::Swp, Rs, Rn, Rt); }
bool InterpreterVisitor::SWPH(bool, bool, Reg Rs, Reg Rn, Reg Rt) { return EmulateAtomicRMW(2, AtomicOp::Swp, Rs, Rn, Rt); }
bool InterpreterVisitor::SWP(bool sz, bool, bool, Reg Rs, Reg Rn, Reg Rt) { return EmulateAtomicRMW(sz ? 8 : 4, AtomicOp::Swp, Rs, Rn, Rt); }

bool InterpreterVisitor::LD1R_1(bool Q, Imm<2> size, Reg Rn, Vec Vt) {
    const size_t ebytes = size_t{1} << size.ZeroExtend<size_t>();
    const size_t total = Q ? 16 : 8;
    const u64 address = (Rn == Reg::SP) ? this->GetSp() : this->GetReg(Rn);
    std::array<u8, 16> out{};
    std::array<u8, 8> elem{};
    m_memory.ReadBlock(address, elem.data(), ebytes);
    for (size_t off = 0; off < total; off += ebytes) {
        std::memcpy(out.data() + off, elem.data(), ebytes);
    }
    u128 vec{};
    std::memcpy(&vec, out.data(), sizeof(vec));
    this->SetVec(Vt, vec);
    return true;
}

bool InterpreterVisitor::LD1R_2(bool Q, Reg Rm, Imm<2> size, Reg Rn, Vec Vt) {
    if (!LD1R_1(Q, size, Rn, Vt)) {
        return false;
    }
    const u64 ebytes = u64{1} << size.ZeroExtend<size_t>();
    const u64 inc = (Rm == Reg::R31) ? ebytes : this->GetReg(Rm);
    const u64 base = (Rn == Reg::SP) ? this->GetSp() : this->GetReg(Rn);
    if (Rn == Reg::SP) {
        this->SetSp(base + inc);
    } else {
        this->SetReg(Rn, base + inc);
    }
    return true;
}

std::optional<u64> MatchAndExecuteOneInstruction(Core::Memory::Memory& memory, mcontext_t* context, fpsimd_context* fpsimd_context) {
    std::span<u64, 31> regs(reinterpret_cast<u64*>(context->regs), 31);
    std::span<u128, 32> vregs(reinterpret_cast<u128*>(fpsimd_context->vregs), 32);
    u64& sp = *reinterpret_cast<u64*>(&context->sp);
    const u64& pc = *reinterpret_cast<u64*>(&context->pc);

    InterpreterVisitor visitor(memory, regs, vregs, sp, pc);
    u32 instruction = memory.Read32(pc);
    bool was_executed = false;

    auto decoder = Dynarmic::A64::Decode<VisitorBase, bool>(visitor, instruction);
    if (decoder) {
        was_executed = *decoder;
    } else {
        was_executed = false;
    }
    return was_executed ? std::optional<u64>(pc + 4) : std::nullopt;
}

} // namespace Core
