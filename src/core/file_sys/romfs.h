// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <optional>
#include <string_view>

#include "common/common_types.h"
#include "core/file_sys/vfs/vfs.h"

namespace FileSys {

struct RomFSFileInfo {
    u64 offset;
    u64 size;
};

// Lightweight probe for a direct child file in the RomFS root directory without extracting
// the full VFS tree. Returns std::nullopt if the header is invalid or the file is absent.
std::optional<RomFSFileInfo> FindRomFSRootFile(const VirtualFile& file, std::string_view filename);

// Lightweight probe for a direct subdirectory in the RomFS root directory without extracting
// the full VFS tree.
bool HasRomFSRootSubdirectory(const VirtualFile& file, std::string_view dirname);

// Computes a deterministic 128-bit fingerprint of the RomFS header and metadata tables.
std::optional<u128> ComputeRomFSMetadataHash(const VirtualFile& file);

// Converts a RomFS binary blob to VFS Filesystem
// Returns nullptr on failure
VirtualDir ExtractRomFS(VirtualFile file);

// Converts a VFS filesystem into a RomFS binary
// Returns nullptr on failure
VirtualFile CreateRomFS(VirtualDir dir, VirtualDir ext = nullptr);

} // namespace FileSys
