// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <utility>

#include "game_settings.h"
#include "core/hle/service/game_fix_database.h"
#include "core/hle/service/stub_telemetry.h"
#include "audio_core/audio_core.h"
#include "common/compat_registry.h"
#include "common/fs/fs.h"
#include "common/logging.h"
#include "common/adpf.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include "common/string_util.h"
#include "core/arm/exclusive_monitor.h"
#include "core/core.h"
#include <cstdlib>
#include "common/cpu_features.h"
#include "common/memory_detect.h"
#include "core/file_sys/submission_package.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/program_metadata.h"
#include "core/file_sys/nup_container.h"
#include "core/file_sys/vfs/vfs_edenpack.h"
#include "video_core/nx2.h"
#include "core/hle/service/nvdrv/devices/nx2_stub_device.h"
#include "core/file_sys/card_image.h"

#include "launch_timestamp_cache.h"
#include "core/core_timing.h"
#include "core/storm_core_info.h"
#include "core/cpu_manager.h"
#include "core/debugger/debugger.h"
#include "core/device_memory.h"
#include "core/file_sys/fs_filesystem.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/romfs_factory.h"
#include "core/file_sys/savedata_factory.h"
#include "core/file_sys/vfs/vfs_concat.h"
#include "core/file_sys/vfs/vfs_real.h"
#include "core/gpu_dirty_memory_manager.h"
#include "core/hle/kernel/k_memory_manager.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/k_resource_limit.h"
#include "core/hle/kernel/k_scheduler.h"
#include "core/hle/kernel/kernel.h"
#include "core/hle/kernel/physical_core.h"
#include "core/hle/service/acc/profile_manager.h"
#include "core/hle/service/am/applet_manager.h"
#include "core/hle/service/am/frontend/applets.h"
#include "core/hle/service/am/process_creation.h"
#include "core/hle/service/apm/apm_controller.h"
#include "core/hle/service/filesystem/filesystem.h"

#include "core/hle/service/glue/glue_manager.h"
#include "core/hle/service/glue/time/static.h"
#include "core/hle/service/psc/time/static.h"
#include "core/hle/service/psc/time/steady_clock.h"
#include "core/hle/service/psc/time/system_clock.h"
#include "core/hle/service/psc/time/time_zone_service.h"
#include "core/hle/service/service.h"
#include "core/hle/service/services.h"
#include "core/hle/service/set/system_settings_server.h"
#include "core/hle/service/sm/sm.h"
#include "core/internal_network/network.h"
#include "core/loader/loader.h"
#include "core/loader/nx.h"
#include "core/memory.h"
#include "core/memory/cheat_engine.h"
#include "core/perf_stats.h"
#include "core/reporter.h"
#include "core/tools/freezer.h"
#include "core/tools/renderdoc.h"
#include "hid_core/hid_core.h"
#include "network/network.h"
#include "video_core/host1x/host1x.h"
#include "video_core/renderer_base.h"
#include "video_core/video_core.h"
#include "video_core/vulkan_common/vulkan_instance.h"
#include "video_core/vulkan_common/vulkan_library.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {
std::string GetCustomDriverDisplayName();
}

// This is defined by synchapi.h and conflicts with Timing::CreateEvent
#undef CreateEvent

namespace Core {

namespace {
std::mutex s_load_error_mutex;
std::string s_last_load_error;
} // namespace

void ClearLastLoadError() {
    std::scoped_lock lock{s_load_error_mutex};
    s_last_load_error.clear();
}

void RecordLoadError(std::string detail) {
    if (detail.empty()) {
        return;
    }
    std::scoped_lock lock{s_load_error_mutex};
    if (s_last_load_error.empty()) {
        s_last_load_error = std::move(detail);
    }
}

std::string GetLastLoadError() {
    std::scoped_lock lock{s_load_error_mutex};
    return s_last_load_error;
}

std::atomic<u64> g_nx2_present_count{};

FileSys::VirtualFile GetGameFileFromPath(const FileSys::VirtualFilesystem& vfs,
                                         const std::string& path) {
    // To account for split 00+01+etc files.
    std::string dir_name;
    std::string filename;
    Common::SplitPath(path, &dir_name, &filename, nullptr);

    if (filename == "00") {
        const auto dir = vfs->OpenDirectory(dir_name, FileSys::OpenMode::Read);
        std::vector<FileSys::VirtualFile> concat;

        for (u32 i = 0; i < 0x10; ++i) {
            const auto file_name = fmt::format("{:02X}", i);
            auto next = dir->GetFile(file_name);

            if (next != nullptr) {
                concat.push_back(std::move(next));
            } else {
                next = dir->GetFile(file_name);

                if (next == nullptr) {
                    break;
                }

                concat.push_back(std::move(next));
            }
        }

        return FileSys::ConcatenatedVfsFile::MakeConcatenatedFile(dir->GetName(),
                                                                  std::move(concat));
    }

    if (Common::FS::IsDir(path)) {
        return vfs->OpenFile(path + "/main", FileSys::OpenMode::Read);
    }

    return vfs->OpenFile(path, FileSys::OpenMode::Read);
}

namespace {

using Common::IsSwitch2TitleId;

bool HasSwitch2ExeFS(const FileSys::VirtualDir& exefs) {
    if (exefs == nullptr) return false;
    if (const auto pkg_npdm = exefs->GetFile("main.npdm"); pkg_npdm != nullptr) {
        FileSys::ProgramMetadata metadata;
        if (metadata.Load(pkg_npdm) == Loader::ResultStatus::Success) {
            return metadata.IsSwitch2() || IsSwitch2TitleId(metadata.GetTitleID());
        }
    }
    for (const char* nso_name : {"sdk", "main", "subsdk0"}) {
        const auto nso_file = exefs->GetFile(nso_name);
        if (nso_file != nullptr && nso_file->GetSize() >= 0x100) {
            std::vector<u8> buf((std::min<size_t>)(0x40000, nso_file->GetSize()));
            nso_file->Read(buf.data(), buf.size(), 0);
            constexpr std::string_view ounce_spec{"spec: Ounce"};
            if (std::search(buf.begin(), buf.end(), ounce_spec.begin(), ounce_spec.end()) != buf.end()) return true;
        }
    }
    return false;
}

// Switch 2 titles boot as a loose ExeFS or packaged NSP/NSZ/XCI/XCZ/NCA/NCZ/NUP.
bool IsSwitch2Program(const FileSys::VirtualFile& file, u64 known_program_id = 0,
                      Loader::AppLoader* loader = nullptr) {
    if (IsSwitch2TitleId(known_program_id)) return true;
    if (file == nullptr && loader == nullptr) return false;
    std::string lower_name = file != nullptr ? file->GetName() : std::string{};
    std::transform(lower_name.begin(), lower_name.end(), lower_name.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (loader != nullptr) {
        if (const auto cached_s2 = loader->IsSwitch2ProgramCached(); cached_s2.has_value()) return *cached_s2;
        const auto type = loader->GetFileType();
        if (type == Loader::FileType::NX) return static_cast<Loader::AppLoader_NX*>(loader)->IsSwitch2Program();
        if (const auto nca = loader->GetNCA(); nca != nullptr) {
            return IsSwitch2TitleId(nca->GetTitleId()) || HasSwitch2ExeFS(nca->GetExeFS());
        }
        if (type == Loader::FileType::DeconstructedRomDirectory && !lower_name.ends_with(".edenpack")) {
            return file != nullptr && HasSwitch2ExeFS(file->GetContainingDirectory());
        }
        if (type != Loader::FileType::NSP && type != Loader::FileType::NSZ &&
            type != Loader::FileType::XCI && type != Loader::FileType::XCZ &&
            !lower_name.ends_with(".edenpack")) {
            return false;
        }
    }
    if (file != nullptr) {
        if (FileSys::NupContainer::IsNupFile(file)) return true;
        if (lower_name.ends_with(".edenpack")) {
            const auto root = FileSys::EdenPackVfsFilesystem::Open(file);
            const auto exefs = root ? root->GetSubdirectory("ExeFS") : nullptr;
            const auto npdm = exefs ? exefs->GetFile("main.npdm") : nullptr;
            FileSys::ProgramMetadata metadata;
            return npdm != nullptr && metadata.Load(npdm) == Loader::ResultStatus::Success && metadata.IsSwitch2();
        }
        if (lower_name == "main" || lower_name == "main.npdm") return HasSwitch2ExeFS(file->GetContainingDirectory());
        if (lower_name.ends_with(".nca") || lower_name.ends_with(".ncz")) {
            FileSys::NCA nca(file);
            if (nca.GetStatus() == Loader::ResultStatus::Success) {
                return IsSwitch2TitleId(nca.GetTitleId()) || HasSwitch2ExeFS(nca.GetExeFS());
            }
        }
        if (lower_name.ends_with(".nsp") || lower_name.ends_with(".nsz")) {
            FileSys::NSP nsp(file);
            if (nsp.GetStatus() == Loader::ResultStatus::Success) {
                return IsSwitch2TitleId(nsp.GetProgramTitleID()) || HasSwitch2ExeFS(nsp.GetExeFS());
            }
        }
        if (lower_name.ends_with(".xci") || lower_name.ends_with(".xcz")) {
            FileSys::XCI xci(file);
            if (xci.GetStatus() == Loader::ResultStatus::Success) {
                if (IsSwitch2TitleId(xci.GetProgramTitleID())) return true;
                if (const auto prog_nca = xci.GetProgramNCAFile(); prog_nca != nullptr) {
                    FileSys::NCA nca(prog_nca);
                    if (nca.GetStatus() == Loader::ResultStatus::Success) {
                        return IsSwitch2TitleId(nca.GetTitleId()) || HasSwitch2ExeFS(nca.GetExeFS());
                    }
                }
                return false;
            }
        }
        if (lower_name.ends_with(".nx")) return Loader::AppLoader_NX::ReadPlatform(file, known_program_id) == 2;
    }
    for (size_t i = 0; i + 16 <= lower_name.size(); ++i) {
        if (lower_name.compare(i, 4, "0400") == 0 &&
            (i == 0 || !std::isxdigit(static_cast<unsigned char>(lower_name[i - 1]))) &&
            (i + 16 == lower_name.size() || !std::isxdigit(static_cast<unsigned char>(lower_name[i + 16]))) &&
            std::all_of(lower_name.begin() + i, lower_name.begin() + i + 16,
                        [](unsigned char ch) { return std::isxdigit(ch) != 0; })) {
            return true;
        }
    }
    return false;
}

} // namespace

struct System::Impl {
    explicit Impl(System& system)
        : kernel{system}, fs_controller{system}, hid_core{kernel}, cpu_manager{system},
          reporter{system}, applet_manager{system}, frontend_applets{system}, profile_manager{} {}

