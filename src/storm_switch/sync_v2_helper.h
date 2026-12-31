// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

class QLayout;
class QWidget;

namespace SyncV2Helper {

/// Attaches QR pairing preview, 4-domain toggles (Saves, Shaders, Input Profiles, Play Time),
/// and 1-click atomic revision snapshot/rollback bar to StormSaveSyncDialog.
void AttachSyncV2Bar(QWidget* parent, QLayout* target_layout);

} // namespace SyncV2Helper
