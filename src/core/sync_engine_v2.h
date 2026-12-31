// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"

namespace Core {

enum SyncDomain : u32 {
    SyncDomain_None = 0,
    SyncDomain_Saves = 1U << 0,
    SyncDomain_Shaders = 1U << 1,
    SyncDomain_InputProfiles = 1U << 2,
    SyncDomain_PlayTime = 1U << 3,
    SyncDomain_All = 0x0FU,
};

struct QrPairingInfo {
    std::string host;
    u16 port{24872};
    std::string token;
    std::string tls_fingerprint_sha256;
};

struct SyncV2Config {
    bool cloud_enabled{false};
    std::string cloud_endpoint_url;
    std::string tls_pin_sha256;
    u32 domains{SyncDomain_All};
};

struct SyncRevisionInfo {
    u64 revision{0};
    std::string timestamp_utc;
    u32 domains{0};
    size_t file_count{0};
    u64 total_bytes{0};
};

struct QrMatrix {
    int size{0};
    std::vector<u8> modules; // 1 = dark, 0 = light (row-major size * size)
};

class SyncEngineV2 {
public:
    [[nodiscard]] static SyncV2Config LoadConfig();
    static bool SaveConfig(const SyncV2Config& cfg);

    [[nodiscard]] static std::string BuildQrPairingUri(const QrPairingInfo& info);
    [[nodiscard]] static bool ParseQrPairingUri(std::string_view uri, QrPairingInfo& out);
    [[nodiscard]] static QrMatrix GenerateQrMatrix(std::string_view payload);

    [[nodiscard]] static bool CreateVersionedSnapshot(u32 domains, SyncRevisionInfo* out_rev = nullptr);
    [[nodiscard]] static std::vector<SyncRevisionInfo> ListRevisions();
    [[nodiscard]] static bool RollbackToRevision(u64 revision);
    [[nodiscard]] static bool StageAndCommitFile(const std::filesystem::path& dst,
                                                 const std::vector<u8>& data);
};

} // namespace Core
