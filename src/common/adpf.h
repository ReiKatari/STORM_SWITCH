// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>

#include "common/common_types.h"

namespace Common::ADPF {

enum class Session {
    Render,
    Background,
};

bool IsSessionSupported(Session session);

bool AddCurrentThread(Session session);
void RemoveCurrentThread();

void SetTargetWorkDuration(std::chrono::nanoseconds target);

void ReportFrameInterval();

/// Reports exact per-frame work duration (and optional target frame duration) directly to the
/// Android ADPF Render hint session, adapting power efficiency hints under thermal pressure.
void ReportActualWorkDurationNs(s64 actual_work_ns, s64 target_work_ns = 0);

void SetPowerEfficiencyHint(bool prefer_efficiency);

void Shutdown();

} // namespace Common::ADPF
