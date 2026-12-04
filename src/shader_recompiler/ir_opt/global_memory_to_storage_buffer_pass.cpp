// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <bit>
#include <deque>
#include <map>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#include <boost/container/flat_set.hpp>
#include <boost/container/small_vector.hpp>

#include "common/alignment.h"
#include "shader_recompiler/environment.h"
#include "shader_recompiler/exception.h"
#include "shader_recompiler/frontend/ir/basic_block.h"
#include "shader_recompiler/frontend/ir/breadth_first_search.h"
#include "shader_recompiler/frontend/ir/ir_emitter.h"
#include "shader_recompiler/frontend/ir/value.h"
#include "shader_recompiler/host_translate_info.h"
#include "shader_recompiler/ir_opt/passes.h"
#include "shader_recompiler/storage_write_extent.h"

namespace Shader::Optimization {
namespace {
/// Address in constant buffers to the storage buffer descriptor
struct StorageBufferAddr {
    auto operator<=>(const StorageBufferAddr&) const noexcept = default;

    u32 index;
    u32 offset;
    /// Offset of the buffer pointer in the memory the constant buffer pointer points to
    u32 indirect{~0U};
};

/// True when the range holds the address. Compares through a predicate: MSVC 14.51's STL sends
/// std::ranges::find on this 12-byte type to its vectorized search, which only takes elements of
/// 1, 2, 4 or 8 bytes and fails a static assertion.
template <typename Range>
bool ContainsAddr(const Range& range, const StorageBufferAddr& addr) {
    return std::ranges::any_of(range,
                               [&addr](const StorageBufferAddr& other) { return other == addr; });
}

/// Block iterator to a global memory instruction and the storage buffer it uses
struct StorageInst {
    StorageBufferAddr storage_buffer;
    IR::Inst* inst;
    IR::Block* block;
};

/// Bias towards a certain range of constant buffers when looking for storage buffers
struct Bias {
    u32 index;
    u32 offset_begin;
    u32 offset_end;
    u32 alignment;
};

using boost::container::flat_set;
using boost::container::small_vector;
using StorageBufferSet =
    flat_set<StorageBufferAddr, std::less<StorageBufferAddr>, small_vector<StorageBufferAddr, 16>>;
using StorageInstVector = small_vector<StorageInst, 24>;
using StorageWritesSet =
    flat_set<StorageBufferAddr, std::less<StorageBufferAddr>, small_vector<StorageBufferAddr, 16>>;

/// Slots first + n * stride of a pointer array read at a dynamic offset (stride is not zero)
struct PointerArray {
    StorageBufferAddr first;
    u32 stride;
};

/// The pointers a native global access's address can come from, see NativePointerCandidates
struct NativeCandidates {
    small_vector<StorageBufferAddr, 4> pointers;
    /// Arrays the pointers were read from at a dynamic offset. The search takes their first slots
    /// only, and any slot is one the address can come from.
    small_vector<PointerArray, 2> arrays;
    /// Every path of the address reaches one of the pointers. Otherwise a path goes through an
    /// instruction the search does not follow, or a table entry it left out, and can carry a
    /// pointer bound for another access.
    bool complete{};
    /// The access block the table holder search left phi inputs out for (see AllowsPhi)
    const IR::Block* pruned_at{};
};

/// A global access left for the backend to route among its own candidate buffers
struct RoutedAccess {
    IR::Inst* inst;
    StorageBufferSet buffers;
    small_vector<PointerArray, 2> arrays;
};

struct StorageInfo {
    StorageBufferSet set;
    StorageInstVector to_replace;
    StorageWritesSet writes;
    /// Constant buffer words that step strided iterators, see CollectIteratorWords
    StorageBufferSet iterator_words;
    /// Constant buffer pointers a global atomic uses as its address, see CollectAtomicPointers
    StorageBufferSet atomic_pointers;
    /// Track results by the instruction the search starts from, with and without the NVN bias:
    /// accesses through the same address share them, and a search can walk thousands of
    /// instructions (the IR does not change while storage buffers are collected).
    std::unordered_map<const IR::Inst*, std::optional<StorageBufferAddr>> biased_tracks;
    std::unordered_map<const IR::Inst*, std::optional<StorageBufferAddr>> unbiased_tracks;
    /// Instructions from which a search with (or without) the bias cannot succeed, so later
    /// searches from other addresses skip what failed ones walked.
    std::unordered_set<const IR::Inst*> biased_exhausted;
    std::unordered_set<const IR::Inst*> unbiased_exhausted;
    std::unordered_map<const IR::Inst*, NativeCandidates> native_candidates;
    /// Accesses left global whose candidates are complete and all bound
    std::vector<RoutedAccess> routed;
    /// Native accesses whose candidates include slots of a dynamically indexed pointer array.
    std::unordered_set<const IR::Inst*> native_dynamic;
    /// A native access with several candidate pointers was left global.
    bool native_runtime_bounds{};
    /// Paired accesses bind the loaded pointers that compete with their pair; cleared when those
    /// leave too few bindings.
    bool bind_competing_loaded{true};
    /// A paired access bound the loaded pointers that compete with its pair.
    bool competing_loaded_bound{};
    /// Pointer table entries reached through a phi or select of table pointers, or through a
    /// table pointer read from a dynamically indexed constant buffer array. They are bound only
    /// in the bindings the program's other storage buffers leave free (table_budget).
    bool tables_enabled{};
    bool tables_seen{};
    size_t table_budget{};
    size_t table_used{};
    /// The storage buffers the pass without table entries bound; bound again, they take nothing
    /// from table_budget, which they were left out of.
    StorageBufferSet counted;
    small_vector<StorageBufferAddr, 8> table_candidates;
    /// Buffers a store or atomic that stayed global may write to (at run time, at any offset)
    StorageBufferSet unbounded_writes;
    /// A store or atomic stayed global without a buffer: it may land in any written buffer
    bool untracked_writes{};
};

/// Returns true when the instruction is a global memory instruction
bool IsGlobalMemory(const IR::Inst& inst) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::LoadGlobalS8:
    case IR::Opcode::LoadGlobalU8:
    case IR::Opcode::LoadGlobalS16:
    case IR::Opcode::LoadGlobalU16:
    case IR::Opcode::LoadGlobal32:
    case IR::Opcode::LoadGlobal64:
    case IR::Opcode::LoadGlobal128:
    case IR::Opcode::WriteGlobalS8:
    case IR::Opcode::WriteGlobalU8:
    case IR::Opcode::WriteGlobalS16:
    case IR::Opcode::WriteGlobalU16:
    case IR::Opcode::WriteGlobal32:
    case IR::Opcode::WriteGlobal64:
    case IR::Opcode::WriteGlobal128:
    case IR::Opcode::GlobalAtomicIAdd32:
    case IR::Opcode::GlobalAtomicSMin32:
    case IR::Opcode::GlobalAtomicUMin32:
    case IR::Opcode::GlobalAtomicSMax32:
    case IR::Opcode::GlobalAtomicUMax32:
    case IR::Opcode::GlobalAtomicInc32:
    case IR::Opcode::GlobalAtomicDec32:
    case IR::Opcode::GlobalAtomicAnd32:
    case IR::Opcode::GlobalAtomicOr32:
    case IR::Opcode::GlobalAtomicXor32:
    case IR::Opcode::GlobalAtomicExchange32:
    case IR::Opcode::GlobalAtomicIAdd64:
    case IR::Opcode::GlobalAtomicSMin64:
    case IR::Opcode::GlobalAtomicUMin64:
    case IR::Opcode::GlobalAtomicSMax64:
    case IR::Opcode::GlobalAtomicUMax64:
    case IR::Opcode::GlobalAtomicAnd64:
    case IR::Opcode::GlobalAtomicOr64:
    case IR::Opcode::GlobalAtomicXor64:
    case IR::Opcode::GlobalAtomicExchange64:
    case IR::Opcode::GlobalAtomicIAdd32x2:
    case IR::Opcode::GlobalAtomicSMin32x2:
    case IR::Opcode::GlobalAtomicUMin32x2:
    case IR::Opcode::GlobalAtomicSMax32x2:
    case IR::Opcode::GlobalAtomicUMax32x2:
    case IR::Opcode::GlobalAtomicAnd32x2:
    case IR::Opcode::GlobalAtomicOr32x2:
    case IR::Opcode::GlobalAtomicXor32x2:
    case IR::Opcode::GlobalAtomicExchange32x2:
    case IR::Opcode::GlobalAtomicAddF32:
    case IR::Opcode::GlobalAtomicAddF16x2:
    case IR::Opcode::GlobalAtomicAddF32x2:
    case IR::Opcode::GlobalAtomicMinF16x2:
    case IR::Opcode::GlobalAtomicMinF32x2:
    case IR::Opcode::GlobalAtomicMaxF16x2:
    case IR::Opcode::GlobalAtomicMaxF32x2:
        return true;
    default:
        return false;
    }
}

/// Returns true when the backend can pick a global access's buffer among the bound ones at run time
bool IsRuntimeRoutable(const IR::Inst& inst) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::LoadGlobal32:
    case IR::Opcode::LoadGlobal64:
    case IR::Opcode::LoadGlobal128:
    case IR::Opcode::WriteGlobal32:
    case IR::Opcode::WriteGlobal64:
    case IR::Opcode::WriteGlobal128:
    case IR::Opcode::GlobalAtomicIAdd32:
    case IR::Opcode::GlobalAtomicUMax32:
        return true;
    default:
        return false;
    }
}

/// Returns true when the instruction is a global memory instruction
bool IsGlobalMemoryWrite(const IR::Inst& inst) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::WriteGlobalS8:
    case IR::Opcode::WriteGlobalU8:
    case IR::Opcode::WriteGlobalS16:
    case IR::Opcode::WriteGlobalU16:
    case IR::Opcode::WriteGlobal32:
    case IR::Opcode::WriteGlobal64:
    case IR::Opcode::WriteGlobal128:
    case IR::Opcode::GlobalAtomicIAdd32:
    case IR::Opcode::GlobalAtomicSMin32:
    case IR::Opcode::GlobalAtomicUMin32:
    case IR::Opcode::GlobalAtomicSMax32:
    case IR::Opcode::GlobalAtomicUMax32:
    case IR::Opcode::GlobalAtomicInc32:
    case IR::Opcode::GlobalAtomicDec32:
    case IR::Opcode::GlobalAtomicAnd32:
    case IR::Opcode::GlobalAtomicOr32:
    case IR::Opcode::GlobalAtomicXor32:
    case IR::Opcode::GlobalAtomicExchange32:
    case IR::Opcode::GlobalAtomicIAdd64:
    case IR::Opcode::GlobalAtomicSMin64:
    case IR::Opcode::GlobalAtomicUMin64:
    case IR::Opcode::GlobalAtomicSMax64:
    case IR::Opcode::GlobalAtomicUMax64:
    case IR::Opcode::GlobalAtomicAnd64:
    case IR::Opcode::GlobalAtomicOr64:
    case IR::Opcode::GlobalAtomicXor64:
    case IR::Opcode::GlobalAtomicExchange64:
    case IR::Opcode::GlobalAtomicIAdd32x2:
    case IR::Opcode::GlobalAtomicSMin32x2:
    case IR::Opcode::GlobalAtomicUMin32x2:
    case IR::Opcode::GlobalAtomicSMax32x2:
    case IR::Opcode::GlobalAtomicUMax32x2:
    case IR::Opcode::GlobalAtomicAnd32x2:
    case IR::Opcode::GlobalAtomicOr32x2:
    case IR::Opcode::GlobalAtomicXor32x2:
    case IR::Opcode::GlobalAtomicExchange32x2:
    case IR::Opcode::GlobalAtomicAddF32:
    case IR::Opcode::GlobalAtomicAddF16x2:
    case IR::Opcode::GlobalAtomicAddF32x2:
    case IR::Opcode::GlobalAtomicMinF16x2:
    case IR::Opcode::GlobalAtomicMinF32x2:
    case IR::Opcode::GlobalAtomicMaxF16x2:
    case IR::Opcode::GlobalAtomicMaxF32x2:
        return true;
    default:
        return false;
    }
}

/// Converts a global memory opcode to its storage buffer equivalent
IR::Opcode GlobalToStorage(IR::Opcode opcode) {
    switch (opcode) {
    case IR::Opcode::LoadGlobalS8:
        return IR::Opcode::LoadStorageS8;
    case IR::Opcode::LoadGlobalU8:
        return IR::Opcode::LoadStorageU8;
    case IR::Opcode::LoadGlobalS16:
        return IR::Opcode::LoadStorageS16;
    case IR::Opcode::LoadGlobalU16:
        return IR::Opcode::LoadStorageU16;
    case IR::Opcode::LoadGlobal32:
        return IR::Opcode::LoadStorage32;
    case IR::Opcode::LoadGlobal64:
        return IR::Opcode::LoadStorage64;
    case IR::Opcode::LoadGlobal128:
        return IR::Opcode::LoadStorage128;
    case IR::Opcode::WriteGlobalS8:
        return IR::Opcode::WriteStorageS8;
    case IR::Opcode::WriteGlobalU8:
        return IR::Opcode::WriteStorageU8;
    case IR::Opcode::WriteGlobalS16:
        return IR::Opcode::WriteStorageS16;
    case IR::Opcode::WriteGlobalU16:
        return IR::Opcode::WriteStorageU16;
    case IR::Opcode::WriteGlobal32:
        return IR::Opcode::WriteStorage32;
    case IR::Opcode::WriteGlobal64:
        return IR::Opcode::WriteStorage64;
    case IR::Opcode::WriteGlobal128:
        return IR::Opcode::WriteStorage128;
    case IR::Opcode::GlobalAtomicIAdd32:
        return IR::Opcode::StorageAtomicIAdd32;
    case IR::Opcode::GlobalAtomicSMin32:
        return IR::Opcode::StorageAtomicSMin32;
    case IR::Opcode::GlobalAtomicUMin32:
        return IR::Opcode::StorageAtomicUMin32;
    case IR::Opcode::GlobalAtomicSMax32:
        return IR::Opcode::StorageAtomicSMax32;
    case IR::Opcode::GlobalAtomicUMax32:
        return IR::Opcode::StorageAtomicUMax32;
    case IR::Opcode::GlobalAtomicInc32:
        return IR::Opcode::StorageAtomicInc32;
    case IR::Opcode::GlobalAtomicDec32:
        return IR::Opcode::StorageAtomicDec32;
    case IR::Opcode::GlobalAtomicAnd32:
        return IR::Opcode::StorageAtomicAnd32;
    case IR::Opcode::GlobalAtomicOr32:
        return IR::Opcode::StorageAtomicOr32;
    case IR::Opcode::GlobalAtomicXor32:
        return IR::Opcode::StorageAtomicXor32;
    case IR::Opcode::GlobalAtomicExchange32:
        return IR::Opcode::StorageAtomicExchange32;
    case IR::Opcode::GlobalAtomicIAdd64:
        return IR::Opcode::StorageAtomicIAdd64;
    case IR::Opcode::GlobalAtomicSMin64:
        return IR::Opcode::StorageAtomicSMin64;
    case IR::Opcode::GlobalAtomicUMin64:
        return IR::Opcode::StorageAtomicUMin64;
    case IR::Opcode::GlobalAtomicSMax64:
        return IR::Opcode::StorageAtomicSMax64;
    case IR::Opcode::GlobalAtomicUMax64:
        return IR::Opcode::StorageAtomicUMax64;
    case IR::Opcode::GlobalAtomicAnd64:
        return IR::Opcode::StorageAtomicAnd64;
    case IR::Opcode::GlobalAtomicOr64:
        return IR::Opcode::StorageAtomicOr64;
    case IR::Opcode::GlobalAtomicXor64:
        return IR::Opcode::StorageAtomicXor64;
    case IR::Opcode::GlobalAtomicExchange64:
        return IR::Opcode::StorageAtomicExchange64;
    case IR::Opcode::GlobalAtomicIAdd32x2:
        return IR::Opcode::StorageAtomicIAdd32x2;
    case IR::Opcode::GlobalAtomicSMin32x2:
        return IR::Opcode::StorageAtomicSMin32x2;
    case IR::Opcode::GlobalAtomicUMin32x2:
        return IR::Opcode::StorageAtomicUMin32x2;
    case IR::Opcode::GlobalAtomicSMax32x2:
        return IR::Opcode::StorageAtomicSMax32x2;
    case IR::Opcode::GlobalAtomicUMax32x2:
        return IR::Opcode::StorageAtomicUMax32x2;
    case IR::Opcode::GlobalAtomicAnd32x2:
        return IR::Opcode::StorageAtomicAnd32x2;
    case IR::Opcode::GlobalAtomicOr32x2:
        return IR::Opcode::StorageAtomicOr32x2;
    case IR::Opcode::GlobalAtomicXor32x2:
        return IR::Opcode::StorageAtomicXor32x2;
    case IR::Opcode::GlobalAtomicExchange32x2:
        return IR::Opcode::StorageAtomicExchange32x2;
    case IR::Opcode::GlobalAtomicAddF32:
        return IR::Opcode::StorageAtomicAddF32;
    case IR::Opcode::GlobalAtomicAddF16x2:
        return IR::Opcode::StorageAtomicAddF16x2;
    case IR::Opcode::GlobalAtomicMinF16x2:
        return IR::Opcode::StorageAtomicMinF16x2;
    case IR::Opcode::GlobalAtomicMaxF16x2:
        return IR::Opcode::StorageAtomicMaxF16x2;
    case IR::Opcode::GlobalAtomicAddF32x2:
        return IR::Opcode::StorageAtomicAddF32x2;
    case IR::Opcode::GlobalAtomicMinF32x2:
        return IR::Opcode::StorageAtomicMinF32x2;
    case IR::Opcode::GlobalAtomicMaxF32x2:
        return IR::Opcode::StorageAtomicMaxF32x2;
    default:
        throw InvalidArgument("Invalid global memory opcode {}", opcode);
    }
}

/// Returns true when a storage buffer address satisfies a bias
bool MeetsBias(const StorageBufferAddr& storage_buffer, const Bias& bias) noexcept {
    return storage_buffer.index == bias.index && storage_buffer.offset >= bias.offset_begin &&
           storage_buffer.offset < bias.offset_end;
}

