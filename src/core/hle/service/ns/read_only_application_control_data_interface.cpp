// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include "core/file_sys/errors.h"
#include <vector>
#include <optional>
#include <string>

#define STBI_ONLY_JPEG 1
#include <stb_image.h>
#include <stb_image_resize.h>
#include <stb_image_write.h>

#include "common/compat_registry.h"
#include "common/settings.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/hle/kernel/k_transfer_memory.h"
#include "core/loader/loader.h"
#include "core/file_sys/patch_manager.h"
#include "core/hle/service/cmif_serialization.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/hle/service/ns/language.h"
#include "core/hle/service/ns/ns_types.h"
#include "core/hle/service/ns/ns_results.h"
#include "core/hle/service/ns/read_only_application_control_data_interface.h"
#include "core/hle/service/set/settings_server.h"
#include "core/hle/service/kernel_helpers.h"

namespace Service::NS {

namespace {

void JPGToMemory(void* context, void* data, int size) {
    auto* buffer = static_cast<std::vector<u8>*>(context);
    const auto* char_data = static_cast<const u8*>(data);
    buffer->insert(buffer->end(), char_data, char_data + size);
}

void SanitizeJPEGImageSize(std::vector<u8>& image) {
    constexpr std::size_t max_jpeg_image_size = 0x20000;
    constexpr int profile_dimensions = 174; // for grid view thingy
    int original_width, original_height, color_channels;

    auto* plain_image =
        stbi_load_from_memory(image.data(), static_cast<int>(image.size()), &original_width,
                              &original_height, &color_channels, STBI_rgb);

    if (plain_image == nullptr) {
        LOG_ERROR(Service_NS, "Failed to load JPEG for sanitization.");
        return;
    }

    if (original_width != profile_dimensions || original_height != profile_dimensions) {
        std::vector<u8> out_image(profile_dimensions * profile_dimensions * STBI_rgb);
        stbir_resize_uint8_srgb(plain_image, original_width, original_height, 0, out_image.data(),
                                profile_dimensions, profile_dimensions, 0, STBI_rgb, 0,
                                STBIR_FILTER_BOX);
        image.clear();
        if (!stbi_write_jpg_to_func(JPGToMemory, &image, profile_dimensions, profile_dimensions,
                                    STBI_rgb, out_image.data(), 90)) {
            LOG_ERROR(Service_NS, "Failed to resize the user provided image.");
        }
    }

    stbi_image_free(plain_image);

    if (image.size() > max_jpeg_image_size) {
        image.resize(max_jpeg_image_size);
    }
}

} // namespace


// IAsyncValue implementation for ListApplicationTitle
// https://switchbrew.org/wiki/NS_services#ListApplicationTitle
class IAsyncValueForListApplicationTitle final : public ServiceFramework<IAsyncValueForListApplicationTitle> {
public:
    explicit IAsyncValueForListApplicationTitle(Core::System& system_, s32 offset, s32 size)
        : ServiceFramework{system_, "IAsyncValue"}, service_context{system_, "IAsyncValue"},
          data_offset{offset}, data_size{size} {
        static const FunctionInfo functions[] = {
            {0, &IAsyncValueForListApplicationTitle::GetSize, "GetSize"},
            {1, &IAsyncValueForListApplicationTitle::Get, "Get"},
            {2, &IAsyncValueForListApplicationTitle::Cancel, "Cancel"},
            {3, &IAsyncValueForListApplicationTitle::GetErrorContext, "GetErrorContext"},
        };
        RegisterHandlers(functions);

        completion_event = service_context.CreateEvent("IAsyncValue:Completion");
        completion_event->GetReadableEvent().Signal(system.Kernel());
    }

    ~IAsyncValueForListApplicationTitle() override {
        service_context.CloseEvent(completion_event);
    }

    Kernel::KReadableEvent& ReadableEvent() const {
        return completion_event->GetReadableEvent();
    }

private:
    void GetSize(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NS, "called");
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<s64>(data_size);
    }