    u64 program_id;

    void Initialize(System& system) {
        memory_layout_mode = Settings::values.memory_layout_mode.GetValue();
        is_multicore = Settings::values.use_multi_core.GetValue();
        extended_memory_layout = memory_layout_mode != Settings::MemoryLayout::Memory_4Gb;
        device_memory.reset();
        core_timing.SetMulticore(is_multicore);
        core_timing.Initialize([&system]() { system.RegisterHostThread(); });
        // Create a default fs if one doesn't already exist.
        if (virtual_filesystem == nullptr) {
            virtual_filesystem = std::make_shared<FileSys::RealVfsFilesystem>();
        }
        if (content_provider == nullptr) {
            content_provider = std::make_unique<FileSys::ContentProviderUnion>();
        }
        // Create default implementations of applets if one is not provided.
        frontend_applets.SetDefaultAppletsIfMissing();
        auto const is_async_gpu = Settings::values.use_asynchronous_gpu_emulation.GetValue();
        kernel.SetMulticore(is_multicore);
        cpu_manager.SetMulticore(is_multicore);
        cpu_manager.SetAsyncGpu(is_async_gpu);
    }

    void EnsureDeviceMemoryInitialized() {
        if (!device_memory.has_value()) [[unlikely]]
            device_memory.emplace();
    }

    void ReinitializeIfNecessary(System& system) {
        const bool layout_changed =
            memory_layout_mode != Settings::values.memory_layout_mode.GetValue();
        const bool must_reinitialize =
            layout_changed || is_multicore != Settings::values.use_multi_core.GetValue();
        if (must_reinitialize) {
            LOG_DEBUG(Kernel, "Re-initializing (memory layout: {}, multicore: {})",
                      Settings::values.memory_layout_mode.GetValue(),
                      Settings::values.use_multi_core.GetValue());
            Initialize(system);
        }
        EnsureDeviceMemoryInitialized();
    }

    void RefreshTime(System& system) {
        if (!system.IsPoweredOn() || system.IsShuttingDown()) {
            return;
        }

        auto settings_service =
            system.ServiceManager().GetService<Service::Set::ISystemSettingsServer>("set:sys",
                                                                                    false);
        auto static_service_a =
            system.ServiceManager().GetService<Service::Glue::Time::StaticService>("time:a", false);

        auto static_service_s =
            system.ServiceManager().GetService<Service::PSC::Time::StaticService>("time:s", false);

        if (!settings_service || !static_service_a || !static_service_s) {
            return;
        }

        std::shared_ptr<Service::PSC::Time::SystemClock> user_clock;
        static_service_a->GetStandardUserSystemClock(&user_clock);

        std::shared_ptr<Service::PSC::Time::SystemClock> local_clock;
        static_service_a->GetStandardLocalSystemClock(&local_clock);

        std::shared_ptr<Service::PSC::Time::SystemClock> network_clock;
        static_service_s->GetStandardNetworkSystemClock(&network_clock);

        std::shared_ptr<Service::Glue::Time::TimeZoneService> timezone_service;
        static_service_a->GetTimeZoneService(&timezone_service);

        Service::PSC::Time::LocationName name{};
        auto new_name = Settings::GetTimeZoneString(Settings::values.time_zone_index.GetValue());
        std::memcpy(name.data(), new_name.data(), (std::min)(name.size(), new_name.size()));

        timezone_service->SetDeviceLocationName(name);

        u64 time_offset = 0;
        if (Settings::values.custom_rtc_enabled) {
            time_offset = Settings::values.custom_rtc_offset.GetValue();
        }

        const auto posix_time = std::chrono::system_clock::now().time_since_epoch();
        const u64 current_time =
            +std::chrono::duration_cast<std::chrono::seconds>(posix_time).count();
        const u64 new_time = current_time + time_offset;

        Service::PSC::Time::SystemClockContext context{};
        settings_service->SetUserSystemClockContext(context);
        user_clock->SetCurrentTime(new_time);

        local_clock->SetCurrentTime(new_time);

        network_clock->GetSystemClockContext(&context);
        settings_service->SetNetworkSystemClockContext(context);
        network_clock->SetCurrentTime(new_time);
    }

    void Run() {
        std::unique_lock<std::mutex> lk(suspend_guard);

        kernel.SuspendEmulation(false);
        core_timing.SyncPause(false);
        is_paused.store(false, std::memory_order_relaxed);
    }

    void Pause() {
        std::unique_lock<std::mutex> lk(suspend_guard);

        core_timing.SyncPause(true);
        kernel.SuspendEmulation(true);
        is_paused.store(true, std::memory_order_relaxed);
    }

    bool IsPaused() const {
        return is_paused.load(std::memory_order_relaxed);
    }

    std::unique_lock<std::mutex> StallApplication() {
        std::unique_lock<std::mutex> lk(suspend_guard);
        kernel.SuspendEmulation(true);
        core_timing.SyncPause(true);
        return lk;
    }

    void UnstallApplication() {
        if (!IsPaused()) {
            core_timing.SyncPause(false);
            kernel.SuspendEmulation(false);
        }
    }

    void SetNVDECActive(bool is_nvdec_active) {
        nvdec_active = is_nvdec_active;
    }

    bool GetNVDECActive() {
        return nvdec_active;
    }

    void InitializeDebugger(System& system, u16 port) {
        debugger.emplace(system, port);
    }

    void InitializeKernel(System& system) {
        LOG_DEBUG(Core, "initialized OK");
        // Setting changes may require a full system reinitialization (e.g., disabling multicore).
        ReinitializeIfNecessary(system);
        EnsureDeviceMemoryInitialized();
        kernel.Initialize();
    }

    SystemResultStatus SetupForApplicationProcess(System& system, Frontend::EmuWindow& emu_window) {
        host1x_core.emplace(system);
        VideoCore::CreateGPU(gpu_core, emu_window, system);
        if (!gpu_core)
            return SystemResultStatus::ErrorVideoCore;

        audio_core.emplace(system);

        service_manager = std::make_shared<Service::SM::ServiceManager>(kernel);
        services.emplace(service_manager, system, stop_event.get_token());

        is_powered_on = true;
        exit_locked = false;
        exit_requested = false;

        if (Settings::values.enable_renderdoc_hotkey) {
            renderdoc_api.emplace();
        }

        LOG_DEBUG(Core, "Initialized OK");

        return SystemResultStatus::Success;
    }

