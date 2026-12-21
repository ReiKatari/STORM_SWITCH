// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// This file implements the SSA rewriting algorithm proposed in
//
//      Simple and Efficient Construction of Static Single Assignment Form.
//      Braun M., Buchwald S., Hack S., Leiba R., Mallon C., Zwinkau A. (2013)
//      In: Jhala R., De Bosschere K. (eds)
//      Compiler Construction. CC 2013.
//      Lecture Notes in Computer Science, vol 7791.
//      Springer, Berlin, Heidelberg
//
//      https://link.springer.com/chapter/10.1007/978-3-642-37051-9_6
//

#include <algorithm>
#include <deque>
#include <map>
#include <span>
#include <ankerl/unordered_dense.h>
#include <variant>
#include <vector>

#include <boost/container/small_vector.hpp>

#include "shader_recompiler/frontend/ir/basic_block.h"
#include "shader_recompiler/frontend/ir/opcodes.h"
#include "shader_recompiler/frontend/ir/pred.h"
#include "shader_recompiler/frontend/ir/reg.h"
#include "shader_recompiler/frontend/ir/value.h"
#include "shader_recompiler/ir_opt/passes.h"

namespace Shader::Optimization {
namespace {
struct FlagTag {
    auto operator<=>(const FlagTag&) const noexcept = default;
};
struct ZeroFlagTag : FlagTag {};
struct SignFlagTag : FlagTag {};
struct CarryFlagTag : FlagTag {};
struct OverflowFlagTag : FlagTag {};

struct GotoVariable : FlagTag {
    GotoVariable() = default;
    explicit GotoVariable(u32 index_) : index{index_} {}

    auto operator<=>(const GotoVariable&) const noexcept = default;

    u32 index;
};

struct IndirectBranchVariable {
    auto operator<=>(const IndirectBranchVariable&) const noexcept = default;
};

using Variant = std::variant<IR::Reg, IR::Pred, ZeroFlagTag, SignFlagTag, CarryFlagTag, OverflowFlagTag, GotoVariable, IndirectBranchVariable>;

struct DefTable {
    explicit DefTable(const IR::Program& program) {
        block_indices.reserve(program.blocks.size() + program.post_order_blocks.size());
        for (const IR::Block* block : program.blocks) {
            EnsureBlock(block);
        }
        for (const IR::Block* block : program.post_order_blocks) {
            EnsureBlock(block);
        }
    }

    static constexpr size_t PRIMARY_REG_COUNT = 256;
    static_assert(IR::NUM_REGS >= PRIMARY_REG_COUNT);

    u32 EnsureBlock(const IR::Block* block) {
        const auto [it, inserted] = block_indices.try_emplace(block, static_cast<u32>(num_blocks));
        if (inserted) {
            ++num_blocks;
            reg_values.emplace_back();
            if (!shadow_reg_values.empty()) {
                shadow_reg_values.emplace_back();
            }
            for (auto& pred_vec : preds) {
                pred_vec.emplace_back();
            }
            for (auto& [_, vec] : goto_vars) {
                vec.emplace_back();
            }
            indirect_branch_var.emplace_back();
            zero_flag.emplace_back();
            sign_flag.emplace_back();
            carry_flag.emplace_back();
            overflow_flag.emplace_back();
        }
        return it->second;
    }

    u32 BlockId(const IR::Block* block) {
        if (const auto it = block_indices.find(block); it != block_indices.end()) {
            return it->second;
        }
        return EnsureBlock(block);
    }

    IR::Value Def(IR::Block* block, IR::Reg variable) {
        const size_t idx = IR::RegIndex(variable);
        if (idx < PRIMARY_REG_COUNT) [[likely]] {
            return reg_values[BlockId(block)][idx];
        }
        if (shadow_reg_values.empty()) [[likely]] {
            return {};
        }
        return shadow_reg_values[BlockId(block)][idx - PRIMARY_REG_COUNT];
    }
    void SetDef(IR::Block* block, IR::Reg variable, const IR::Value& value) {
        const size_t idx = IR::RegIndex(variable);
        const u32 block_id = BlockId(block);
        if (idx < PRIMARY_REG_COUNT) [[likely]] {
            reg_values[block_id][idx] = value;
            return;
        }
        if (shadow_reg_values.empty()) [[unlikely]] {
            shadow_reg_values.resize(num_blocks);
        }
        shadow_reg_values[block_id][idx - PRIMARY_REG_COUNT] = value;
    }

