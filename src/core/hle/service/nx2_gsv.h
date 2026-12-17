// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>

#include "common/common_types.h"
#include "video_core/host1x/nx2_video_decoder.h"

namespace Core {
class System;
}

namespace Kernel {
class KClientSession;
}

namespace Service {

class HLERequestContext;
class SessionRequestHandler;
struct Nx2NativeObjects;

// Block-linear layout of an InterModuleUserImagePreference (16 words): word 2 holds
// (width - 1) | (height - 1) << 16, word 4 the block height (log2 of GOB rows), word 5 the row
// pitch in 64-byte GOBs.
struct Nx2ImageLayout {
    u32 width;
    u32 height;
    u64 pitch;
    u32 block_height_log2;
    u64 size;
    u64 alignment;
};

// Pitch-linear layout for Switch 2 video decoder output images (gsv 961).
struct Nx2DecoderImageLayout {
    u32 code;
    u32 width;
    u32 height;
    Tegra::Host1x::Nx2PictureFormat format;
    u64 pitch;
    u64 chroma_offset;
    u64 size;
};

Nx2ImageLayout Nx2CalculateImageLayout(const u32* preference);
Nx2ImageLayout Nx2CalculateNativeImageRequirements(const u32* preference, u32 count);
Nx2DecoderImageLayout Nx2CalculateDecoderImageLayout(const u32* preference);

// Creates a raw session served by `iface` and returns its client end.
Kernel::KClientSession* CreateRawSession(Core::System& system, HLERequestContext& ctx,
                                         std::shared_ptr<SessionRequestHandler> iface);

// Replies with success and a copied handle to a new session served by `iface`.
void ReturnRawSession(Core::System& system, HLERequestContext& ctx,
                      std::shared_ptr<SessionRequestHandler> iface);

std::shared_ptr<Nx2NativeObjects> CreateNx2NativeObjects();
std::shared_ptr<SessionRequestHandler> CreateNx2VideoSession(
    Core::System& system, std::shared_ptr<Nx2NativeObjects> objects, const char* name);
std::shared_ptr<SessionRequestHandler> CreateNx2CameraSession(Core::System& system);
std::shared_ptr<SessionRequestHandler> CreateNx2ChatGsvSession(Core::System& system);
std::shared_ptr<SessionRequestHandler> CreateNx2GraphicsSystemSession(Core::System& system);

} // namespace Service