    SystemResultStatus Load(System& system, Frontend::EmuWindow& emu_window, const std::string& filepath, Service::AM::FrontendAppletParameters& params) {
        ClearLastLoadError();
        Settings::RefreshDebugOverrides();
        SetShuttingDown(false);
        if (params.launch_type == Service::AM::LaunchType::FrontendInitiated) {
            fs_controller.InitTempStorage();
        }

        FileSys::VirtualFile file;
        app_loader.reset();
        if (preloaded_loader != nullptr && preloaded_filepath == filepath &&
            params.program_index >= 0 &&
            preloaded_program_index == static_cast<std::size_t>(params.program_index) &&
            (params.program_id == 0 || preloaded_program_id == params.program_id)) {
            file = std::move(preloaded_file);
            app_loader = std::move(preloaded_loader);
        }
        ClearPreloadedLoader();
        if (file == nullptr) {
            file = GetGameFileFromPath(virtual_filesystem, filepath);
        }
        if (file == nullptr) {
            LOG_ERROR(Core, "Failed to open game file '{}'", filepath);
            RecordLoadError(fmt::format("Failed to open game file '{}'", filepath));
        }

        // Obtain app_loader and read container metadata FIRST so Switch 2 detection, 12 GiB
        // layout, and 31.25 MHz clock prioritize NPDM/container metadata over filename heuristics.
        if (!app_loader && file != nullptr) {
            app_loader = Loader::GetLoader(system, file, params.program_id, params.program_index);
        }
        if (params.program_id == 0 && app_loader != nullptr) {
            app_loader->ReadProgramId(params.program_id);
        }
        if (params.program_id == 0 && file != nullptr) {
            const std::string fname = file->GetName();
            for (size_t i = 0; i + 16 <= fname.size(); ++i) {
                if ((fname.compare(i, 4, "0400") == 0 || fname.compare(i, 4, "0100") == 0) &&
                    (i == 0 || !std::isxdigit(static_cast<unsigned char>(fname[i - 1]))) &&
                    (i + 16 == fname.size() || !std::isxdigit(static_cast<unsigned char>(fname[i + 16])))) {
                    u64 parsed = 0;
                    const auto [ptr, ec] = std::from_chars(fname.data() + i, fname.data() + i + 16, parsed, 16);
                    if (ec == std::errc{} && ptr == fname.data() + i + 16 && parsed != 0) {
                        params.program_id = parsed;
                        break;
                    }
                }
            }
        }

        if (params.program_id != 0) {
            Settings::SetCurrentProgramID(params.program_id);
        }

        const bool detected_switch2 =
            IsSwitch2TitleId(params.program_id) ||
            (virtual_filesystem != nullptr && IsSwitch2Program(file, params.program_id, app_loader.get()));
        const bool switch2_program = Settings::ResolveSwitch2Mode(detected_switch2);
        Settings::SetCurrentProgramIsSwitch2(switch2_program);
        Settings::SetAstcRecompressionOverride(std::nullopt);

        // S2-UI-16: Unconditionally enforce RAM safety clamp on Switch 2 titles (even if 10/12 GiB selected).
        if (switch2_program) {
#if defined(ANDROID) || defined(__ANDROID__)
            constexpr bool is_android = true;
#else
            constexpr bool is_android = false;
#endif
            const u64 host_phys_ram = Common::GetMemInfo().TotalPhysicalMemory;
            const bool limited_ram = is_android || (host_phys_ram < (14ULL * 1024ULL * 1024ULL * 1024ULL));
            const auto cur_mem = Settings::values.memory_layout_mode.GetValue();
            if (host_phys_ram > 0 && host_phys_ram < (5500ULL * 1024ULL * 1024ULL)) {
                if (cur_mem != Settings::MemoryLayout::Memory_4Gb) {
                    LOG_WARNING(Core, "Switch 2 program ({:016X}): <=4 GiB host RAM, clamping layout to 4 GiB to prevent OOM", params.program_id);
                    Settings::values.memory_layout_mode.SetGlobal(false);
                    Settings::values.memory_layout_mode.SetValue(Settings::MemoryLayout::Memory_4Gb);
                }
            } else if (host_phys_ram > 0 && host_phys_ram < (9000ULL * 1024ULL * 1024ULL)) {
                if (cur_mem != Settings::MemoryLayout::Memory_6Gb) {
                    LOG_WARNING(Core, "Switch 2 program ({:016X}): <=8 GiB host RAM, clamping layout to 6 GiB to prevent host OOM", params.program_id);
                    Settings::values.memory_layout_mode.SetGlobal(false);
                    Settings::values.memory_layout_mode.SetValue(Settings::MemoryLayout::Memory_6Gb);
                }
            } else if (limited_ram) {
                if (cur_mem == Settings::MemoryLayout::Memory_10Gb ||
                    cur_mem == Settings::MemoryLayout::Memory_12Gb ||
                    cur_mem == Settings::MemoryLayout::Memory_6Gb ||
                    cur_mem == Settings::MemoryLayout::Memory_4Gb) {
                    LOG_WARNING(Core, "Switch 2 program ({:016X}): host RAM < 14 GiB or Android, setting layout to 8 GiB", params.program_id);
                    Settings::values.memory_layout_mode.SetGlobal(false);
                    Settings::values.memory_layout_mode.SetValue(Settings::MemoryLayout::Memory_8Gb);
                }
            } else if (cur_mem != Settings::MemoryLayout::Memory_12Gb) {
                LOG_INFO(Core, "Switch 2 program ({:016X}): activating 12 GiB memory layout and Ampere T239 profile", params.program_id);
                Settings::values.memory_layout_mode.SetGlobal(false);
                Settings::values.memory_layout_mode.SetValue(Settings::MemoryLayout::Memory_12Gb);
            }
        }

        // Switch 2 games use a 31.25 MHz counter clock instead of the Switch 1 19.2 MHz clock.
        // Debugging\nx2_cntfrq_override (or opted-in EDEN_NX2_CNTFRQ) allows forcing a specific
        // frequency for profiling / experiments without silently altering release timing.
        u64 forced_cntfrq = 0;
        if (const char* value = Settings::GetDebugOverride("EDEN_NX2_CNTFRQ");
            value != nullptr && *value != '\0') {
            char* endptr = nullptr;
            const u64 parsed = std::strtoull(value, &endptr, 10);
            if (endptr != value && *endptr == '\0' && parsed > 0) {
                forced_cntfrq = parsed;
            } else {
                LOG_WARNING(Core, "Ignoring invalid nx2_cntfrq_override value '{}'", value);
            }
        }
        // Apply unified compatibility profile (GameFixDatabase) before kernel init so memory layout
        // and per-game compatibility overrides take effect consistently across Desktop, Android,
        // and CLI while respecting user opt-out, per-game custom settings, and key exclusions.
        if (Core::GameFixDatabase::AreFixesEnabled()) {
            if (!Core::GameFixDatabase::HasSessionAppliedProfile(params.program_id)) {
                Core::GameFixDatabase::ApplyProfileDirectly(params.program_id, filepath);
            }

            // Switch 2 platform baseline for titles without a dedicated JSON profile entry
            // (applied only to global, non-excluded settings; user per-game overrides are preserved).
            if (switch2_program) {
                auto apply_s2_default = [](const char* key_name, auto& setting, auto target_val) {
                    if (Core::GameFixDatabase::IsKeyExcluded(key_name)) {
                        LOG_INFO(Core, "[GameFix] Skipped Switch 2 baseline '{}' (excluded by user)", key_name);
                        return;
                    }
                    if (!setting.UsingGlobal()) {
                        return;
                    }
                    const auto prev_val = setting.GetValue();
                    setting.SetGlobal(false);
                    setting.SetValue(target_val);
                    if (prev_val != target_val) {
                        LOG_INFO(Core, "[GameFix] Applied Switch 2 baseline override: {}", key_name);
                    }
                };

                const bool is_dkb = Common::Compat::HasQuirk(
                    params.program_id, Common::Compat::Quirk::DkbSwitch2Baseline);
#ifndef __ANDROID__
                apply_s2_default("System\\eco_thermal_mode", Settings::values.eco_thermal_mode, false);
#else
                if (Common::GetMemInfo().TotalPhysicalMemory < (10ULL * 1024ULL * 1024ULL * 1024ULL) &&
                    Settings::values.resolution_setup.GetValue() > Settings::ResolutionSetup::Res1X) {
                    apply_s2_default("Renderer\\resolution_setup", Settings::values.resolution_setup,
                                     Settings::ResolutionSetup::Res1X);
                    Settings::UpdateRescalingInfo();
                }
#endif
                apply_s2_default("Renderer\\early_release_fences", Settings::values.early_release_fences, false);
                apply_s2_default("Renderer\\enable_frame_skipping", Settings::values.enable_frame_skipping, false);
                if (!Common::Compat::HasQuirk(params.program_id,
                                              Common::Compat::Quirk::PreserveDrsResolutionLock)) {
                    apply_s2_default("Renderer\\drs_resolution_lock", Settings::values.drs_resolution_lock, false);
                }
                apply_s2_default("Renderer\\sync_memory_operations", Settings::values.sync_memory_operations, false);
                apply_s2_default("Renderer\\use_fast_gpu_time", Settings::values.use_fast_gpu_time, false);
                apply_s2_default("Renderer\\dynamic_performance_scaler", Settings::values.dynamic_performance_scaler, false);
#ifdef __ANDROID__
                apply_s2_default("Renderer\\vram_budget_governor", Settings::values.vram_budget_governor, true);
#else
                // Pre-renderer host RAM check; GPU VRAM <= 8 GiB is enforced below once Renderer exists
                // (in GameSettings::LoadOverrides and post-SetupForApplicationProcess).
                if (Common::GetMemInfo().TotalPhysicalMemory < (16ULL * 1024ULL * 1024ULL * 1024ULL)) {
                    apply_s2_default("Renderer\\vram_budget_governor", Settings::values.vram_budget_governor, true);
                }
#endif
                apply_s2_default("Renderer\\smart_shader_throttle", Settings::values.smart_shader_throttle, false);
                apply_s2_default("Renderer\\use_video_framerate", Settings::values.use_video_framerate, false);
                apply_s2_default("Renderer\\enable_gpu_buffer_readback", Settings::values.enable_gpu_buffer_readback, false);
                apply_s2_default("Renderer\\optimize_spirv_output", Settings::values.optimize_spirv_output,
                                 Settings::SpirvOptimizeMode::Never);
                if (is_dkb) {
                    apply_s2_default("Renderer\\skip_cpu_inner_invalidation", Settings::values.skip_cpu_inner_invalidation, false);
                } else {
                    apply_s2_default("Renderer\\use_reactive_flushing", Settings::values.use_reactive_flushing, false);
                }
                apply_s2_default("Renderer\\use_asynchronous_shaders", Settings::values.use_asynchronous_shaders, true);
                apply_s2_default("Renderer\\gpu_fence_behavior", Settings::values.gpu_fence_behavior,
                                 Settings::GpuFenceBehavior::Default);
                if (Settings::values.nvdec_emulation.GetValue() == Settings::NvdecEmulation::Hybrid) {
                    apply_s2_default("Renderer\\nvdec_emulation", Settings::values.nvdec_emulation,
                                     Settings::NvdecEmulation::Gpu);
                }
                if (Settings::values.cpu_accuracy.GetValue() == Settings::CpuAccuracy::Unsafe) {
                    apply_s2_default("Cpu\\cpu_accuracy", Settings::values.cpu_accuracy, Settings::CpuAccuracy::Auto);
                }
                if (Settings::values.max_anisotropy.GetValue() > Settings::AnisotropyMode::X16 &&
                    Settings::values.max_anisotropy.GetValue() != Settings::AnisotropyMode::None) {
                    apply_s2_default("Renderer\\max_anisotropy", Settings::values.max_anisotropy,
                                     Settings::AnisotropyMode::Automatic);
                }
                apply_s2_default("Core\\cpu_clock", Settings::values.cpu_clock, Settings::CpuClock::Normal);
                apply_s2_default("Core\\gpu_clock", Settings::values.gpu_clock, Settings::GpuClock::Normal);
                if (Settings::values.gpu_accuracy.GetValue() != Settings::GpuAccuracy::Normal) {
                    apply_s2_default("Renderer\\gpu_accuracy", Settings::values.gpu_accuracy,
                                     Settings::GpuAccuracy::Normal);
                }
            }
        } else {
            LOG_INFO(Core, "[GameFix] Compatibility overrides disabled by user for {:016X}; preserving all user settings",
                     params.program_id);
        }

        const u64 cntfrq = forced_cntfrq != 0 ? forced_cntfrq
                           : switch2_program  ? Common::WallClock::Switch2CNTFRQ
                                              : Common::WallClock::CNTFRQ;
        Common::g_wall_clock.SetGuestCNTFRQ(cntfrq);
        Common::g_wall_clock.SetGuestCPUFreq(
            switch2_program ? Common::WallClock::Switch2CPUTickFreq : Common::WallClock::CPUTickFreq);
        LOG_INFO(Core, "Guest counter frequency: {} Hz (CPU base: {} Hz)", cntfrq,
                 Common::g_wall_clock.GetGuestCPUFreq());

        InitializeKernel(system);

        // Create the application process
        Loader::ResultStatus load_result{};
        std::vector<u8> control;
        auto process = Service::AM::CreateApplicationProcess(control, app_loader, load_result, system, file, params.program_id, params.program_index);
        if (load_result != Loader::ResultStatus::Success) {
            LOG_CRITICAL(Core, "Failed to load ROM (Error {})!", load_result);
            ShutdownMainProcess();
            return SystemResultStatus(u32(SystemResultStatus::ErrorLoader) + u32(load_result));
        }

        if (!app_loader) {
            LOG_CRITICAL(Core, "Failed to obtain loader for {}!", filepath);
            ShutdownMainProcess();
            return SystemResultStatus::ErrorGetLoader;
        }

        if (app_loader->ReadProgramId(params.program_id) != Loader::ResultStatus::Success) {
            LOG_ERROR(Core, "Failed to find program id for ROM!");
        }

        std::string name = "Unknown program";
        if (app_loader->ReadTitle(name) != Loader::ResultStatus::Success) {
            LOG_ERROR(Core, "Failed to read title for ROM!");
        }

        LOG_INFO(Core, "[{} {} | {}] Loading {} ({:016X}) ...",
                 Core::StormEngine::STORM_CORE_NAME,
                 Core::StormEngine::STORM_ENGINE_VERSION,
                 Core::StormEngine::STORM_COMPILER_NAME,
                 name, params.program_id);
        Common::Log::AttachGameLog(params.program_id, name);
        Service::StubTelemetry::Get().BeginSession(params.program_id, name);

        // Expose program id to dump sites and other global readers.
        Settings::SetCurrentProgramID(params.program_id);

        // Track launch time for frontend launches
        LaunchTimestampCache::SaveLaunchTimestamp(params.program_id);

        // Make the process created be the application
        kernel.MakeApplicationProcess(process->GetHandle());

        // Probe Vulkan physical device vendor before SetupForApplicationProcess so per-game
        // GPU/Vulkan overrides apply BEFORE RendererVulkan, PipelineCache, and TextureCache init.
        // Cache the probed vendor per (vulkan_device, window_type, custom_driver_name) so
        // subsequent game launches skip OpenLibrary + CreateInstance + EnumeratePhysicalDevices.
        if (Settings::values.renderer_backend.GetValue() == Settings::RendererBackend::Vulkan) {
            try {
                struct CachedVulkanProbe {
                    u32 vendor_id{};
                    std::string device_name;
                    bool is_xclipse{};
                };
                static std::mutex s_probe_cache_mutex;
                static std::unordered_map<std::string, CachedVulkanProbe> s_probe_cache;
                const s32 dev_idx = Settings::values.vulkan_device.GetValue();
                const std::string probe_key = fmt::format(
                    "{}|{}|{}", dev_idx, static_cast<u32>(emu_window.GetWindowInfo().type),
                    Vulkan::GetCustomDriverDisplayName());

                bool cache_hit = false;
                CachedVulkanProbe cached{};
                {
                    std::scoped_lock lock{s_probe_cache_mutex};
                    if (const auto it = s_probe_cache.find(probe_key); it != s_probe_cache.end()) {
                        cached = it->second;
                        cache_hit = true;
                    }
                }

                if (cache_hit) {
                    if (cached.is_xclipse) {
                        Core::GameFixDatabase::SetDetectedGpuVendor("Xclipse");
                    } else {
                        Core::GameFixDatabase::SetDetectedGpuVendorFromDriver(
                            cached.vendor_id, cached.device_name);
                    }
                } else {
                    auto probe_ctx = emu_window.CreateSharedContext();
                    if (auto lib = Vulkan::OpenLibrary(probe_ctx.get()); lib && lib->IsOpen()) {
                        Vulkan::vk::InstanceDispatch dld{};
                        auto instance = Vulkan::CreateInstance(
                            *lib, dld, VK_API_VERSION_1_1, emu_window.GetWindowInfo().type, false, {});
                        const auto physical_devices = instance.EnumeratePhysicalDevices();
                        if (!physical_devices.empty()) {
                            const size_t safe_idx =
                                (dev_idx >= 0 && static_cast<size_t>(dev_idx) < physical_devices.size())
                                    ? static_cast<size_t>(dev_idx)
                                    : 0;
                            const Vulkan::vk::PhysicalDevice phys_dev{physical_devices[safe_idx], dld};
                            const auto props = phys_dev.GetProperties();
                            std::string dev_name{props.deviceName};
                            const bool is_xclipse =
                                dev_name.find("Xclipse") != std::string::npos ||
                                dev_name.find("xclipse") != std::string::npos;
                            {
                                std::scoped_lock lock{s_probe_cache_mutex};
                                s_probe_cache.emplace(
                                    probe_key, CachedVulkanProbe{props.vendorID, dev_name, is_xclipse});
                            }
                            if (is_xclipse) {
                                Core::GameFixDatabase::SetDetectedGpuVendor("Xclipse");
                            } else {
                                Core::GameFixDatabase::SetDetectedGpuVendorFromDriver(
                                    props.vendorID, std::move(dev_name));
                            }
                        }
                    }
                }
            } catch (const std::exception& e) {
                // Fall back to existing detected vendor / post-init LoadOverrides
                LOG_WARNING(Core, "Pre-init GPU vendor probe skipped: {}", e.what());
            }
        }

        // Apply base/known-vendor GameFix overrides BEFORE GPU / PipelineCache / DmaPusher initialization
        Core::GameFixDatabase::ReapplyVendorOverrides(params.program_id);
        if (Core::GameFixDatabase::AreFixesEnabled() &&
            Common::Compat::HasQuirk(params.program_id,
                                     Common::Compat::Quirk::ForceSquashedIteratedBlend)) {
            Settings::values.use_squashed_iterated_blend = true;
        }

        // Set up the rest of the system.
        SystemResultStatus init_result{SetupForApplicationProcess(system, emu_window)};
        if (init_result != SystemResultStatus::Success) {
            LOG_CRITICAL(Core, "Failed to initialize system (Error {})!", int(init_result));
            ShutdownMainProcess();
            return init_result;
        }

        // Apply full GPU-vendor overrides immediately once Renderer exists, before CPU/pipeline loading
        program_id = params.program_id;
        GameSettings::LoadOverrides(params.program_id, gpu_core->Renderer());
#ifndef __ANDROID__
        if (switch2_program && Core::GameFixDatabase::AreFixesEnabled() &&
            !Core::GameFixDatabase::IsKeyExcluded("Renderer\\vram_budget_governor") &&
            Settings::values.vram_budget_governor.UsingGlobal()) {
            const u64 vram_bytes = gpu_core->Renderer().GetDeviceLocalMemoryBytes();
            if (vram_bytes > 0 && vram_bytes <= (8ULL * 1024ULL * 1024ULL * 1024ULL)) {
                Settings::values.vram_budget_governor.SetGlobal(false);
                Settings::values.vram_budget_governor.SetValue(true);
                LOG_INFO(Core,
                         "[GameFix] Enabled Switch 2 Renderer\\vram_budget_governor for constrained VRAM ({} MiB <= 8 GiB)",
                         vram_bytes >> 20);
            }
        }
#endif
        Common::Log::WriteGameDiag(
            "SESSION.CONFIG",
            fmt::format(
                "switch2={} mem_layout={} cpu_acc={} gpu_acc={} dyna={} async_shaders={} reactive_flush={} vram_gov={} spirv_opt={} scale={} aa={} res={} eco_thermal={}",
                switch2_program, static_cast<int>(Settings::values.memory_layout_mode.GetValue()),
                static_cast<int>(Settings::values.cpu_accuracy.GetValue()),
                static_cast<int>(Settings::values.gpu_accuracy.GetValue()),
                static_cast<int>(Settings::values.dyna_state.GetValue()),
                Settings::values.use_asynchronous_shaders.GetValue(),
                Settings::values.use_reactive_flushing.GetValue(),
                Settings::values.vram_budget_governor.GetValue(),
                static_cast<int>(Settings::values.optimize_spirv_output.GetValue()),
                static_cast<int>(Settings::values.scaling_filter.GetValue()),
                static_cast<int>(Settings::values.anti_aliasing.GetValue()),
                static_cast<int>(Settings::values.resolution_setup.GetValue()),
                Settings::values.eco_thermal_mode.GetValue()));

        // Waiting for GPU before initializing CPU
        cpu_manager.Initialize();

        // Register with applet manager
        // All threads are started, begin main process execution, now that we're in the clear
        applet_manager.CreateAndInsertByFrontendAppletParameters(std::move(process), params);

        if (Settings::values.gamecard_inserted) {
            if (Settings::values.gamecard_current_game) {
                fs_controller.SetGameCard(GetGameFileFromPath(virtual_filesystem, filepath));
            } else if (!Settings::values.gamecard_path.GetValue().empty()) {
                const auto& gamecard_path = Settings::values.gamecard_path.GetValue();
                fs_controller.SetGameCard(GetGameFileFromPath(virtual_filesystem, gamecard_path));
            }
        }

        perf_stats.emplace(params.program_id);
        // Reset counters and set time origin to current frame
        GetAndResetPerfStats();
        perf_stats->BeginSystemFrame();

        if (auto room_member = Network::GetRoomMember().lock();
            room_member && room_member->IsConnected()) {
            std::string title_version;
            FileSys::NACP app_nacp;
            if (app_loader && app_loader->ReadControlData(app_nacp) == Loader::ResultStatus::Success) {
                title_version = app_nacp.GetVersionString();
            }
            if (title_version.empty()) {
                const FileSys::PatchManager pm(params.program_id, system.GetFileSystemController(),
                                               system.GetContentProvider());
                const auto metadata = pm.GetControlMetadata();
                if (metadata.first != nullptr) {
                    title_version = metadata.first->GetVersionString();
                }
            }
            Network::GameInfo game_info;
            game_info.name = name;
            game_info.id = params.program_id;
            game_info.version = title_version;
            room_member->SendGameInfo(game_info);
        }
        return SystemResultStatus::Success;
    }