    IR::Value Def(IR::Block* block, IR::Pred variable) {
        return preds[IR::PredIndex(variable)][BlockId(block)];
    }
    void SetDef(IR::Block* block, IR::Pred variable, const IR::Value& value) {
        preds[IR::PredIndex(variable)][BlockId(block)] = value;
    }

    IR::Value Def(IR::Block* block, GotoVariable variable) {
        auto& vec = goto_vars[variable.index];
        if (vec.size() < num_blocks) {
            vec.resize(num_blocks);
        }
        return vec[BlockId(block)];
    }
    void SetDef(IR::Block* block, GotoVariable variable, const IR::Value& value) {
        auto& vec = goto_vars[variable.index];
        if (vec.size() < num_blocks) {
            vec.resize(num_blocks);
        }
        vec[BlockId(block)] = value;
    }

    IR::Value Def(IR::Block* block, IndirectBranchVariable) {
        return indirect_branch_var[BlockId(block)];
    }
    void SetDef(IR::Block* block, IndirectBranchVariable, const IR::Value& value) {
        indirect_branch_var[BlockId(block)] = value;
    }

    IR::Value Def(IR::Block* block, ZeroFlagTag) {
        return zero_flag[BlockId(block)];
    }
    void SetDef(IR::Block* block, ZeroFlagTag, const IR::Value& value) {
        zero_flag[BlockId(block)] = value;
    }

    IR::Value Def(IR::Block* block, SignFlagTag) {
        return sign_flag[BlockId(block)];
    }
    void SetDef(IR::Block* block, SignFlagTag, const IR::Value& value) {
        sign_flag[BlockId(block)] = value;
    }

    IR::Value Def(IR::Block* block, CarryFlagTag) {
        return carry_flag[BlockId(block)];
    }
    void SetDef(IR::Block* block, CarryFlagTag, const IR::Value& value) {
        carry_flag[BlockId(block)] = value;
    }

    IR::Value Def(IR::Block* block, OverflowFlagTag) {
        return overflow_flag[BlockId(block)];
    }
    void SetDef(IR::Block* block, OverflowFlagTag, const IR::Value& value) {
        overflow_flag[BlockId(block)] = value;
    }

    ankerl::unordered_dense::map<const IR::Block*, u32> block_indices;
    size_t num_blocks{};
    std::vector<std::array<IR::Value, PRIMARY_REG_COUNT>> reg_values;
    std::vector<std::array<IR::Value, IR::NUM_REGS - PRIMARY_REG_COUNT>> shadow_reg_values;
    std::array<std::vector<IR::Value>, IR::NUM_USER_PREDS> preds;
    ankerl::unordered_dense::map<u32, std::vector<IR::Value>> goto_vars;
    std::vector<IR::Value> indirect_branch_var;
    std::vector<IR::Value> zero_flag;
    std::vector<IR::Value> sign_flag;
    std::vector<IR::Value> carry_flag;
    std::vector<IR::Value> overflow_flag;
};

IR::Opcode UndefOpcode(IR::Reg) noexcept {
    return IR::Opcode::UndefU32;
}

IR::Opcode UndefOpcode(IR::Pred) noexcept {
    return IR::Opcode::UndefU1;
}

IR::Opcode UndefOpcode(const FlagTag&) noexcept {
    return IR::Opcode::UndefU1;
}

IR::Opcode UndefOpcode(IndirectBranchVariable) noexcept {
    return IR::Opcode::UndefU32;
}

enum class Status {
    Start,
    SetValue,
    PreparePhiArgument,
    PushPhiArgument,
};

struct ReadState {
    ReadState(IR::Block* block_) : block{block_} {}
    ReadState() = default;

    IR::Block* block{};
    IR::Value result{};
    IR::Inst* phi{};
    IR::Block* const* pred_it{};
    IR::Block* const* pred_end{};
    Status pc{Status::Start};
};

class Pass {
public:
    explicit Pass(const IR::Program& program)
        : current_def{program}, incomplete_phis(current_def.num_blocks) {
        read_stack.reserve(16);
    }

    template <typename Type>
    void WriteVariable(Type variable, IR::Block* block, const IR::Value& value) {
        current_def.SetDef(block, variable, value);
    }