struct LowAddrInfo {
    IR::U32 value;
    IR::U32 high;
    s32 imm_offset;
};

/// Tries to track the first 32-bits of a global memory instruction
std::optional<LowAddrInfo> TrackLowAddress(IR::Inst* inst) {
    // The first argument is the low level GPU pointer to the global memory instruction
    const IR::Value addr{inst->Arg(0)};
    if (addr.IsImmediate()) {
        // Not much we can do if it's an immediate
        return std::nullopt;
    }
    // This address is expected to either be a PackUint2x32, a IAdd64, or a CompositeConstructU32x2
    IR::Inst* addr_inst{addr.InstRecursive()};
    s32 imm_offset{0};
    if (addr_inst->GetOpcode() == IR::Opcode::IAdd64) {
        // If it's an IAdd64, get the immediate offset it is applying and grab the address
        // instruction. This expects for the instruction to be canonicalized having the address on
        // the first argument and the immediate offset on the second one.
        const IR::U64 imm_offset_value{addr_inst->Arg(1)};
        if (!imm_offset_value.IsImmediate()) {
            return std::nullopt;
        }
        imm_offset = static_cast<s32>(static_cast<s64>(imm_offset_value.U64()));
        const IR::U64 iadd_addr{addr_inst->Arg(0)};
        if (iadd_addr.IsImmediate()) {
            return std::nullopt;
        }
        addr_inst = iadd_addr.InstRecursive();
    }
    // With IAdd64 handled, now PackUint2x32 is expected
    if (addr_inst->GetOpcode() == IR::Opcode::PackUint2x32) {
        // PackUint2x32 is expected to be generated from a vector
        const IR::Value vector{addr_inst->Arg(0)};
        if (vector.IsImmediate()) {
            return std::nullopt;
        }
        addr_inst = vector.InstRecursive();
    }
    // The vector is expected to be a CompositeConstructU32x2
    if (addr_inst->GetOpcode() != IR::Opcode::CompositeConstructU32x2) {
        return std::nullopt;
    }
    // Grab the first argument from the CompositeConstructU32x2, this is the low address.
    return LowAddrInfo{
        .value{IR::U32{addr_inst->Arg(0)}},
        .high{IR::U32{addr_inst->Arg(1)}},
        .imm_offset = imm_offset,
    };
}

/// Tries to track the storage buffer address used by a global memory instruction
std::optional<StorageBufferAddr> Track(const IR::Value& value, const Bias* bias,
                                       std::unordered_set<const IR::Inst*>& exhausted) {
    const auto pred{[bias](const IR::Inst* inst) -> std::optional<StorageBufferAddr> {
        if (inst->GetOpcode() != IR::Opcode::GetCbufU32 &&
            inst->GetOpcode() != IR::Opcode::GetCbufU32x2) {
            return std::nullopt;
        }
        const IR::Value index{inst->Arg(0)};
        const IR::Value offset{inst->Arg(1)};
        if (!index.IsImmediate()) {
            // Definitely not a storage buffer if it's read from a
            // non-immediate index
            return std::nullopt;
        }
        if (!offset.IsImmediate()) {
            // TODO: Support SSBO arrays
            return std::nullopt;
        }
        const StorageBufferAddr storage_buffer{
            .index = index.U32(),
            .offset = offset.U32(),
        };
        const u32 alignment{bias ? bias->alignment : 8U};
        if (!Common::IsAligned(storage_buffer.offset, alignment)) {
            // The SSBO pointer has to be aligned
            return std::nullopt;
        }
        if (bias && !MeetsBias(storage_buffer, *bias)) {
            // We have to blacklist some addresses in case we wrongly
            // point to them
            return std::nullopt;
        }
        return storage_buffer;
    }};
    // A pointer loaded from memory is a new address, not an offset into the buffer that supplied
    // it. Do not follow that load back to its own constant-buffer descriptor.
    const auto stop_at_memory = [](IR::Value operand) {
        if (!operand.IsImmediate() && IsGlobalMemory(*operand.InstRecursive())) {
            return IR::Value{u32{0}};
        }
        return operand;
    };
    return BreadthFirstSearchPruned(value, pred, exhausted, stop_at_memory);
}

/// Finds the one constant buffer word added directly into the low address, which is the base
/// pointer even when other constant buffer reads feed the computed offset
std::optional<StorageBufferAddr> TrackAddend(const IR::Value& value) {
    std::optional<StorageBufferAddr> result;
    bool ambiguous{};
    // Explicit stack, not recursion: a long IAdd32 chain would take one host frame per addition
    // (the same overflow as CollectIteratorWords). Pushing Arg(1) first keeps Arg(0) first.
    std::vector<IR::Value> pending{value};
    std::unordered_set<const IR::Inst*> visited;
    while (!pending.empty() && !ambiguous) {
        const IR::Value term{pending.back()};
        pending.pop_back();
        if (term.IsImmediate()) {
            continue;
        }
        const IR::Inst* const inst{term.InstRecursive()};
        if (inst->GetOpcode() == IR::Opcode::IAdd32) {
            if (!visited.insert(inst).second) {
                continue;
            }
            pending.push_back(inst->Arg(1));
            pending.push_back(inst->Arg(0));
            continue;
        }
        if (inst->GetOpcode() != IR::Opcode::GetCbufU32 || !inst->Arg(0).IsImmediate() ||
            !inst->Arg(1).IsImmediate() || !Common::IsAligned(inst->Arg(1).U32(), 8)) {
            continue;
        }
        const StorageBufferAddr found{.index = inst->Arg(0).U32(), .offset = inst->Arg(1).U32()};
        ambiguous = result.has_value();
        result = found;
    }
    return ambiguous ? std::nullopt : result;
}

/// Returns the constant buffer word an instruction reads, including one half of a 64-bit read
std::optional<StorageBufferAddr> CbufWord(const IR::Inst* inst) {
    if (inst->GetOpcode() == IR::Opcode::CompositeExtractU32x2 && !inst->Arg(0).IsImmediate()) {
        const IR::Inst* const vector{inst->Arg(0).InstRecursive()};
        if (vector->GetOpcode() != IR::Opcode::GetCbufU32x2 || !vector->Arg(0).IsImmediate() ||
            !vector->Arg(1).IsImmediate()) {
            return std::nullopt;
        }
        return StorageBufferAddr{
            .index = vector->Arg(0).U32(),
            .offset = vector->Arg(1).U32() + inst->Arg(1).U32() * 4,
        };
    }
    if (inst->GetOpcode() != IR::Opcode::GetCbufU32 || !inst->Arg(0).IsImmediate() ||
        !inst->Arg(1).IsImmediate()) {
        return std::nullopt;
    }
    return StorageBufferAddr{.index = inst->Arg(0).U32(), .offset = inst->Arg(1).U32()};
}

struct TrackingConditions {
    using Predicate = std::pair<IR::Value, bool>;

    struct Scope {
        Predicate condition;
        IR::Block* header;
        IR::Block* merge;
    };
    std::unordered_map<const IR::Inst*, IR::Block*> owners;
    std::unordered_map<IR::Block*, std::vector<Scope>> scopes;
    std::unordered_map<IR::Block*, std::vector<Scope>> merges;
    std::unordered_map<IR::Block*, IR::Block*> loops;
    IR::Block* current{};
    using BitKey = std::tuple<const IR::Inst*, u32, const IR::Inst*, int>;
    mutable std::map<BitKey, std::optional<Predicate>> bit_cache;

    explicit TrackingConditions(IR::Program& program) {
        for (IR::Block* block : program.post_order_blocks) {
            for (IR::Inst& inst : block->Instructions()) {
                if (inst.GetOpcode() == IR::Opcode::Phi) {
                    owners.emplace(&inst, block);
                }
            }
        }
        std::vector<Scope> active;
        std::vector<IR::Block*> loop_stack;
        IR::Block* previous{};
        for (const auto& node : program.syntax_list) {
            switch (node.type) {
            case IR::AbstractSyntaxNode::Type::Block:
                previous = node.data.block;
                scopes[previous] = active;
                loops[previous] = loop_stack.empty() ? nullptr : loop_stack.back();
                break;
            case IR::AbstractSyntaxNode::Type::If: {
                bit_cache.clear();
                const Scope scope{Literal(node.data.if_node.cond), previous,
                                  node.data.if_node.merge};
                merges[scope.merge].push_back(scope);
                active.push_back(scope);
                break;
            }
            case IR::AbstractSyntaxNode::Type::EndIf:
                active.pop_back();
                break;
            case IR::AbstractSyntaxNode::Type::Loop:
                loop_stack.push_back(node.data.loop.body);
                break;
            case IR::AbstractSyntaxNode::Type::Repeat:
                loop_stack.pop_back();
                break;
            default:
                break;
            }
        }
    }

    static std::optional<bool> Constant(Predicate value) {
        if (value.first.IsImmediate() && value.first.Type() == IR::Type::U1) {
            return value.first.U1() == value.second;
        }
        return std::nullopt;
    }

    std::optional<Predicate> Bit(IR::Value value, u32 bit, u32 depth,
                                 std::optional<Predicate> assumed = {}) const {
        if (value.IsImmediate())
            return BitImpl(value, bit, depth, assumed);
        const BitKey key{
            value.InstRecursive(), bit, assumed ? assumed->first.TryInstRecursive() : nullptr,
            assumed
                ? (Constant(*assumed).has_value() ? 4 + *Constant(*assumed) : 1 + assumed->second)
                : 0};
        if (const auto found = bit_cache.find(key); found != bit_cache.end())
            return found->second;
        bit_cache[key] = std::nullopt;
        const auto result = BitImpl(value, bit, depth, assumed);
        bit_cache[key] = result;
        return result;
    }

    std::optional<Predicate> BitImpl(IR::Value value, u32 bit, u32 depth,
                                     std::optional<Predicate> assumed) const {
        if (bit >= 32 || depth == 0) {
            return std::nullopt;
        }
        if (value.IsImmediate()) {
            return Predicate{IR::Value{((value.U32() >> bit) & 1) != 0}, true};
        }
        const auto* inst = value.InstRecursive();
        if (inst->GetOpcode() == IR::Opcode::Phi && inst->NumArgs() == 2) {
            const auto owner = owners.find(inst);
            if (owner != owners.end()) {
                const auto merge = merges.find(owner->second);
                if (merge != merges.end() && merge->second.size() == 1) {
                    const auto& branch = merge->second.front();
                    size_t bypass = inst->PhiBlock(0) == branch.header ? 0 : 1;
                    if (inst->PhiBlock(bypass) == branch.header &&
                        inst->PhiBlock(1 - bypass)->GetOrder() < owner->second->GetOrder()) {
                        if (assumed && assumed->first == branch.condition.first) {
                            const bool take_body = assumed->second == branch.condition.second;
                            return Bit(inst->Arg(take_body ? 1 - bypass : bypass), bit, depth - 1,
                                       assumed);
                        }
                        auto false_guard = branch.condition;
                        false_guard.second = !false_guard.second;
                        const auto no = Bit(inst->Arg(bypass), bit, depth - 1, false_guard);
                        const auto yes =
                            Bit(inst->Arg(1 - bypass), bit, depth - 1, branch.condition);
                        if (no && yes) {
                            if (*no == *yes)
                                return no;
                            const auto nc = Constant(*no);
                            const auto yc = Constant(*yes);
                            if (nc && yc) {
                                if (*nc == *yc)
                                    return Predicate{IR::Value{*yc}, true};
                                auto result = branch.condition;
                                result.second = result.second == *yc;
                                return result;
                            }
                        }
                    }
                }
            }
            return std::nullopt;
        }
        if (inst->GetOpcode() == IR::Opcode::SelectU32) {
            const auto yes = Bit(inst->Arg(1), bit, depth - 1, assumed);
            const auto no = Bit(inst->Arg(2), bit, depth - 1, assumed);
            if (yes && no) {
                if (*yes == *no)
                    return yes;
                const auto yc = Constant(*yes);
                const auto nc = Constant(*no);
                if (yc && nc) {
                    if (*nc == *yc)
                        return Predicate{IR::Value{*yc}, true};
                    auto cond = Literal(inst->Arg(0), depth - 1);
                    cond.second = cond.second == *yc;
                    return cond;
                }
            }
        }
        if (inst->GetOpcode() == IR::Opcode::BitwiseOr32 ||
            inst->GetOpcode() == IR::Opcode::BitwiseAnd32) {
            const auto lhs = Bit(inst->Arg(0), bit, depth - 1, assumed);
            const auto rhs = Bit(inst->Arg(1), bit, depth - 1, assumed);
            const bool is_or = inst->GetOpcode() == IR::Opcode::BitwiseOr32;
            if (lhs) {
                if (const auto c = Constant(*lhs))
                    return *c == is_or ? lhs : rhs;
            }
            if (rhs) {
                if (const auto c = Constant(*rhs))
                    return *c == is_or ? rhs : lhs;
            }
        }
        if (inst->GetOpcode() == IR::Opcode::BitFieldUExtract && inst->Arg(1).IsImmediate() &&
            inst->Arg(2).IsImmediate()) {
            if (bit >= inst->Arg(2).U32())
                return Predicate{IR::Value{false}, true};
            return Bit(inst->Arg(0), bit + inst->Arg(1).U32(), depth - 1, assumed);
        }
        return std::nullopt;
    }

    Predicate Literal(IR::Value value, u32 depth = 256) const {
        value = value.Resolve();
        if (value.IsImmediate() || depth == 0) {
            return {value, true};
        }
        const auto* inst = value.InstRecursive();
        switch (inst->GetOpcode()) {
        case IR::Opcode::ConditionRef:
            return Literal(inst->Arg(0), depth - 1);
        case IR::Opcode::LogicalNot: {
            auto result = Literal(inst->Arg(0), depth - 1);
            result.second = !result.second;
            return result;
        }
        case IR::Opcode::SelectU1: {
            if (const auto c = Constant(Literal(inst->Arg(0), depth - 1))) {
                return Literal(inst->Arg(*c ? 1 : 2), depth - 1);
            }
            break;
        }
        case IR::Opcode::IEqual:
        case IR::Opcode::INotEqual:
            if (!inst->Arg(1).IsImmediate() || inst->Arg(1).U32() != 0) {
                break;
            }
            [[fallthrough]];
        case IR::Opcode::GetZeroFromOp: {
            const bool is_zero = inst->GetOpcode() != IR::Opcode::INotEqual;
            const auto input = inst->Arg(0).Resolve();
            if (input.IsImmediate() && input.Type() == IR::Type::U32) {
                return {IR::Value{input.U32() == 0}, is_zero};
            }
            if (!input.IsImmediate()) {
                const auto* extract = input.InstRecursive();
                if (extract->GetOpcode() == IR::Opcode::BitwiseAnd32) {
                    for (size_t arg = 0; arg < 2; ++arg) {
                        const auto mask = extract->Arg(arg).Resolve();
                        if (mask.IsImmediate() && std::has_single_bit(mask.U32())) {
                            if (auto result = Bit(extract->Arg(1 - arg),
                                                  std::countr_zero(mask.U32()), depth - 1)) {
                                result->second = result->second != is_zero;
                                return *result;
                            }
                        }
                    }
                }
                if (extract->GetOpcode() == IR::Opcode::BitFieldUExtract &&
                    extract->Arg(2).IsImmediate() && extract->Arg(2).U32() == 1) {
                    if (auto result = Bit(input, 0, depth - 1)) {
                        result->second = result->second != is_zero;
                        return *result;
                    }
                }
            }
            break;
        }
        default:
            break;
        }
        return {IR::Value{const_cast<IR::Inst*>(inst)}, true};
    }

    bool IsBackEdge(const IR::Inst* phi, size_t arg) const {
        const auto owner = owners.find(phi);
        return owner != owners.end() && phi->PhiBlock(arg)->GetOrder() >= owner->second->GetOrder();
    }

    bool AllowsPhi(const IR::Inst* phi, size_t arg) const {
        const auto owner = owners.find(phi);
        if (owner == owners.end() || !loops.contains(owner->second) || !loops.contains(current) ||
            loops.at(owner->second) != loops.at(current)) {
            return true;
        }
        const auto merge = merges.find(owner->second);
        const auto current_scopes = scopes.find(current);
        if (merge == merges.end() || current_scopes == scopes.end()) {
            return true;
        }
        for (const auto& branch : merge->second) {
            const auto [condition, positive] = branch.condition;
            for (const auto& known : current_scopes->second) {
                const auto [known_condition, known_positive] = known.condition;
                if (condition != known_condition) {
                    continue;
                }
                const bool taken = positive == known_positive;
                const bool bypass = phi->PhiBlock(arg) == branch.header;
                if (bypass == taken) {
                    return false;
                }
            }
        }
        return true;
    }
};

/// Visits the constant buffer words summed into a value, nearest first, looking through phis
template <typename Func>
void ForEachSummedWord(const IR::Value& value, Func&& func,
                       const TrackingConditions* conditions = nullptr) {
    std::deque<std::tuple<IR::Value, u32, bool>> queue{{value, 0, true}};
    std::array<std::unordered_set<const IR::Inst*>, 2> visited;
    while (!queue.empty()) {
        const auto [term, depth, same_iteration] = queue.front();
        queue.pop_front();
        if (term.IsImmediate()) {
            continue;
        }
        const IR::Inst* const inst{term.InstRecursive()};
        if (!visited[same_iteration].insert(inst).second) {
            continue;
        }
        if (const auto word{CbufWord(inst)}) {
            func(*word, depth);
            continue;
        }
        if (inst->GetOpcode() == IR::Opcode::IAdd32 || inst->GetOpcode() == IR::Opcode::Phi ||
            inst->GetOpcode() == IR::Opcode::SelectU32) {
            for (size_t arg = inst->GetOpcode() == IR::Opcode::SelectU32 ? 1 : 0;
                 arg < inst->NumArgs(); ++arg) {
                if (inst->GetOpcode() == IR::Opcode::Phi && conditions && same_iteration &&
                    !conditions->AllowsPhi(inst, arg)) {
                    continue;
                }
                const bool next_iteration =
                    same_iteration && !(conditions && inst->GetOpcode() == IR::Opcode::Phi &&
                                        conditions->IsBackEdge(inst, arg));
                queue.emplace_back(inst->Arg(arg), depth + 1, next_iteration);
            }
        }
    }
}