    void ShutdownMainProcess() {
        std::scoped_lock shutdown_lock{shutdown_mutex};
        if (!is_powered_on.load() && !gpu_core && !host1x_core && !services && !app_loader) {
            SetShuttingDown(false);
            return;
        }
        const auto shutdown_t0 = std::chrono::steady_clock::now();
        const auto elapsed_ms = [&] { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - shutdown_t0).count(); };
        SetShuttingDown(true);
        Common::ADPF::Shutdown();

        // Reset per-game flags
        Settings::values.use_squashed_iterated_blend = false;
        Settings::RestoreGlobalState(false);
        Core::GameFixDatabase::ResetSessionTracking();

        // Once powered off, services stop writing replies, so a guest thread whose IPC call
        // completes would read its own request back and abort (2010-0212, a Userspace PANIC on
        // every stop). Keep guest threads from running again first; the wait for running ones
        // comes after the GPU has released any that it holds in host code.
        kernel.PrepareShutdown();
        if (service_manager) service_manager->NotifyShutdown();
        kernel.RequestSuspendEmulation();
        const bool was_powered_on = is_powered_on.exchange(false);
        exit_locked = false;
        exit_requested = false;
        if (gpu_core) {
            LOG_INFO(Core, "ShutdownMainProcess: [0/10] gpu_core.SignalShutdown (+{} ms)", elapsed_ms());
            gpu_core->SignalShutdown();
        }
        if (host1x_core) {
            host1x_core->GetSyncpointManager().NotifyShutdown();
        }
        stop_event.request_stop();
        core_timing.SyncPause(false);
        Network::CancelPendingSocketOperations();
        LOG_INFO(Core, "ShutdownMainProcess: [1/10] kernel.SuspendEmulation (+{} ms)", elapsed_ms());
        const bool all_suspended = kernel.SuspendEmulation(true);
        if (!all_suspended) {
            LOG_WARNING(Core, "ShutdownMainProcess: guest cores remained active during suspend wait; closing services and joining CPU threads before teardown");
        }
        LOG_INFO(Core, "ShutdownMainProcess: [2/10] kernel.CloseServices (+{} ms)", elapsed_ms());
        kernel.CloseServices();
        if (was_powered_on || !all_suspended) {
            LOG_INFO(Core, "ShutdownMainProcess: [3/10] kernel.ShutdownCores (+{} ms)", elapsed_ms());
            kernel.ShutdownCores();
        }
        LOG_INFO(Core, "ShutdownMainProcess: [4/10] cpu_manager.Shutdown (+{} ms)", elapsed_ms());
        cpu_manager.Shutdown();
        kernel.FinalizeDeferredServices();
        core_timing.SyncPause(true);
        if (gpu_core) {
            gpu_core->NotifyShutdown();
        }

