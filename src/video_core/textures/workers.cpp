// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "video_core/textures/workers.h"

namespace Tegra::Texture {

namespace {

size_t ComputeTextureWorkerCount() {
    // Unified background worker budget shared across texture decode, ASTC/BCN transcode,
    // and speculative background work (D-10 / F-11 / G-04).
    return Common::ThreadBudget::TextureWorkers();
}

} // namespace

Common::ThreadWorker& GetThreadWorkers() {
    static Common::ThreadWorker workers{ComputeTextureWorkerCount(), "TextureWorker", {},
                                        Common::ThreadPlacement::Background};
    return workers;
}

} // namespace Tegra::Texture
