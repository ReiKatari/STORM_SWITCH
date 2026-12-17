// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/hle/service/cmif_serialization.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/olsc/native_handle_holder.h"
#include "core/hle/service/olsc/olsc_service_for_application.h"

namespace Service::OLSC {

IOlscServiceForApplication::IOlscServiceForApplication(Core::System& system_)
    : ServiceFramework{system_, "olsc:u"} {
    // clang-format off
        static const FunctionInfo functions[] = {
            {0, D<&IOlscServiceForApplication::Initialize>, "Initialize"},
            {10, &IOlscServiceForApplication::HandleAsyncBackupCommand, "VerifySaveDataBackupLicenseAsync"},
            {13, D<&IOlscServiceForApplication::GetSaveDataBackupSetting>, "GetSaveDataBackupSetting"},
            {14, D<&IOlscServiceForApplication::SetSaveDataBackupSettingEnabled>, "SetSaveDataBackupSettingEnabled"},
            {15, D<&IOlscServiceForApplication::SetCustomData>, "SetCustomData"},
            {16, D<&IOlscServiceForApplication::DeleteSaveDataBackupSetting>, "DeleteSaveDataBackupSetting"},
            {18, D<&IOlscServiceForApplication::GetSaveDataBackupInfoCache>, "GetSaveDataBackupInfoCache"},
            {19, &IOlscServiceForApplication::HandleAsyncBackupCommand, "UpdateSaveDataBackupInfoCacheAsync"},
            {22, &IOlscServiceForApplication::HandleAsyncBackupCommand, "DeleteSaveDataBackupAsync"},
            {25, &IOlscServiceForApplication::HandleAsyncBackupCommand, "ListDownloadableSaveDataBackupInfoAsync"},
            {26, &IOlscServiceForApplication::HandleAsyncBackupCommand, "DownloadSaveDataBackupAsync"},
            {27, &IOlscServiceForApplication::HandleAsyncBackupCommand, "UploadSaveDataBackupAsync"},
            {40, D<&IOlscServiceForApplication::Unknown40>, "Unknown40"}, // [20.0.0+]
            {42, D<&IOlscServiceForApplication::Unknown42>, "Unknown42"}, // [21.0.0+]
            {50, D<&IOlscServiceForApplication::Unknown40>, "Unknown50"}, // [22.0.0+]
            {60, D<&IOlscServiceForApplication::Unknown42>, "Unknown60"}, // [23.0.0+]
            {9010, nullptr, "VerifySaveDataBackupLicenseAsyncForDebug"},
            {9013, nullptr, "GetSaveDataBackupSettingForDebug"},
            {9014, nullptr, "SetSaveDataBackupSettingEnabledForDebug"},
            {9015, nullptr, "SetCustomDataForDebug"},
            {9016, nullptr, "DeleteSaveDataBackupSettingForDebug"},
            {9018, nullptr, "GetSaveDataBackupInfoCacheForDebug"},
            {9019, nullptr, "UpdateSaveDataBackupInfoCacheAsyncForDebug"},
            {9022, nullptr, "DeleteSaveDataBackupAsyncForDebug"},
            {9025, nullptr, "ListDownloadableSaveDataBackupInfoAsyncForDebug"},
            {9026, nullptr, "DownloadSaveDataBackupAsyncForDebug"},
        };
    // clang-format on

    RegisterHandlers(functions);
}

IOlscServiceForApplication::~IOlscServiceForApplication() = default;

Result IOlscServiceForApplication::Initialize(ClientProcessId process_id) {
    LOG_WARNING(Service_OLSC, "(STUBBED) called");
    initialized = true;
    R_SUCCEED();
}

Result IOlscServiceForApplication::GetSaveDataBackupSetting(Out<u8> out_save_data_backup_setting) {
    LOG_WARNING(Service_OLSC, "(STUBBED) called");
    // backup_setting is set to 0 since real value is unknown
    *out_save_data_backup_setting = 0;
    R_SUCCEED();
}

Result IOlscServiceForApplication::SetSaveDataBackupSettingEnabled(bool enabled,
                                                                   NS::Uid account_id) {
    LOG_WARNING(Service_OLSC, "(STUBBED) called, enabled={}, account_id={}", enabled,
                account_id.uuid.FormattedString());
    R_SUCCEED();
}

Result IOlscServiceForApplication::SetCustomData() {
    LOG_WARNING(Service_OLSC, "(STUBBED) called");
    R_SUCCEED();
}

Result IOlscServiceForApplication::DeleteSaveDataBackupSetting() {
    LOG_WARNING(Service_OLSC, "(STUBBED) called");
    R_SUCCEED();
}

Result IOlscServiceForApplication::GetSaveDataBackupInfoCache(Out<u32> out_count) {
    LOG_WARNING(Service_OLSC, "(STUBBED) called");
    *out_count = 0;
    R_SUCCEED();
}

Result IOlscServiceForApplication::Unknown40(Out<u8> out_val) {
    LOG_WARNING(Service_OLSC, "(STUBBED) called");
    *out_val = 0;
    R_SUCCEED();
}

void IOlscServiceForApplication::HandleAsyncBackupCommand(HLERequestContext& ctx) {
    LOG_DEBUG(Service_OLSC, "olsc:u async offline-safe cmd={}", ctx.GetCommand());
    if (ctx.CanWriteBuffer()) {
        std::vector<u8> zeros(ctx.GetWriteBufferSize(), 0);
        ctx.WriteBuffer(zeros);
    }
    IPC::ResponseBuilder rb{ctx, 2, 0, 1};
    rb.Push(ResultSuccess);
    rb.PushIpcInterface<INativeHandleHolder>(ctx, system);
}

Result IOlscServiceForApplication::Unknown42() {
    LOG_WARNING(Service_OLSC, "(STUBBED) called");
    R_SUCCEED();
}

} // namespace Service::OLSC