        // Stop and clear cheat engines first so a running cheat tick cannot access freed mutexes.
        core_timing.UnscheduleEvent(cheat_engines_event, Timing::UnscheduleEventType::NoWait);
        {
            std::scoped_lock lock{cheat_engines_mutex};
            cheat_engines.clear();
        }
        // Tear down services (nvdrv/nvmap/vi/am) BEFORE host1x & gpu_core so DeviceMemoryManager::Unmap()
        // always runs while Tegra::GPU (device_inter) is still alive (fixes 0xC0000005 crash on Stop!).
        LOG_INFO(Core, "ShutdownMainProcess: [5/10] services.reset (+{} ms)", elapsed_ms());
        services.reset();
        LOG_INFO(Core, "ShutdownMainProcess: [6/10] service_manager.reset (+{} ms)", elapsed_ms());
        service_manager.reset();
        LOG_INFO(Core, "ShutdownMainProcess: [7/10] audio_core.reset (+{} ms)", elapsed_ms());
        audio_core.reset();
        if (host1x_core) {
            host1x_core->Shutdown();
            host1x_core->MemoryManager().BindInterface(nullptr);
        }
        LOG_INFO(Core, "ShutdownMainProcess: [8/10] gpu_core.reset (+{} ms)", elapsed_ms());
        gpu_core.reset();
        LOG_INFO(Core, "ShutdownMainProcess: [9/10] host1x_core.reset (+{} ms)", elapsed_ms());
        host1x_core.reset();
        fs_controller.Reset();
        main_nso_begin = 0;
        main_nso_size = 0;
        core_timing.ClearPendingEvents();
        app_loader.reset();
        ClearPreloadedLoader();
        perf_stats.reset();

