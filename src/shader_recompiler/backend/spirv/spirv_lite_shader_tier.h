// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sirit/sirit.h>

namespace Shader::IR {
class Inst;
}

namespace Shader::Backend::SPIRV {

class EmitContext;

/// Lite Shader Tier: enables RelaxedPrecision strictly on fragment color-chain math and
/// transcendentals under GPU thermal throttling (zero impact on geometry, UVs, depth, physics).
void SetLiteShaderTierActive(bool enabled) noexcept;
[[nodiscard]] bool IsLiteShaderTierActive() noexcept;

void DecorateLiteFragmentOp(EmitContext& ctx, IR::Inst* inst, Sirit::Id op) noexcept;
void DecorateLiteFragmentTranscendental(EmitContext& ctx, Sirit::Id op) noexcept;

} // namespace Shader::Backend::SPIRV