struct WordSum {
    StorageBufferSet words;
    u32 count{};
    u32 budget{64};
    bool reaches_loop{};
};

/// Collects the constant buffer words of an addition tree and returns false when another value
/// feeds it. Reaching the phi given as the loop variable is recorded in the sum.
bool SumWords(const IR::Value& value, const IR::Inst* loop, WordSum& sum) {
    if (value.IsImmediate()) {
        return true;
    }
    if (sum.budget == 0) {
        return false;
    }
    --sum.budget;
    const IR::Inst* const inst{value.InstRecursive()};
    if (inst == loop) {
        sum.reaches_loop = true;
        return false;
    }
    if (const auto word{CbufWord(inst)}) {
        sum.words.insert(*word);
        ++sum.count;
        return true;
    }
    if (inst->GetOpcode() != IR::Opcode::IAdd32) {
        return false;
    }
    const bool lhs{SumWords(inst->Arg(0), loop, sum)};
    if (!lhs && !loop) {
        return false;
    }
    const bool rhs{SumWords(inst->Arg(1), loop, sum)};
    return lhs && rhs;
}

/// Finds the constant buffer words that step strided iterators (CUTLASS-style kernel parameters):
/// words added to a loop-carried value on its back edge, and words summed with two or more other
/// words into an offset table. A base pointer is neither.
StorageBufferSet CollectIteratorWords(IR::Program& program) {
    StorageBufferSet result;
    for (IR::Block* const block : program.post_order_blocks) {
        for (IR::Inst& inst : block->Instructions()) {
            if (inst.GetOpcode() == IR::Opcode::Phi) {
                for (size_t arg = 0; arg < inst.NumArgs(); ++arg) {
                    WordSum sum;
                    SumWords(inst.Arg(arg), &inst, sum);
                    if (sum.reaches_loop) {
                        result.insert(sum.words.begin(), sum.words.end());
                    }
                }
            } else if (inst.GetOpcode() == IR::Opcode::IAdd32) {
                WordSum sum;
                if (SumWords(IR::Value{&inst}, nullptr, sum) && sum.words.size() >= 3) {
                    result.insert(sum.words.begin(), sum.words.end());
                }
            }
        }
    }
    std::unordered_map<const IR::Inst*, u32> indices;
    std::unordered_map<const IR::Inst*, u32> lowlinks;
    std::unordered_set<const IR::Inst*> on_stack;
    std::vector<const IR::Inst*> stack;
    u32 next_index{};
    struct VisitFrame {
        const IR::Inst* inst;
        size_t next_arg;
    };
    std::vector<VisitFrame> pending;
    const auto enter = [&](const IR::Inst* inst) {
        const u32 index = next_index++;
        indices[inst] = lowlinks[inst] = index;
        stack.push_back(inst);
        on_stack.insert(inst);
        pending.push_back({inst, inst->GetOpcode() == IR::Opcode::SelectU32 ? 1U : 0U});
    };
    const auto visit = [&](const IR::Inst* root) {
        if (indices.contains(root)) {
            return;
        }
        enter(root);
        while (!pending.empty()) {
            auto& frame = pending.back();
            const IR::Inst* inst = frame.inst;
            const auto op = inst->GetOpcode();
            const bool follows_args = op == IR::Opcode::IAdd32 || op == IR::Opcode::Phi ||
                                      op == IR::Opcode::SelectU32;
            if (follows_args && frame.next_arg < inst->NumArgs()) {
                const auto& arg = inst->Arg(frame.next_arg++);
                if (arg.IsImmediate()) {
                    continue;
                }
                const IR::Inst* next = arg.InstRecursive();
                if (!indices.contains(next)) {
                    enter(next);
                } else if (on_stack.contains(next)) {
                    lowlinks[inst] = std::min(lowlinks[inst], indices[next]);
                }
                continue;
            }
            pending.pop_back();
            if (!pending.empty()) {
                const IR::Inst* parent = pending.back().inst;
                lowlinks[parent] = std::min(lowlinks[parent], lowlinks[inst]);
            }
            if (lowlinks[inst] != indices[inst]) {
                continue;
            }
            std::vector<const IR::Inst*> component;
            const IR::Inst* member;
            do {
                member = stack.back();
                stack.pop_back();
                on_stack.erase(member);
                component.push_back(member);
            } while (member != inst);
            if (component.size() < 2) {
                continue;
            }
            const std::unordered_set<const IR::Inst*> members(component.begin(), component.end());
            for (const IR::Inst* add : component) {
                if (add->GetOpcode() != IR::Opcode::IAdd32) {
                    continue;
                }
                for (size_t arg = 0; arg < add->NumArgs(); ++arg) {
                    const auto& term = add->Arg(arg);
                    if (!term.IsImmediate() && members.contains(term.InstRecursive())) {
                        continue;
                    }
                    ForEachSummedWord(term, [&](StorageBufferAddr word, u32) { result.insert(word); });
                }
            }
        }
    };
    for (IR::Block* block : program.post_order_blocks) {
        for (IR::Inst& inst : block->Instructions()) {
            if (inst.GetOpcode() == IR::Opcode::Phi) {
                visit(&inst);
            }
        }
    }
    return result;
}

/// Returns true when a condition reads a constant buffer word, as the carry out of an addition to
/// that word does
bool ReadsCbufWord(const IR::Value& condition, StorageBufferAddr word) {
    std::deque<IR::Value> queue{condition};
    std::unordered_set<const IR::Inst*> visited;
    while (!queue.empty() && visited.size() < 64) {
        const IR::Value value{queue.front()};
        queue.pop_front();
        if (value.IsImmediate()) {
            continue;
        }
        const IR::Inst* const inst{value.InstRecursive()};
        if (!visited.insert(inst).second) {
            continue;
        }
        if (CbufWord(inst) == word) {
            return true;
        }
        for (size_t arg = 0; arg < inst->NumArgs(); ++arg) {
            queue.push_back(inst->Arg(arg));
        }
    }
    return false;
}

/// Finds the 64-bit constant buffer pointers a global atomic's address is based on: the whole
/// address apart from an immediate offset, or a 64-bit sum whose high half adds the pointer's high
/// word and the carry out of its low word. An atomic has no global fallback, so such a pointer is a
/// buffer even while it is unmapped. A 32-bit scalar added to a pointer carries nothing.
StorageBufferSet CollectAtomicPointers(IR::Program& program) {
    const auto word = [](const IR::U32& value) {
        return value.IsImmediate() ? std::nullopt : CbufWord(value.InstRecursive());
    };
    StorageBufferSet result;
    for (IR::Block* const block : program.post_order_blocks) {
        for (IR::Inst& inst : block->Instructions()) {
            if (!IsGlobalMemoryWrite(inst) || inst.Type() == IR::Type::Void) {
                continue;
            }
            const std::optional<LowAddrInfo> addr{TrackLowAddress(&inst)};
            if (!addr) {
                continue;
            }
            const std::optional<StorageBufferAddr> low{word(addr->value)};
            if (low && Common::IsAligned(low->offset, 8) &&
                word(addr->high) ==
                    StorageBufferAddr{.index = low->index, .offset = low->offset + 4}) {
                result.insert(*low);
                continue;
            }
            StorageBufferSet high_words;
            small_vector<IR::Value, 2> carries;
            std::vector<IR::Value> pending{addr->high};
            std::unordered_set<const IR::Inst*> visited;
            while (!pending.empty()) {
                const IR::Value term{pending.back()};
                pending.pop_back();
                if (term.IsImmediate() || !visited.insert(term.InstRecursive()).second) {
                    continue;
                }
                const IR::Inst* const term_inst{term.InstRecursive()};
                if (const auto high_word{CbufWord(term_inst)}) {
                    high_words.insert(*high_word);
                    continue;
                }
                switch (term_inst->GetOpcode()) {
                case IR::Opcode::IAdd32:
                case IR::Opcode::Phi:
                    for (size_t arg = 0; arg < term_inst->NumArgs(); ++arg) {
                        pending.push_back(term_inst->Arg(arg));
                    }
                    break;
                case IR::Opcode::SelectU32:
                    if (term_inst->Arg(1).IsImmediate() && term_inst->Arg(2).IsImmediate()) {
                        carries.push_back(term_inst->Arg(0));
                    }
                    break;
                default:
                    break;
                }
            }
            if (carries.empty()) {
                continue;
            }
            ForEachSummedWord(addr->value, [&](StorageBufferAddr pointer, u32) {
                if (Common::IsAligned(pointer.offset, 8) &&
                    high_words.contains({.index = pointer.index, .offset = pointer.offset + 4}) &&
                    std::ranges::any_of(carries, [&](const IR::Value& carry) {
                        return ReadsCbufWord(carry, pointer);
                    })) {
                    result.insert(pointer);
                }
            });
        }
    }
    return result;
}

/// Finds the 64-bit constant buffer pointer summed into an address: its low word is summed into
/// the low half and its high word into the high half. Iterator steps and 32-bit scalars such as
/// strides and sizes are skipped. Competing bases require the legacy nearest-word fallback.
std::optional<StorageBufferAddr> TrackPointerAddend(const LowAddrInfo& addr,
                                                    const StorageBufferSet& iterator_words,
                                                    const TrackingConditions& conditions,
                                                    bool legacy_nearest = false) {
    StorageBufferSet high_words;
    ForEachSummedWord(
        addr.high, [&](StorageBufferAddr word, u32) { high_words.insert(word); }, &conditions);
    std::optional<StorageBufferAddr> result;
    u32 result_depth{};
    bool tied{};
    StorageBufferSet candidates;
    ForEachSummedWord(
        addr.value,
        [&](StorageBufferAddr word, u32 depth) {
            if (!Common::IsAligned(word.offset, 8) || iterator_words.contains(word) ||
                !high_words.contains({.index = word.index, .offset = word.offset + 4})) {
                return;
            }
            candidates.insert(word);
            if (!result || depth < result_depth) {
                result = word;
                result_depth = depth;
                tied = false;
            } else if (depth == result_depth && *result != word) {
                tied = true;
            }
        },
        &conditions);
    return tied || (!legacy_nearest && candidates.size() != 1) ? std::nullopt : result;
}

/// The first slot and stride of a pointer array read at a dynamic constant buffer offset:
/// (index << shift) + base or index * stride + base.
std::optional<std::pair<u32, u32>> DynamicPointerSlots(const IR::Value& offset) {
    const auto stride_of = [](const IR::Value& value) -> std::optional<u32> {
        if (value.IsImmediate()) {
            return std::nullopt;
        }
        const IR::Inst* const inst{value.InstRecursive()};
        if (inst->GetOpcode() == IR::Opcode::ShiftLeftLogical32 && inst->Arg(1).IsImmediate() &&
            inst->Arg(1).U32() < 16) {
            return 1U << inst->Arg(1).U32();
        }
        if (inst->GetOpcode() == IR::Opcode::IMul32 && inst->Arg(1).IsImmediate()) {
            return inst->Arg(1).U32();
        }
        return std::nullopt;
    };
    u32 base{};
    std::optional<u32> stride{stride_of(offset)};
    if (!stride && !offset.IsImmediate() &&
        offset.InstRecursive()->GetOpcode() == IR::Opcode::IAdd32) {
        const IR::Inst* const add{offset.InstRecursive()};
        for (size_t arg = 0; arg < 2 && !stride; ++arg) {
            if (add->Arg(arg ^ 1).IsImmediate()) {
                base = add->Arg(arg ^ 1).U32();
                stride = stride_of(add->Arg(arg));
            }
        }
    }
    if (!stride || *stride < 8 || !Common::IsAligned(*stride, 8)) {
        return std::nullopt;
    }
    return std::pair{base, *stride};
}

/// Slots of a pointer array read at a dynamic offset, following phis and selects of the offset.
/// A stride of zero is a single slot. Returns false when a path of the offset matches no slot
/// pattern.
bool CollectPointerSlots(const IR::Value& offset, small_vector<std::pair<u32, u32>, 4>& slots,
                         std::unordered_set<const IR::Inst*>& visited) {
    if (offset.IsImmediate()) {
        if (std::ranges::find(slots, std::pair{offset.U32(), 0U}) == slots.end()) {
            slots.emplace_back(offset.U32(), 0U);
        }
        return true;
    }
    const IR::Inst* const inst{offset.InstRecursive()};
    if (!visited.insert(inst).second) {
        return true;
    }
    if (const auto pattern{DynamicPointerSlots(offset)}) {
        if (std::ranges::find(slots, *pattern) == slots.end()) {
            slots.push_back(*pattern);
        }
        return true;
    }
    switch (inst->GetOpcode()) {
    case IR::Opcode::Phi: {
        bool complete{true};
        for (size_t arg = 0; arg < inst->NumArgs(); ++arg) {
            complete &= CollectPointerSlots(inst->Arg(arg), slots, visited);
        }
        return complete;
    }
    case IR::Opcode::SelectU32: {
        const bool lhs{CollectPointerSlots(inst->Arg(1), slots, visited)};
        return CollectPointerSlots(inst->Arg(2), slots, visited) && lhs;
    }
    default:
        return false;
    }
}

