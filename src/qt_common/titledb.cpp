// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#ifdef _WIN32
#include <windows.h>
#include <urlmon.h>
#pragma comment(lib, "urlmon.lib")
#endif
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>
#include <nlohmann/json.hpp>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/hex_util.h"
#include "common/logging.h"
#include "core/crypto/key_manager.h"
#include "common/nx2_title_id.h"
#include "qt_common/titledb.h"

namespace TitleDB {

namespace {
std::atomic<TitleDatabase*> s_titledb_instance{nullptr};

#ifdef _WIN32
class StopTokenBindCallback final : public IBindStatusCallback {
public:
    explicit StopTokenBindCallback(std::stop_token stoken_, const std::atomic<bool>& shutting_down_)
        : stoken(std::move(stoken_)), shutting_down(shutting_down_) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) {
            return E_POINTER;
        }
        if (riid == IID_IUnknown || riid == IID_IBindStatusCallback) {
            *ppvObject = static_cast<IBindStatusCallback*>(this);
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE OnStartBinding(DWORD, IBinding*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetPriority(LONG*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE OnLowResource(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnProgress(ULONG, ULONG, ULONG, LPCWSTR) override {
        return (stoken.stop_requested() || shutting_down.load(std::memory_order_acquire))
                   ? E_ABORT
                   : S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnStopBinding(HRESULT, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetBindInfo(DWORD*, BINDINFO*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE OnDataAvailable(DWORD, DWORD, FORMATETC*, STGMEDIUM*) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnObjectAvailable(REFIID, IUnknown*) override { return S_OK; }

private:
    std::stop_token stoken;
    const std::atomic<bool>& shutting_down;
};
#endif
} // namespace

TitleDatabase& TitleDatabase::Instance() {
    static TitleDatabase instance;
    return instance;
}

void TitleDatabase::ShutdownIfCreated() {
    if (auto* inst = s_titledb_instance.load(std::memory_order_acquire)) {
        inst->Stop();
    }
}

TitleDatabase::TitleDatabase() {
    s_titledb_instance.store(this, std::memory_order_release);
    EnsureLoaded();
}

TitleDatabase::~TitleDatabase() {
    Stop();
    TitleDatabase* expected = this;
    s_titledb_instance.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
}

void TitleDatabase::Stop() {
    shutting_down.store(true, std::memory_order_release);
    cv.notify_all();
    std::jthread worker;
    {
        std::lock_guard<std::mutex> lock(thread_mutex);
        worker = std::move(load_thread);
    }
    if (worker.joinable()) {
        worker.request_stop();
        worker.join();
    }
}

void TitleDatabase::EnsureLoaded() {
    if (shutting_down.load(std::memory_order_acquire) ||
        is_loaded.load(std::memory_order_relaxed)) {
        return;
    }
    std::lock_guard<std::mutex> lock(thread_mutex);
    if (shutting_down.load(std::memory_order_acquire) ||
        is_loaded.load(std::memory_order_relaxed)) {
        return;
    }
    bool expected = false;
    if (is_loading.compare_exchange_strong(expected, true)) {
        // A-13: owned jthread with stop_token instead of detached std::thread holding `this`.
        load_thread = std::jthread([this](std::stop_token stoken) { LoadDataSync(stoken); });
    }
}

void TitleDatabase::WaitLoaded(std::chrono::milliseconds timeout) {
    if (is_loaded.load(std::memory_order_acquire) ||
        shutting_down.load(std::memory_order_acquire)) {
        return;
    }
    EnsureLoaded();
    const auto safe_timeout = std::min(timeout, std::chrono::milliseconds(2500));
    std::unique_lock<std::mutex> lock(db_mutex);
    cv.wait_for(lock, safe_timeout, [this]() {
        return is_loaded.load(std::memory_order_acquire) ||
               shutting_down.load(std::memory_order_acquire);
    });
}

bool TitleDatabase::IsLoaded() const {
    return is_loaded.load(std::memory_order_acquire);
}

static std::string ExtractDlcTitleFromDesc(std::string_view desc) {
    if (desc.empty()) return {};

    // 1. Look for leading quotes: "The Master Trials" or "The Champions' Ballad"
    size_t start_q = desc.find('"');
    if (start_q != std::string_view::npos && start_q < 40) {
        size_t end_q = desc.find('"', start_q + 1);
        if (end_q != std::string_view::npos && end_q > start_q + 1) {
            std::string title(desc.substr(start_q + 1, end_q - (start_q + 1)));
            if (!title.empty() && title.length() < 80) {
                return title;
            }
        }
    }

    // 2. Look for first line before newline
    size_t newline = desc.find('\n');
    std::string_view first_line = (newline != std::string_view::npos) ? desc.substr(0, newline) : desc;

    size_t will_inc = first_line.find(" will include");
    if (will_inc == std::string_view::npos) will_inc = first_line.find(" includes ");
    if (will_inc == std::string_view::npos) will_inc = first_line.find(" features ");
    if (will_inc == std::string_view::npos) will_inc = first_line.find(" contains ");
    if (will_inc != std::string_view::npos) {
        std::string_view candidate = first_line.substr(0, will_inc);
        while (!candidate.empty() && (candidate.front() == '"' || candidate.front() == ' ' || candidate.front() == '\\' || candidate.front() == '\'')) {
            candidate.remove_prefix(1);
        }
        while (!candidate.empty() && (candidate.back() == '"' || candidate.back() == ' ' || candidate.back() == '\\' || candidate.back() == '\'')) {
            candidate.remove_suffix(1);
        }
        if (!candidate.empty() && candidate.length() < 80) return std::string(candidate);
    }

    return {};
}

namespace {

constexpr u32 TITLEDB_BIN_MAGIC = 0x42445453U; // "STDB"
constexpr u32 TITLEDB_BIN_VERSION = 2U;

struct TitleDBBinHeader {
    u32 magic;
    u32 version;
    u64 src_size;
    s64 src_mtime;
    u32 count;
    u32 reserved;
};

template <typename T>
inline void AppendPod(std::vector<u8>& buf, const T& val) {
    const auto* p = reinterpret_cast<const u8*>(&val);
    buf.insert(buf.end(), p, p + sizeof(T));
}

inline void AppendString(std::vector<u8>& buf, const std::string& s) {
    const u32 len = static_cast<u32>(s.size());
    AppendPod(buf, len);
    if (len > 0) {
        buf.insert(buf.end(), s.begin(), s.end());
    }
}

template <typename T>
inline bool ReadPod(const u8*& ptr, const u8* end, T& out) {
    if (static_cast<size_t>(end - ptr) < sizeof(T)) {
        return false;
    }
    std::memcpy(&out, ptr, sizeof(T));
    ptr += sizeof(T);
    return true;
}

inline bool ReadString(const u8*& ptr, const u8* end, std::string& out) {
    u32 len = 0;
    if (!ReadPod(ptr, end, len) || static_cast<size_t>(end - ptr) < len) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(ptr), len);
    ptr += len;
    return true;
}

bool TryLoadBinaryTitleDB(const std::filesystem::path& bin_path, u64 src_size, s64 src_mtime,
                          std::unordered_map<std::string, Entry>& temp_db,
                          std::unordered_map<u64, Entry>& temp_by_id,
                          std::unordered_map<u64, std::vector<Entry>>& temp_base_dlcs,
                          std::unordered_map<u64, int>& temp_base_dlc_counts) {
    std::error_code ec;
    const auto bin_sz = std::filesystem::file_size(bin_path, ec);
    if (ec || bin_sz < sizeof(TitleDBBinHeader) || bin_sz > 256ULL * 1024 * 1024) {
        return false;
    }

    std::FILE* bf =
#ifdef _WIN32
        _wfopen(bin_path.c_str(), L"rb");
#else
        std::fopen(bin_path.c_str(), "rb");
#endif
    if (!bf) {
        return false;
    }
    std::vector<u8> buf(static_cast<size_t>(bin_sz));
    const size_t nread = std::fread(buf.data(), 1, buf.size(), bf);
    std::fclose(bf);
    if (nread != buf.size()) {
        return false;
    }

    const u8* ptr = buf.data();
    const u8* end = buf.data() + buf.size();
    TitleDBBinHeader hdr{};
    if (!ReadPod(ptr, end, hdr) || hdr.magic != TITLEDB_BIN_MAGIC ||
        hdr.version != TITLEDB_BIN_VERSION || hdr.src_size != src_size ||
        hdr.src_mtime != src_mtime || hdr.count == 0) {
        return false;
    }

    temp_db.reserve(hdr.count);
    temp_by_id.reserve(hdr.count);

    for (u32 i = 0; i < hdr.count; ++i) {
        u64 tid_val = 0;
        std::string key;
        Entry entry;
        if (!ReadPod(ptr, end, tid_val) || !ReadString(ptr, end, key) ||
            !ReadString(ptr, end, entry.name) || !ReadString(ptr, end, entry.description) ||
            !ReadString(ptr, end, entry.version) || !ReadString(ptr, end, entry.icon_url) ||
            !ReadString(ptr, end, entry.banner_url)) {
            return false;
        }
        entry.id = key;
        if (tid_val != 0) {
            temp_by_id.emplace(tid_val, entry);
            const bool is_dlc_item =
                (((tid_val & 0x1FFF) >= 0x1000) || ((tid_val & 0xFFF) > 0 && (tid_val & 0x800) == 0));
            if (is_dlc_item) {
                const u64 base_id = (tid_val & ~0x1000ULL) & ~0xFFFULL;
                const u64 base_masked = tid_val & 0xFFFFFFFFFFFFE000;
                temp_base_dlcs[base_id].push_back(entry);
                temp_base_dlc_counts[base_id]++;
                if (base_masked != base_id) {
                    temp_base_dlcs[base_masked].push_back(entry);
                    temp_base_dlc_counts[base_masked]++;
                }
            }
        }
        temp_db.emplace(std::move(key), std::move(entry));
    }

    for (auto& [bid, dlc_list] : temp_base_dlcs) {
        std::sort(dlc_list.begin(), dlc_list.end(),
                  [](const Entry& a, const Entry& b) { return a.id < b.id; });
    }
    return true;
}

void SaveBinaryTitleDB(const std::filesystem::path& bin_path, u64 src_size, s64 src_mtime,
                       const std::unordered_map<std::string, Entry>& entries) {
    if (entries.empty()) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(bin_path.parent_path(), ec);

    std::vector<u8> buf;
    buf.reserve(sizeof(TitleDBBinHeader) + entries.size() * 96ULL);
    TitleDBBinHeader hdr{
        .magic = TITLEDB_BIN_MAGIC,
        .version = TITLEDB_BIN_VERSION,
        .src_size = src_size,
        .src_mtime = src_mtime,
        .count = static_cast<u32>(entries.size()),
        .reserved = 0,
    };
    AppendPod(buf, hdr);

    for (const auto& [key, entry] : entries) {
        u64 tid_val = 0;
        if (key.length() == 16) {
            try {
                tid_val = std::stoull(key, nullptr, 16);
            } catch (const std::exception& e) {
                LOG_DEBUG(Frontend, "TitleDB: invalid 16-hex key '{}': {}", key, e.what());
                tid_val = 0;
            }
        }
        AppendPod(buf, tid_val);
        AppendString(buf, key);
        AppendString(buf, entry.name);
        AppendString(buf, entry.description);
        AppendString(buf, entry.version);
        AppendString(buf, entry.icon_url);
        AppendString(buf, entry.banner_url);
    }

    auto tmp_path = bin_path;
    tmp_path += ".tmp";
    std::FILE* wf =
#ifdef _WIN32
        _wfopen(tmp_path.c_str(), L"wb");
#else
        std::fopen(tmp_path.c_str(), "wb");
#endif
    if (!wf) {
        return;
    }
    const size_t nwritten = std::fwrite(buf.data(), 1, buf.size(), wf);
    std::fclose(wf);
    if (nwritten == buf.size()) {
        std::filesystem::rename(tmp_path, bin_path, ec);
        if (ec) {
            std::filesystem::remove(bin_path, ec);
            ec.clear();
            std::filesystem::rename(tmp_path, bin_path, ec);
        }
    } else {
        std::filesystem::remove(tmp_path, ec);
    }
}

} // namespace

void TitleDatabase::LoadDataSync(std::stop_token stop_token) {
    const auto is_stopped = [&]() {
        return stop_token.stop_requested() || shutting_down.load(std::memory_order_acquire);
    };
    const auto finish_load = [&](bool mark_loaded) {
        if (mark_loaded) {
            is_loaded.store(true, std::memory_order_release);
        }
        is_loading.store(false, std::memory_order_release);
        cv.notify_all();
    };
    if (is_stopped()) {
        finish_load(false);
        return;
    }
    std::vector<std::filesystem::path> candidate_paths;

    // 1. Check userprofile ~/.switch/titledb.json (from STORM SWITCH BOX)
#ifdef _WIN32
    const char* userprofile = std::getenv("USERPROFILE");
    if (userprofile) {
        candidate_paths.push_back(std::filesystem::path(userprofile) / ".switch" / "titledb.json");
        candidate_paths.push_back(std::filesystem::path(userprofile) / ".switch" / "titles.json");
    }
#else
    const char* home = std::getenv("HOME");
    if (home) {
        candidate_paths.push_back(std::filesystem::path(home) / ".switch" / "titledb.json");
        candidate_paths.push_back(std::filesystem::path(home) / ".switch" / "titles.json");
    }
#endif

    // 2. Check emulator config, keys & cache paths
    candidate_paths.push_back(Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "titledb" / "titledb.json");
    candidate_paths.push_back(Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "titledb" / "titles.json");
    candidate_paths.push_back(Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "titledb" / "nutdb_America.json");
    candidate_paths.push_back(Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "titledb" / "nutdb.json");
    candidate_paths.push_back(Common::FS::GetEdenPath(Common::FS::EdenPath::KeysDir) / "titledb.json");
    candidate_paths.push_back(Common::FS::GetEdenPath(Common::FS::EdenPath::KeysDir) / "titles.json");
    candidate_paths.push_back(Common::FS::GetEdenPath(Common::FS::EdenPath::KeysDir) / "nutdb_America.json");
    candidate_paths.push_back(Common::FS::GetEdenPath(Common::FS::EdenPath::KeysDir) / "nutdb.json");
    candidate_paths.push_back(Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "titledb.json");
    candidate_paths.push_back(Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "titles.json");
    // Standard portable user/config/titledb, keys, and cache paths are checked above

    std::filesystem::path found_path;
    for (const auto& p : candidate_paths) {
        if (std::filesystem::exists(p)) {
            found_path = p;
            break;
        }
    }

    if (found_path.empty() && !is_stopped()) {
#ifdef _WIN32
        const auto dl_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "titledb";
        std::error_code dl_ec;
        std::filesystem::create_directories(dl_dir, dl_ec);
        const auto dl_target = dl_dir / "titledb.json";
        LOG_INFO(Frontend, "TitleDB missing locally; downloading official Tinfoil US.en.json...");
        StopTokenBindCallback bind_cb{stop_token, shutting_down};
        const HRESULT hr = URLDownloadToFileW(
            nullptr, L"https://raw.githubusercontent.com/blawar/titledb/master/US.en.json",
            dl_target.c_str(), 0, &bind_cb);
        if (!is_stopped() && SUCCEEDED(hr) && std::filesystem::exists(dl_target) &&
            std::filesystem::file_size(dl_target, dl_ec) > 100000) {
            found_path = dl_target;
            LOG_INFO(Frontend, "Downloaded Tinfoil TitleDB successfully to {}", Common::FS::PathToUTF8String(dl_target));
        }
#endif
    }
    if (is_stopped()) {
        finish_load(false);
        return;
    }
    if (found_path.empty()) {
        LOG_DEBUG(Frontend, "TitleDB database file not found in search paths");
        finish_load(true);
        return;
    }

    LOG_INFO(Frontend, "Loading TitleDB in background from: {}", Common::FS::PathToUTF8String(found_path));

    try {
        std::error_code stat_ec;
        const u64 src_size = std::filesystem::file_size(found_path, stat_ec);
        const s64 src_mtime = std::filesystem::last_write_time(found_path, stat_ec).time_since_epoch().count();
        const auto bin_cache_path =
            Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "titledb_cache_v2.bin";

        if (!stat_ec && src_size > 0) {
            std::unordered_map<std::string, Entry> temp_db;
            std::unordered_map<u64, Entry> temp_by_id;
            std::unordered_map<u64, std::vector<Entry>> temp_base_dlcs;
            std::unordered_map<u64, int> temp_base_dlc_counts;
            if (TryLoadBinaryTitleDB(bin_cache_path, src_size, src_mtime, temp_db, temp_by_id,
                                     temp_base_dlcs, temp_base_dlc_counts)) {
                std::unordered_map<u64, u64> temp_sw1_low, temp_sw2_to_sw1, temp_sw1_to_sw2;
                for (const auto& [tid_k, _] : temp_by_id) {
                    if ((tid_k >> 48) == 0x0100ULL && (tid_k & 0xFFFULL) == 0ULL) {
                        temp_sw1_low[tid_k & 0x0000FFFFFFFFE000ULL] = tid_k;
                    }
                }
                for (const auto& [tid_k, _] : temp_by_id) {
                    if (Common::IsSwitch2TitleId(tid_k) && (tid_k & 0xFFFULL) == 0ULL) {
                        if (auto it = temp_sw1_low.find(tid_k & 0x0000FFFFFFFFE000ULL); it != temp_sw1_low.end()) {
                            temp_sw2_to_sw1[tid_k] = it->second;
                            temp_sw1_to_sw2[it->second] = tid_k;
                        }
                    }
                }
                {
                    std::lock_guard<std::mutex> lock(db_mutex);
                    db = std::move(temp_db);
                    db_by_id = std::move(temp_by_id);
                    base_to_dlcs = std::move(temp_base_dlcs);
                    base_to_dlc_count = std::move(temp_base_dlc_counts);
                    sw2_to_sw1_base = std::move(temp_sw2_to_sw1);
                    sw1_to_sw2_upgrade = std::move(temp_sw1_to_sw2);
                }
                LOG_INFO(Frontend, "TitleDB loaded from binary cache with {} entries", db.size());
                is_loaded.store(true, std::memory_order_release);
                is_loading.store(false, std::memory_order_release);
                cv.notify_all();
                return;
            }
        }

        std::FILE* f =
#ifdef _WIN32
            _wfopen(found_path.c_str(), L"rb");
#else
            std::fopen(found_path.c_str(), "rb");
#endif
        if (!f) {
            is_loaded.store(true, std::memory_order_release);
            is_loading.store(false, std::memory_order_release);
            cv.notify_all();
            return;
        }

        std::fseek(f, 0, SEEK_END);
        const long sz = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);

        if (sz <= 0) {
            std::fclose(f);
            is_loaded.store(true, std::memory_order_release);
            is_loading.store(false, std::memory_order_release);
            cv.notify_all();
            return;
        }

        std::string json_buffer(static_cast<size_t>(sz), '\0');
        const size_t read_bytes = std::fread(json_buffer.data(), 1, sz, f);
        std::fclose(f);

        if (read_bytes != static_cast<size_t>(sz)) {
            is_loaded.store(true, std::memory_order_release);
            is_loading.store(false, std::memory_order_release);
            cv.notify_all();
            return;
        }

        if (is_stopped()) {
            finish_load(false);
            return;
        }
        const auto json_data = nlohmann::json::parse(json_buffer, nullptr, false);
        if (is_stopped()) {
            finish_load(false);
            return;
        }
        if (json_data.is_discarded() || !json_data.is_object()) {
            LOG_WARNING(Frontend, "Failed to parse TitleDB JSON");
            finish_load(true);
            return;
        }

        std::unordered_map<std::string, Entry> temp_db;
        std::unordered_map<u64, Entry> temp_by_id;
        std::unordered_map<u64, std::vector<Entry>> temp_base_dlcs;
        std::unordered_map<u64, int> temp_base_dlc_counts;
        temp_db.reserve(json_data.size() + 16);
        temp_by_id.reserve(json_data.size() + 16);

        size_t entry_idx = 0;
        for (auto it = json_data.begin(); it != json_data.end(); ++it) {
            if ((++entry_idx & 0xFFU) == 0 && is_stopped()) {
                finish_load(false);
                return;
            }
            const auto& val = it.value();
            if (!val.is_object()) continue;

            std::string key = it.key();
            if (val.contains("id") && !val["id"].is_null() && val["id"].is_string()) {
                const std::string explicit_id = val["id"].get<std::string>();
                if (explicit_id.length() == 16) {
                    key = explicit_id;
                }
            }
            std::transform(key.begin(), key.end(), key.begin(), ::toupper);

            Entry entry;
            entry.id = key;
            if (val.contains("name") && !val["name"].is_null()) {
                entry.name = val["name"].get<std::string>();
                std::replace(entry.name.begin(), entry.name.end(), '\n', ' ');
                std::replace(entry.name.begin(), entry.name.end(), '\r', ' ');
                // Trim multiple spaces
                while (entry.name.find("  ") != std::string::npos) {
                    entry.name.replace(entry.name.find("  "), 2, " ");
                }
            }
            if (val.contains("description") && !val["description"].is_null()) {
                entry.description = val["description"].get<std::string>();
            }

            u64 tid_val = 0;
            if (key.length() == 16) {
                try {
                    tid_val = std::stoull(key, nullptr, 16);
                } catch (const std::exception& e) {
                    LOG_DEBUG(Frontend, "TitleDB: invalid JSON key '{}': {}", key, e.what());
                    tid_val = 0;
                }
            }

            const bool is_dlc_item = (tid_val != 0) && (((tid_val & 0x1FFF) >= 0x1000) || ((tid_val & 0xFFF) > 0 && (tid_val & 0x800) == 0));
            if (entry.name.empty() && !entry.description.empty()) {
                const std::string extracted = ExtractDlcTitleFromDesc(entry.description);
                if (!extracted.empty()) {
                    entry.name = extracted;
                }
            }

            if (val.contains("version") && !val["version"].is_null()) {
                if (val["version"].is_string()) {
                    entry.version = val["version"].get<std::string>();
                } else if (val["version"].is_number()) {
                    entry.version = std::to_string(val["version"].get<u64>());
                }
            }

            if (val.contains("iconUrl") && !val["iconUrl"].is_null() && val["iconUrl"].is_string()) {
                entry.icon_url = val["iconUrl"].get<std::string>();
            }
            if (val.contains("bannerUrl") && !val["bannerUrl"].is_null() && val["bannerUrl"].is_string()) {
                entry.banner_url = val["bannerUrl"].get<std::string>();
            }

            if (tid_val != 0) {
                temp_by_id.emplace(tid_val, entry);

                // Index DLCs
                if (is_dlc_item) {
                    const u64 base_id = (tid_val & ~0x1000ULL) & ~0xFFFULL;
                    const u64 base_masked = tid_val & 0xFFFFFFFFFFFFE000;
                    temp_base_dlcs[base_id].push_back(entry);
                    temp_base_dlc_counts[base_id]++;
                    if (base_masked != base_id) {
                        temp_base_dlcs[base_masked].push_back(entry);
                        temp_base_dlc_counts[base_masked]++;
                    }
                }
            }

            temp_db.emplace(std::move(key), std::move(entry));
        }

        // Supplement with built-in 2026 Tinfoil DLC names for newest releases not yet in local nutdb
        struct BuiltinDlc {
            u64 tid;
            const char* name;
        };
        static constexpr BuiltinDlc s_builtin_dlcs[] = {
            // Captain Tsubasa 2: World Fighters (01009720213B0000)
            {0x01009720213B1001ULL, "Captain Tsubasa 2: World Fighters - Pre-Order Bonus Pack"},
            {0x01009720213B1002ULL, "Captain Tsubasa 2: World Fighters - Deluxe Edition Uniform & Ball Set"},
            {0x01009720213B1003ULL, "Captain Tsubasa 2: World Fighters - Character Pass Season 1"},
            {0x01009720213B1004ULL, "Captain Tsubasa 2: World Fighters - Classic BGM & Goal Celebration Pack"},
            {0x01009720213B1005ULL, "Captain Tsubasa 2: World Fighters - New Champions Collaboration Pack"},
            {0x01009720213B1006ULL, "Captain Tsubasa 2: World Fighters - Training & Ability Boost Pack"},
            // Qliphah in Providence's Shadow (01008E20257E0000)
            {0x01008E20257E1001ULL, "Qliphah in Providence's Shadow - Special Costume Set"},
            {0x01008E20257E1002ULL, "Qliphah in Providence's Shadow - Starter Support Relic Pack"},
        };
        for (const auto& bdlc : s_builtin_dlcs) {
            if (temp_by_id.find(bdlc.tid) == temp_by_id.end()) {
                Entry entry;
                entry.id = fmt::format("{:016X}", bdlc.tid);
                entry.name = bdlc.name;
                temp_by_id.emplace(bdlc.tid, entry);
                const u64 base_id = (bdlc.tid & ~0x1000ULL) & ~0xFFFULL;
                temp_base_dlcs[base_id].push_back(entry);
                temp_base_dlc_counts[base_id]++;
                temp_db.emplace(entry.id, std::move(entry));
            }
        }

        // Sort DLC lists by Title ID
        for (auto& [bid, dlc_list] : temp_base_dlcs) {
            std::sort(dlc_list.begin(), dlc_list.end(), [](const Entry& a, const Entry& b) {
                return a.id < b.id;
            });
        }

        if (is_stopped()) {
            finish_load(false);
            return;
        }

        if (!stat_ec && src_size > 0) {
            SaveBinaryTitleDB(bin_cache_path, src_size, src_mtime, temp_db);
        }

        // S2-UI-02: Index Switch 2 (0400...) titles and Switch 2 Edition upgrade mappings
        std::unordered_map<u64, u64> temp_sw1_low, temp_sw2_to_sw1, temp_sw1_to_sw2;
        for (const auto& [tid_k, _] : temp_by_id) {
            if ((tid_k >> 48) == 0x0100ULL && (tid_k & 0xFFFULL) == 0ULL) {
                temp_sw1_low[tid_k & 0x0000FFFFFFFFE000ULL] = tid_k;
            }
        }
        for (const auto& [tid_k, _] : temp_by_id) {
            if (Common::IsSwitch2TitleId(tid_k) && (tid_k & 0xFFFULL) == 0ULL) {
                if (auto it = temp_sw1_low.find(tid_k & 0x0000FFFFFFFFE000ULL); it != temp_sw1_low.end()) {
                    temp_sw2_to_sw1[tid_k] = it->second;
                    temp_sw1_to_sw2[it->second] = tid_k;
                }
            }
        }
        {
            std::lock_guard<std::mutex> lock(db_mutex);
            db = std::move(temp_db);
            db_by_id = std::move(temp_by_id);
            base_to_dlcs = std::move(temp_base_dlcs);
            base_to_dlc_count = std::move(temp_base_dlc_counts);
            sw2_to_sw1_base = std::move(temp_sw2_to_sw1);
            sw1_to_sw2_upgrade = std::move(temp_sw1_to_sw2);
        }

        LOG_INFO(Frontend, "TitleDB loaded successfully with {} entries in background", db.size());
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "Exception while parsing TitleDB: {}", e.what());
    }

    is_loaded.store(true, std::memory_order_release);
    is_loading.store(false, std::memory_order_release);
    cv.notify_all();
}

std::optional<Entry> TitleDatabase::Lookup(u64 title_id) {
    std::lock_guard<std::mutex> lock(db_mutex);
    auto it = db_by_id.find(title_id);
    if (it != db_by_id.end()) {
        if (!it->second.name.empty()) {
            return it->second;
        }
        if (!it->second.description.empty()) {
            const std::string extracted = ExtractDlcTitleFromDesc(it->second.description);
            if (!extracted.empty()) {
                it->second.name = extracted;
                return it->second;
            }
        }
    }

    // Check if it's an Update or DLC
    const bool is_update = ((title_id & 0x800) != 0);
    const bool is_dlc = ((title_id & 0x1FFF) >= 0x1000);

    if (is_dlc) {
        const u64 base_clean = (title_id & ~0x1000ULL) & ~0xFFFULL;
        const u32 dlc_idx = static_cast<u32>(title_id & 0x7FF);
        auto dlc_list_it = base_to_dlcs.find(base_clean);
        if (dlc_list_it == base_to_dlcs.end()) {
            dlc_list_it = base_to_dlcs.find(title_id & 0xFFFFFFFFFFFFE000);
        }
        if (dlc_list_it != base_to_dlcs.end() && dlc_idx > 0 && dlc_idx <= dlc_list_it->second.size()) {
            return dlc_list_it->second[dlc_idx - 1];
        }
    }

    u64 base_tid = 0;
    if (is_update) {
        base_tid = title_id - 0x800;
    } else {
        base_tid = (title_id & ~0x1000ULL) & ~0xFFFULL;
    }

    auto base_it = db_by_id.find(base_tid);
    if (base_it == db_by_id.end()) {
        base_tid = title_id & 0xFFFFFFFFFFFFE000;
        base_it = db_by_id.find(base_tid);
    }
    if (base_it == db_by_id.end() && Common::IsSwitch2TitleId(title_id)) {
        const u64 sw2_base = Common::GetBaseProgramId(title_id);
        if (auto map_it = sw2_to_sw1_base.find(sw2_base); map_it != sw2_to_sw1_base.end()) {
            base_it = db_by_id.find(map_it->second);
        } else {
            const u64 sw1_candidate = (0x0100ULL << 48) | (sw2_base & 0x0000FFFFFFFFE000ULL);
            base_it = db_by_id.find(sw1_candidate);
        }
    }

    if (base_it != db_by_id.end() && !base_it->second.name.empty()) {
        Entry fallback_entry;
        const std::string exact_key = fmt::format("{:016X}", title_id);
        fallback_entry.id = exact_key;
        const auto& base = base_it->second;
        const u32 dlc_num = static_cast<u32>(title_id & 0x7FF);

        if (is_update) {
            fallback_entry.name = "Пакет обновления игры";
            fallback_entry.description = "Накопительный пакет обновлений. Включает оптимизацию производительности, исправления ошибок и актуальные игровые данные.";
            fallback_entry.version = base.version;
        } else if (is_dlc) {
            fallback_entry.name = fmt::format("Дополнение #{}", dlc_num > 0 ? dlc_num : 1);
            fallback_entry.description = "Официальный загружаемый контент (DLC). Включает дополнительные игровые материалы, бонусы или сценарии.";
            fallback_entry.version = "0";
        } else {
            fallback_entry.name = base.name;
            fallback_entry.description = base.description;
            fallback_entry.version = base.version;
        }
        return fallback_entry;
    }

    return std::nullopt;
}

std::optional<Entry> TitleDatabase::Lookup(std::string_view hex_id) {
    try {
        u64 tid = std::stoull(std::string(hex_id), nullptr, 16);
        return Lookup(tid);
    } catch (const std::exception& e) {
        LOG_DEBUG(Frontend, "TitleDB::Lookup hex parse fallback for '{}': {}", hex_id, e.what());
        std::string key(hex_id);
        std::transform(key.begin(), key.end(), key.begin(), ::toupper);

        std::lock_guard<std::mutex> lock(db_mutex);
        auto it = db.find(key);
        if (it != db.end()) {
            return it->second;
        }
        return std::nullopt;
    }
}

std::vector<Entry> TitleDatabase::GetDlcs(u64 base_title_id) {
    std::lock_guard<std::mutex> lock(db_mutex);

    // 1. Direct AOC range probe (0x1001 to 0x1200)
    std::vector<Entry> results;
    const u64 aoc_base = (base_title_id & 0xFFFFFFFFFFFFF000) | 0x1000;
    for (u32 i = 1; i <= 500; ++i) {
        auto dlc_it = db_by_id.find(aoc_base + i);
        if (dlc_it != db_by_id.end()) {
            results.push_back(dlc_it->second);
        }
    }
    if (!results.empty()) {
        return results;
    }

    const u64 base_clean = (base_title_id & ~0x1000ULL) & ~0xFFFULL;
    auto it = base_to_dlcs.find(base_clean);
    if (it != base_to_dlcs.end() && !it->second.empty()) {
        return it->second;
    }
    const u64 base_masked = base_title_id & 0xFFFFFFFFFFFFE000;
    auto it2 = base_to_dlcs.find(base_masked);
    if (it2 != base_to_dlcs.end() && !it2->second.empty()) {
        return it2->second;
    }
    const u64 base_fff0 = base_title_id & 0xFFFFFFFFFFFFF000;
    auto it3 = base_to_dlcs.find(base_fff0);
    if (it3 != base_to_dlcs.end() && !it3->second.empty()) {
        return it3->second;
    }
    const u64 base_f000 = base_title_id & 0xFFFFFFFFFFFF0000;
    auto it4 = base_to_dlcs.find(base_f000);
    if (it4 != base_to_dlcs.end() && !it4->second.empty()) {
        return it4->second;
    }
    return {};
}

int TitleDatabase::GetDlcCount(u64 base_title_id) {
    if (!is_loaded.load(std::memory_order_acquire)) {
        return 0;
    }

    std::lock_guard<std::mutex> lock(db_mutex);

    // 1. Fast O(1) lookup in base_to_dlc_count map
    const u64 base_clean = (base_title_id & ~0x1000ULL) & ~0xFFFULL;
    auto it = base_to_dlc_count.find(base_clean);
    if (it != base_to_dlc_count.end() && it->second > 0) {
        return it->second;
    }
    const u64 base_masked = base_title_id & 0xFFFFFFFFFFFFE000;
    auto it2 = base_to_dlc_count.find(base_masked);
    if (it2 != base_to_dlc_count.end() && it2->second > 0) {
        return it2->second;
    }
    const u64 base_fff0 = base_title_id & 0xFFFFFFFFFFFFF000;
    auto it3 = base_to_dlc_count.find(base_fff0);
    if (it3 != base_to_dlc_count.end() && it3->second > 0) {
        return it3->second;
    }
    const u64 base_f000 = base_title_id & 0xFFFFFFFFFFFF0000;
    auto it4 = base_to_dlc_count.find(base_f000);
    if (it4 != base_to_dlc_count.end() && it4->second > 0) {
        return it4->second;
    }

    // 2. Direct AOC range probe count (fallback)
    int count = 0;
    const u64 aoc_base = (base_title_id & 0xFFFFFFFFFFFFF000) | 0x1000;
    for (u32 i = 1; i <= 200; ++i) {
        if (db_by_id.find(aoc_base + i) != db_by_id.end()) {
            count++;
        }
    }
    if (count > 0) {
        return count;
    }
    return 0;
}

} // namespace TitleDB
