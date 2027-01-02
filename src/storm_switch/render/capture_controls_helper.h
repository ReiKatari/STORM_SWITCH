// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

class QWidget;

namespace CaptureControlsHelper {

/// Strips everything from the first '(' or '[' onward and sanitizes filesystem characters.
QString CleanGameFolderName(const QString& raw_title_or_filename);

/// Sets the active game title/filename used to build per-game screenshot/video/replay subfolders.
void SetActiveGameLabel(const QString& raw_title_or_filename);

/// Returns the active sanitized per-game folder name (empty if unknown).
QString GetActiveGameFolderName();

/// Toggles gameplay recording; returns true if recording is now active.
bool ToggleRecording(QWidget* parent, bool game_running = true);

/// Toggles the circular Instant Replay ring buffer; returns true if buffer is now enabled.
bool ToggleInstantReplay(QWidget* parent, unsigned int window_seconds = 30U,
                         bool game_running = true);

/// Saves the last `window_seconds` from the Instant Replay buffer.
/// If the buffer was off, enables it and prompts the user to press again after gameplay.
bool SaveInstantReplayClip(QWidget* parent, unsigned int window_seconds = 30U,
                           bool game_running = true);

} // namespace CaptureControlsHelper