/// Native programs: every constant buffer pointer the low address can come from, following only
/// additions, selects and phis. A predicated address assignment becomes a phi whose other input
/// can point into a different buffer, so the search does not stop at the first pointer. A pointer
/// read from an array at a dynamic offset contributes every mapped slot of the array.
NativeCandidates NativePointerCandidates(const IR::U32& low_addr, Environment& env, bool& dynamic,
                                         StorageInfo& info, const TrackingConditions& conditions) {
    NativeCandidates result;
    auto& candidates{result.pointers};
    // Whether each pointer source the search reached (a constant buffer read or a table load)
    // gave its pointers: a missing entry is one that did not.
    std::unordered_map<const IR::Inst*, bool> sources;
    // Table loads whose pointer reaches the address from another iteration (a loop back edge) or
    // another lane (a shuffle): the access's conditions say nothing about their table pointer.
    std::unordered_set<const IR::Inst*> foreign_loads;
    {
        std::deque<std::pair<const IR::Inst*, bool>> queue{{low_addr.InstRecursive(), false}};
        std::array<std::unordered_set<const IR::Inst*>, 2> seen;
        while (!queue.empty()) {
            const auto [inst, foreign] = queue.front();
            queue.pop_front();
            if (!seen[foreign].insert(inst).second) {
                continue;
            }
            const auto follow = [&](const IR::Value& value, bool next_foreign) {
                if (!value.IsImmediate()) {
                    queue.emplace_back(value.InstRecursive(), next_foreign);
                }
            };
            switch (inst->GetOpcode()) {
            case IR::Opcode::IAdd32:
            case IR::Opcode::Phi:
                for (size_t arg = 0; arg < inst->NumArgs(); ++arg) {
                    follow(inst->Arg(arg), foreign || (inst->GetOpcode() == IR::Opcode::Phi &&
                                                       conditions.IsBackEdge(inst, arg)));
                }
                break;
            case IR::Opcode::SelectU32:
                follow(inst->Arg(1), foreign);
                follow(inst->Arg(2), foreign);
                break;
            case IR::Opcode::ShuffleIndex:
                follow(inst->Arg(0), true);
                break;
            case IR::Opcode::CompositeExtractU32x2:
                if (inst->Arg(1).IsImmediate() && inst->Arg(1).U32() == 0) {
                    follow(inst->Arg(0), foreign);
                }
                break;
            case IR::Opcode::LoadGlobal64:
                if (foreign) {
                    foreign_loads.insert(inst);
                }
                break;
            default:
                break;
            }
        }
    }
    small_vector<const IR::Inst*, 16> pending{low_addr.InstRecursive()};
    std::unordered_set<const IR::Inst*> visited{pending.front()};
    const auto enqueue = [&](const IR::Value& value) {
        if (!value.IsImmediate() && visited.insert(value.InstRecursive()).second) {
            pending.push_back(value.InstRecursive());
        }
    };
    for (size_t next = 0; next < pending.size(); ++next) {
        const IR::Inst* const inst{pending[next]};
        switch (inst->GetOpcode()) {
        case IR::Opcode::GetCbufU32:
        case IR::Opcode::GetCbufU32x2: {
            const IR::Value index{inst->Arg(0)};
            const IR::Value offset{inst->Arg(1)};
            if (index.IsImmediate() && !offset.IsImmediate()) {
                static constexpr u32 max_slots{16};
                small_vector<std::pair<u32, u32>, 4> slots;
                std::unordered_set<const IR::Inst*> slot_visited;
                const bool complete{CollectPointerSlots(offset, slots, slot_visited) &&
                                    !slots.empty()};
                for (const auto& [first, stride] : slots) {
                    if (stride != 0) {
                        result.arrays.push_back(
                            {.first{.index = index.U32(), .offset = first}, .stride = stride});
                    }
                    for (u32 slot = 0; slot < (stride ? max_slots : 1U); ++slot) {
                        const StorageBufferAddr pointer{.index = index.U32(),
                                                        .offset = first + slot * stride};
                        if (Common::IsAligned(pointer.offset, 8) &&
                            !ContainsAddr(candidates, pointer) &&
                            env.IsCbufStorageBufferPointer(pointer.index, pointer.offset)) {
                            candidates.push_back(pointer);
                            dynamic = true;
                        }
                    }
                }
                sources.emplace(inst, complete);
                break;
            }
            if (!index.IsImmediate() || !offset.IsImmediate()) {
                break;
            }
            const StorageBufferAddr pointer{.index = index.U32(), .offset = offset.U32()};
            const bool is_pointer{Common::IsAligned(pointer.offset, 8) &&
                                  env.IsCbufStorageBufferPointer(pointer.index, pointer.offset)};
            if (is_pointer && !ContainsAddr(candidates, pointer)) {
                candidates.push_back(pointer);
            }
            sources.emplace(inst, is_pointer);
            break;
        }
        case IR::Opcode::IAdd32:
        case IR::Opcode::Phi:
            for (size_t arg = inst->NumArgs(); arg--;) {
                enqueue(inst->Arg(arg));
            }
            break;
        case IR::Opcode::SelectU32:
            enqueue(inst->Arg(1));
            enqueue(inst->Arg(2));
            break;
        case IR::Opcode::ShuffleIndex:
            // A pointer made uniform (R2UR broadcasts the first active lane's value).
            enqueue(inst->Arg(0));
            break;
        case IR::Opcode::CompositeExtractU32x2:
            if (inst->Arg(1).IsImmediate() && inst->Arg(1).U32() == 0) {
                enqueue(inst->Arg(0));
            }
            break;
        case IR::Opcode::LoadGlobal64: {
            // A pointer loaded from the memory a constant buffer pointer points to (the binding
            // reads it again for every dispatch and draw).
            // The table address: a tracked low word, or a constant buffer pointer packed whole.
            const IR::Inst* holder_root{};
            s32 holder_offset{};
            const auto holder_addr{TrackLowAddress(const_cast<IR::Inst*>(inst))};
            if (holder_addr) {
                if (holder_addr->value.IsImmediate()) {
                    break;
                }
                holder_root = holder_addr->value.InstRecursive();
                holder_offset = holder_addr->imm_offset;
            } else {
                IR::Value address{inst->Arg(0)};
                if (!address.IsImmediate() &&
                    address.InstRecursive()->GetOpcode() == IR::Opcode::IAdd64 &&
                    address.InstRecursive()->Arg(1).IsImmediate()) {
                    holder_offset =
                        static_cast<s32>(static_cast<s64>(address.InstRecursive()->Arg(1).U64()));
                    address = address.InstRecursive()->Arg(0);
                }
                if (address.IsImmediate() ||
                    address.InstRecursive()->GetOpcode() != IR::Opcode::PackUint2x32 ||
                    address.InstRecursive()->Arg(0).IsImmediate()) {
                    break;
                }
                holder_root = address.InstRecursive()->Arg(0).InstRecursive();
            }
            if (holder_offset < 0 || !Common::IsAligned(holder_offset, 8)) {
                break;
            }
            const u32 indirect{static_cast<u32>(holder_offset)};
            bool table_complete{true};
            // The table pointer can also be one of several constant buffer pointers (a phi or
            // select of them), or an entry of a constant buffer array indexed at run time (one
            // table per object type: every slot whose table entry is a pointer). Those are table
            // candidates, bound only in the bindings the other storage buffers leave free.
            const auto add = [&](const StorageBufferAddr& pointer, bool table) {
                if (ContainsAddr(candidates, pointer)) {
                    return;
                }
                if (table && env.ShaderStage() != Stage::Compute) {
                    // Graphics programs bind every candidate for every draw: table entries
                    // multiply the storage buffers of draws that never read them.
                    table_complete = false;
                    return;
                }
                if (table) {
                    info.tables_seen = true;
                    if (!info.tables_enabled) {
                        table_complete = false;
                        return;
                    }
                    if (!ContainsAddr(info.table_candidates, pointer)) {
                        info.table_candidates.push_back(pointer);
                    }
                }
                candidates.push_back(pointer);
                dynamic = true;
            };
            // Each holder, whether it was reached through a phi or select, and whether its value
            // can come from another iteration or lane
            small_vector<std::tuple<const IR::Inst*, bool, bool>, 4> holders{
                {holder_root, false, foreign_loads.contains(inst)}};
            std::array<std::unordered_set<const IR::Inst*>, 2> holder_visited;
            holder_visited[std::get<2>(holders.front())].insert(holder_root);
            for (size_t pending_holder = 0; pending_holder < holders.size(); ++pending_holder) {
                const auto [holder, via_phi, foreign] = holders[pending_holder];
                const auto enqueue_holder = [&](const IR::Value& value, bool branch,
                                                bool back_edge = false) {
                    const bool next_foreign{foreign || back_edge};
                    if (value.IsImmediate() ||
                        (holders.size() >= 8 &&
                         !holder_visited[next_foreign].contains(value.InstRecursive()))) {
                        table_complete = false;
                        return;
                    }
                    if (holder_visited[next_foreign].insert(value.InstRecursive()).second) {
                        holders.emplace_back(value.InstRecursive(), via_phi || branch,
                                             next_foreign);
                    }
                };
                switch (holder->GetOpcode()) {
                case IR::Opcode::CompositeExtractU32x2:
                    if (holder->Arg(1).IsImmediate() && holder->Arg(1).U32() == 0) {
                        enqueue_holder(holder->Arg(0), false);
                    } else {
                        table_complete = false;
                    }
                    continue;
                case IR::Opcode::Phi: {
                    // A predicated table pointer assignment: the input of the path that skips it
                    // cannot reach an access under the same predicate.
                    small_vector<size_t, 4> feasible;
                    for (size_t arg = 0; arg < holder->NumArgs(); ++arg) {
                        if (foreign || conditions.AllowsPhi(holder, arg)) {
                            feasible.push_back(arg);
                        }
                    }
                    if (feasible.empty()) {
                        for (size_t arg = 0; arg < holder->NumArgs(); ++arg) {
                            feasible.push_back(arg);
                        }
                    } else if (feasible.size() < holder->NumArgs()) {
                        result.pruned_at = conditions.current;
                    }
                    for (const size_t arg : feasible) {
                        enqueue_holder(holder->Arg(arg), feasible.size() > 1,
                                       conditions.IsBackEdge(holder, arg));
                    }
                    continue;
                }
                case IR::Opcode::SelectU32:
                    enqueue_holder(holder->Arg(1), true);
                    enqueue_holder(holder->Arg(2), true);
                    continue;
                case IR::Opcode::GetCbufU32:
                case IR::Opcode::GetCbufU32x2:
                    break;
                default:
                    table_complete = false;
                    continue;
                }
                if (!holder->Arg(0).IsImmediate()) {
                    table_complete = false;
                    continue;
                }
                const u32 index{holder->Arg(0).U32()};
                if (holder->Arg(1).IsImmediate()) {
                    const StorageBufferAddr pointer{
                        .index = index, .offset = holder->Arg(1).U32(), .indirect = indirect};
                    if (Common::IsAligned(pointer.offset, 8) &&
                        env.IsCbufStorageBufferPointer(pointer.index, pointer.offset)) {
                        add(pointer, via_phi || !holder_addr);
                    } else {
                        table_complete = false;
                    }
                    continue;
                }
                static constexpr u32 max_slots{16};
                small_vector<std::pair<u32, u32>, 4> slots;
                std::unordered_set<const IR::Inst*> slot_visited;
                table_complete &=
                    CollectPointerSlots(holder->Arg(1), slots, slot_visited) && !slots.empty();
                for (const auto& [first, stride] : slots) {
                    if (stride != 0) {
                        result.arrays.push_back(
                            {.first{.index = index, .offset = first, .indirect = indirect},
                             .stride = stride});
                    }
                    for (u32 slot = 0; slot < (stride ? max_slots : 1U); ++slot) {
                        const StorageBufferAddr pointer{
                            .index = index, .offset = first + slot * stride, .indirect = indirect};
                        if (Common::IsAligned(pointer.offset, 8) &&
                            env.IsCbufIndirectStorageBufferPointer(pointer.index, pointer.offset,
                                                                   pointer.indirect)) {
                            add(pointer, true);
                        }
                    }
                }
            }
            sources.emplace(inst, table_complete);
            break;
        }
        default:
            break;
        }
    }
    // The pointer is in one input of an addition (the others are offsets), in every input of a phi
    // or select. A greatest fixed point: a phi reached again through a loop is complete when the
    // values entering the loop are.
    std::unordered_map<const IR::Inst*, bool> complete;
    for (const IR::Inst* const inst : pending) {
        complete.emplace(inst, true);
    }
    const auto is_complete = [&](const IR::Value& value) {
        return !value.IsImmediate() && complete.at(value.InstRecursive());
    };
    for (bool changed{true}; changed;) {
        changed = false;
        for (const IR::Inst* const inst : pending) {
            bool value{};
            switch (inst->GetOpcode()) {
            case IR::Opcode::IAdd32:
                value = is_complete(inst->Arg(0)) || is_complete(inst->Arg(1));
                break;
            case IR::Opcode::Phi:
                value = true;
                for (size_t arg = 0; arg < inst->NumArgs(); ++arg) {
                    value &= is_complete(inst->Arg(arg));
                }
                break;
            case IR::Opcode::SelectU32:
                value = is_complete(inst->Arg(1)) && is_complete(inst->Arg(2));
                break;
            case IR::Opcode::ShuffleIndex:
                value = is_complete(inst->Arg(0));
                break;
            case IR::Opcode::CompositeExtractU32x2:
                value = inst->Arg(1).IsImmediate() && inst->Arg(1).U32() == 0 &&
                        is_complete(inst->Arg(0));
                break;
            default: {
                const auto source{sources.find(inst)};
                value = source != sources.end() && source->second;
                break;
            }
            }
            if (value != complete[inst]) {
                complete[inst] = value;
                changed = true;
            }
        }
    }
    result.complete = complete.at(low_addr.InstRecursive());
    return result;
}

/// Collects the storage buffer used by a global memory instruction and the instruction itself.
/// Returns false when the access stays global without a buffer.
bool CollectStorageBuffers(IR::Block& block, IR::Inst& inst, StorageInfo& info, Environment& env,
                           const TrackingConditions& conditions) {
    // NVN puts storage buffers in a specific range, we have to bias towards these addresses to
    // avoid getting false positives
    static constexpr Bias nvn_bias{
        .index = 0,
        .offset_begin = 0x100,
        .offset_end = 0x700,
        .alignment = 16,
    };
    // Track the low address of the instruction
    const std::optional<LowAddrInfo> low_addr_info{TrackLowAddress(&inst)};
    if (!low_addr_info) {
        // Failed to track the low address, use NVN fallbacks
        return false;
    }
    // First try to find storage buffers in the NVN address
    const IR::U32 low_addr{low_addr_info->value};
    const std::optional<StorageBufferAddr> paired_pointer{
        TrackPointerAddend(*low_addr_info, info.iterator_words, conditions)};
    std::optional<StorageBufferAddr> storage_buffer{paired_pointer};
    const bool native = env.IsNativeProgram();
    if (native && storage_buffer &&
        !env.IsCbufStorageBufferPointer(storage_buffer->index, storage_buffer->offset)) {
        storage_buffer.reset();
    }
    // A paired constant buffer pointer can be only one input of a select or phi whose other input
    // is a pointer loaded from that buffer (Ocarina of Time's foliage unit placement records are
    // read from c0[12] or from *c0[12]). Rebasing on the constant buffer pointer then reads the
    // loaded path's records out of bounds, as zeros, so look for loaded pointers here as well.
    const bool paired_found = storage_buffer.has_value();
    if (native && !low_addr.IsImmediate()) {
        const IR::Inst* const start{low_addr.InstRecursive()};
        auto it{info.native_candidates.find(start)};
        if (it != info.native_candidates.end() && it->second.pruned_at &&
            it->second.pruned_at != conditions.current) {
            // Searched for an access in another block, whose conditions left other inputs out
            info.native_candidates.erase(it);
            it = info.native_candidates.end();
        }
        if (it == info.native_candidates.end()) {
            bool dynamic{};
            it = info.native_candidates
                     .emplace(start,
                              NativePointerCandidates(low_addr, env, dynamic, info, conditions))
                     .first;
            if (dynamic) {
                info.native_dynamic.insert(start);
            }
        }
        const auto& candidates{it->second.pointers};
        const bool has_loaded_pointer{std::ranges::any_of(
            candidates, [](const StorageBufferAddr& c) { return c.indirect != ~0U; })};
        if (paired_found &&
            (!has_loaded_pointer || !info.bind_competing_loaded || !IsRuntimeRoutable(inst))) {
            // No pointer loaded from memory competes with the paired one, or the access cannot
            // stay global: keep the pair.
        } else if (candidates.size() > 1 || paired_found ||
                   (!candidates.empty() && info.native_dynamic.contains(start))) {
            // Bind every candidate and keep the access global; the backend picks the buffer at
            // run time. Rebasing on one of them drops the other path's accesses.
            bool accepted{};
            // Its own buffers, routed among alone when the candidates are complete and all bound
            RoutedAccess routed{.inst = &inst, .arrays = it->second.arrays};
            bool all_bound{it->second.complete};
            if (paired_found) {
                // The paired pointer is the other input of the select or phi; bind it too.
                info.competing_loaded_bound = true;
                info.set.insert(*storage_buffer);
                routed.buffers.insert(*storage_buffer);
                if (IsGlobalMemoryWrite(inst)) {
                    info.writes.insert(*storage_buffer);
                }
            }
            for (const StorageBufferAddr& candidate : candidates) {
                if (ContainsAddr(info.table_candidates, candidate)) {
                    const StorageBufferAddr holder{.index = candidate.index,
                                                   .offset = candidate.offset};
                    const auto takes_binding = [&info](const StorageBufferAddr& buffer) {
                        return info.set.find(buffer) == info.set.end() &&
                               !info.counted.contains(buffer);
                    };
                    const size_t added{
                        (takes_binding(candidate) ? 1U : 0U) +
                        (candidate.indirect != ~0U && takes_binding(holder) ? 1U : 0U)};
                    if (info.table_used + added > info.table_budget) {
                        all_bound = false;
                        continue;
                    }
                    info.table_used += added;
                }
                info.set.insert(candidate);
                routed.buffers.insert(candidate);
                if (IsGlobalMemoryWrite(inst)) {
                    info.writes.insert(candidate);
                    info.unbounded_writes.insert(candidate);
                }
                if (candidate.indirect != ~0U) {
                    // The backend reads the pointer through the buffer that holds it.
                    info.set.insert(StorageBufferAddr{.index = candidate.index,
                                                      .offset = candidate.offset});
                }
                accepted = true;
            }
            if (accepted) {
                info.native_runtime_bounds = true;
                if (all_bound) {
                    info.routed.push_back(std::move(routed));
                }
                return true;
            }
            // Only table entries, and no free binding for them: as if none had been found.
        } else if (candidates.size() == 1 && !paired_found) {
            // The one pointer the address is built from. The NVN search below only takes 16-byte
            // aligned slots, so for a pointer at an 8-byte slot it can return a dimension or stride
            // the address arithmetic reads instead, and the access then lands in the wrong buffer.
            storage_buffer = candidates.front();
        }
    }
    if (native && !storage_buffer) {
        // A pointer that is an atomic's address keeps its buffer while unmapped, for the atomic
        // and every access based on it: Bananza's append counters and the records stored after
        // them were unmapped when their pipelines were first built. The binding reads the pointer
        // again for every dispatch.
        if (!paired_pointer || !info.atomic_pointers.contains(*paired_pointer)) {
            return false;
        }
        storage_buffer = paired_pointer;
    }
    const auto cached_track = [&](const Bias* bias, auto& cache, auto& exhausted) {
        if (low_addr.IsImmediate()) {
            return Track(low_addr, bias, exhausted);
        }
        const IR::Inst* const start{low_addr.InstRecursive()};
        if (const auto it = cache.find(start); it != cache.end()) {
            return it->second;
        }
        const std::optional<StorageBufferAddr> result{Track(low_addr, bias, exhausted)};
        cache.emplace(start, result);
        return result;
    };
    if (!storage_buffer) {
        storage_buffer = TrackPointerAddend(*low_addr_info, info.iterator_words, conditions, true);
    }
    if (!storage_buffer) {
        storage_buffer = TrackAddend(low_addr);
    }
    if (!storage_buffer) {
        storage_buffer = cached_track(&nvn_bias, info.biased_tracks, info.biased_exhausted);
    }
    if (!storage_buffer) {
        // If it fails, track without a bias
        storage_buffer = cached_track(nullptr, info.unbiased_tracks, info.unbiased_exhausted);
        if (!storage_buffer) {
            // If that also fails, use NVN fallbacks
            LOG_WARNING(Shader, "Storage buffer failed to track, using global memory fallbacks");
            return false;
        }
        LOG_DEBUG(Shader, "Storage buffer tracked without bias, index {} offset {}",
                    storage_buffer->index, storage_buffer->offset);
    }
    // Collect storage buffer and the instruction
    if (IsGlobalMemoryWrite(inst)) {
        info.writes.insert(*storage_buffer);
    }
    info.set.insert(*storage_buffer);
    info.to_replace.push_back(StorageInst{
        .storage_buffer{*storage_buffer},
        .inst = &inst,
        .block = &block,
    });
    return true;
}

/// Bytes a global store or atomic writes
u32 StoreSize(IR::Opcode opcode) {
    switch (opcode) {
    case IR::Opcode::WriteGlobalS8:
    case IR::Opcode::WriteGlobalU8:
        return 1;
    case IR::Opcode::WriteGlobalS16:
    case IR::Opcode::WriteGlobalU16:
        return 2;
    case IR::Opcode::WriteGlobal64:
    case IR::Opcode::GlobalAtomicIAdd64:
    case IR::Opcode::GlobalAtomicSMin64:
    case IR::Opcode::GlobalAtomicUMin64:
    case IR::Opcode::GlobalAtomicSMax64:
    case IR::Opcode::GlobalAtomicUMax64:
    case IR::Opcode::GlobalAtomicAnd64:
    case IR::Opcode::GlobalAtomicOr64:
    case IR::Opcode::GlobalAtomicXor64:
    case IR::Opcode::GlobalAtomicExchange64:
    case IR::Opcode::GlobalAtomicIAdd32x2:
    case IR::Opcode::GlobalAtomicSMin32x2:
    case IR::Opcode::GlobalAtomicUMin32x2:
    case IR::Opcode::GlobalAtomicSMax32x2:
    case IR::Opcode::GlobalAtomicUMax32x2:
    case IR::Opcode::GlobalAtomicAnd32x2:
    case IR::Opcode::GlobalAtomicOr32x2:
    case IR::Opcode::GlobalAtomicXor32x2:
    case IR::Opcode::GlobalAtomicExchange32x2:
    case IR::Opcode::GlobalAtomicAddF32x2:
    case IR::Opcode::GlobalAtomicMinF32x2:
    case IR::Opcode::GlobalAtomicMaxF32x2:
        return 8;
    case IR::Opcode::WriteGlobal128:
        return 16;
    default:
        return 4;
    }
}

