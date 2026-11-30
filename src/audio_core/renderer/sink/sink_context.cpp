// SPDX-FileCopyrightText: Copyright 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>

#include "audio_core/renderer/sink/sink_context.h"

namespace AudioCore::Renderer {

void SinkContext::Initialize(std::span<SinkInfoBase> sink_infos_, const u32 sink_count_) {
    sink_infos = sink_infos_;
    sink_count = (std::min)(sink_count_, static_cast<u32>(sink_infos.size()));
}

SinkInfoBase* SinkContext::GetInfo(const u32 index) {
    if (index >= sink_infos.size()) {
        return nullptr;
    }
    return &sink_infos[index];
}

u32 SinkContext::GetCount() const {
    return sink_count;
}

} // namespace AudioCore::Renderer