    void Get(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NS, "called");
        std::vector<u8> buffer(sizeof(s32));
        std::memcpy(buffer.data(), &data_offset, sizeof(s32));
        ctx.WriteBuffer(buffer);

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void Cancel(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NS, "called");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetErrorContext(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NS, "called");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* completion_event{};
    s32 data_offset;
    s32 data_size;
};

IReadOnlyApplicationControlDataInterface::IReadOnlyApplicationControlDataInterface(
    Core::System& system_)
    : ServiceFramework{system_, "IReadOnlyApplicationControlDataInterface"} {
    // clang-format off
    static const FunctionInfo functions[] = {
        {0, D<&IReadOnlyApplicationControlDataInterface::GetApplicationControlData>, "GetApplicationControlData"},
        {1, D<&IReadOnlyApplicationControlDataInterface::GetApplicationDesiredLanguage>, "GetApplicationDesiredLanguage"},
        {2, D<&IReadOnlyApplicationControlDataInterface::ConvertApplicationLanguageToLanguageCode>, "ConvertApplicationLanguageToLanguageCode"},
        {3, D<&IReadOnlyApplicationControlDataInterface::ConvertLanguageCodeToApplicationLanguage>, "ConvertLanguageCodeToApplicationLanguage"},
        {4, D<&IReadOnlyApplicationControlDataInterface::SelectApplicationDesiredLanguage>, "SelectApplicationDesiredLanguage"},
        {5, D<&IReadOnlyApplicationControlDataInterface::GetApplicationControlData2>, "GetApplicationControlData"},
        {13, &IReadOnlyApplicationControlDataInterface::ListApplicationTitle, "ListApplicationTitle"},
        {19, D<&IReadOnlyApplicationControlDataInterface::GetApplicationControlData3>, "GetApplicationControlData"},
        {23, D<&IReadOnlyApplicationControlDataInterface::GetApplicationControlData3>, "GetApplicationControlData"},
    };
    // clang-format on

    RegisterHandlers(functions);
}

IReadOnlyApplicationControlDataInterface::~IReadOnlyApplicationControlDataInterface() = default;

std::mutex IReadOnlyApplicationControlDataInterface::s_cache_mutex;
std::unordered_map<u64, IReadOnlyApplicationControlDataInterface::CachedControlData>
    IReadOnlyApplicationControlDataInterface::s_control_cache;

const IReadOnlyApplicationControlDataInterface::CachedControlData&
IReadOnlyApplicationControlDataInterface::GetOrCreateCachedControl(u64 application_id) {
    std::scoped_lock lock{s_cache_mutex};
    const auto it = s_control_cache.find(application_id);
    if (it != s_control_cache.end() && it->second.has_nacp) {
        return it->second;
    }

    CachedControlData data;
    const FileSys::PatchManager pm{application_id, system.GetFileSystemController(),
                                   system.GetContentProvider()};
    const auto control = pm.GetControlMetadata();

    if (control.first != nullptr) {
        data.nacp_bytes = control.first->GetRawBytes();
        data.language_entry = control.first->GetLanguageEntry();
        data.has_nacp = true;
    }

    if (control.second != nullptr) {
        const size_t icon_size = control.second->GetSize();
        if (icon_size > 0) {
            data.icon_bytes.resize(icon_size);
            control.second->Read(data.icon_bytes.data(), icon_size);
            data.has_icon = true;
        }
    }

    // Fallback to active AppLoader if ContentProvider does not have the Control NCA registered
    if (!data.has_nacp) {
        auto& app_loader = system.GetAppLoader();
        FileSys::NACP loader_nacp{};
        if (app_loader.ReadControlData(loader_nacp) == Loader::ResultStatus::Success) {
            data.nacp_bytes = loader_nacp.GetRawBytes();
            data.language_entry = loader_nacp.GetLanguageEntry();
            data.has_nacp = true;
        }
        if (!data.has_icon) {
            std::vector<u8> loader_icon;
            if (app_loader.ReadIcon(loader_icon) == Loader::ResultStatus::Success &&
                !loader_icon.empty()) {
                data.icon_bytes = std::move(loader_icon);
                data.has_icon = true;
            }
        }
    }

    s_control_cache[application_id] = std::move(data);
    return s_control_cache[application_id];
}