/// An upper bound of an unsigned 32-bit value for every invocation of a dispatch:
/// c + sum(coef[i] * id[i]) over gl_LocalInvocationID.xyz (0-2) and gl_WorkGroupID.xyz (3-5),
/// plus `base` times the storage buffer's pointer word. All coefficients are non-negative, so the
/// bound is largest at the largest ids.
/// An exact bound is the value itself modulo 2^32, so a negative c means the value can wrap below
/// zero and is no bound for an unsigned operation. An inexact bound (a select, mask, shift or field
/// extract) is only an upper bound, with c >= 0: subtracting from it or scaling a value that can
/// wrap by it can wrap too, so those leave the value unknown.
struct IdBound {
    s64 c{};
    std::array<u64, 6> coef{};
    u32 base{};
    bool exact{true};

    bool IsConstant() const {
        return base == 0 && std::ranges::all_of(coef, [](u64 value) { return value == 0; });
    }
    bool HasGroupTerms() const {
        return coef[3] != 0 || coef[4] != 0 || coef[5] != 0;
    }
};

/// Proves where a program's stores to one storage buffer can land relative to its pointer word.
/// Anything not provably affine in the invocation and workgroup ids with constant non-negative
/// strides (a value loaded from memory or read from another constant buffer word, a loop-carried
/// index, a signed or 64-bit computation) leaves the extent unknown.
class StoreExtentAnalysis {
public:
    explicit StoreExtentAnalysis(StorageBufferAddr buffer_, const std::array<u32, 3>& workgroup_)
        : buffer{buffer_}, workgroup{workgroup_} {}

    /// Extent of one store, merged into `extent`
    void AddStore(IR::Inst& inst, StorageWriteExtent& extent) {
        const std::optional<StorageWriteExtent> store{StoreExtent(inst)};
        if (!store) {
            extent = StorageWriteExtent{};
            return;
        }
        MergeStorageWriteExtent(extent, *store);
    }

private:
    static constexpr s64 CONST_LIMIT = s64{1} << 40;
    static constexpr u64 COEF_LIMIT = u64{1} << 32;
    static constexpr u32 MAX_DEPTH = 256;

    std::optional<StorageWriteExtent> StoreExtent(IR::Inst& inst) {
        const std::optional<LowAddrInfo> addr{TrackLowAddress(&inst)};
        if (!addr) {
            return std::nullopt;
        }
        const std::optional<IdBound> low{Evaluate(addr->value, 0)};
        if (!low || low->base != 1 || guard_failed) {
            return std::nullopt;
        }
        // Below zero, invocation 0's offset wraps modulo 2^32 (see IdBound).
        const s64 start{low->c + addr->imm_offset};
        const s64 end{start + StoreSize(inst.GetOpcode())};
        if (start < 0 || end > s64{0xffffffff}) {
            return std::nullopt;
        }
        StorageWriteExtent result{
            .bounded = true,
            .const_end = static_cast<u32>(end),
        };
        for (size_t i = 0; i < 3; ++i) {
            if (low->coef[i] >= COEF_LIMIT || low->coef[i + 3] >= COEF_LIMIT) {
                return std::nullopt;
            }
            result.local_stride[i] = static_cast<u32>(low->coef[i]);
            result.group_stride[i] = static_cast<u32>(low->coef[i + 3]);
        }
        if (guard) {
            if (guard->c > s64{0xffff}) {
                return std::nullopt;
            }
            result.guarded = true;
            result.guard_const = static_cast<u32>((std::max)(guard->c, s64{0}));
            for (size_t i = 0; i < 3; ++i) {
                if (guard->coef[i] > 0xffff || guard->coef[i + 3] > 0xffff) {
                    return std::nullopt;
                }
                result.guard_local_stride[i] = static_cast<u32>(guard->coef[i]);
                result.guard_group_stride[i] = static_cast<u32>(guard->coef[i + 3]);
            }
        }
        return result;
    }

    static std::optional<IdBound> Checked(IdBound value) {
        if (value.c > CONST_LIMIT || value.c < -CONST_LIMIT || value.base > 1) {
            return std::nullopt;
        }
        for (const u64 coef : value.coef) {
            if (coef >= COEF_LIMIT) {
                return std::nullopt;
            }
        }
        return value;
    }

    static std::optional<IdBound> Constant(s64 value) {
        return IdBound{.c = value};
    }

    static std::optional<IdBound> Inexact(IdBound value) {
        value.exact = false;
        return value;
    }

    static std::optional<IdBound> Sum(const IdBound& lhs, const IdBound& rhs) {
        // An upper bound minus a constant: the value itself can be below the constant
        if ((!lhs.exact && rhs.c < 0) || (!rhs.exact && lhs.c < 0)) {
            return std::nullopt;
        }
        IdBound result{
            .c = lhs.c + rhs.c, .base = lhs.base + rhs.base, .exact = lhs.exact && rhs.exact};
        for (size_t i = 0; i < result.coef.size(); ++i) {
            result.coef[i] = lhs.coef[i] + rhs.coef[i];
        }
        return Checked(result);
    }

    /// Component-wise maximum: a bound of either value (ids are non-negative). A value that can
    /// wrap below zero is larger than any bound of the other.
    static std::optional<IdBound> Max(const IdBound& lhs, const IdBound& rhs) {
        if (lhs.base != rhs.base || lhs.c < 0 || rhs.c < 0) {
            return std::nullopt;
        }
        IdBound result{.c = (std::max)(lhs.c, rhs.c), .base = lhs.base, .exact = false};
        for (size_t i = 0; i < result.coef.size(); ++i) {
            result.coef[i] = (std::max)(lhs.coef[i], rhs.coef[i]);
        }
        return result;
    }

    /// value * factor, where an inexact factor only bounds the multiplier: then the value must not
    /// wrap below zero
    static std::optional<IdBound> Scale(const IdBound& value, u64 factor,
                                        bool exact_factor = true) {
        if (value.base != 0 || factor >= COEF_LIMIT || (!exact_factor && value.c < 0)) {
            return std::nullopt;
        }
        // Before multiplying: |c| is at most 2^40 and the factor below 2^32, so the product can
        // overflow 64 bits (either sign)
        const u64 magnitude{static_cast<u64>(value.c < 0 ? -value.c : value.c)};
        if (magnitude != 0 && factor > static_cast<u64>(CONST_LIMIT) / magnitude) {
            return std::nullopt;
        }
        IdBound result{.c = value.c * static_cast<s64>(factor),
                       .exact = value.exact && exact_factor};
        for (size_t i = 0; i < result.coef.size(); ++i) {
            if (value.coef[i] != 0 && factor > (COEF_LIMIT - 1) / value.coef[i]) {
                return std::nullopt;
            }
            result.coef[i] = value.coef[i] * factor;
        }
        return Checked(result);
    }

    /// value >> shift, rounded up term by term (the sum of the rounded terms bounds the shifted sum)
    static std::optional<IdBound> ShiftDown(const IdBound& value, u32 shift) {
        if (value.base != 0 || value.c < 0 || shift >= 32) {
            return std::nullopt;
        }
        const auto up = [shift](u64 x) { return (x + (u64{1} << shift) - 1) >> shift; };
        IdBound result{.c = static_cast<s64>(up(static_cast<u64>(value.c))), .exact = false};
        for (size_t i = 0; i < result.coef.size(); ++i) {
            result.coef[i] = up(value.coef[i]);
        }
        return result;
    }

    /// The value's bound when only its local-id terms vary (the workgroup size is fixed), or
    /// nullopt when it has workgroup terms or the pointer
    std::optional<u64> StaticMax(const IdBound& value) const {
        if (value.base != 0 || value.HasGroupTerms() || value.c < 0) {
            return std::nullopt;
        }
        u64 total{static_cast<u64>(value.c)};
        for (size_t i = 0; i < 3; ++i) {
            if (workgroup[i] == 0) {
                return std::nullopt;
            }
            total += value.coef[i] * (workgroup[i] - 1);
        }
        return total;
    }

    /// Requires a value to stay below 2^16 for the bound to hold
    void Guard(const IdBound& value) {
        if (value.base != 0 || value.c < 0) {
            guard_failed = true;
            return;
        }
        if (!guard) {
            guard = value;
            return;
        }
        const std::optional<IdBound> merged{Max(*guard, value)};
        if (!merged) {
            guard_failed = true;
            return;
        }
        guard = *merged;
    }

    std::optional<IdBound> BitFieldExtract(const IR::Inst& inst, u32 depth) {
        if (!inst.Arg(1).IsImmediate() || !inst.Arg(2).IsImmediate()) {
            return std::nullopt;
        }
        const u32 offset{inst.Arg(1).U32()};
        const u32 count{inst.Arg(2).U32()};
        if (offset >= 32 || count == 0 || count > 32) {
            return std::nullopt;
        }
        if (inst.Arg(0).IsImmediate()) {
            const u64 field{(u64{inst.Arg(0).U32()} >> offset) & ((u64{1} << count) - 1)};
            return Constant(static_cast<s64>(field));
        }
        const std::optional<IdBound> source{Evaluate(inst.Arg(0), depth + 1)};
        const std::optional<IdBound> field_max{
            count <= 24 ? Inexact(IdBound{.c = (s64{1} << count) - 1}) : std::nullopt};
        if (!source || source->base != 0 || source->c < 0) {
            return field_max;
        }
        if (const std::optional<u64> static_max{StaticMax(*source)}) {
            if (offset < 64 && (*static_max >> offset) == 0) {
                return Constant(0);
            }
        }
        if (offset == 0) {
            // A low field is at most the whole value
            return count == 32 ? source : Inexact(*source);
        }
        if (offset >= 16) {
            // The high half of a lowered 32-bit multiplication's operand: zero while the operand
            // stays below 2^16, which the dispatch checks
            Guard(*source);
            return Constant(0);
        }
        return ShiftDown(*source, offset);
    }

    std::optional<IdBound> Evaluate(const IR::Value& value, u32 depth) {
        if (value.IsImmediate()) {
            if (value.Type() != IR::Type::U32) {
                return std::nullopt;
            }
            return Constant(static_cast<s64>(static_cast<s32>(value.U32())));
        }
        if (depth > MAX_DEPTH) {
            return std::nullopt;
        }
        const IR::Inst* const inst{value.InstRecursive()};
        if (const auto it{memo.find(inst)}; it != memo.end()) {
            return it->second;
        }
        if (!active.insert(inst).second) {
            // A cycle: a loop-carried value
            return std::nullopt;
        }
        const std::optional<IdBound> result{EvaluateInst(*inst, depth)};
        active.erase(inst);
        memo.emplace(inst, result);
        return result;
    }

    std::optional<IdBound> EvaluateInst(const IR::Inst& inst, u32 depth) {
        if (const std::optional<StorageBufferAddr> word{CbufWord(&inst)}) {
            if (*word == buffer) {
                return IdBound{.base = 1};
            }
            return std::nullopt;
        }
        const auto arg{[&](size_t index) { return Evaluate(inst.Arg(index), depth + 1); }};
        switch (inst.GetOpcode()) {
        case IR::Opcode::CompositeExtractU32x3: {
            if (inst.Arg(0).IsImmediate() || !inst.Arg(1).IsImmediate() || inst.Arg(1).U32() > 2) {
                return std::nullopt;
            }
            const IR::Opcode vector{inst.Arg(0).InstRecursive()->GetOpcode()};
            const u32 element{inst.Arg(1).U32()};
            IdBound result;
            if (vector == IR::Opcode::LocalInvocationId) {
                result.coef[element] = 1;
            } else if (vector == IR::Opcode::WorkgroupId) {
                result.coef[3 + element] = 1;
            } else {
                return std::nullopt;
            }
            return result;
        }
        case IR::Opcode::IAdd32: {
            const auto lhs{arg(0)};
            const auto rhs{lhs ? arg(1) : std::nullopt};
            return lhs && rhs ? Sum(*lhs, *rhs) : std::nullopt;
        }
        case IR::Opcode::ISub32: {
            const auto lhs{arg(0)};
            const auto rhs{lhs ? arg(1) : std::nullopt};
            // Subtracting a bound of the subtrahend bounds nothing
            if (!lhs || !rhs || !rhs->IsConstant() || !rhs->exact) {
                return std::nullopt;
            }
            return Sum(*lhs, IdBound{.c = -rhs->c});
        }
        case IR::Opcode::IMul32: {
            const auto lhs{arg(0)};
            const auto rhs{lhs ? arg(1) : std::nullopt};
            if (!lhs || !rhs) {
                return std::nullopt;
            }
            if (rhs->IsConstant() && rhs->c >= 0) {
                return Scale(*lhs, static_cast<u64>(rhs->c), rhs->exact);
            }
            if (lhs->IsConstant() && lhs->c >= 0) {
                return Scale(*rhs, static_cast<u64>(lhs->c), lhs->exact);
            }
            return std::nullopt;
        }
        case IR::Opcode::ShiftLeftLogical32: {
            if (!inst.Arg(1).IsImmediate() || inst.Arg(1).U32() >= 32) {
                return std::nullopt;
            }
            const auto lhs{arg(0)};
            return lhs ? Scale(*lhs, u64{1} << inst.Arg(1).U32()) : std::nullopt;
        }
        case IR::Opcode::ShiftRightLogical32: {
            if (!inst.Arg(1).IsImmediate()) {
                return std::nullopt;
            }
            const auto lhs{arg(0)};
            return lhs ? ShiftDown(*lhs, inst.Arg(1).U32()) : std::nullopt;
        }
        case IR::Opcode::BitwiseAnd32: {
            // x & y <= min(x, y) for unsigned values
            const auto lhs{arg(0)};
            const auto rhs{arg(1)};
            const auto usable{[](const std::optional<IdBound>& bound) {
                return bound && bound->base == 0 && bound->c >= 0;
            }};
            for (const auto* side : {&rhs, &lhs}) {
                if (usable(*side) && (*side)->IsConstant() && (*side)->c <= 0xffffff) {
                    return Inexact(**side);
                }
            }
            for (const auto* side : {&lhs, &rhs}) {
                if (usable(*side)) {
                    return Inexact(**side);
                }
            }
            return std::nullopt;
        }
        case IR::Opcode::BitwiseOr32:
        case IR::Opcode::BitwiseXor32:
        case IR::Opcode::UMax32: {
            // x | y, x ^ y and max(x, y) are at most x + y for unsigned values
            const auto lhs{arg(0)};
            const auto rhs{lhs ? arg(1) : std::nullopt};
            if (!lhs || !rhs || lhs->base != 0 || rhs->base != 0 || lhs->c < 0 || rhs->c < 0) {
                return std::nullopt;
            }
            const auto sum{Sum(*lhs, *rhs)};
            return sum ? Inexact(*sum) : std::nullopt;
        }
        case IR::Opcode::UMin32: {
            const auto lhs{arg(0)};
            const auto rhs{arg(1)};
            for (const auto* side : {&rhs, &lhs}) {
                if (*side && (*side)->base == 0 && (*side)->c >= 0) {
                    return Inexact(**side);
                }
            }
            return std::nullopt;
        }
        case IR::Opcode::BitFieldUExtract:
            return BitFieldExtract(inst, depth);
        case IR::Opcode::BitFieldInsert: {
            // (base & ~mask) | ((insert << offset) & mask) <= base + (insert << offset)
            if (!inst.Arg(2).IsImmediate() || !inst.Arg(3).IsImmediate() ||
                inst.Arg(2).U32() >= 32) {
                return std::nullopt;
            }
            const auto base_value{arg(0)};
            const auto insert{base_value ? arg(1) : std::nullopt};
            if (!base_value || !insert || base_value->base != 0 || insert->base != 0 ||
                base_value->c < 0 || insert->c < 0) {
                return std::nullopt;
            }
            const auto shifted{Scale(*insert, u64{1} << inst.Arg(2).U32())};
            const auto sum{shifted ? Sum(*base_value, *shifted) : std::nullopt};
            return sum ? Inexact(*sum) : std::nullopt;
        }
        case IR::Opcode::SelectU32: {
            const auto lhs{arg(1)};
            const auto rhs{lhs ? arg(2) : std::nullopt};
            return lhs && rhs ? Max(*lhs, *rhs) : std::nullopt;
        }
        case IR::Opcode::Phi: {
            std::optional<IdBound> result;
            for (size_t index = 0; index < inst.NumArgs(); ++index) {
                const auto incoming{arg(index)};
                if (!incoming) {
                    return std::nullopt;
                }
                result = result ? Max(*result, *incoming) : incoming;
                if (!result) {
                    return std::nullopt;
                }
            }
            return result;
        }
        default:
            return std::nullopt;
        }
    }

    StorageBufferAddr buffer;
    std::array<u32, 3> workgroup;
    std::unordered_map<const IR::Inst*, std::optional<IdBound>> memo;
    std::unordered_set<const IR::Inst*> active;
    std::optional<IdBound> guard;
    bool guard_failed{};
};

/// Returns the offset in indices (not bytes) for an equivalent storage instruction
IR::U32 StorageOffset(IR::Block& block, IR::Inst& inst, StorageBufferAddr buffer, u32 alignment) {
    IR::IREmitter ir{block, IR::Block::InstructionList::s_iterator_to(inst)};
    IR::U32 offset;
    if (const std::optional<LowAddrInfo> low_addr{TrackLowAddress(&inst)}) {
        offset = low_addr->value;
        if (low_addr->imm_offset != 0) {
            offset = ir.IAdd(offset, ir.Imm32(low_addr->imm_offset));
        }
    } else {
        offset = ir.UConvert(32, IR::U64{inst.Arg(0)});
    }
    // Subtract the least significant 32 bits from the guest offset. The result is the storage
    // buffer offset in bytes.
    IR::U32 low_cbuf{ir.GetCbuf(ir.Imm32(buffer.index), ir.Imm32(buffer.offset))};

    // Align the offset base to match the host alignment requirements
    low_cbuf = ir.BitwiseAnd(low_cbuf, ir.Imm32(~(alignment - 1U)));
    return ir.ISub(offset, low_cbuf);
}

/// Replace a global memory load instruction with its storage buffer equivalent
void ReplaceLoad(IR::Block& block, IR::Inst& inst, const IR::U32& storage_index,
                 const IR::U32& offset) {
    const IR::Opcode new_opcode{GlobalToStorage(inst.GetOpcode())};
    const auto it{IR::Block::InstructionList::s_iterator_to(inst)};
    const IR::Value value{
        &*block.PrependNewInst(it, new_opcode, {storage_index, offset}, inst.Flags<u32>())};
    inst.ReplaceUsesWith(value);
}