        debugger.reset();
        LOG_INFO(Core, "ShutdownMainProcess: [10/10] kernel.Shutdown (+{} ms)", elapsed_ms());
        kernel.Shutdown();
        device_memory.reset();
        stop_event = {};
        Network::RestartSocketOperations();

        if (auto room_member = Network::GetRoomMember().lock()) {
            Network::GameInfo game_info{};
            room_member->SendGameInfo(game_info);
        }

        arp_manager.ResetAll();
        Settings::SetCurrentProgramID(0); Settings::SetCurrentProgramIsSwitch2(false);
        Common::g_wall_clock.SetGuestCNTFRQ(Common::WallClock::CNTFRQ); Common::g_wall_clock.SetGuestCPUFreq(Common::WallClock::CPUTickFreq);
        SetShuttingDown(false);

        LOG_INFO(Core, "ShutdownMainProcess: DONE ({} ms)", elapsed_ms());
        Service::StubTelemetry::Get().EndSession();
        Common::Log::DetachGameLog();
    }

    bool IsShuttingDown() const {
        return is_shutting_down;
    }

    void SetShuttingDown(bool shutting_down) {
        is_shutting_down = shutting_down;
    }

    Loader::ResultStatus GetGameName(std::string& out) const {
        return app_loader ? app_loader->ReadTitle(out) : Loader::ResultStatus::ErrorNotInitialized;
    }

    PerfStatsResults GetAndResetPerfStats() {
        return perf_stats->GetAndResetStats(core_timing.GetGlobalTimeUs());
    }

    // Cheats run only for the application process, which is also the one frontends show.
    Memory::CheatEngine* FindApplicationCheatEngine() const {
        const auto it = cheat_engines.find(kernel.ApplicationProcess());
        return it != cheat_engines.end() ? it->second.get() : nullptr;
    }

    Timing::CoreTiming core_timing;
    Kernel::KernelCore kernel;
    // Outlive applet owners so process finalization can always unregister its engine.
    mutable std::mutex cheat_engines_mutex;
    std::unordered_map<const Kernel::KProcess*, std::unique_ptr<Memory::CheatEngine>> cheat_engines;
    // Scheduled while any engine is registered.
    std::shared_ptr<Timing::EventType> cheat_engines_event{Timing::CreateEvent(
        "CheatEngine::FrameCallback",
        [this](s64, std::chrono::nanoseconds) -> std::optional<std::chrono::nanoseconds> {
            std::scoped_lock lock{cheat_engines_mutex};
            if (auto* const engine = FindApplicationCheatEngine()) {
                engine->Execute();
            }
            return std::nullopt;
        })};
    /// RealVfsFilesystem instance
    FileSys::VirtualFilesystem virtual_filesystem;
    Service::FileSystem::FileSystemController fs_controller;
    Core::HID::HIDCore hid_core;
    CpuManager cpu_manager;
    Reporter reporter;
    /// Applets
    Service::AM::AppletManager applet_manager;
    Service::AM::Frontend::FrontendAppletHolder frontend_applets;
    /// APM (Performance) services
    Service::APM::Controller apm_controller{core_timing};
    /// Service State
    Service::Glue::ARPManager arp_manager;
    Service::Account::ProfileManager profile_manager;
    /// Network instance
    Network::NetworkInstance network_instance;
    Core::SpeedLimiter speed_limiter;
    ExecuteProgramCallback execute_program_callback;
    ExitCallback exit_callback;

    std::optional<Service::Services> services;
    std::optional<Core::Debugger> debugger;
    std::optional<Service::KernelHelpers::ServiceContext> general_channel_context;
    std::optional<Service::Event> general_channel_event;
    std::optional<Core::PerfStats> perf_stats;
    std::optional<Tegra::Host1x::Host1x> host1x_core;
    std::optional<Core::DeviceMemory> device_memory;
    std::optional<AudioCore::AudioCore> audio_core;
    std::optional<Tools::Freezer> memory_freezer;
    std::optional<Tools::RenderdocAPI> renderdoc_api;
    std::optional<Tegra::GPU> gpu_core;

    std::array<Core::GPUDirtyMemoryManager, Core::Hardware::NUM_CPU_CORES + 1> gpu_dirty_memory_managers;
    std::vector<std::vector<u8>> user_channel;
    std::vector<std::vector<u8>> general_channel;

    std::array<u64, Core::Hardware::NUM_CPU_CORES> dynarmic_ticks{};
    std::array<u8, 0x20> build_id{};

    /// Service manager
    std::shared_ptr<Service::SM::ServiceManager> service_manager;
    /// ContentProviderUnion instance
    std::unique_ptr<FileSys::ContentProviderUnion> content_provider;
    /// AppLoader used to load the current executing application
    std::unique_ptr<Loader::AppLoader> app_loader;
    std::string preloaded_filepath;
    FileSys::VirtualFile preloaded_file;
    std::unique_ptr<Loader::AppLoader> preloaded_loader;
    u64 preloaded_program_id{0};
    std::size_t preloaded_program_index{0};
    void ClearPreloadedLoader() {
        preloaded_filepath.clear();
        preloaded_file.reset();
        preloaded_loader.reset();
        preloaded_program_id = 0;
        preloaded_program_index = 0;
    }
    std::stop_source stop_event;

    mutable std::mutex suspend_guard;
    std::mutex shutdown_mutex;
    std::mutex general_channel_mutex;
    std::atomic_bool is_paused{};
    std::atomic_bool is_shutting_down{};
    std::atomic_bool is_powered_on{};
    bool is_multicore : 1 = false;
    bool extended_memory_layout : 1 = false;
    Settings::MemoryLayout memory_layout_mode{Settings::MemoryLayout::Memory_4Gb};
    bool exit_locked : 1 = false;
    bool exit_requested : 1 = false;
    bool nvdec_active : 1 = false;
    u64 main_nso_begin{};
    u64 main_nso_size{};

