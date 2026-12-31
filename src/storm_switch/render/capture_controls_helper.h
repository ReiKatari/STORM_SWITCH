// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

class QWidget;

namespace CaptureControlsHelper {

void ToggleRecording(QWidget* parent);
void SaveInstantReplayClip(QWidget* parent, unsigned int window_seconds = 30U);
void ToggleInstantReplay(QWidget* parent, unsigned int window_seconds = 30U);

} // namespace CaptureControlsHelper