    template <typename Type>
    IR::Value ReadVariable(Type variable, IR::Block* root_block) {
        // Block-local fast path: avoids stack manipulation/allocation for ~90% of SSA reads.
        if (const IR::Value local_def = current_def.Def(root_block, variable);
            !local_def.IsEmpty()) [[likely]] {
            return local_def;
        }
        auto& stack = read_stack;
        stack.clear();
        stack.emplace_back(nullptr);
        stack.emplace_back(root_block);
        const auto prepare_phi_operand{[&] {
            if (stack.back().pred_it == stack.back().pred_end) {
                IR::Inst* const phi{stack.back().phi};
                IR::Block* const block{stack.back().block};
                const IR::Value result{TryRemoveTrivialPhi(*phi, block, UndefOpcode(variable))};
                stack.pop_back();
                stack.back().result = result;
                WriteVariable(variable, block, result);
            } else {
                IR::Block* const imm_pred{*stack.back().pred_it};
                stack.back().pc = Status::PushPhiArgument;
                stack.emplace_back(imm_pred);
            }
        }};
        do {
            IR::Block* const block{stack.back().block};
            switch (stack.back().pc) {
            case Status::Start: {
                if (const IR::Value def = current_def.Def(block, variable); !def.IsEmpty()) {
                    stack.back().result = def;
                } else if (!block->IsSsaSealed()) {
                    // Incomplete CFG
                    const IR::Opcode undef_op = UndefOpcode(variable);
                    IR::Inst* phi{&*block->PrependNewInst(block->begin(), IR::Opcode::Phi)};
                    phi->SetFlags(IR::TypeOf(undef_op));
                    phi_metadata.emplace(phi, PhiMeta{block, undef_op});

                    const u32 block_id = current_def.BlockId(block);
                    if (block_id >= incomplete_phis.size()) {
                        incomplete_phis.resize(block_id + 1);
                    }
                    auto& list = incomplete_phis[block_id];
                    auto it = std::ranges::find_if(list, [&](const auto& entry) {
                        return entry.first == Variant{variable};
                    });
                    if (it != list.end()) {
                        it->second = phi;
                    } else {
                        list.emplace_back(variable, phi);
                    }
                    stack.back().result = IR::Value{&*phi};
                } else if (const std::span imm_preds = block->ImmPredecessors();
                           imm_preds.size() == 1) {
                    // Optimize the common case of one predecessor: no phi needed
                    stack.back().pc = Status::SetValue;
                    stack.emplace_back(imm_preds.front());
                    break;
                } else {
                    // Break potential cycles with operandless phi
                    const IR::Opcode undef_op = UndefOpcode(variable);
                    IR::Inst* const phi{&*block->PrependNewInst(block->begin(), IR::Opcode::Phi)};
                    phi->SetFlags(IR::TypeOf(undef_op));
                    phi_metadata.emplace(phi, PhiMeta{block, undef_op});

                    WriteVariable(variable, block, IR::Value{phi});

                    stack.back().phi = phi;
                    stack.back().pred_it = imm_preds.data();
                    stack.back().pred_end = imm_preds.data() + imm_preds.size();
                    prepare_phi_operand();
                    break;
                }
            }
                [[fallthrough]];
            case Status::SetValue: {
                const IR::Value result{stack.back().result};
                WriteVariable(variable, block, result);
                stack.pop_back();
                stack.back().result = result;
                break;
            }
            case Status::PushPhiArgument: {
                IR::Inst* const phi{stack.back().phi};
                AddPhiOperandTracked(*phi, *stack.back().pred_it, stack.back().result);
                ++stack.back().pred_it;
            }
                [[fallthrough]];
            case Status::PreparePhiArgument:
                prepare_phi_operand();
                break;
            }
        } while (stack.size() > 1);
        return stack.back().result;
    }

    void SealBlock(IR::Block* block) {
        const u32 block_id = current_def.BlockId(block);
        while (block_id < incomplete_phis.size() && !incomplete_phis[block_id].empty()) {
            auto phis = std::move(incomplete_phis[block_id]);
            incomplete_phis[block_id].clear();
            for (auto& pair : phis) {
                auto& variant{pair.first};
                auto& phi{pair.second};
                std::visit([&](auto& variable) { AddPhiOperands(variable, *phi, block); }, variant);
            }
        }
        block->SsaSeal();
    }

private:
    struct PhiMeta {
        IR::Block* block{};
        IR::Opcode undef_opcode{};
    };

    void AddPhiOperandTracked(IR::Inst& phi, IR::Block* pred, const IR::Value& value) {
        phi.AddPhiOperand(pred, value);
        const IR::Value resolved = value.Resolve();
        if (!resolved.IsImmediate()) {
            IR::Inst* const target = resolved.Inst();
            if (target->GetOpcode() == IR::Opcode::Phi && target != &phi) {
                phi_users[target].push_back(&phi);
            }
        }
    }

