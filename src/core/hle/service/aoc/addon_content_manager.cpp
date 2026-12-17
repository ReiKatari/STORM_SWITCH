// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include "core/hle/kernel/svc_results.h"
#include <cctype>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <vector>

#include "common/compat_registry.h"
#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/nca_metadata.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/hle/kernel/k_event.h"
#include "core/hle/service/aoc/addon_content_manager.h"
#include "core/hle/service/aoc/purchase_event_manager.h"
#include "core/hle/service/cmif_serialization.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/server_manager.h"
#include "core/loader/loader.h"

namespace Service::AOC {

static void AppendParsedDlcIds(const FileSys::Patch& patch, u64 base_title_id,
                               std::vector<u32>& out) {
    std::stringstream ss(patch.version);
    std::string item;
    while (std::getline(ss, item, ',')) {
        const auto first = item.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) {
            continue;
        }
        const auto last = item.find_last_not_of(" \t\r\n");
        const std::string trimmed = item.substr(first, last - first + 1);
        try {
            std::size_t parsed_len = 0;
            const unsigned long parsed = std::stoul(trimmed, &parsed_len, 10);
            if (parsed_len != trimmed.size()) {
                LOG_WARNING(Service_AOC,
                            "Ignoring trailing characters in DLC index '{}' (patch '{}', title {:016X})",
                            trimmed, patch.name, base_title_id);
                continue;
            }
            out.push_back(static_cast<u32>(parsed));
        } catch (const std::invalid_argument& e) {
            LOG_WARNING(Service_AOC,
                        "Malformed DLC index '{}' in patch '{}' for title {:016X}: {}",
                        trimmed, patch.name, base_title_id, e.what());
        } catch (const std::out_of_range& e) {
            LOG_WARNING(Service_AOC,
                        "Out-of-range DLC index '{}' in patch '{}' for title {:016X}: {}",
                        trimmed, patch.name, base_title_id, e.what());
        }
    }
}

static bool CheckAOCTitleIDMatchesBase(u64 title_id, u64 base) {
    const u64 aoc_base = FileSys::GetBaseTitleID(title_id);
    if (aoc_base == base) {
        return true;
    }
    const u64 base_prefix = base & 0xFF00000000000000ULL;
    // Bidirectional Switch 2 Edition (0400...) <-> Switch 1 (0100...) DLC/Upgrade matching
    if (base_prefix == 0x0400000000000000ULL) {
        const u64 mapped_s1 = (base & 0x00FFFFFFFFFFFFFFULL) | 0x0100000000000000ULL;
        if (aoc_base == mapped_s1) {
            return true;
        }
    } else if (base_prefix == 0x0100000000000000ULL) {
        const u64 mapped_s2 = (base & 0x00FFFFFFFFFFFFFFULL) | 0x0400000000000000ULL;
        if (aoc_base == mapped_s2) {
            return true;
        }
    }
    return false;
}

static u64 GetCallerAOCBaseTitleID(Core::System& system, const ClientProcessId& process_id) {
    u64 program_id = system.GetApplicationProcessProgramID();
    const auto& process_list = system.Kernel().GetProcessList();
    for (const auto& proc_ref : process_list) {
        const auto* process = proc_ref.GetPointerUnsafe();
        if (process != nullptr && process->GetProcessId() == process_id.pid) {
            program_id = process->GetProgramId();
            break;
        }
    }
    if (FileSys::GetBaseTitleID(program_id) ==
        FileSys::GetBaseTitleID(system.GetApplicationProcessProgramID())) {
        FileSys::NACP control;
        if (system.GetAppLoader().ReadControlData(control) == Loader::ResultStatus::Success &&
            control.GetDLCBaseTitleId() != 0) {
            return control.GetDLCBaseTitleId();
        }
    }
    const FileSys::PatchManager pm{program_id, system.GetFileSystemController(),
                                   system.GetContentProvider()};
    const auto metadata = pm.GetControlMetadata();
    if (metadata.first && metadata.first->GetDLCBaseTitleId() != 0) {
        return metadata.first->GetDLCBaseTitleId();
    }
    if ((program_id & 0xFF00000000000000ULL) == 0x0400000000000000ULL) {
        return (program_id & 0x00FFFFFFFFFFFFFFULL) | 0x0100000000000000ULL;
    }
    return FileSys::GetAOCBaseTitleID(program_id);
}

