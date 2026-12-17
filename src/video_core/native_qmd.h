#include <functional>
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace Tegra {

// Native QMD 3.0 dependency scheduling; nonempty grids require a dispatch backend.
class NativeQmdScheduler {
public:
    std::function<void(std::string_view, std::uint64_t, std::int32_t)> trace;
public:
    using Word = std::uint32_t;
    using Address = std::uint64_t;
    using Descriptor = std::array<Word, 64>;
    struct RejectShaderDispatch { bool operator()(const Descriptor&) const { return false; } };
    template <typename Read, typename Release>
    std::string_view Signal(Address address, Word argument, Read read, Release release) {
        return Signal(address, argument, read, release, RejectShaderDispatch{});
    }
    template <typename Read, typename Release, typename Dispatch>
    std::string_view Signal(Address address, Word argument, Read read, Release release, Dispatch dispatch) {
        struct Pending { Address address; Word action; Word count; };
        std::vector<Pending> pending;
        pending.reserve(64);
        pending.push_back({address, argument & 15, ((argument >> 14) & 0x3ff) + 1});
        constexpr std::size_t MaxQmdChain = 2048;
        for (std::size_t i = 0; i < pending.size(); ++i) {
            const auto request = pending[i];
            if (states.size() >= 4096 && !states.contains(request.address)) return "QMD cache limit";
            auto& state = states[request.address];
            if (request.action == 3 || request.action == 2) {
                if (request.action == 3 || !state.loaded) {
                    if (!read(request.address, state.descriptor)) return "unmapped QMD";
                    const auto& qmd = state.descriptor;
                    if ((qmd[18] & 0xff) != 0x30 || (qmd[4] & 0x100)) return "unsupported QMD version or queue";
                    if constexpr (std::is_same_v<Dispatch, RejectShaderDispatch>) {
                        if (qmd[12] && (qmd[13] & 0xffff) && (qmd[14] & 0xffff))
                            return "native shader dispatch required";
                    }
                    state.dependencies = std::int32_t((qmd[4] >> 14) & 0xffff) + state.deferred;
                    state.deferred = 0;
                    state.loaded = true;
                    state.completed = false;
                }
                state.scheduled = true;
            } else if (request.action == 7 || request.action == 12) {
                const auto delta = request.action == 7 ? -std::int32_t(request.count) : std::int32_t(request.count);
                if (!state.loaded || state.completed) { state.deferred += delta; continue; }
                state.dependencies += delta;
            } else if (request.action == 0 || request.action == 1) {
                continue;
            } else {
                return "unsupported PCAS action";
            }
            if (!state.loaded || !state.scheduled || state.completed || state.dependencies > 0) continue;
            if (state.dependencies < 0) return "QMD dependency underflow";
            // The SDK patches release payloads while a scheduled QMD is
            // waiting for its remaining dependencies. Fetch them at execution.
            if (!read(request.address, state.descriptor)) return "unmapped QMD";
            const auto qmd = state.descriptor;
            if ((qmd[18] & 0xff) != 0x30 || (qmd[4] & 0x100)) return "unsupported QMD version or queue";
            // Ampere QMDV03_00 release slots: RELEASE0 at word 24 (0x60), RELEASE1 at word 52 (0xD0).
            static constexpr std::array<Word, 2> ReleaseSlotBases{24, 52};
            // Validate both release slots before making either visible.
            for (const Word base : ReleaseSlotBases) {
                const Word flags = qmd[base + 1];
                if (!(flags & (1U << 23))) continue;
                const bool add = (flags & (1U << 26)) != 0;
                if ((flags & (0x3bU << 24)) || (flags >> 30) != 1 ||
                    (add && (flags & (7U << 20)))) return "unsupported QMD release format";
                if (add) {
                    if constexpr (!std::is_invocable_r_v<bool, Release, Address, Word, Word>)
                        return "unsupported QMD reduction callback";
                }
            }
            if (qmd[12] && (qmd[13] & 0xffff) && (qmd[14] & 0xffff) && !dispatch(qmd))
                return "native shader dispatch required";
            state.completed = true;
            for (const Word base : ReleaseSlotBases) {
                const Word flags = qmd[base + 1];
                if (!(flags & (1U << 23))) continue;
                const Address destination = (Address{flags & 0x1ffff} << 32) | qmd[base];
                bool released{};
                if constexpr (std::is_invocable_r_v<bool, Release, Address, Word, Word>) {
                    released = release(destination, qmd[base + 2], flags);
                } else {
                    released = release(destination, qmd[base + 2]);
                }
                if (!released) return "unmapped QMD release";
            }
            auto enqueue_dep = [&](Address dep_addr, Word action) -> std::string_view {
                if (action != 4 && action != 3 && action != 1 && action != 2) return "unsupported dependent QMD action";
                if (pending.size() >= MaxQmdChain) return "QMD chain limit";
                const Word mapped = (action == 4) ? 7U : (action == 3) ? 3U : 2U;
                pending.push_back({dep_addr, mapped, 1});
                return {};
            };
            if (qmd[16] & 1) {
                if (auto err = enqueue_dep(Address{qmd[15]} << 8, (qmd[16] >> 1) & 7); !err.empty()) return err;
            }
            // S2-GPU-09: Support second dependent QMD fan-out (QMDV03_00 word 16 bit 5 + word 17).
            if (qmd[16] & (1U << 5)) {
                const Word dep2_action = (qmd[16] >> 6) & 7;
                if (auto err = enqueue_dep(Address{qmd[17]} << 8, dep2_action ? dep2_action : 3U); !err.empty()) return err;
            }
        }
        return {};
    }
private:
    struct State {
        Descriptor descriptor{};
        std::int32_t dependencies{};
        std::int32_t deferred{};
        bool loaded{};
        bool scheduled{};
        bool completed{};
    };
    std::unordered_map<Address, State> states;
};
} // namespace Tegra