Result IReadOnlyApplicationControlDataInterface::GetApplicationControlData(
    OutBuffer<BufferAttr_HipcMapAlias> out_buffer, Out<u32> out_actual_size,
    ApplicationControlSource application_control_source, u64 application_id) {
    LOG_DEBUG(Service_NS, "called with control_source={}, application_id={:016X}",
              application_control_source, application_id);

    const auto& control = GetOrCreateCachedControl(application_id);
    const auto size = out_buffer.size();

    const auto icon_size = control.icon_bytes.size();
    const auto total_size = sizeof(FileSys::RawNACP) + icon_size;

    if (size < total_size) {
        LOG_ERROR(Service_NS, "output buffer is too small! (actual={:016X}, expected_min=0x4000)",
                  size);
        R_THROW(FileSys::ResultInvalidSize);
    }

    if (control.has_nacp) {
        const auto copy_len = (std::min)(out_buffer.size(), control.nacp_bytes.size());
        std::memcpy(out_buffer.data(), control.nacp_bytes.data(), copy_len);
    } else {
        LOG_WARNING(Service_NS, "missing NACP data for application_id={:016X}, defaulting to zero",
                    application_id);
        std::memset(out_buffer.data(), 0, sizeof(FileSys::RawNACP));
    }

    if (control.has_icon) {
        control.icon_bytes.empty() ? void() : static_cast<void>(std::memcpy(out_buffer.data() + sizeof(FileSys::RawNACP), control.icon_bytes.data(), icon_size));
    } else {
        LOG_WARNING(Service_NS, "missing icon data for application_id={:016X}", application_id);
    }

    *out_actual_size = static_cast<u32>(total_size);
    R_SUCCEED();
}