    template <typename Type>
    IR::Value AddPhiOperands(Type variable, IR::Inst& phi, IR::Block* block) {
        for (IR::Block* const imm_pred : block->ImmPredecessors()) {
            AddPhiOperandTracked(phi, imm_pred, ReadVariable(variable, imm_pred));
        }
        return TryRemoveTrivialPhi(phi, block, UndefOpcode(variable));
    }

    IR::Value RemoveSingleTrivialPhi(IR::Inst& phi, IR::Block* block, IR::Opcode undef_opcode,
                                      bool& removed) {
        removed = false;
        if (phi.GetOpcode() != IR::Opcode::Phi) {
            return IR::Value{&phi}.Resolve();
        }
        IR::Value same;
        const size_t num_args{phi.NumArgs()};
        for (size_t arg_index = 0; arg_index < num_args; ++arg_index) {
            const IR::Value& op{phi.Arg(arg_index)};
            if (op.Resolve() == same.Resolve() || op.Resolve() == IR::Value{&phi}) {
                // Unique value or self-reference
                continue;
            }
            if (!same.IsEmpty()) {
                // The phi merges at least two values: not trivial
                return IR::Value{&phi};
            }
            same = op;
        }
        // Remove the phi node from the block, it will be reinserted
        IR::Block::InstructionList& list{block->Instructions()};
        list.erase(IR::Block::InstructionList::s_iterator_to(phi));

        // Find the first non-phi instruction and use it as an insertion point
        IR::Block::iterator reinsert_point{std::ranges::find_if_not(list, IR::IsPhi)};
        if (same.IsEmpty()) {
            // The phi is unreachable or in the start block
            // Insert an undefined instruction and make it the phi node replacement
            // The "phi" node reinsertion point is specified after this instruction
            reinsert_point = block->PrependNewInst(reinsert_point, undef_opcode);
            same = IR::Value{&*reinsert_point};
            ++reinsert_point;
        }
        // Reinsert the phi node and reroute all its uses to the "same" value
        list.insert(reinsert_point, phi);
        phi.ReplaceUsesWith(same);
        removed = true;
        return same;
    }

    IR::Value TryRemoveTrivialPhi(IR::Inst& root_phi, IR::Block* root_block,
                                  IR::Opcode root_undef_opcode) {
        bool removed = false;
        IR::Value root_same = RemoveSingleTrivialPhi(root_phi, root_block, root_undef_opcode, removed);
        if (!removed) {
            return root_same;
        }
        boost::container::small_vector<IR::Inst*, 8> worklist;
        auto enqueue_users = [&](IR::Inst* removed_phi, const IR::Value& replacement) {
            auto users_it = phi_users.find(removed_phi);
            if (users_it == phi_users.end()) {
                return;
            }
            auto users = std::move(users_it->second);
            phi_users.erase(users_it);
            const IR::Value resolved_rep = replacement.Resolve();
            IR::Inst* rep_phi = (!resolved_rep.IsImmediate() &&
                                 resolved_rep.Inst()->GetOpcode() == IR::Opcode::Phi)
                                    ? resolved_rep.Inst()
                                    : nullptr;
            for (IR::Inst* user : users) {
                if (user == removed_phi || user->GetOpcode() != IR::Opcode::Phi) {
                    continue;
                }
                if (rep_phi && rep_phi != user) {
                    phi_users[rep_phi].push_back(user);
                }
                worklist.push_back(user);
            }
        };
        enqueue_users(&root_phi, root_same);
        while (!worklist.empty()) {
            IR::Inst* const user = worklist.back();
            worklist.pop_back();
            if (user->GetOpcode() != IR::Opcode::Phi) {
                continue;
            }
            const auto meta_it = phi_metadata.find(user);
            if (meta_it == phi_metadata.end() || !meta_it->second.block->IsSsaSealed()) {
                continue;
            }
            bool user_removed = false;
            const IR::Value user_same = RemoveSingleTrivialPhi(
                *user, meta_it->second.block, meta_it->second.undef_opcode, user_removed);
            if (user_removed) {
                enqueue_users(user, user_same);
            }
        }
        return root_same.Resolve();
    }