static std::vector<u64> AccumulateAOCTitleIDs(Core::System& system) {
    std::vector<u64> add_on_content;
    const auto& rcu = system.GetContentProvider();
    const u64 current_base_id = FileSys::GetBaseTitleID(system.GetApplicationProcessProgramID());
    const auto list_data =
        rcu.ListEntriesFilter(FileSys::TitleType::AOC, FileSys::ContentRecordType::Data);
    for (const FileSys::ContentProviderEntry& rce : list_data) {
        if (current_base_id == 0 || CheckAOCTitleIDMatchesBase(rce.title_id, current_base_id)) {
            add_on_content.push_back(rce.title_id);
        }
    }

    const auto list_prog =
        rcu.ListEntriesFilter(FileSys::TitleType::AOC, FileSys::ContentRecordType::Program);
    for (const FileSys::ContentProviderEntry& rce : list_prog) {
        if (current_base_id == 0 || CheckAOCTitleIDMatchesBase(rce.title_id, current_base_id)) {
            add_on_content.push_back(rce.title_id);
        }
    }

    std::sort(add_on_content.begin(), add_on_content.end());
    add_on_content.erase(std::unique(add_on_content.begin(), add_on_content.end()),
                         add_on_content.end());

    add_on_content.erase(
        std::remove_if(
            add_on_content.begin(), add_on_content.end(),
            [&rcu](u64 tid) {
                auto entry = rcu.GetEntry(tid, FileSys::ContentRecordType::Data);
                if (entry == nullptr) {
                    entry = rcu.GetEntry(tid, FileSys::ContentRecordType::Program);
                }
                if (entry == nullptr) {
                    LOG_WARNING(Service_AOC, "DLC title_id={:016X} has no Data or Program entry in ContentProvider, ignoring", tid);
                    return true;
                }
                if (entry->GetStatus() != Loader::ResultStatus::Success &&
                    entry->GetStatus() != Loader::ResultStatus::ErrorMissingBKTRBaseRomFS) {
                    LOG_WARNING(Service_AOC, "DLC title_id={:016X} has invalid NCA status ({}), ignoring",
                                tid, static_cast<int>(entry->GetStatus()));
                    return true;
                }
                if (entry->GetRomFS() == nullptr) {
                    LOG_WARNING(Service_AOC, "DLC title_id={:016X} has no RomFS payload, ignoring", tid);
                    return true;
                }
                LOG_INFO(Service_AOC, "Indexed DLC title_id={:016X}", tid);
                return false;
            }),
        add_on_content.end());
    return add_on_content;
}

IAddOnContentManager::IAddOnContentManager(Core::System& system_)
    : ServiceFramework{system_, "aoc:u"}, add_on_content{AccumulateAOCTitleIDs(system)},
      service_context{system_, "aoc:u"} {
    // clang-format off
    static const FunctionInfo functions[] = {
        {0, D<&IAddOnContentManager::CountAddOnContentByApplicationId>, "CountAddOnContentByApplicationId"},
        {1, D<&IAddOnContentManager::ListAddOnContentByApplicationId>, "ListAddOnContentByApplicationId"},
        {2, D<&IAddOnContentManager::CountAddOnContent>, "CountAddOnContent"},
        {3, D<&IAddOnContentManager::ListAddOnContent>, "ListAddOnContent"},
        {4, D<&IAddOnContentManager::GetAddOnContentBaseIdByApplicationId>, "GetAddOnContentBaseIdByApplicationId"},
        {5, D<&IAddOnContentManager::GetAddOnContentBaseId>, "GetAddOnContentBaseId"},
        {6, D<&IAddOnContentManager::PrepareAddOnContentByApplicationId>, "PrepareAddOnContentByApplicationId"},
        {7, D<&IAddOnContentManager::PrepareAddOnContent>, "PrepareAddOnContent"},
        {8, D<&IAddOnContentManager::GetAddOnContentListChangedEvent>, "GetAddOnContentListChangedEvent"},
        {9, D<&IAddOnContentManager::GetAddOnContentLostErrorCode>, "GetAddOnContentLostErrorCode"},
        {10, D<&IAddOnContentManager::GetAddOnContentListChangedEventWithProcessId>, "GetAddOnContentListChangedEventWithProcessId"},
        {11, D<&IAddOnContentManager::NotifyMountAddOnContent>, "NotifyMountAddOnContent"},
        {12, D<&IAddOnContentManager::NotifyUnmountAddOnContent>, "NotifyUnmountAddOnContent"},
        {13, D<&IAddOnContentManager::CheckAddOnContentMountStatus>, "CheckAddOnContentMountStatus"},
        {50, D<&IAddOnContentManager::CheckAddOnContentMountStatus>, "CheckAddOnContentMountStatus"},
        {100, D<&IAddOnContentManager::CreateEcPurchasedEventManager>, "CreateEcPurchasedEventManager"},
        {101, D<&IAddOnContentManager::CreatePermanentEcPurchasedEventManager>, "CreatePermanentEcPurchasedEventManager"},
    };
    // clang-format on

    RegisterHandlers(functions);

    aoc_change_event = service_context.CreateEvent("GetAddOnContentListChanged:Event");
}

