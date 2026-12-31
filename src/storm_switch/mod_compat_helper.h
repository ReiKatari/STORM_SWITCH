// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <vector>

#include "common/common_types.h"

class QLayout;
class QString;
class QWidget;
struct ModEntryInfo;

namespace ModCompatHelper {

/// Checks installed mods against game version and appends mismatch warnings to conflict_warning.
int AnnotateModCompatibility(u64 title_id, const QString& game_version,
                             std::vector<ModEntryInfo>& mods);

/// Attaches 1-click Save Rollback Point and Restore Latest Rollback buttons.
void AttachRollbackButtons(QWidget* parent, QLayout* toolbar_layout, u64 title_id,
                           std::function<void()> on_restored);

} // namespace ModCompatHelper