    DefTable current_def;
    std::vector<ReadState> read_stack;
    std::vector<boost::container::small_vector<std::pair<Variant, IR::Inst*>, 4>> incomplete_phis;
    ankerl::unordered_dense::map<const IR::Inst*, PhiMeta> phi_metadata;
    ankerl::unordered_dense::map<const IR::Inst*, boost::container::small_vector<IR::Inst*, 4>>
        phi_users;
};

void VisitInst(Pass& pass, IR::Block* block, IR::Inst& inst) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::SetRegister:
        if (const IR::Reg reg{inst.Arg(0).Reg()}; reg != IR::Reg::RZ) {
            pass.WriteVariable(reg, block, inst.Arg(1));
        }
        break;
    case IR::Opcode::SetPred:
        if (const IR::Pred pred{inst.Arg(0).Pred()}; pred != IR::Pred::PT) {
            pass.WriteVariable(pred, block, inst.Arg(1));
        }
        break;
    case IR::Opcode::SetGotoVariable:
        pass.WriteVariable(GotoVariable{inst.Arg(0).U32()}, block, inst.Arg(1));
        break;
    case IR::Opcode::SetIndirectBranchVariable:
        pass.WriteVariable(IndirectBranchVariable{}, block, inst.Arg(0));
        break;
    case IR::Opcode::SetZFlag:
        pass.WriteVariable(ZeroFlagTag{}, block, inst.Arg(0));
        break;
    case IR::Opcode::SetSFlag:
        pass.WriteVariable(SignFlagTag{}, block, inst.Arg(0));
        break;
    case IR::Opcode::SetCFlag:
        pass.WriteVariable(CarryFlagTag{}, block, inst.Arg(0));
        break;
    case IR::Opcode::SetOFlag:
        pass.WriteVariable(OverflowFlagTag{}, block, inst.Arg(0));
        break;
    case IR::Opcode::GetRegister:
        if (const IR::Reg reg{inst.Arg(0).Reg()}; reg != IR::Reg::RZ) {
            inst.ReplaceUsesWith(pass.ReadVariable(reg, block));
        }
        break;
    case IR::Opcode::GetPred:
        if (const IR::Pred pred{inst.Arg(0).Pred()}; pred != IR::Pred::PT) {
            inst.ReplaceUsesWith(pass.ReadVariable(pred, block));
        }
        break;
    case IR::Opcode::GetGotoVariable:
        inst.ReplaceUsesWith(pass.ReadVariable(GotoVariable{inst.Arg(0).U32()}, block));
        break;
    case IR::Opcode::GetIndirectBranchVariable:
        inst.ReplaceUsesWith(pass.ReadVariable(IndirectBranchVariable{}, block));
        break;
    case IR::Opcode::GetZFlag:
        inst.ReplaceUsesWith(pass.ReadVariable(ZeroFlagTag{}, block));
        break;
    case IR::Opcode::GetSFlag:
        inst.ReplaceUsesWith(pass.ReadVariable(SignFlagTag{}, block));
        break;
    case IR::Opcode::GetCFlag:
        inst.ReplaceUsesWith(pass.ReadVariable(CarryFlagTag{}, block));
        break;
    case IR::Opcode::GetOFlag:
        inst.ReplaceUsesWith(pass.ReadVariable(OverflowFlagTag{}, block));
        break;
    default:
        break;
    }
}

void VisitBlock(Pass& pass, IR::Block* block) {
    for (IR::Inst& inst : block->Instructions()) {
        VisitInst(pass, block, inst);
    }
    pass.SealBlock(block);
}

IR::Type GetConcreteType(IR::Inst* inst) {
    boost::container::small_vector<IR::Inst*, 16> visited;
    std::deque<IR::Inst*> queue;
    visited.push_back(inst);
    queue.push_back(inst);
    while (!queue.empty()) {
        IR::Inst* current = queue.front();
        queue.pop_front();
        const size_t num_args{current->NumArgs()};
        for (size_t i = 0; i < num_args; ++i) {
            const IR::Value resolved{current->Arg(i).Resolve()};
            const auto set_type = resolved.Type();
            if (set_type != IR::Type::Opaque) {
                return set_type;
            }
            if (!resolved.IsImmediate()) {
                IR::Inst* const next_inst{resolved.Inst()};
                if (std::ranges::find(visited, next_inst) == visited.end()) {
                    visited.push_back(next_inst);
                    queue.push_back(next_inst);
                }
            }
        }
    }
    return IR::Type::Opaque;
}
} // Anonymous namespace

void SsaRewritePass(IR::Program& program) {
    Pass pass{program};
    const auto end{program.post_order_blocks.rend()};
    for (auto block = program.post_order_blocks.rbegin(); block != end; ++block) {
        VisitBlock(pass, *block);
    }
    for (auto block = program.post_order_blocks.rbegin(); block != end; ++block) {
        for (IR::Inst& inst : (*block)->Instructions()) {
            if (inst.GetOpcode() == IR::Opcode::Phi) {
                if (inst.Type() == IR::Type::Opaque) {
                    inst.SetFlags(GetConcreteType(&inst));
                }
                inst.OrderPhiArgs();
            }
        }
    }
}

} // namespace Shader::Optimization