IAddOnContentManager::~IAddOnContentManager() {
    service_context.CloseEvent(aoc_change_event);
}

Result IAddOnContentManager::CountAddOnContentByApplicationId(Out<u32> out_count,
                                                              u64 application_id) {
    if (application_id == 0) {
        application_id = system.GetApplicationProcessProgramID();
    }
    const auto base_id = FileSys::GetBaseTitleID(application_id);

    const auto disabled = Settings::GetDisabledAddons(base_id);
    if (std::find(disabled.begin(), disabled.end(), "DLC") != disabled.end()) {
        *out_count = 0;
        LOG_INFO(Service_AOC, "CountAddOnContentByApplicationId: DLC disabled in settings for {:016X}", base_id);
        R_SUCCEED();
    }

    // Dynamic refresh in case DLCs were registered after service init
    if (add_on_content.empty()) {
        add_on_content = AccumulateAOCTitleIDs(system);
    }

    *out_count = static_cast<u32>(
        std::count_if(add_on_content.begin(), add_on_content.end(),
                      [base_id](u64 tid) { return CheckAOCTitleIDMatchesBase(tid, base_id); }));

    // Fallback: check PatchManager or special collection title ID
    if (*out_count == 0) {
        const FileSys::PatchManager pm{base_id, system.GetFileSystemController(), system.GetContentProvider()};
        for (const auto& patch : pm.GetPatches()) {
            if (patch.type == FileSys::PatchType::DLC && patch.enabled) {
                // If DLC patch has indices in version string e.g. "1, 2, 3"
                if (!patch.version.empty()) {
                    u32 parsed_count = 0;
                    std::stringstream ss(patch.version);
                    std::string item;
                    while (std::getline(ss, item, ',')) {
                        parsed_count++;
                    }
                    *out_count = std::max(*out_count, parsed_count);
                } else {
                    *out_count = std::max(*out_count, 1u);
                }
            }
        }
        if (*out_count == 0 &&
            Common::Compat::HasQuirk(base_id, Common::Compat::Quirk::SynthesizeDefaultDlcIds123)) {
            // Assassin's Creed: The Rebel Collection: 3 DLCs (Rogue, French Audio, Extra Audio)
            *out_count = 3;
        }
    }

    LOG_INFO(Service_AOC, "CountAddOnContentByApplicationId: application_id={:016X} (base={:016X}) returned count={}",
             application_id, base_id, *out_count);

    R_SUCCEED();
}

Result IAddOnContentManager::ListAddOnContentByApplicationId(
    Out<u32> out_count, OutBuffer<BufferAttr_HipcMapAlias> out_addons, u32 offset, u32 count,
    u64 application_id) {
    if (application_id == 0) {
        application_id = system.GetApplicationProcessProgramID();
    }
    const auto base_id = FileSys::GetBaseTitleID(application_id);

    // Dynamic refresh in case DLCs were registered after service init
    if (add_on_content.empty()) {
        add_on_content = AccumulateAOCTitleIDs(system);
    }

    std::vector<u32> out;
    const auto disabled = Settings::GetDisabledAddons(base_id);
    if (std::find(disabled.begin(), disabled.end(), "DLC") == disabled.end()) {
        for (u64 content_id : add_on_content) {
            if (!CheckAOCTitleIDMatchesBase(content_id, base_id)) {
                continue;
            }

            out.push_back(static_cast<u32>(FileSys::GetAOCID(content_id)));
        }

        if (out.empty()) {
            const FileSys::PatchManager pm{base_id, system.GetFileSystemController(), system.GetContentProvider()};
            for (const auto& patch : pm.GetPatches()) {
                if (patch.type == FileSys::PatchType::DLC && patch.enabled && !patch.version.empty()) {
                    AppendParsedDlcIds(patch, base_id, out);
                }
            }
            if (out.empty() &&
                Common::Compat::HasQuirk(base_id,
                                         Common::Compat::Quirk::SynthesizeDefaultDlcIds123)) {
                // Rogue, French Audio Pack, Audio Pack
                out = {1, 2, 3};
            }
        }

        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
    }

    R_UNLESS(out.size() >= offset, Kernel::ResultOutOfRange);

    *out_count = static_cast<u32>(std::min<size_t>(out.size() - offset, count));
    std::rotate(out.begin(), out.begin() + offset, out.end());

    if (*out_count > 0 && out_addons.data() != nullptr) {
        std::memcpy(out_addons.data(), out.data(), *out_count * sizeof(u32));
    }

    LOG_INFO(Service_AOC, "ListAddOnContentByApplicationId: app_id={:016X} (base={:016X}) offset={} count={} returned out_count={} addons=[{}]",
             application_id, base_id, offset, count, *out_count, fmt::join(out, ", "));

    R_SUCCEED();
}