Result IReadOnlyApplicationControlDataInterface::GetApplicationDesiredLanguage(
    Out<ApplicationLanguage> out_desired_language, u32 supported_languages) {
    if (supported_languages == 0) {
        FileSys::NACP app_nacp{};
        const auto nacp_rc = system.GetAppLoader().ReadControlData(app_nacp);
        if (nacp_rc == Loader::ResultStatus::Success) {
            const u32 loader_langs = app_nacp.GetSupportedLanguages();
            if (loader_langs != 0) {
                supported_languages = loader_langs;
            }
            LOG_INFO(Service_NS,
                     "GetApplicationDesiredLanguage: resolved from AppLoader NACP -> mask={:08X}",
                     supported_languages);
        } else if (const u64 cur_pid = Settings::GetCurrentProgramID(); cur_pid != 0) {
            const auto& cached = GetOrCreateCachedControl(cur_pid);
            if (cached.has_nacp && cached.nacp_bytes.size() >= sizeof(FileSys::RawNACP)) {
                u32 raw_mask = 0;
                std::memcpy(&raw_mask, cached.nacp_bytes.data() + offsetof(FileSys::RawNACP, supported_languages),
                            sizeof(raw_mask));
                if (raw_mask == 0) {
                    std::memcpy(&raw_mask,
                                cached.nacp_bytes.data() + offsetof(FileSys::RawNACP, supported_language_copy),
                                sizeof(raw_mask));
                }
                if (raw_mask != 0) {
                    supported_languages = raw_mask;
                }
            }
            LOG_INFO(Service_NS,
                     "GetApplicationDesiredLanguage: AppLoader rc={} cached_nacp={} -> mask={:08X}",
                     static_cast<u32>(nacp_rc), cached.has_nacp, supported_languages);
        }
    }
    LOG_INFO(Service_NS, "GetApplicationDesiredLanguage: supported_languages={:08X}, setting_lang={}",
             supported_languages, static_cast<u32>(Settings::values.language_index.GetValue()));

    // Get language code from settings
    const auto language_code =
        Set::GetLanguageCodeFromIndex(static_cast<s32>(Settings::values.language_index.GetValue()));

    // Convert to application language, get priority list
    const auto application_language = ConvertToApplicationLanguage(language_code);
    if (application_language == std::nullopt) {
        LOG_ERROR(Service_NS, "Could not convert application language! language_code={}",
                  language_code);
        R_THROW(Service::NS::ResultApplicationLanguageNotFound);
    }
    const auto priority_list = GetApplicationLanguagePriorityList(*application_language);
    if (!priority_list) {
        LOG_ERROR(Service_NS,
                  "Could not find application language priorities! application_language={}",
                  *application_language);
        R_THROW(Service::NS::ResultApplicationLanguageNotFound);
    }

    // Check if user's desired language is supported directly, or if an active LayeredFS RomFS
    // translation mod / known unflagged release (Crypt Custodian) supplies it. Otherwise fall
    // through to Horizon's priority list so unsupported games do not fall back to Japanese.
    const auto desired_flag = GetSupportedLanguageFlag(*application_language);
    const u64 prog_id = Settings::GetCurrentProgramID();
    const u64 base_tid = prog_id & ~0xFFFULL;
    const bool is_english_variant =
        *application_language == ApplicationLanguage::AmericanEnglish ||
        *application_language == ApplicationLanguage::BritishEnglish;
    bool has_romfs_mod = false;
    if (prog_id != 0 && !is_english_variant) {
        if (const auto load_dir = system.GetFileSystemController().GetModificationLoadRoot(prog_id)) {
            const auto disabled = Settings::GetDisabledAddons(prog_id);
            for (const auto& subdir : load_dir->GetSubdirectories()) {
                if (std::find(disabled.cbegin(), disabled.cend(), subdir->GetName()) !=
                    disabled.cend()) {
                    continue;
                }
                if (FileSys::PatchManager::IsModSkippedForCurrentBuild(prog_id, subdir->GetName())) {
                    continue;
                }
                if (subdir->GetSubdirectory("romfs") != nullptr ||
                    subdir->GetSubdirectory("romfslite") != nullptr) {
                    has_romfs_mod = true;
                    break;
                }
            }
        }
    }
    const bool known_unflagged_rus = Common::Compat::HasQuirk(
        base_tid, Common::Compat::Quirk::AllowUnflaggedRussianLanguage);
    if (supported_languages == 0) {
        if (Settings::IsCurrentProgramSwitch2() && !is_english_variant && !has_romfs_mod &&
            !known_unflagged_rus) {
            *out_desired_language = ApplicationLanguage::AmericanEnglish;
            LOG_INFO(Service_NS,
                     "Switch 2 title {:016X} has supported_languages=0 without Russian quirk/mod; "
                     "falling back to AmericanEnglish",
                     base_tid);
            R_SUCCEED();
        }
        *out_desired_language = *application_language;
        LOG_DEBUG(Service_NS, "Using user configured application language: {}", *application_language);
        R_SUCCEED();
    }
    if ((supported_languages & desired_flag) == desired_flag || has_romfs_mod ||
        known_unflagged_rus) {
        *out_desired_language = *application_language;
        LOG_DEBUG(Service_NS, "Using user configured application language: {}", *application_language);
        R_SUCCEED();
    }

    // Try to find a valid language from priority list (e.g. for Japanese-only or CJK-only titles)
    for (const auto lang : *priority_list) {
        const auto supported_flag = GetSupportedLanguageFlag(lang);
        if ((supported_languages & supported_flag) == supported_flag) {
            *out_desired_language = lang;
            LOG_INFO(Service_NS, "Fallback application language: {} (supported_languages={:08X})", lang, supported_languages);
            R_SUCCEED();
        }
    }

    *out_desired_language = *application_language;
    LOG_DEBUG(Service_NS, "Defaulting to user configured application language: {}", *application_language);
    R_SUCCEED();
}

Result IReadOnlyApplicationControlDataInterface::ConvertApplicationLanguageToLanguageCode(
    Out<u64> out_language_code, ApplicationLanguage application_language) {
    const auto language_code = ConvertToLanguageCode(application_language);
    if (language_code == std::nullopt) {
        LOG_ERROR(Service_NS, "Language not found! application_language={}", application_language);
        R_THROW(Service::NS::ResultApplicationLanguageNotFound);
    }

    *out_language_code = static_cast<u64>(*language_code);
    R_SUCCEED();
}