    void EnsureGeneralChannelInitialized(System& system) {
        if (!general_channel_event) {
            general_channel_context.emplace(system, "GeneralChannel");
            general_channel_event.emplace(*general_channel_context);
        }
    }
};

System::System() : impl{std::make_unique<Impl>(*this)} {}

System::~System() = default;

CpuManager& System::GetCpuManager() {
    return impl->cpu_manager;
}

const CpuManager& System::GetCpuManager() const {
    return impl->cpu_manager;
}

void System::Initialize() { impl->Initialize(*this); }
void System::Run() { impl->Run(); }
void System::Pause() { impl->Pause(); }
bool System::IsPaused() const { return impl->IsPaused(); }
void System::ShutdownMainProcess() { impl->ShutdownMainProcess(); }
bool System::IsShuttingDown() const { return impl->IsShuttingDown(); }
void System::SetShuttingDown(bool shutting_down) { impl->SetShuttingDown(shutting_down); }
void System::DetachDebugger() {
    if (impl->debugger) impl->debugger->NotifyShutdown();
}
std::unique_lock<std::mutex> System::StallApplication() { return impl->StallApplication(); }
void System::UnstallApplication() { impl->UnstallApplication(); }
void System::SetNVDECActive(bool is_nvdec_active) { impl->SetNVDECActive(is_nvdec_active); }
bool System::GetNVDECActive() { return impl->GetNVDECActive(); }
void System::InitializeDebugger() { impl->InitializeDebugger(*this, Settings::values.gdbstub_port.GetValue()); }
SystemResultStatus System::Load(Frontend::EmuWindow& emu_window, const std::string& filepath, Service::AM::FrontendAppletParameters& params) { return impl->Load(*this, emu_window, filepath, params); }
void System::SetPreloadedLoader(const std::string& filepath, FileSys::VirtualFile file, std::unique_ptr<Loader::AppLoader> loader, u64 program_id, std::size_t program_index) {
    impl->preloaded_filepath = filepath;
    impl->preloaded_file = std::move(file);
    impl->preloaded_loader = std::move(loader);
    impl->preloaded_program_id = program_id;
    impl->preloaded_program_index = program_index;
}
u64 System::GetPreloadedProgramId(const std::string& filepath) const {
    if (!impl->preloaded_loader || impl->preloaded_filepath != filepath) return 0;
    if (impl->preloaded_program_id == 0) {
        if (impl->preloaded_loader->ReadProgramId(impl->preloaded_program_id) != Loader::ResultStatus::Success || impl->preloaded_program_id == 0) {
            std::vector<u64> pids;
            if (impl->preloaded_loader->ReadProgramIds(pids) == Loader::ResultStatus::Success && !pids.empty()) impl->preloaded_program_id = pids[0];
        }
    }
    return impl->preloaded_program_id;
}
void System::ClearPreloadedLoader() { impl->ClearPreloadedLoader(); }
bool System::IsPoweredOn() const { return impl->is_powered_on.load(std::memory_order::relaxed); }
void System::PrepareReschedule(const u32 core_index) { impl->kernel.PrepareReschedule(core_index); }
size_t System::GetCurrentHostThreadID() const { return impl->kernel.GetCurrentHostThreadID(); }

std::span<GPUDirtyMemoryManager> System::GetGPUDirtyMemoryManager() {
    return impl->gpu_dirty_memory_managers;
}

void System::GatherGPUDirtyMemory(std::function<void(PAddr, size_t)>& callback) {
    for (auto& manager : impl->gpu_dirty_memory_managers) {
        manager.Gather(callback);
    }
}

PerfStatsResults System::GetAndResetPerfStats() {
    return impl->GetAndResetPerfStats();
}

Kernel::PhysicalCore& System::CurrentPhysicalCore() {
    return impl->kernel.CurrentPhysicalCore();
}

const Kernel::PhysicalCore& System::CurrentPhysicalCore() const {
    return impl->kernel.CurrentPhysicalCore();
}

/// Gets the global scheduler
Kernel::GlobalSchedulerContext& System::GlobalSchedulerContext() {
    return impl->kernel.GlobalSchedulerContext();
}

/// Gets the global scheduler
const Kernel::GlobalSchedulerContext& System::GlobalSchedulerContext() const {
    return impl->kernel.GlobalSchedulerContext();
}

Kernel::KProcess* System::ApplicationProcess() {
    return impl->kernel.ApplicationProcess();
}

void System::EnsureDeviceMemoryInitialized() { impl->EnsureDeviceMemoryInitialized(); }
Core::DeviceMemory& System::DeviceMemory() {
    impl->EnsureDeviceMemoryInitialized();
    return *impl->device_memory;
}
const Core::DeviceMemory& System::DeviceMemory() const {
    impl->EnsureDeviceMemoryInitialized();
    return *impl->device_memory;
}

const Kernel::KProcess* System::ApplicationProcess() const {
    return impl->kernel.ApplicationProcess();
}

Memory::Memory& System::ApplicationMemory() {
    return impl->kernel.ApplicationProcess()->GetMemory();
}

const Core::Memory::Memory& System::ApplicationMemory() const {
    return impl->kernel.ApplicationProcess()->GetMemory();
}

Tegra::GPU& System::GPU() {
    return *impl->gpu_core;
}

const Tegra::GPU& System::GPU() const {
    return *impl->gpu_core;
}

Tegra::Host1x::Host1x& System::Host1x() {
    return *impl->host1x_core;
}

const Tegra::Host1x::Host1x& System::Host1x() const {
    return *impl->host1x_core;
}

VideoCore::RendererBase& System::Renderer() {
    return impl->gpu_core->Renderer();
}

const VideoCore::RendererBase& System::Renderer() const {
    return impl->gpu_core->Renderer();
}

Kernel::KernelCore& System::Kernel() {
    return impl->kernel;
}

const Kernel::KernelCore& System::Kernel() const {
    return impl->kernel;
}

HID::HIDCore& System::HIDCore() {
    return impl->hid_core;
}

const HID::HIDCore& System::HIDCore() const {
    return impl->hid_core;
}

AudioCore::AudioCore& System::AudioCore() {
    return *impl->audio_core;
}

const AudioCore::AudioCore& System::AudioCore() const {
    return *impl->audio_core;
}

Timing::CoreTiming& System::CoreTiming() {
    return impl->core_timing;
}

const Timing::CoreTiming& System::CoreTiming() const {
    return impl->core_timing;
}

Core::PerfStats& System::GetPerfStats() {
    return *impl->perf_stats;
}

const Core::PerfStats& System::GetPerfStats() const {
    return *impl->perf_stats;
}

Core::SpeedLimiter& System::SpeedLimiter() {
    return impl->speed_limiter;
}

const Core::SpeedLimiter& System::SpeedLimiter() const {
    return impl->speed_limiter;
}

u64 System::GetApplicationProcessProgramID() const {
    if (!IsPoweredOn() || !impl || !impl->kernel.ApplicationProcess()) {
        return 0;
    }
    return impl->kernel.ApplicationProcess()->GetProgramId();
}

Loader::ResultStatus System::GetGameName(std::string& out) const {
    return impl->GetGameName(out);
}

bool System::HasAppLoader() const noexcept {
    return impl && impl->app_loader != nullptr;
}

Loader::AppLoader& System::GetAppLoader() {
    return *impl->app_loader;
}

const Loader::AppLoader& System::GetAppLoader() const {
    return *impl->app_loader;
}

void System::SetFilesystem(FileSys::VirtualFilesystem vfs) {
    impl->virtual_filesystem = std::move(vfs);
}

FileSys::VirtualFilesystem System::GetFilesystem() const {
    if (!impl->virtual_filesystem) {
        impl->virtual_filesystem = std::make_shared<FileSys::RealVfsFilesystem>();
    }
    return impl->virtual_filesystem;
}

void System::RegisterCheatList(Kernel::KProcess& process, Memory::CheatList list,
                               const std::array<u8, 0x20>& build_id, u64 main_region_begin,
                               u64 main_region_size) {
    constexpr auto CHEAT_ENGINE_NS = std::chrono::nanoseconds{1000000000 / 12};

    if (list.cheats.empty() && list.menu.empty()) {
        UnregisterCheatList(process);
        return;
    }

    if (main_region_begin != 0) {
        impl->main_nso_begin = main_region_begin;
        impl->main_nso_size = main_region_size;
    }
    const u64 effective_begin = (main_region_begin != 0) ? main_region_begin : impl->main_nso_begin;
    const u64 effective_size = (main_region_size != 0) ? main_region_size : impl->main_nso_size;
    auto engine = std::make_unique<Memory::CheatEngine>(*this, process, std::move(list), build_id, effective_begin, effective_size);
    std::scoped_lock lock{impl->cheat_engines_mutex};
    if (auto it = impl->cheat_engines.find(&process); it != impl->cheat_engines.end() && it->second) it->second->RestoreOriginalCode();
    if (impl->cheat_engines.empty())
        impl->core_timing.ScheduleLoopingEvent(CHEAT_ENGINE_NS, CHEAT_ENGINE_NS, impl->cheat_engines_event);
    impl->cheat_engines.insert_or_assign(&process, std::move(engine));
}

void System::UnregisterCheatList(const Kernel::KProcess& process) {
    std::scoped_lock lock{impl->cheat_engines_mutex};
    if (auto it = impl->cheat_engines.find(&process); it != impl->cheat_engines.end()) {
        if (it->second) it->second->RestoreOriginalCode();
        impl->cheat_engines.erase(it);
        if (impl->cheat_engines.empty()) impl->core_timing.UnscheduleEvent(impl->cheat_engines_event, Timing::UnscheduleEventType::NoWait);
    }
}

void System::ReloadCheatList(Memory::CheatList list) {
    auto* const process = impl->kernel.ApplicationProcess();
    if (process == nullptr) return;
    if (list.cheats.empty() && list.menu.empty()) { UnregisterCheatList(*process); return; }
    RegisterCheatList(*process, std::move(list), GetApplicationProcessBuildID(), impl->main_nso_begin, impl->main_nso_size);
}

std::vector<Memory::RuntimeCheatInfo> System::GetRuntimeCheats() const {
    std::scoped_lock lock{impl->cheat_engines_mutex};
    const auto* const engine = impl->FindApplicationCheatEngine();
    return engine != nullptr ? engine->GetCheats() : std::vector<Memory::RuntimeCheatInfo>{};
}

bool System::SetCheatEnabled(u32 id, bool enabled) {
    std::scoped_lock lock{impl->cheat_engines_mutex};
    auto* const engine = impl->FindApplicationCheatEngine();
    return engine != nullptr && engine->SetCheatEnabled(id, enabled);
}

void System::SetMainNsoParameters(u64 main_region_begin, u64 main_region_size) {
    impl->main_nso_begin = main_region_begin;
    impl->main_nso_size = main_region_size;
}

u64 System::GetMainNsoBase() const {
    return impl->main_nso_begin;
}

u64 System::GetMainNsoSize() const {
    return impl->main_nso_size;
}

bool System::HasCheatEngine() const {
    std::scoped_lock lock{impl->cheat_engines_mutex};
    return impl->FindApplicationCheatEngine() != nullptr;
}

void System::SetFrontendAppletSet(Service::AM::Frontend::FrontendAppletSet&& set) {
    impl->frontend_applets.SetFrontendAppletSet(std::move(set));
}

Service::AM::Frontend::FrontendAppletHolder& System::GetFrontendAppletHolder() {
    return impl->frontend_applets;
}

const Service::AM::Frontend::FrontendAppletHolder& System::GetFrontendAppletHolder() const {
    return impl->frontend_applets;
}

Service::AM::AppletManager& System::GetAppletManager() {
    return impl->applet_manager;
}

void System::SetContentProvider(std::unique_ptr<FileSys::ContentProviderUnion> provider) {
    impl->content_provider = std::move(provider);
}

FileSys::ContentProvider& System::GetContentProvider() {
    if (!impl->content_provider) {
        impl->content_provider = std::make_unique<FileSys::ContentProviderUnion>();
    }
    return *impl->content_provider;
}

const FileSys::ContentProvider& System::GetContentProvider() const {
    if (!impl->content_provider) {
        impl->content_provider = std::make_unique<FileSys::ContentProviderUnion>();
    }
    return *impl->content_provider;
}

FileSys::ContentProviderUnion& System::GetContentProviderUnion() {
    if (!impl->content_provider) {
        impl->content_provider = std::make_unique<FileSys::ContentProviderUnion>();
    }
    return *impl->content_provider;
}

const FileSys::ContentProviderUnion& System::GetContentProviderUnion() const {
    if (!impl->content_provider) {
        impl->content_provider = std::make_unique<FileSys::ContentProviderUnion>();
    }
    return *impl->content_provider;
}

Service::FileSystem::FileSystemController& System::GetFileSystemController() {
    return impl->fs_controller;
}

const Service::FileSystem::FileSystemController& System::GetFileSystemController() const {
    return impl->fs_controller;
}

void System::RegisterContentProvider(FileSys::ContentProviderUnionSlot slot,
                                     FileSys::ContentProvider* provider) {
    if (!impl->content_provider) {
        impl->content_provider = std::make_unique<FileSys::ContentProviderUnion>();
    }
    impl->content_provider->SetSlot(slot, provider);
}

const Reporter& System::GetReporter() const {
    return impl->reporter;
}

Service::Glue::ARPManager& System::GetARPManager() {
    return impl->arp_manager;
}

const Service::Glue::ARPManager& System::GetARPManager() const {
    return impl->arp_manager;
}

Service::APM::Controller& System::GetAPMController() {
    return impl->apm_controller;
}

const Service::APM::Controller& System::GetAPMController() const {
    return impl->apm_controller;
}

Service::Account::ProfileManager& System::GetProfileManager() {
    return impl->profile_manager;
}

const Service::Account::ProfileManager& System::GetProfileManager() const {
    return impl->profile_manager;
}

void System::SetExitLocked(bool locked) {
    impl->exit_locked = locked;
}

bool System::GetExitLocked() const {
    return impl->exit_locked;
}

void System::SetExitRequested(bool requested) {
    impl->exit_requested = requested;
}

bool System::GetExitRequested() const {
    return impl->exit_requested;
}

void System::SetApplicationProcessBuildID(const CurrentBuildProcessID& id) {
    impl->build_id = id;
    Settings::SetCurrentProgramBuildID(id);
}

const System::CurrentBuildProcessID& System::GetApplicationProcessBuildID() const {
    return impl->build_id;
}

Service::SM::ServiceManager& System::ServiceManager() {
    return *impl->service_manager;
}

const Service::SM::ServiceManager& System::ServiceManager() const {
    return *impl->service_manager;
}

void System::RegisterCoreThread(std::size_t id) {
    impl->kernel.RegisterCoreThread(id);
}

void System::RegisterHostThread() {
    impl->kernel.RegisterHostThread();
}

bool System::IsMulticore() const {
    return impl->is_multicore;
}

bool System::DebuggerEnabled() const {
    return Settings::values.use_gdbstub.GetValue();
}

Core::Debugger& System::GetDebugger() {
    return *impl->debugger;
}

const Core::Debugger& System::GetDebugger() const {
    return *impl->debugger;
}

Tools::RenderdocAPI& System::GetRenderdocAPI() {
    return *impl->renderdoc_api;
}

void System::RunServer(std::unique_ptr<Service::ServerManager>&& server_manager) {
    return impl->kernel.RunServer(std::move(server_manager));
}

void System::RegisterExecuteProgramCallback(ExecuteProgramCallback&& callback) {
    impl->execute_program_callback = std::move(callback);
}

void System::ExecuteProgram(std::size_t program_index) {
    if (impl->execute_program_callback) {
        impl->execute_program_callback(program_index);
    } else {
        LOG_CRITICAL(Core, "execute_program_callback must be initialized by the frontend");
    }
}

/// @brief Gets a reference to the user channel stack.
/// It is used to transfer data between programs.
std::vector<std::vector<u8>>& System::GetUserChannel() {
    return impl->user_channel;
}

std::vector<std::vector<u8>>& System::GetGeneralChannel() {
    return impl->general_channel;
}

void System::PushGeneralChannelData(std::vector<u8>&& data) {
    std::scoped_lock lk{impl->general_channel_mutex};
    impl->EnsureGeneralChannelInitialized(*this);
    const bool was_empty = impl->general_channel.empty();
    impl->general_channel.push_back(std::move(data));
    if (was_empty) {
        impl->general_channel_event->Signal(impl->kernel);
    }
}

bool System::TryPopGeneralChannel(std::vector<u8>& out_data) {
    std::scoped_lock lk{impl->general_channel_mutex};
    if (!impl->general_channel_event || impl->general_channel.empty()) {
        return false;
    }
    out_data = std::move(impl->general_channel.back());
    impl->general_channel.pop_back();
    if (impl->general_channel.empty()) {
        impl->general_channel_event->Clear(impl->kernel);
    }
    return true;
}

Service::Event& System::GetGeneralChannelEvent() {
    std::scoped_lock lk{impl->general_channel_mutex};
    impl->EnsureGeneralChannelInitialized(*this);
    return *impl->general_channel_event;
}

void System::RegisterExitCallback(ExitCallback&& callback) {
    impl->exit_callback = std::move(callback);
}

void System::Exit() {
    if (impl->exit_callback) {
        impl->exit_callback();
    } else {
        LOG_CRITICAL(Core, "exit_callback must be initialized by the frontend");
    }
}

void System::ApplySettings() {
    Settings::UpdateGPUAccuracy();
    if (IsPoweredOn()) {
        Settings::RequestResolutionUpdate();
    } else {
        Settings::UpdateRescalingInfo();
    }
    impl->RefreshTime(*this);

    if (IsPoweredOn()) {
        ApplicationMemory().RefreshSettings();
        Renderer().RefreshBaseSettings();
        GetAppletManager().OperationModeChanged();
    }
}

} // namespace Core