Result IAddOnContentManager::GetAddOnContentBaseIdByApplicationId(Out<u64> out_title_id,
                                                                  u64 application_id) {
    if (application_id == 0) {
        application_id = system.GetApplicationProcessProgramID();
    }
    const FileSys::PatchManager pm{application_id, system.GetFileSystemController(),
                                   system.GetContentProvider()};

    const auto res = pm.GetControlMetadata();
    if (res.first == nullptr) {
        *out_title_id = FileSys::GetAOCBaseTitleID(application_id);
    } else {
        *out_title_id = res.first->GetDLCBaseTitleId();
        if (*out_title_id == 0) {
            *out_title_id = FileSys::GetAOCBaseTitleID(application_id);
        }
    }

    LOG_INFO(Service_AOC, "GetAddOnContentBaseIdByApplicationId: app_id={:016X} returned out_title_id={:016X}",
             application_id, *out_title_id);

    R_SUCCEED();
}

Result IAddOnContentManager::PrepareAddOnContentByApplicationId(s32 addon_index,
                                                                u64 application_id) {
    LOG_INFO(Service_AOC, "PrepareAddOnContentByApplicationId: addon_index={}, app_id={:016X}",
             addon_index, application_id);

    R_SUCCEED();
}

Result IAddOnContentManager::GetAddOnContentLostErrorCode(Out<u32> out_error_code, u32 index,
                                                          u64 application_id) {
    LOG_INFO(Service_AOC, "GetAddOnContentLostErrorCode: index={}, app_id={:016X}", index,
             application_id);

    *out_error_code = 0;
    R_SUCCEED();
}

Result IAddOnContentManager::CountAddOnContent(Out<u32> out_count, ClientProcessId process_id) {
    const auto current = GetCallerAOCBaseTitleID(system, process_id);
    const auto base_id = FileSys::GetBaseTitleID(current);

    const auto disabled = Settings::GetDisabledAddons(base_id);
    if (std::find(disabled.begin(), disabled.end(), "DLC") != disabled.end()) {
        *out_count = 0;
        LOG_INFO(Service_AOC, "CountAddOnContent: DLC disabled in settings, returned count=0 (process_id={})", process_id.pid);
        R_SUCCEED();
    }

    // Dynamic refresh in case DLCs were registered after service init
    if (add_on_content.empty()) {
        add_on_content = AccumulateAOCTitleIDs(system);
    }

    *out_count = static_cast<u32>(
        std::count_if(add_on_content.begin(), add_on_content.end(),
                      [base_id](u64 tid) { return CheckAOCTitleIDMatchesBase(tid, base_id); }));

    // Fallback: check PatchManager or special collection title ID
    if (*out_count == 0) {
        const FileSys::PatchManager pm{base_id, system.GetFileSystemController(), system.GetContentProvider()};
        for (const auto& patch : pm.GetPatches()) {
            if (patch.type == FileSys::PatchType::DLC && patch.enabled) {
                if (!patch.version.empty()) {
                    u32 parsed_count = 0;
                    std::stringstream ss(patch.version);
                    std::string item;
                    while (std::getline(ss, item, ',')) {
                        parsed_count++;
                    }
                    *out_count = std::max(*out_count, parsed_count);
                } else {
                    *out_count = std::max(*out_count, 1u);
                }
            }
        }
        if (*out_count == 0 &&
            Common::Compat::HasQuirk(base_id, Common::Compat::Quirk::SynthesizeDefaultDlcIds123)) {
            *out_count = 3;
        }
    }

    LOG_INFO(Service_AOC, "CountAddOnContent: title_id={:016X} (base={:016X}) returned count={} (process_id={})",
             current, base_id, *out_count, process_id.pid);

    R_SUCCEED();
}