Result IReadOnlyApplicationControlDataInterface::ConvertLanguageCodeToApplicationLanguage(
    Out<ApplicationLanguage> out_application_language, u64 language_code) {
    const auto application_language =
        ConvertToApplicationLanguage(static_cast<Set::LanguageCode>(language_code));
    if (application_language == std::nullopt) {
        LOG_ERROR(Service_NS, "Application language not found! language_code={:016X}",
                  language_code);
        R_THROW(Service::NS::ResultApplicationLanguageNotFound);
    }

    *out_application_language = *application_language;
    R_SUCCEED();
}

Result IReadOnlyApplicationControlDataInterface::SelectApplicationDesiredLanguage(
    Out<ApplicationLanguage> out_desired_language, u32 supported_languages) {
    return GetApplicationDesiredLanguage(out_desired_language, supported_languages);
}

Result IReadOnlyApplicationControlDataInterface::GetApplicationControlData2(
    OutBuffer<BufferAttr_HipcMapAlias> out_buffer, Out<u64> out_total_size,
    ApplicationControlSource application_control_source, u8 flag1, u8 flag2, u64 application_id) {
    LOG_DEBUG(Service_NS, "called with control_source={}, flags=({:02X},{:02X}), application_id={:016X}",
              application_control_source, flag1, flag2, application_id);

    const auto& control = GetOrCreateCachedControl(application_id);
    const auto size = out_buffer.size();
    const auto nacp_size = sizeof(FileSys::RawNACP);

    if (size < nacp_size) {
        LOG_ERROR(Service_NS, "output buffer is too small! (actual={:016X}, expected_min={:08X})",
                  size, nacp_size);
        R_THROW(FileSys::ResultInvalidSize);
    }

    if (control.has_nacp) {
        const auto copy_len = (std::min)(static_cast<size_t>(control.nacp_bytes.size()), static_cast<size_t>(nacp_size));
        std::memcpy(out_buffer.data(), control.nacp_bytes.data(), copy_len);
        if (copy_len < nacp_size) {
            std::memset(out_buffer.data() + copy_len, 0, nacp_size - copy_len);
        }
    } else {
        LOG_WARNING(Service_NS, "missing NACP data for application_id={:016X}", application_id);
        std::memset(out_buffer.data(), 0, nacp_size);
    }

    const auto icon_area_size = size - nacp_size;
    std::vector<u8> final_icon_data = control.icon_bytes;
    if (!final_icon_data.empty() && flag1 == 1) {
        SanitizeJPEGImageSize(final_icon_data);
    }

    const size_t available_icon_bytes = final_icon_data.size();

    if (icon_area_size > 0) {
        const size_t to_copy = (std::min)(available_icon_bytes, icon_area_size);

        if (to_copy > 0) {
            std::memcpy(out_buffer.data() + nacp_size, final_icon_data.data(), to_copy);
        }

        if (to_copy < icon_area_size) {
            std::memset(out_buffer.data() + nacp_size + to_copy, 0, icon_area_size - to_copy);
        }
    }

    const u32 total_available = static_cast<u32>(nacp_size + available_icon_bytes);

    *out_total_size = (static_cast<u64>(total_available) << 32) | static_cast<u64>(flag1);
    R_SUCCEED();
}