/// Replace a global memory write instruction with its storage buffer equivalent
void ReplaceWrite(IR::Block& block, IR::Inst& inst, const IR::U32& storage_index,
                  const IR::U32& offset) {
    const IR::Opcode new_opcode{GlobalToStorage(inst.GetOpcode())};
    const auto it{IR::Block::InstructionList::s_iterator_to(inst)};
    block.PrependNewInst(it, new_opcode, {storage_index, offset, inst.Arg(1)});
    inst.Invalidate();
}

/// Replace an atomic operation on global memory instruction with its storage buffer equivalent
void ReplaceAtomic(IR::Block& block, IR::Inst& inst, const IR::U32& storage_index,
                   const IR::U32& offset) {
    const IR::Opcode new_opcode{GlobalToStorage(inst.GetOpcode())};
    const auto it{IR::Block::InstructionList::s_iterator_to(inst)};
    const IR::Value value{
        &*block.PrependNewInst(it, new_opcode, {storage_index, offset, inst.Arg(1)})};
    inst.ReplaceUsesWith(value);
}

/// Replace a global memory instruction with its storage buffer equivalent
void Replace(IR::Block& block, IR::Inst& inst, const IR::U32& storage_index,
             const IR::U32& offset) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::LoadGlobalS8:
    case IR::Opcode::LoadGlobalU8:
    case IR::Opcode::LoadGlobalS16:
    case IR::Opcode::LoadGlobalU16:
    case IR::Opcode::LoadGlobal32:
    case IR::Opcode::LoadGlobal64:
    case IR::Opcode::LoadGlobal128:
        return ReplaceLoad(block, inst, storage_index, offset);
    case IR::Opcode::WriteGlobalS8:
    case IR::Opcode::WriteGlobalU8:
    case IR::Opcode::WriteGlobalS16:
    case IR::Opcode::WriteGlobalU16:
    case IR::Opcode::WriteGlobal32:
    case IR::Opcode::WriteGlobal64:
    case IR::Opcode::WriteGlobal128:
        return ReplaceWrite(block, inst, storage_index, offset);
    case IR::Opcode::GlobalAtomicIAdd32:
    case IR::Opcode::GlobalAtomicSMin32:
    case IR::Opcode::GlobalAtomicUMin32:
    case IR::Opcode::GlobalAtomicSMax32:
    case IR::Opcode::GlobalAtomicUMax32:
    case IR::Opcode::GlobalAtomicInc32:
    case IR::Opcode::GlobalAtomicDec32:
    case IR::Opcode::GlobalAtomicAnd32:
    case IR::Opcode::GlobalAtomicOr32:
    case IR::Opcode::GlobalAtomicXor32:
    case IR::Opcode::GlobalAtomicExchange32:
    case IR::Opcode::GlobalAtomicIAdd64:
    case IR::Opcode::GlobalAtomicSMin64:
    case IR::Opcode::GlobalAtomicUMin64:
    case IR::Opcode::GlobalAtomicSMax64:
    case IR::Opcode::GlobalAtomicUMax64:
    case IR::Opcode::GlobalAtomicAnd64:
    case IR::Opcode::GlobalAtomicOr64:
    case IR::Opcode::GlobalAtomicXor64:
    case IR::Opcode::GlobalAtomicExchange64:
    case IR::Opcode::GlobalAtomicIAdd32x2:
    case IR::Opcode::GlobalAtomicSMin32x2:
    case IR::Opcode::GlobalAtomicUMin32x2:
    case IR::Opcode::GlobalAtomicSMax32x2:
    case IR::Opcode::GlobalAtomicUMax32x2:
    case IR::Opcode::GlobalAtomicAnd32x2:
    case IR::Opcode::GlobalAtomicOr32x2:
    case IR::Opcode::GlobalAtomicXor32x2:
    case IR::Opcode::GlobalAtomicExchange32x2:
    case IR::Opcode::GlobalAtomicAddF32:
    case IR::Opcode::GlobalAtomicAddF16x2:
    case IR::Opcode::GlobalAtomicAddF32x2:
    case IR::Opcode::GlobalAtomicMinF16x2:
    case IR::Opcode::GlobalAtomicMinF32x2:
    case IR::Opcode::GlobalAtomicMaxF16x2:
    case IR::Opcode::GlobalAtomicMaxF32x2:
        return ReplaceAtomic(block, inst, storage_index, offset);
    default:
        throw InvalidArgument("Invalid global memory opcode {}", inst.GetOpcode());
    }
}
} // Anonymous namespace

size_t StorageBufferLimit(const HostTranslateInfo& host_info);

namespace MaxwellLegacy {
/// Address in constant buffers to the storage buffer descriptor
struct StorageBufferAddr {
    auto operator<=>(const StorageBufferAddr&) const noexcept = default;

    u32 index;
    u32 offset;
};

/// Block iterator to a global memory instruction and the storage buffer it uses
struct StorageInst {
    StorageBufferAddr storage_buffer;
    IR::Inst* inst;
    IR::Block* block;
};

/// Bias towards a certain range of constant buffers when looking for storage buffers
struct Bias {
    u32 index;
    u32 offset_begin;
    u32 offset_end;
    u32 alignment;
};

using boost::container::flat_set;
using boost::container::small_vector;
using StorageBufferSet =
    flat_set<StorageBufferAddr, std::less<StorageBufferAddr>, small_vector<StorageBufferAddr, 16>>;
using StorageInstVector = small_vector<StorageInst, 24>;
using StorageWritesSet =
    flat_set<StorageBufferAddr, std::less<StorageBufferAddr>, small_vector<StorageBufferAddr, 16>>;

struct StorageInfo {
    StorageBufferSet set;
    StorageInstVector to_replace;
    StorageWritesSet writes;
    /// Track results by the instruction the search starts from, with and without the NVN bias:
    /// accesses through the same address share them, and a search can walk thousands of
    /// instructions (the IR does not change while storage buffers are collected).
    std::unordered_map<const IR::Inst*, std::optional<StorageBufferAddr>> biased_tracks;
    std::unordered_map<const IR::Inst*, std::optional<StorageBufferAddr>> unbiased_tracks;
};

/// Returns true when the instruction is a global memory instruction
bool IsGlobalMemory(const IR::Inst& inst) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::LoadGlobalS8:
    case IR::Opcode::LoadGlobalU8:
    case IR::Opcode::LoadGlobalS16:
    case IR::Opcode::LoadGlobalU16:
    case IR::Opcode::LoadGlobal32:
    case IR::Opcode::LoadGlobal64:
    case IR::Opcode::LoadGlobal128:
    case IR::Opcode::WriteGlobalS8:
    case IR::Opcode::WriteGlobalU8:
    case IR::Opcode::WriteGlobalS16:
    case IR::Opcode::WriteGlobalU16:
    case IR::Opcode::WriteGlobal32:
    case IR::Opcode::WriteGlobal64:
    case IR::Opcode::WriteGlobal128:
    case IR::Opcode::GlobalAtomicIAdd32:
    case IR::Opcode::GlobalAtomicSMin32:
    case IR::Opcode::GlobalAtomicUMin32:
    case IR::Opcode::GlobalAtomicSMax32:
    case IR::Opcode::GlobalAtomicUMax32:
    case IR::Opcode::GlobalAtomicInc32:
    case IR::Opcode::GlobalAtomicDec32:
    case IR::Opcode::GlobalAtomicAnd32:
    case IR::Opcode::GlobalAtomicOr32:
    case IR::Opcode::GlobalAtomicXor32:
    case IR::Opcode::GlobalAtomicExchange32:
    case IR::Opcode::GlobalAtomicIAdd64:
    case IR::Opcode::GlobalAtomicSMin64:
    case IR::Opcode::GlobalAtomicUMin64:
    case IR::Opcode::GlobalAtomicSMax64:
    case IR::Opcode::GlobalAtomicUMax64:
    case IR::Opcode::GlobalAtomicAnd64:
    case IR::Opcode::GlobalAtomicOr64:
    case IR::Opcode::GlobalAtomicXor64:
    case IR::Opcode::GlobalAtomicExchange64:
    case IR::Opcode::GlobalAtomicIAdd32x2:
    case IR::Opcode::GlobalAtomicSMin32x2:
    case IR::Opcode::GlobalAtomicUMin32x2:
    case IR::Opcode::GlobalAtomicSMax32x2:
    case IR::Opcode::GlobalAtomicUMax32x2:
    case IR::Opcode::GlobalAtomicAnd32x2:
    case IR::Opcode::GlobalAtomicOr32x2:
    case IR::Opcode::GlobalAtomicXor32x2:
    case IR::Opcode::GlobalAtomicExchange32x2:
    case IR::Opcode::GlobalAtomicAddF32:
    case IR::Opcode::GlobalAtomicAddF16x2:
    case IR::Opcode::GlobalAtomicAddF32x2:
    case IR::Opcode::GlobalAtomicMinF16x2:
    case IR::Opcode::GlobalAtomicMinF32x2:
    case IR::Opcode::GlobalAtomicMaxF16x2:
    case IR::Opcode::GlobalAtomicMaxF32x2:
        return true;
    default:
        return false;
    }
}

/// Returns true when the instruction is a global memory instruction
bool IsGlobalMemoryWrite(const IR::Inst& inst) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::WriteGlobalS8:
    case IR::Opcode::WriteGlobalU8:
    case IR::Opcode::WriteGlobalS16:
    case IR::Opcode::WriteGlobalU16:
    case IR::Opcode::WriteGlobal32:
    case IR::Opcode::WriteGlobal64:
    case IR::Opcode::WriteGlobal128:
    case IR::Opcode::GlobalAtomicIAdd32:
    case IR::Opcode::GlobalAtomicSMin32:
    case IR::Opcode::GlobalAtomicUMin32:
    case IR::Opcode::GlobalAtomicSMax32:
    case IR::Opcode::GlobalAtomicUMax32:
    case IR::Opcode::GlobalAtomicInc32:
    case IR::Opcode::GlobalAtomicDec32:
    case IR::Opcode::GlobalAtomicAnd32:
    case IR::Opcode::GlobalAtomicOr32:
    case IR::Opcode::GlobalAtomicXor32:
    case IR::Opcode::GlobalAtomicExchange32:
    case IR::Opcode::GlobalAtomicIAdd64:
    case IR::Opcode::GlobalAtomicSMin64:
    case IR::Opcode::GlobalAtomicUMin64:
    case IR::Opcode::GlobalAtomicSMax64:
    case IR::Opcode::GlobalAtomicUMax64:
    case IR::Opcode::GlobalAtomicAnd64:
    case IR::Opcode::GlobalAtomicOr64:
    case IR::Opcode::GlobalAtomicXor64:
    case IR::Opcode::GlobalAtomicExchange64:
    case IR::Opcode::GlobalAtomicIAdd32x2:
    case IR::Opcode::GlobalAtomicSMin32x2:
    case IR::Opcode::GlobalAtomicUMin32x2:
    case IR::Opcode::GlobalAtomicSMax32x2:
    case IR::Opcode::GlobalAtomicUMax32x2:
    case IR::Opcode::GlobalAtomicAnd32x2:
    case IR::Opcode::GlobalAtomicOr32x2:
    case IR::Opcode::GlobalAtomicXor32x2:
    case IR::Opcode::GlobalAtomicExchange32x2:
    case IR::Opcode::GlobalAtomicAddF32:
    case IR::Opcode::GlobalAtomicAddF16x2:
    case IR::Opcode::GlobalAtomicAddF32x2:
    case IR::Opcode::GlobalAtomicMinF16x2:
    case IR::Opcode::GlobalAtomicMinF32x2:
    case IR::Opcode::GlobalAtomicMaxF16x2:
    case IR::Opcode::GlobalAtomicMaxF32x2:
        return true;
    default:
        return false;
    }
}

/// Converts a global memory opcode to its storage buffer equivalent
IR::Opcode GlobalToStorage(IR::Opcode opcode) {
    switch (opcode) {
    case IR::Opcode::LoadGlobalS8:
        return IR::Opcode::LoadStorageS8;
    case IR::Opcode::LoadGlobalU8:
        return IR::Opcode::LoadStorageU8;
    case IR::Opcode::LoadGlobalS16:
        return IR::Opcode::LoadStorageS16;
    case IR::Opcode::LoadGlobalU16:
        return IR::Opcode::LoadStorageU16;
    case IR::Opcode::LoadGlobal32:
        return IR::Opcode::LoadStorage32;
    case IR::Opcode::LoadGlobal64:
        return IR::Opcode::LoadStorage64;
    case IR::Opcode::LoadGlobal128:
        return IR::Opcode::LoadStorage128;
    case IR::Opcode::WriteGlobalS8:
        return IR::Opcode::WriteStorageS8;
    case IR::Opcode::WriteGlobalU8:
        return IR::Opcode::WriteStorageU8;
    case IR::Opcode::WriteGlobalS16:
        return IR::Opcode::WriteStorageS16;
    case IR::Opcode::WriteGlobalU16:
        return IR::Opcode::WriteStorageU16;
    case IR::Opcode::WriteGlobal32:
        return IR::Opcode::WriteStorage32;
    case IR::Opcode::WriteGlobal64:
        return IR::Opcode::WriteStorage64;
    case IR::Opcode::WriteGlobal128:
        return IR::Opcode::WriteStorage128;
    case IR::Opcode::GlobalAtomicIAdd32:
        return IR::Opcode::StorageAtomicIAdd32;
    case IR::Opcode::GlobalAtomicSMin32:
        return IR::Opcode::StorageAtomicSMin32;
    case IR::Opcode::GlobalAtomicUMin32:
        return IR::Opcode::StorageAtomicUMin32;
    case IR::Opcode::GlobalAtomicSMax32:
        return IR::Opcode::StorageAtomicSMax32;
    case IR::Opcode::GlobalAtomicUMax32:
        return IR::Opcode::StorageAtomicUMax32;
    case IR::Opcode::GlobalAtomicInc32:
        return IR::Opcode::StorageAtomicInc32;
    case IR::Opcode::GlobalAtomicDec32:
        return IR::Opcode::StorageAtomicDec32;
    case IR::Opcode::GlobalAtomicAnd32:
        return IR::Opcode::StorageAtomicAnd32;
    case IR::Opcode::GlobalAtomicOr32:
        return IR::Opcode::StorageAtomicOr32;
    case IR::Opcode::GlobalAtomicXor32:
        return IR::Opcode::StorageAtomicXor32;
    case IR::Opcode::GlobalAtomicExchange32:
        return IR::Opcode::StorageAtomicExchange32;
    case IR::Opcode::GlobalAtomicIAdd64:
        return IR::Opcode::StorageAtomicIAdd64;
    case IR::Opcode::GlobalAtomicSMin64:
        return IR::Opcode::StorageAtomicSMin64;
    case IR::Opcode::GlobalAtomicUMin64:
        return IR::Opcode::StorageAtomicUMin64;
    case IR::Opcode::GlobalAtomicSMax64:
        return IR::Opcode::StorageAtomicSMax64;
    case IR::Opcode::GlobalAtomicUMax64:
        return IR::Opcode::StorageAtomicUMax64;
    case IR::Opcode::GlobalAtomicAnd64:
        return IR::Opcode::StorageAtomicAnd64;
    case IR::Opcode::GlobalAtomicOr64:
        return IR::Opcode::StorageAtomicOr64;
    case IR::Opcode::GlobalAtomicXor64:
        return IR::Opcode::StorageAtomicXor64;
    case IR::Opcode::GlobalAtomicExchange64:
        return IR::Opcode::StorageAtomicExchange64;
    case IR::Opcode::GlobalAtomicIAdd32x2:
        return IR::Opcode::StorageAtomicIAdd32x2;
    case IR::Opcode::GlobalAtomicSMin32x2:
        return IR::Opcode::StorageAtomicSMin32x2;
    case IR::Opcode::GlobalAtomicUMin32x2:
        return IR::Opcode::StorageAtomicUMin32x2;
    case IR::Opcode::GlobalAtomicSMax32x2:
        return IR::Opcode::StorageAtomicSMax32x2;
    case IR::Opcode::GlobalAtomicUMax32x2:
        return IR::Opcode::StorageAtomicUMax32x2;
    case IR::Opcode::GlobalAtomicAnd32x2:
        return IR::Opcode::StorageAtomicAnd32x2;
    case IR::Opcode::GlobalAtomicOr32x2:
        return IR::Opcode::StorageAtomicOr32x2;
    case IR::Opcode::GlobalAtomicXor32x2:
        return IR::Opcode::StorageAtomicXor32x2;
    case IR::Opcode::GlobalAtomicExchange32x2:
        return IR::Opcode::StorageAtomicExchange32x2;
    case IR::Opcode::GlobalAtomicAddF32:
        return IR::Opcode::StorageAtomicAddF32;
    case IR::Opcode::GlobalAtomicAddF16x2:
        return IR::Opcode::StorageAtomicAddF16x2;
    case IR::Opcode::GlobalAtomicMinF16x2:
        return IR::Opcode::StorageAtomicMinF16x2;
    case IR::Opcode::GlobalAtomicMaxF16x2:
        return IR::Opcode::StorageAtomicMaxF16x2;
    case IR::Opcode::GlobalAtomicAddF32x2:
        return IR::Opcode::StorageAtomicAddF32x2;
    case IR::Opcode::GlobalAtomicMinF32x2:
        return IR::Opcode::StorageAtomicMinF32x2;
    case IR::Opcode::GlobalAtomicMaxF32x2:
        return IR::Opcode::StorageAtomicMaxF32x2;
    default:
        throw InvalidArgument("Invalid global memory opcode {}", opcode);
    }
}

/// Returns true when a storage buffer address satisfies a bias
bool MeetsBias(const StorageBufferAddr& storage_buffer, const Bias& bias) noexcept {
    return storage_buffer.index == bias.index && storage_buffer.offset >= bias.offset_begin &&
           storage_buffer.offset < bias.offset_end;
}

struct LowAddrInfo {
    IR::U32 value;
    s32 imm_offset;
    bool exact_low_addr;
};

constexpr size_t kMaxAddrTrackSteps = 256;

