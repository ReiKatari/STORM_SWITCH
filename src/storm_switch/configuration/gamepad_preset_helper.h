// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <functional>

class QLayout;
class QWidget;

namespace GamepadPresetHelper {

/// Attaches a compact 1-click controller auto-detection and preset selector bar
/// (Xbox, DualSense, DualShock 4, Switch Pro, 8BitDo, Flydigi, Bebocool MC500).
void AttachAutoPresetBar(QWidget* host, QLayout* target_layout, size_t player_index,
                         std::function<void()> on_applied);

} // namespace GamepadPresetHelper
