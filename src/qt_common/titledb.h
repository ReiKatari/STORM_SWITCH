// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "common/common_types.h"
#include "common/polyfill_thread.h"

namespace TitleDB {

struct Entry {
    std::string id;
    std::string name;
    std::string description;
    std::string version;
    std::string release_date;
    std::string icon_url;
    std::string banner_url;
};

class TitleDatabase {
public:
    static TitleDatabase& Instance();
    static void ShutdownIfCreated();

    void EnsureLoaded();
    void Stop();
    void WaitLoaded(std::chrono::milliseconds timeout = std::chrono::milliseconds(5000));
    bool IsLoaded() const;

    std::optional<Entry> Lookup(u64 title_id);
    std::optional<Entry> Lookup(std::string_view hex_id);
    std::vector<Entry> GetDlcs(u64 base_title_id);
    int GetDlcCount(u64 base_title_id);

private:
    TitleDatabase();
    ~TitleDatabase();

    void LoadDataSync(std::stop_token stop_token);

    std::unordered_map<std::string, Entry> db;
    std::unordered_map<u64, Entry> db_by_id;
    std::unordered_map<u64, std::vector<Entry>> base_to_dlcs;
    std::unordered_map<u64, int> base_to_dlc_count;
    std::unordered_map<u64, u64> sw2_to_sw1_base;
    std::unordered_map<u64, u64> sw1_to_sw2_upgrade;

    std::atomic<bool> is_loaded{false};
    std::atomic<bool> is_loading{false};
    std::atomic<bool> shutting_down{false};
    std::mutex db_mutex;
    std::condition_variable cv;
    std::mutex thread_mutex;
    std::jthread load_thread;
};

} // namespace TitleDB