std::optional<LowAddrInfo> ExtractExactLowAddr(const IR::Value& addr, s32 imm_offset, u32 depth = 0) {
    if (depth >= 24 || addr.IsImmediate()) {
        return std::nullopt;
    }
    const IR::Inst* const inst{addr.InstRecursive()};
    switch (inst->GetOpcode()) {
    case IR::Opcode::IAdd64: {
        const IR::Value arg0{inst->Arg(0)};
        const IR::Value arg1{inst->Arg(1)};
        if (arg1.IsImmediate()) {
            const s32 delta = static_cast<s32>(static_cast<s64>(arg1.U64()));
            const u32 sum = static_cast<u32>(imm_offset) + static_cast<u32>(delta);
            return ExtractExactLowAddr(arg0, static_cast<s32>(sum), depth + 1);
        }
        if (arg0.IsImmediate()) {
            const s32 delta = static_cast<s32>(static_cast<s64>(arg0.U64()));
            const u32 sum = static_cast<u32>(imm_offset) + static_cast<u32>(delta);
            return ExtractExactLowAddr(arg1, static_cast<s32>(sum), depth + 1);
        }
        return std::nullopt;
    }
    case IR::Opcode::ISub64: {
        const IR::Value arg0{inst->Arg(0)};
        const IR::Value arg1{inst->Arg(1)};
        if (arg1.IsImmediate()) {
            const s32 delta = static_cast<s32>(static_cast<s64>(arg1.U64()));
            const u32 diff = static_cast<u32>(imm_offset) - static_cast<u32>(delta);
            return ExtractExactLowAddr(arg0, static_cast<s32>(diff), depth + 1);
        }
        return std::nullopt;
    }
    case IR::Opcode::ConvertU64U32:
        return LowAddrInfo{
            .value{IR::U32{inst->Arg(0)}},
            .imm_offset = imm_offset,
            .exact_low_addr = true,
        };
    case IR::Opcode::PackUint2x32: {
        const IR::Value vector{inst->Arg(0)};
        if (vector.IsImmediate()) {
            return std::nullopt;
        }
        const IR::Inst* const vec_inst{vector.InstRecursive()};
        if (vec_inst->GetOpcode() == IR::Opcode::CompositeConstructU32x2) {
            return LowAddrInfo{
                .value{IR::U32{vec_inst->Arg(0)}},
                .imm_offset = imm_offset,
                .exact_low_addr = true,
            };
        }
        return std::nullopt;
    }
    case IR::Opcode::CompositeConstructU32x2:
        return LowAddrInfo{
            .value{IR::U32{inst->Arg(0)}},
            .imm_offset = imm_offset,
            .exact_low_addr = true,
        };
    default:
        return std::nullopt;
    }
}

/// Tries to track the first 32-bits of a global memory instruction (exact low-32 fast path)
std::optional<LowAddrInfo> TrackLowAddress(IR::Inst* inst) {
    return ExtractExactLowAddr(inst->Arg(0), 0);
}

std::optional<u32> ExtractCbufBaseOffset(const IR::Value& value, u32 depth = 0) {
    if (value.IsImmediate()) {
        return value.U32();
    }
    if (depth >= 24) {
        return std::nullopt;
    }
    const IR::Inst* const inst{value.InstRecursive()};
    if (!inst) {
        return std::nullopt;
    }
    switch (inst->GetOpcode()) {
    case IR::Opcode::Identity:
        return ExtractCbufBaseOffset(inst->Arg(0), depth + 1);
    case IR::Opcode::IAdd32: {
        const auto lhs = ExtractCbufBaseOffset(inst->Arg(0), depth + 1);
        const auto rhs = ExtractCbufBaseOffset(inst->Arg(1), depth + 1);
        if (lhs && rhs) {
            return *lhs + *rhs;
        }
        return std::nullopt;
    }
    case IR::Opcode::ISub32: {
        const auto lhs = ExtractCbufBaseOffset(inst->Arg(0), depth + 1);
        const auto rhs = ExtractCbufBaseOffset(inst->Arg(1), depth + 1);
        if (lhs && rhs) {
            return *lhs - *rhs;
        }
        return std::nullopt;
    }
    case IR::Opcode::ShiftLeftLogical32: {
        const auto lhs = ExtractCbufBaseOffset(inst->Arg(0), depth + 1);
        const auto rhs = ExtractCbufBaseOffset(inst->Arg(1), depth + 1);
        if (lhs && rhs && *rhs < 32U) {
            return *lhs << *rhs;
        }
        return std::nullopt;
    }
    case IR::Opcode::BitwiseAnd32: {
        const auto lhs = ExtractCbufBaseOffset(inst->Arg(0), depth + 1);
        const auto rhs = ExtractCbufBaseOffset(inst->Arg(1), depth + 1);
        if (lhs && rhs) {
            return *lhs & *rhs;
        }
        return std::nullopt;
    }
    case IR::Opcode::BitwiseOr32: {
        const auto lhs = ExtractCbufBaseOffset(inst->Arg(0), depth + 1);
        const auto rhs = ExtractCbufBaseOffset(inst->Arg(1), depth + 1);
        if (lhs && rhs) {
            return *lhs | *rhs;
        }
        return std::nullopt;
    }
    case IR::Opcode::Phi: {
        if (inst->NumArgs() == 0) {
            return std::nullopt;
        }
        std::optional<u32> agreed;
        for (size_t i = 0; i < inst->NumArgs(); ++i) {
            const auto branch = ExtractCbufBaseOffset(inst->Arg(i), depth + 1);
            if (!branch) {
                return std::nullopt;
            }
            if (!agreed) {
                agreed = *branch;
            } else if (*agreed != *branch) {
                return std::nullopt;
            }
        }
        return agreed;
    }
    default:
        return std::nullopt;
    }
}

/// Tries to track the storage buffer address used by a global memory instruction
std::optional<StorageBufferAddr> Track(const IR::Value& value, const Bias* bias) {
    const auto pred{[bias](const IR::Inst* inst) -> std::optional<StorageBufferAddr> {
        if (inst->GetOpcode() != IR::Opcode::GetCbufU32 &&
            inst->GetOpcode() != IR::Opcode::GetCbufF32 &&
            inst->GetOpcode() != IR::Opcode::GetCbufU32x2) {
            return std::nullopt;
        }
        const IR::Value index{inst->Arg(0)};
        const IR::Value offset{inst->Arg(1)};
        if (!index.IsImmediate()) {
            // Definitely not a storage buffer if it's read from a
            // non-immediate index
            return std::nullopt;
        }
        const std::optional<u32> extracted_offset{ExtractCbufBaseOffset(offset)};
        if (!extracted_offset) {
            return std::nullopt;
        }
        const u32 offset_val{*extracted_offset};
        const StorageBufferAddr storage_buffer{
            .index = index.U32(),
            .offset = offset_val,
        };
        const u32 alignment{bias ? bias->alignment : 8U};
        if (!Common::IsAligned(storage_buffer.offset, alignment)) {
            // The SSBO pointer has to be aligned
            return std::nullopt;
        }
        if (bias && !MeetsBias(storage_buffer, *bias)) {
            // We have to blacklist some addresses in case we wrongly
            // point to them
            return std::nullopt;
        }
        return storage_buffer;
    }};
    return BreadthFirstSearch(value, pred);
}

/// Collects the storage buffer used by a global memory instruction and the instruction itself
void CollectStorageBuffers(IR::Block& block, IR::Inst& inst, StorageInfo& info) {
    // NVN puts storage buffers in a specific range, we have to bias towards these addresses to
    // avoid getting false positives
    static constexpr Bias nvn_bias{
        .index = 0,
        .offset_begin = 0x100,
        .offset_end = 0x700,
        .alignment = 16,
    };
    const IR::Value addr{inst.Arg(0)};
    if (addr.IsImmediate()) {
        return;
    }
    const auto cached_track = [&](const IR::Value& low_addr, const Bias* bias, auto& cache) {
        if (low_addr.IsImmediate()) {
            return Track(low_addr, bias);
        }
        const IR::Inst* const start{low_addr.InstRecursive()};
        if (const auto it = cache.find(start); it != cache.end()) {
            return it->second;
        }
        const std::optional<StorageBufferAddr> result{Track(low_addr, bias)};
        cache.emplace(start, result);
        return result;
    };
    enum class ResolveStatus : u8 { Failed, Cycle, Resolved };
    struct ResolveResult {
        ResolveStatus status{ResolveStatus::Failed};
        StorageBufferAddr addr{};
    };
    auto resolve_expr = [&](auto& self, const IR::Value& value, const Bias* bias, auto& cache,
                            boost::container::small_vector<const IR::Inst*, 64>& on_stack,
                            size_t& steps, bool allow_u32_ptr) -> ResolveResult {
        if (value.IsImmediate() || steps >= kMaxAddrTrackSteps) {
            return {};
        }
        const IR::Inst* const node{value.InstRecursive()};
        if (std::ranges::find(on_stack, node) != on_stack.end()) {
            return {.status = ResolveStatus::Cycle};
        }
        ++steps;
        on_stack.push_back(node);
        struct PopGuard {
            boost::container::small_vector<const IR::Inst*, 64>& s;
            ~PopGuard() { s.pop_back(); }
        } pop{on_stack};

        switch (node->GetOpcode()) {
        case IR::Opcode::IAdd64: {
            const IR::Value arg0{node->Arg(0)};
            const IR::Value arg1{node->Arg(1)};
            if (arg1.IsImmediate()) {
                return self(self, arg0, bias, cache, on_stack, steps, allow_u32_ptr);
            }
            if (arg0.IsImmediate()) {
                return self(self, arg1, bias, cache, on_stack, steps, allow_u32_ptr);
            }
            const ResolveResult lhs = self(self, arg0, bias, cache, on_stack, steps, false);
            const ResolveResult rhs = self(self, arg1, bias, cache, on_stack, steps, false);
            if (lhs.status == ResolveStatus::Resolved && rhs.status == ResolveStatus::Resolved) {
                return lhs.addr == rhs.addr ? lhs : ResolveResult{};
            }
            if (lhs.status == ResolveStatus::Resolved) {
                return lhs;
            }
            if (rhs.status == ResolveStatus::Resolved) {
                return rhs;
            }
            if (lhs.status == ResolveStatus::Cycle || rhs.status == ResolveStatus::Cycle) {
                return {.status = ResolveStatus::Cycle};
            }
            return {};
        }
        case IR::Opcode::ISub64: {
            const IR::Value arg0{node->Arg(0)};
            const IR::Value arg1{node->Arg(1)};
            if (arg1.IsImmediate()) {
                return self(self, arg0, bias, cache, on_stack, steps, allow_u32_ptr);
            }
            const ResolveResult lhs = self(self, arg0, bias, cache, on_stack, steps, false);
            if (lhs.status == ResolveStatus::Resolved || lhs.status == ResolveStatus::Cycle) {
                return lhs;
            }
            return {};
        }
        case IR::Opcode::SelectU64:
        case IR::Opcode::Phi: {
            const size_t start_idx = node->GetOpcode() == IR::Opcode::SelectU64 ? 1 : 0;
            const size_t count = node->NumArgs();
            std::optional<StorageBufferAddr> agreed;
            for (size_t i = start_idx; i < count; ++i) {
                const ResolveResult br =
                    self(self, node->Arg(i), bias, cache, on_stack, steps, allow_u32_ptr);
                if (br.status == ResolveStatus::Failed) {
                    return {};
                }
                if (br.status == ResolveStatus::Resolved) {
                    if (!agreed) {
                        agreed = br.addr;
                    } else if (*agreed != br.addr) {
                        return {};
                    }
                }
            }
            return agreed ? ResolveResult{ResolveStatus::Resolved, *agreed}
                          : ResolveResult{ResolveStatus::Cycle};
        }
        case IR::Opcode::ConvertU64U32: {
            if (!allow_u32_ptr) {
                return {};
            }
            const auto found = cached_track(IR::U32{node->Arg(0)}, bias, cache);
            return found ? ResolveResult{ResolveStatus::Resolved, *found} : ResolveResult{};
        }
        case IR::Opcode::BitCastU64F64: {
            return self(self, node->Arg(0), bias, cache, on_stack, steps, allow_u32_ptr);
        }
        case IR::Opcode::ShiftLeftLogical64: {
            if (node->Arg(1).IsImmediate() && node->Arg(1).U64() == 0ULL) {
                return self(self, node->Arg(0), bias, cache, on_stack, steps, allow_u32_ptr);
            }
            return {};
        }
        case IR::Opcode::IMul32: {
            if (!allow_u32_ptr) {
                return {};
            }
            if (node->Arg(0).IsImmediate()) {
                const auto found = cached_track(IR::U32{node->Arg(1)}, bias, cache);
                return found ? ResolveResult{ResolveStatus::Resolved, *found} : ResolveResult{};
            }
            if (node->Arg(1).IsImmediate()) {
                const auto found = cached_track(IR::U32{node->Arg(0)}, bias, cache);
                return found ? ResolveResult{ResolveStatus::Resolved, *found} : ResolveResult{};
            }
            return {};
        }
        case IR::Opcode::PackUint2x32: {
            auto resolve_u32x2 = [&](auto& u_self, const IR::Value& vec_val) -> ResolveResult {
                if (vec_val.IsImmediate() || steps >= kMaxAddrTrackSteps) {
                    return {};
                }
                const IR::Inst* const vec_inst{vec_val.InstRecursive()};
                if (!vec_inst) {
                    return {};
                }
                if (std::ranges::find(on_stack, vec_inst) != on_stack.end()) {
                    return {.status = ResolveStatus::Cycle};
                }
                ++steps;
                on_stack.push_back(vec_inst);
                PopGuard vec_pop{on_stack};
                if (vec_inst->GetOpcode() == IR::Opcode::GetCbufU32x2) {
                    const auto found = cached_track(vec_val, bias, cache);
                    return found ? ResolveResult{ResolveStatus::Resolved, *found} : ResolveResult{};
                }
                if (vec_inst->GetOpcode() == IR::Opcode::CompositeConstructU32x2) {
                    const IR::Value hi_val{vec_inst->Arg(1)};
                    if (!allow_u32_ptr && hi_val.IsImmediate() && hi_val.U32() == 0U) {
                        return {};
                    }
                    const auto found = cached_track(IR::U32{vec_inst->Arg(0)}, bias, cache);
                    return found ? ResolveResult{ResolveStatus::Resolved, *found} : ResolveResult{};
                }
                if (vec_inst->GetOpcode() == IR::Opcode::UnpackUint2x32) {
                    return self(self, vec_inst->Arg(0), bias, cache, on_stack, steps,
                                allow_u32_ptr);
                }
                if (vec_inst->GetOpcode() == IR::Opcode::CompositeInsertU32x2) {
                    if (!vec_inst->Arg(2).IsImmediate()) {
                        return {};
                    }
                    const u32 elem{vec_inst->Arg(2).U32()};
                    if (elem == 0) {
                        const auto found = cached_track(IR::U32{vec_inst->Arg(1)}, bias, cache);
                        return found ? ResolveResult{ResolveStatus::Resolved, *found}
                                     : ResolveResult{};
                    }
                    if (elem == 1) {
                        return u_self(u_self, vec_inst->Arg(0));
                    }
                    return {};
                }
                if (vec_inst->GetOpcode() == IR::Opcode::Phi) {
                    std::optional<StorageBufferAddr> agreed;
                    for (size_t i = 0; i < vec_inst->NumArgs(); ++i) {
                        const ResolveResult br = u_self(u_self, vec_inst->Arg(i));
                        if (br.status == ResolveStatus::Failed) {
                            return {};
                        }
                        if (br.status == ResolveStatus::Resolved) {
                            if (!agreed) {
                                agreed = br.addr;
                            } else if (*agreed != br.addr) {
                                return {};
                            }
                        }
                    }
                    return agreed ? ResolveResult{ResolveStatus::Resolved, *agreed}
                                  : ResolveResult{ResolveStatus::Cycle};
                }
                return {};
            };
            return resolve_u32x2(resolve_u32x2, node->Arg(0));
        }
        case IR::Opcode::GetCbufU32x2: {
            const auto found = cached_track(value, bias, cache);
            return found ? ResolveResult{ResolveStatus::Resolved, *found} : ResolveResult{};
        }
        case IR::Opcode::CompositeInsertU32x2: {
            if (!node->Arg(2).IsImmediate()) {
                return {};
            }
            const u32 elem{node->Arg(2).U32()};
            if (elem == 0) {
                const auto found = cached_track(IR::U32{node->Arg(1)}, bias, cache);
                return found ? ResolveResult{ResolveStatus::Resolved, *found} : ResolveResult{};
            }
            if (elem == 1) {
                return self(self, node->Arg(0), bias, cache, on_stack, steps, allow_u32_ptr);
            }
            return {};
        }
        case IR::Opcode::UnpackUint2x32: {
            return self(self, node->Arg(0), bias, cache, on_stack, steps, allow_u32_ptr);
        }
        case IR::Opcode::CompositeConstructU32x2: {
            const auto found = cached_track(IR::U32{node->Arg(0)}, bias, cache);
            return found ? ResolveResult{ResolveStatus::Resolved, *found} : ResolveResult{};
        }
        default:
            return {};
        }
    };
    auto resolve_with_bias = [&](const Bias* bias, auto& cache) -> std::optional<StorageBufferAddr> {
        boost::container::small_vector<const IR::Inst*, 64> on_stack;
        size_t steps = 0;
        const ResolveResult res =
            resolve_expr(resolve_expr, addr, bias, cache, on_stack, steps, true);
        if (res.status == ResolveStatus::Resolved) {
            return res.addr;
        }
        return std::nullopt;
    };
    std::optional<StorageBufferAddr> storage_buffer{resolve_with_bias(&nvn_bias, info.biased_tracks)};
    if (!storage_buffer) {
        // If it fails, track without a bias
        storage_buffer = resolve_with_bias(nullptr, info.unbiased_tracks);
        if (!storage_buffer) {
            // If that also fails, use NVN fallbacks
            LOG_WARNING(Shader, "Storage buffer failed to track, using global memory fallbacks");
            return;
        }
        LOG_DEBUG(Shader, "Storage buffer tracked without bias, index {} offset {}",
                    storage_buffer->index, storage_buffer->offset);
    }
    // Collect storage buffer and the instruction
    if (IsGlobalMemoryWrite(inst)) {
        info.writes.insert(*storage_buffer);
    }
    info.set.insert(*storage_buffer);
    info.to_replace.push_back(StorageInst{
        .storage_buffer{*storage_buffer},
        .inst = &inst,
        .block = &block,
    });
}