void IReadOnlyApplicationControlDataInterface::ListApplicationTitle(HLERequestContext& ctx) {
    const auto app_ids_buffer = ctx.ReadBuffer();
    const size_t app_count = app_ids_buffer.size() / sizeof(u64);

    std::vector<u64> application_ids(app_count);
    if (app_count > 0) {
        std::memcpy(application_ids.data(), app_ids_buffer.data(), app_count * sizeof(u64));
    }

    auto t_mem_obj = ctx.GetObjectFromHandle<Kernel::KTransferMemory>(ctx.GetCopyHandle(0));
    auto* t_mem = t_mem_obj.GetPointerUnsafe();

    constexpr size_t title_entry_size = sizeof(FileSys::LanguageEntry);
    const size_t total_data_size = app_count * title_entry_size;

    constexpr s32 data_offset = 0;

    if (t_mem != nullptr && app_count > 0) {
        auto& memory = system.ApplicationMemory();
        const auto t_mem_address = t_mem->GetSourceAddress();
        const auto t_mem_size = t_mem->GetSize();

        for (size_t i = 0; i < app_count; ++i) {
            const size_t offset = i * title_entry_size;
            if (offset + title_entry_size > t_mem_size) {
                break;
            }

            const u64 app_id = application_ids[i];
            const auto& control = GetOrCreateCachedControl(app_id);
            FileSys::LanguageEntry entry = control.language_entry;
            memory.WriteBlock(t_mem_address + offset, &entry, title_entry_size);
        }
    }

    auto async_value = std::make_shared<IAsyncValueForListApplicationTitle>(
        system, data_offset, static_cast<s32>(total_data_size));

    IPC::ResponseBuilder rb{ctx, 2, 1, 1};
    rb.Push(ResultSuccess);
    rb.PushCopyObjects(ctx, async_value->ReadableEvent());
    rb.PushIpcInterface(ctx, std::move(async_value));
}

Result IReadOnlyApplicationControlDataInterface::GetApplicationControlData3(
   OutBuffer<BufferAttr_HipcMapAlias> out_buffer, Out<u32> out_flags_a, Out<u32> out_flags_b,
   Out<u32> out_actual_size, ApplicationControlSource application_control_source, u8 flag1, u8 flag2, u64 application_id) {
    LOG_DEBUG(Service_NS, "called with control_source={}, flags=({:02X},{:02X}), application_id={:016X}",
              application_control_source, flag1, flag2, application_id);

    const auto& control = GetOrCreateCachedControl(application_id);
    const auto size = out_buffer.size();
    const auto nacp_size = sizeof(FileSys::RawNACP);

    if (size < nacp_size) {
        LOG_ERROR(Service_NS, "output buffer is too small! (actual={:016X}, expected_min={:08X})",
                  size, nacp_size);
        R_THROW(FileSys::ResultInvalidSize);
    }

    if (control.has_nacp) {
        const auto copy_len = (std::min)(static_cast<size_t>(control.nacp_bytes.size()), static_cast<size_t>(nacp_size));
        std::memcpy(out_buffer.data(), control.nacp_bytes.data(), copy_len);
        if (copy_len < nacp_size) {
            std::memset(out_buffer.data() + copy_len, 0, nacp_size - copy_len);
        }
    } else {
        LOG_WARNING(Service_NS, "missing NACP data for application_id={:016X}, defaulting to zero",
                    application_id);
        std::memset(out_buffer.data(), 0, nacp_size);
    }

    const auto icon_area_size = size - nacp_size;
    std::vector<u8> final_icon_data = control.icon_bytes;
    if (!final_icon_data.empty() && flag1 == 1) {
        SanitizeJPEGImageSize(final_icon_data);
    }

    const size_t available_icon_bytes = final_icon_data.size();

    if (icon_area_size > 0) {
        const size_t to_copy = (std::min)(available_icon_bytes, icon_area_size);
        if (to_copy > 0) {
            std::memcpy(out_buffer.data() + nacp_size, final_icon_data.data(), to_copy);
        }
        if (to_copy < icon_area_size) {
            std::memset(out_buffer.data() + nacp_size + to_copy, 0, icon_area_size - to_copy);
        }
    } else {
        std::memset(out_buffer.data() + nacp_size, 0, icon_area_size);
    }

    const u32 actual_total_size = static_cast<u32>(nacp_size + available_icon_bytes);

    // Out 1: always 0x10001 (likely presents flags: Bit0=Icon, Bit16=NACP)
    // Out 2: reflects flag1 application (0 if flag1=0, 0x10001 if flag1=1)
    // Out 3: The actual size of data
    *out_flags_a = 0x10001;
    *out_flags_b = (flag1 == 1) ? 0x10001 : 0;
    *out_actual_size = actual_total_size;

    R_SUCCEED();
}

} // namespace Service::NS