Result IAddOnContentManager::ListAddOnContent(Out<u32> out_count,
                                              OutBuffer<BufferAttr_HipcMapAlias> out_addons,
                                              u32 offset, u32 count, ClientProcessId process_id) {
    const auto current = FileSys::GetBaseTitleID(GetCallerAOCBaseTitleID(system, process_id));

    // Dynamic refresh in case DLCs were registered after service init
    if (add_on_content.empty()) {
        add_on_content = AccumulateAOCTitleIDs(system);
    }

    std::vector<u32> out;
    const auto disabled = Settings::GetDisabledAddons(current);
    if (std::find(disabled.begin(), disabled.end(), "DLC") == disabled.end()) {
        for (u64 content_id : add_on_content) {
            if (!CheckAOCTitleIDMatchesBase(content_id, current)) {
                continue;
            }

            out.push_back(static_cast<u32>(FileSys::GetAOCID(content_id)));
        }

        if (out.empty()) {
            const FileSys::PatchManager pm{current, system.GetFileSystemController(), system.GetContentProvider()};
            for (const auto& patch : pm.GetPatches()) {
                if (patch.type == FileSys::PatchType::DLC && patch.enabled && !patch.version.empty()) {
                    AppendParsedDlcIds(patch, current, out);
                }
            }
            if (out.empty() &&
                Common::Compat::HasQuirk(current,
                                         Common::Compat::Quirk::SynthesizeDefaultDlcIds123)) {
                out = {1, 2, 3};
            }
        }

        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
    }

    R_UNLESS(out.size() >= offset, Kernel::ResultOutOfRange);

    *out_count = static_cast<u32>(std::min<size_t>(out.size() - offset, count));
    std::rotate(out.begin(), out.begin() + offset, out.end());

    if (*out_count > 0 && out_addons.data() != nullptr) {
        std::memcpy(out_addons.data(), out.data(), *out_count * sizeof(u32));
    }

    LOG_INFO(Service_AOC, "ListAddOnContent: offset={} count={} returned out_count={} addons=[{}] (process_id={})",
             offset, count, *out_count, fmt::join(out, ", "), process_id.pid);

    R_SUCCEED();
}

Result IAddOnContentManager::GetAddOnContentBaseId(Out<u64> out_title_id,
                                                   ClientProcessId process_id) {
    *out_title_id = GetCallerAOCBaseTitleID(system, process_id);

    LOG_INFO(Service_AOC, "GetAddOnContentBaseId: returned out_title_id={:016X} (process_id={})",
             *out_title_id, process_id.pid);

    R_SUCCEED();
}

Result IAddOnContentManager::PrepareAddOnContent(s32 addon_index, ClientProcessId process_id) {
    LOG_INFO(Service_AOC, "PrepareAddOnContent: addon_index={}, process_id={}", addon_index,
             process_id.pid);

    R_SUCCEED();
}

Result IAddOnContentManager::GetAddOnContentListChangedEvent(
    OutCopyHandle<Kernel::KReadableEvent> out_event) {
    LOG_DEBUG(Service_AOC, "GetAddOnContentListChangedEvent called");

    *out_event = &aoc_change_event->GetReadableEvent();

    R_SUCCEED();
}

Result IAddOnContentManager::GetAddOnContentListChangedEventWithProcessId(
    OutCopyHandle<Kernel::KReadableEvent> out_event, ClientProcessId process_id) {
    LOG_DEBUG(Service_AOC, "GetAddOnContentListChangedEventWithProcessId called (process_id={})", process_id.pid);

    *out_event = &aoc_change_event->GetReadableEvent();

    R_SUCCEED();
}

Result IAddOnContentManager::NotifyMountAddOnContent() {
    LOG_INFO(Service_AOC, "NotifyMountAddOnContent called");

    R_SUCCEED();
}

Result IAddOnContentManager::NotifyUnmountAddOnContent() {
    LOG_INFO(Service_AOC, "NotifyUnmountAddOnContent called");

    R_SUCCEED();
}

Result IAddOnContentManager::CheckAddOnContentMountStatus() {
    LOG_INFO(Service_AOC, "CheckAddOnContentMountStatus called");

    R_SUCCEED();
}

Result IAddOnContentManager::CreateEcPurchasedEventManager(
    OutInterface<IPurchaseEventManager> out_interface) {
    LOG_WARNING(Service_AOC, "(STUBBED) called");

    *out_interface = std::make_shared<IPurchaseEventManager>(system);

    R_SUCCEED();
}

Result IAddOnContentManager::CreatePermanentEcPurchasedEventManager(
    OutInterface<IPurchaseEventManager> out_interface) {
    LOG_WARNING(Service_AOC, "(STUBBED) called");

    *out_interface = std::make_shared<IPurchaseEventManager>(system);

    R_SUCCEED();
}

void LoopProcess(Core::System& system) {
    auto server_manager = std::make_unique<ServerManager>(system);
    server_manager->RegisterNamedService("aoc:u", std::make_shared<IAddOnContentManager>(system));
    ServerManager::RunServer(std::move(server_manager));
}

} // namespace Service::AOC