/// Returns the offset in indices (not bytes) for an equivalent storage instruction
IR::U32 StorageOffset(IR::Block& block, IR::Inst& inst, StorageBufferAddr buffer, u32 alignment) {
    IR::IREmitter ir{block, IR::Block::InstructionList::s_iterator_to(inst)};
    IR::U32 offset;
    if (const std::optional<LowAddrInfo> low_addr{TrackLowAddress(&inst)};
        low_addr && low_addr->exact_low_addr) {
        offset = low_addr->value;
        if (low_addr->imm_offset != 0) {
            offset = ir.IAdd(offset, ir.Imm32(low_addr->imm_offset));
        }
    } else {
        offset = ir.UConvert(32, IR::U64{inst.Arg(0)});
    }
    // Subtract the least significant 32 bits from the guest offset. The result is the storage
    // buffer offset in bytes.
    IR::U32 low_cbuf{ir.GetCbuf(ir.Imm32(buffer.index), ir.Imm32(buffer.offset))};

    // Align the offset base to match the host alignment requirements
    low_cbuf = ir.BitwiseAnd(low_cbuf, ir.Imm32(~(alignment - 1U)));
    return ir.ISub(offset, low_cbuf);
}

/// Replace a global memory load instruction with its storage buffer equivalent
void ReplaceLoad(IR::Block& block, IR::Inst& inst, const IR::U32& storage_index,
                 const IR::U32& offset) {
    const IR::Opcode new_opcode{GlobalToStorage(inst.GetOpcode())};
    const auto it{IR::Block::InstructionList::s_iterator_to(inst)};
    const IR::Value value{&*block.PrependNewInst(it, new_opcode, {storage_index, offset})};
    inst.ReplaceUsesWith(value);
}

/// Replace a global memory write instruction with its storage buffer equivalent
void ReplaceWrite(IR::Block& block, IR::Inst& inst, const IR::U32& storage_index,
                  const IR::U32& offset) {
    const IR::Opcode new_opcode{GlobalToStorage(inst.GetOpcode())};
    const auto it{IR::Block::InstructionList::s_iterator_to(inst)};
    block.PrependNewInst(it, new_opcode, {storage_index, offset, inst.Arg(1)});
    inst.Invalidate();
}

/// Replace an atomic operation on global memory instruction with its storage buffer equivalent
void ReplaceAtomic(IR::Block& block, IR::Inst& inst, const IR::U32& storage_index,
                   const IR::U32& offset) {
    const IR::Opcode new_opcode{GlobalToStorage(inst.GetOpcode())};
    const auto it{IR::Block::InstructionList::s_iterator_to(inst)};
    const IR::Value value{
        &*block.PrependNewInst(it, new_opcode, {storage_index, offset, inst.Arg(1)})};
    inst.ReplaceUsesWith(value);
}

/// Replace a global memory instruction with its storage buffer equivalent
void Replace(IR::Block& block, IR::Inst& inst, const IR::U32& storage_index,
             const IR::U32& offset) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::LoadGlobalS8:
    case IR::Opcode::LoadGlobalU8:
    case IR::Opcode::LoadGlobalS16:
    case IR::Opcode::LoadGlobalU16:
    case IR::Opcode::LoadGlobal32:
    case IR::Opcode::LoadGlobal64:
    case IR::Opcode::LoadGlobal128:
        return ReplaceLoad(block, inst, storage_index, offset);
    case IR::Opcode::WriteGlobalS8:
    case IR::Opcode::WriteGlobalU8:
    case IR::Opcode::WriteGlobalS16:
    case IR::Opcode::WriteGlobalU16:
    case IR::Opcode::WriteGlobal32:
    case IR::Opcode::WriteGlobal64:
    case IR::Opcode::WriteGlobal128:
        return ReplaceWrite(block, inst, storage_index, offset);
    case IR::Opcode::GlobalAtomicIAdd32:
    case IR::Opcode::GlobalAtomicSMin32:
    case IR::Opcode::GlobalAtomicUMin32:
    case IR::Opcode::GlobalAtomicSMax32:
    case IR::Opcode::GlobalAtomicUMax32:
    case IR::Opcode::GlobalAtomicInc32:
    case IR::Opcode::GlobalAtomicDec32:
    case IR::Opcode::GlobalAtomicAnd32:
    case IR::Opcode::GlobalAtomicOr32:
    case IR::Opcode::GlobalAtomicXor32:
    case IR::Opcode::GlobalAtomicExchange32:
    case IR::Opcode::GlobalAtomicIAdd64:
    case IR::Opcode::GlobalAtomicSMin64:
    case IR::Opcode::GlobalAtomicUMin64:
    case IR::Opcode::GlobalAtomicSMax64:
    case IR::Opcode::GlobalAtomicUMax64:
    case IR::Opcode::GlobalAtomicAnd64:
    case IR::Opcode::GlobalAtomicOr64:
    case IR::Opcode::GlobalAtomicXor64:
    case IR::Opcode::GlobalAtomicExchange64:
    case IR::Opcode::GlobalAtomicIAdd32x2:
    case IR::Opcode::GlobalAtomicSMin32x2:
    case IR::Opcode::GlobalAtomicUMin32x2:
    case IR::Opcode::GlobalAtomicSMax32x2:
    case IR::Opcode::GlobalAtomicUMax32x2:
    case IR::Opcode::GlobalAtomicAnd32x2:
    case IR::Opcode::GlobalAtomicOr32x2:
    case IR::Opcode::GlobalAtomicXor32x2:
    case IR::Opcode::GlobalAtomicExchange32x2:
    case IR::Opcode::GlobalAtomicAddF32:
    case IR::Opcode::GlobalAtomicAddF16x2:
    case IR::Opcode::GlobalAtomicAddF32x2:
    case IR::Opcode::GlobalAtomicMinF16x2:
    case IR::Opcode::GlobalAtomicMinF32x2:
    case IR::Opcode::GlobalAtomicMaxF16x2:
    case IR::Opcode::GlobalAtomicMaxF32x2:
        return ReplaceAtomic(block, inst, storage_index, offset);
    default:
        throw InvalidArgument("Invalid global memory opcode {}", inst.GetOpcode());
    }
}

void GlobalMemoryToStorageBufferPass(IR::Program& program, const HostTranslateInfo& host_info) {
    StorageInfo info;
    for (IR::Block* const block : program.post_order_blocks) {
        for (IR::Inst& inst : block->Instructions()) {
            if (!IsGlobalMemory(inst)) {
                continue;
            }
            CollectStorageBuffers(*block, inst, info);
        }
    }
    for (const StorageBufferAddr& storage_buffer : info.set) {
        program.info.storage_buffers_descriptors.push_back({
            .cbuf_index = storage_buffer.index,
            .cbuf_offset = storage_buffer.offset,
            .count = 1,
            .is_written = info.writes.contains(storage_buffer),
        });
    }
    for (const StorageInst& storage_inst : info.to_replace) {
        const StorageBufferAddr storage_buffer{storage_inst.storage_buffer};
        const auto it{info.set.find(storage_inst.storage_buffer)};
        const IR::U32 index{IR::Value{static_cast<u32>(info.set.index_of(it))}};
        IR::Block* const block{storage_inst.block};
        IR::Inst* const inst{storage_inst.inst};
        const IR::U32 offset{
            StorageOffset(*block, *inst, storage_buffer, u32(host_info.min_ssbo_alignment))};
        Replace(*block, *inst, index, offset);
    }
}
} // namespace MaxwellLegacy

void GlobalMemoryToStorageBufferPass(Environment& env, IR::Program& program,
                                     const HostTranslateInfo& host_info) {
    if (!env.IsNativeProgram()) {
        MaxwellLegacy::GlobalMemoryToStorageBufferPass(program, host_info);
        return;
    }
    const bool has_global_memory =
        std::ranges::any_of(program.post_order_blocks, [](const auto* block) {
            return std::ranges::any_of(block->Instructions(), IsGlobalMemory);
        });
    if (!has_global_memory) {
        return;
    }
    const size_t max_ssbos{StorageBufferLimit(host_info)};
    TrackingConditions conditions{program};
    StorageInfo info;
    // Without 64-bit integers the backend cannot route global accesses among bound buffers.
    info.bind_competing_loaded = host_info.support_int64;
    info.iterator_words = CollectIteratorWords(program);
    info.atomic_pointers = CollectAtomicPointers(program);
    const auto collect = [&] {
        for (IR::Block* const block : program.post_order_blocks) {
            for (IR::Inst& inst : block->Instructions()) {
                if (!IsGlobalMemory(inst)) {
                    continue;
                }
                conditions.current = block;
                const bool bound{CollectStorageBuffers(*block, inst, info, env, conditions)};
                info.untracked_writes |= !bound && IsGlobalMemoryWrite(inst);
            }
        }
    };
    collect();
    if (info.competing_loaded_bound && info.set.size() > max_ssbos) {
        // Not enough bindings for the loaded pointers that compete with paired ones: keep the
        // pairs, as if no loaded pointer competed.
        StorageInfo paired;
        paired.iterator_words = std::move(info.iterator_words);
        paired.atomic_pointers = std::move(info.atomic_pointers);
        paired.bind_competing_loaded = false;
        info = std::move(paired);
        collect();
    }
    if (info.tables_seen && info.set.size() < max_ssbos) {
        // Again with pointer table entries, in the bindings the first pass left free.
        StorageInfo with_tables;
        with_tables.iterator_words = info.iterator_words;
        with_tables.atomic_pointers = info.atomic_pointers;
        with_tables.bind_competing_loaded = info.bind_competing_loaded;
        with_tables.tables_enabled = true;
        with_tables.table_budget = max_ssbos - info.set.size();
        with_tables.counted = info.set;
        std::swap(info, with_tables);
        collect();
        if (info.set.size() > max_ssbos) {
            // Never more storage buffers than a stage binds: without the table entries, then.
            info = std::move(with_tables);
        }
    }
    if (info.set.size() > max_ssbos) {
        // Binding only some of them would drop the accesses through the others.
        throw NotImplementedException("Binding {} storage buffers to a stage that binds {}",
                                      info.set.size(), max_ssbos);
    }
    program.info.native_global_bounds |= info.native_runtime_bounds;
    // Store extents, before the accesses are rebased (the analysis reads the guest addresses).
    // None while a store stays global: the backend routes it to the descriptor whose pointer is the
    // closest one at or below the address, which need not be one of the store's candidates.
    std::map<StorageBufferAddr, StorageWriteExtent> extents;
    if (!info.untracked_writes && info.unbounded_writes.empty()) {
        std::map<StorageBufferAddr, StoreExtentAnalysis> analyses;
        for (const StorageInst& storage_inst : info.to_replace) {
            if (!IsGlobalMemoryWrite(*storage_inst.inst) ||
                info.unbounded_writes.contains(storage_inst.storage_buffer)) {
                continue;
            }
            auto analysis{analyses.find(storage_inst.storage_buffer)};
            if (analysis == analyses.end()) {
                analysis = analyses
                               .emplace(storage_inst.storage_buffer,
                                        StoreExtentAnalysis{storage_inst.storage_buffer,
                                                            program.workgroup_size})
                               .first;
                // An empty bounded extent, widened by every store
                extents.emplace(storage_inst.storage_buffer, StorageWriteExtent{.bounded = true});
            }
            analysis->second.AddStore(*storage_inst.inst, extents[storage_inst.storage_buffer]);
        }
    }
    for (const StorageBufferAddr& storage_buffer : info.set) {
        const bool is_written{info.writes.contains(storage_buffer)};
        const auto extent{extents.find(storage_buffer)};
        program.info.storage_buffers_descriptors.push_back({
            .cbuf_index = storage_buffer.index,
            .cbuf_offset = storage_buffer.offset,
            .count = 1,
            .is_written = is_written,
            .indirect_offset = storage_buffer.indirect,
            .write_extent = is_written && extent != extents.end() ? extent->second
                                                                  : StorageWriteExtent{},
        });
    }
#if 0
    std::map<std::vector<u32>, u32> route_indices;
    for (RoutedAccess& routed : info.routed) {
        // A dynamic index can reach slots past those searched, bound for other accesses
        for (const PointerArray& array : routed.arrays) {
            for (const StorageBufferAddr& buffer : info.set) {
                if (buffer.index == array.first.index && buffer.indirect == array.first.indirect &&
                    buffer.offset >= array.first.offset &&
                    (buffer.offset - array.first.offset) % array.stride == 0) {
                    routed.buffers.insert(buffer);
                }
            }
        }
        if (routed.buffers.size() == info.set.size()) {
            continue;
        }
        std::vector<u32> buffers;
        for (const StorageBufferAddr& buffer : routed.buffers) {
            buffers.push_back(static_cast<u32>(info.set.index_of(info.set.find(buffer))));
        }
        const auto [route, inserted] = route_indices.try_emplace(
            buffers, static_cast<u32>(program.global_memory_routes.size()));
        if (inserted) {
            program.global_memory_routes.push_back(std::move(buffers));
        }
        program.global_memory_route.emplace(routed.inst, route->second);
    }
#endif
    for (const StorageInst& storage_inst : info.to_replace) {
        const StorageBufferAddr storage_buffer{storage_inst.storage_buffer};
        const auto it{info.set.find(storage_inst.storage_buffer)};
        const IR::U32 index{IR::Value{static_cast<u32>(info.set.index_of(it))}};
        IR::Block* const block{storage_inst.block};
        IR::Inst* const inst{storage_inst.inst};
        const IR::U32 offset{
            StorageOffset(*block, *inst, storage_buffer, u32(host_info.min_ssbo_alignment))};
        Replace(*block, *inst, index, offset);
    }
}

size_t StorageBufferLimit(const HostTranslateInfo& host_info) {
    size_t limit{Info::MAX_SSBOS};
    for (const u32 device_limit : {host_info.max_per_stage_descriptor_storage_buffers,
                                   host_info.max_descriptor_set_storage_buffers}) {
        if (device_limit != 0) {
            limit = (std::min)(limit, size_t{device_limit});
        }
    }
    return limit;
}

std::vector<u32> JoinStorageInfo(Info& base, Info& source, size_t limit) {
    base.native_global_bounds |= source.native_global_bounds;
    auto& descriptors = base.storage_buffers_descriptors;
    std::vector<u32> bindings;
    for (auto& desc : source.storage_buffers_descriptors) {
        auto it{std::ranges::find_if(descriptors, [&desc](const auto& existing) {
            return desc.cbuf_index == existing.cbuf_index &&
                   desc.cbuf_offset == existing.cbuf_offset && desc.count == existing.count &&
                   desc.indirect_offset == existing.indirect_offset;
        })};
        if (it != descriptors.end()) {
            if (desc.is_written) {
                if (it->is_written) {
                    MergeStorageWriteExtent(it->write_extent, desc.write_extent);
                } else {
                    it->write_extent = desc.write_extent;
                }
            }
            it->is_written |= desc.is_written;
            bindings.push_back(static_cast<u32>(it - descriptors.begin()));
            continue;
        }
        if (descriptors.size() >= limit) {
            throw NotImplementedException("Binding {} storage buffers to a stage that binds {}",
                                          descriptors.size() + 1, limit);
        }
        bindings.push_back(static_cast<u32>(descriptors.size()));
        descriptors.push_back(desc);
    }
    return bindings;
}

void RemapStorageBindings(IR::Program& program, std::span<const u32> bindings) {
    for (IR::Block* const block : program.post_order_blocks) {
        for (IR::Inst& inst : block->Instructions()) {
            // Each takes the binding as its first argument (see GlobalToStorage and Replace).
            switch (inst.GetOpcode()) {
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
            case IR::Opcode::StorageAtomicIAdd32:
            case IR::Opcode::StorageAtomicSMin32:
            case IR::Opcode::StorageAtomicUMin32:
            case IR::Opcode::StorageAtomicSMax32:
            case IR::Opcode::StorageAtomicUMax32:
            case IR::Opcode::StorageAtomicInc32:
            case IR::Opcode::StorageAtomicDec32:
            case IR::Opcode::StorageAtomicAnd32:
            case IR::Opcode::StorageAtomicOr32:
            case IR::Opcode::StorageAtomicXor32:
            case IR::Opcode::StorageAtomicExchange32:
                    case IR::Opcode::StorageAtomicIAdd64:
            case IR::Opcode::StorageAtomicSMin64:
            case IR::Opcode::StorageAtomicUMin64:
            case IR::Opcode::StorageAtomicSMax64:
            case IR::Opcode::StorageAtomicUMax64:
            case IR::Opcode::StorageAtomicAnd64:
            case IR::Opcode::StorageAtomicOr64:
            case IR::Opcode::StorageAtomicXor64:
            case IR::Opcode::StorageAtomicExchange64:
            case IR::Opcode::StorageAtomicIAdd32x2:
            case IR::Opcode::StorageAtomicSMin32x2:
            case IR::Opcode::StorageAtomicUMin32x2:
            case IR::Opcode::StorageAtomicSMax32x2:
            case IR::Opcode::StorageAtomicUMax32x2:
            case IR::Opcode::StorageAtomicAnd32x2:
            case IR::Opcode::StorageAtomicOr32x2:
            case IR::Opcode::StorageAtomicXor32x2:
            case IR::Opcode::StorageAtomicExchange32x2:
            case IR::Opcode::StorageAtomicAddF32:
            case IR::Opcode::StorageAtomicAddF16x2:
            case IR::Opcode::StorageAtomicAddF32x2:
            case IR::Opcode::StorageAtomicMinF16x2:
            case IR::Opcode::StorageAtomicMinF32x2:
            case IR::Opcode::StorageAtomicMaxF16x2:
            case IR::Opcode::StorageAtomicMaxF32x2:
                break;
            default:
                continue;
            }
            const IR::Value binding{inst.Arg(0)};
            if (binding.IsImmediate() && binding.U32() < bindings.size()) {
                inst.SetArg(0, IR::Value{bindings[binding.U32()]});
            }
        }
    }
}

void JoinStorageInfo(Info& base, Info& source) {
    (void)JoinStorageInfo(base, source, Info::MAX_SSBOS);
}

} // namespace Shader::Optimization
