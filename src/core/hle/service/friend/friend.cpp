// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <cstring>
#include <queue>
#include <unordered_map>
#include <fmt/format.h>
#include "common/logging.h"
#include "common/uuid.h"
#include "core/core.h"
#include "core/hle/kernel/k_event.h"
#include "core/hle/service/acc/errors.h"
#include "core/hle/service/friend/friend.h"
#include "core/hle/service/friend/friend_interface.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/kernel_helpers.h"
#include "core/hle/service/nx2_stub_interface.h"
#include "core/hle/service/server_manager.h"
#include "core/hle/service/stub_telemetry.h"
#include "network/network.h"
#include "network/room_member.h"

namespace Service::Friend {

class IFriendService final : public ServiceFramework<IFriendService> {
public:
    explicit IFriendService(Core::System& system_)
        : ServiceFramework{system_, "IFriendService"}, service_context{system, "IFriendService"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IFriendService::GetCompletionEvent, "GetCompletionEvent"},
            {1, &IFriendService::Cancel, "Cancel"},
            {10100, &IFriendService::GetFriendListIds, "GetFriendListIds"},
            {10101, &IFriendService::GetFriendList, "GetFriendList"},
            {10102, nullptr, "UpdateFriendInfo"},
            {10110, nullptr, "GetFriendProfileImage"},
            {10111, nullptr, "GetFriendProfileImageWithImageSize"}, // 18.0.0+
            {10120, &IFriendService::CheckFriendListAvailability, "CheckFriendListAvailability"},
            {10121, &IFriendService::EnsureFriendListAvailable, "EnsureFriendListAvailable"},
            {10200, nullptr, "SendFriendRequestForApplication"},
            {10211, nullptr, "AddFacedFriendRequestForApplication"},
            {10400, &IFriendService::GetBlockedUserListIds, "GetBlockedUserListIds"},
            {10420, &IFriendService::CheckBlockedUserListAvailability, "CheckBlockedUserListAvailability"},
            {10421, &IFriendService::EnsureBlockedUserListAvailable, "EnsureBlockedUserListAvailable"},
            {10500, nullptr, "GetProfileList"},
            {10501, &IFriendService::ReturnEmptyListV2, "GetProfileListV2"}, // 18.0.0+
            {10600, &IFriendService::DeclareOpenOnlinePlaySession, "DeclareOpenOnlinePlaySession"},
            {10601, &IFriendService::DeclareCloseOnlinePlaySession, "DeclareCloseOnlinePlaySession"},
            {10610, &IFriendService::UpdateUserPresence, "UpdateUserPresence"},
            {10700, &IFriendService::GetPlayHistoryRegistrationKey, "GetPlayHistoryRegistrationKey"},
            {10701, nullptr, "GetPlayHistoryRegistrationKeyWithNetworkServiceAccountId"},
            {10702, nullptr, "AddPlayHistory"},
            {11000, nullptr, "GetProfileImageUrl"},
            {11001, nullptr, "GetProfileImageUrlV2"}, // 18.0.0+
            {20100, &IFriendService::GetFriendCount, "GetFriendCount"},
            {20101, &IFriendService::GetNewlyFriendCount, "GetNewlyFriendCount"},
            {20102, nullptr, "GetFriendDetailedInfo"},
            {20103, nullptr, "SyncFriendList"},
            {20104, &IFriendService::RequestSyncFriendList, "RequestSyncFriendList"},
            {20105, &IFriendService::GetFriendListForViewer, "GetFriendListForViewerV1"},
            {20106, nullptr, "UpdateFriendInfoForViewerV1"},
            {20107, &IFriendService::ReturnEmptyListV2, "GetFriendDetailedInfoV2"}, // 20.0.0+
            {20108, &IFriendService::GetFriendListForViewer, "GetFriendListForViewerV2"}, // 22.0.0+
            {20109, nullptr, "UpdateFriendInfoForViewerV2"}, // 22.0.0+
            {20110, nullptr, "LoadFriendSettingV1"},
            {20111, &IFriendService::ReturnEmptyListV2, "LoadFriendSettingV2"}, // 22.0.0+
            {20200, &IFriendService::GetReceivedFriendRequestCount, "GetReceivedFriendRequestCount"},
            {20201, nullptr, "GetFriendRequestListV1"},
            {20202, &IFriendService::ReturnEmptyListV2, "GetFriendRequestListV2"}, // 20.0.0+
            {20203, &IFriendService::GetFriendRequestReceivedNotificationCount, "GetFriendRequestReceivedNotificationCount"}, // 22.0.0+
            {20300, nullptr, "GetFriendCandidateList"},
            {20301, nullptr, "GetNintendoNetworkIdInfo"},
            {20302, nullptr, "GetSnsAccountLinkage"}, // 5.0.0-19.0.1
            {20303, nullptr, "GetSnsAccountProfile"}, // 5.0.0-19.0.1
            {20304, nullptr, "GetSnsAccountFriendList"}, // 5.0.0-19.0.1
            {20400, nullptr, "GetBlockedUserListV1"},
            {20401, nullptr, "SyncBlockedUserList"},
            {20402, &IFriendService::GetBlockedUserListV2, "GetBlockedUserListV2"}, // 20.0.0+
            {20500, nullptr, "GetProfileExtraListV1"},
            {20501, nullptr, "GetRelationship"},
            {20502, &IFriendService::GetProfileExtraListV2, "GetProfileExtraListV2"}, // 19.0.0+
            {20600, &IFriendService::GetUserPresenceView, "GetUserPresenceViewV1"},
            {20601, &IFriendService::GetUserPresenceView, "GetUserPresenceViewV2"}, // 19.0.0+
            {20700, nullptr, "GetPlayHistoryListV1"},
            {20701, &IFriendService::GetPlayHistoryStatistics, "GetPlayHistoryStatistics"},
            {20702, &IFriendService::GetPlayHistoryListV2, "GetPlayHistoryListV2"}, // 19.0.0+
            {20800, &IFriendService::LoadUserSetting, "LoadUserSettingV1"},
            {20801, nullptr, "SyncUserSetting"},
            {20802, &IFriendService::LoadUserSetting, "LoadUserSettingV2"}, // 19.0.0+
            {20900, &IFriendService::RequestListSummaryOverlayNotification, "RequestListSummaryOverlayNotification"},
            {21000, nullptr, "GetExternalApplicationCatalog"},
            {22000, nullptr, "GetReceivedFriendInvitationListV1"},
            {22001, nullptr, "GetReceivedFriendInvitationDetailedInfoV1"},
            {22002, &IFriendService::GetReceivedFriendInvitationListV2, "GetReceivedFriendInvitationListV2"}, // 19.0.0+
            {22003, &IFriendService::ReturnEmptyListV2, "GetReceivedFriendInvitationDetailedInfoV2"}, // 19.0.0+
            {22010, &IFriendService::GetReceivedFriendInvitationCountCache, "GetReceivedFriendInvitationCountCache"},
            {30100, nullptr, "DropFriendNewlyFlags"},
            {30101, nullptr, "DeleteFriend"},
            {30110, nullptr, "DropFriendNewlyFlag"},
            {30120, nullptr, "ChangeFriendFavoriteFlag"},
            {30121, nullptr, "ChangeFriendOnlineNotificationFlag"},
            {30130, &IFriendService::SetFriendNote, "SetFriendNote"}, // 22.0.0+
            {30131, &IFriendService::RequestUploadPendingNote, "RequestUploadPendingNote"}, // 22.0.0+
            {30190, &IFriendService::RequestSyncLocalUpdates, "RequestSyncLocalUpdates"}, // 22.0.0+
            {30200, nullptr, "SendFriendRequest"},
            {30201, nullptr, "SendFriendRequestWithApplicationInfoV1"},
            {30202, nullptr, "CancelFriendRequest"},
            {30203, nullptr, "AcceptFriendRequest"},
            {30204, nullptr, "RejectFriendRequest"},
            {30205, nullptr, "ReadFriendRequest"},
            {30210, nullptr, "GetFacedFriendRequestRegistrationKey"},
            {30211, nullptr, "AddFacedFriendRequest"},
            {30212, nullptr, "CancelFacedFriendRequest"},
            {30213, nullptr, "GetFacedFriendRequestProfileImage"},
            {30214, nullptr, "GetFacedFriendRequestProfileImageFromPath"},
            {30215, nullptr, "SendFriendRequestWithExternalApplicationCatalogId"},
            {30216, nullptr, "ResendFacedFriendRequest"},
            {30217, nullptr, "SendFriendRequestWithNintendoNetworkIdInfo"},
            {30218, &IFriendService::SendFriendRequestWithApplicationInfoV2, "SendFriendRequestWithApplicationInfoV2"}, // 20.0.0+
            {30300, nullptr, "GetSnsAccountLinkPageUrl"}, // 5.0.0-19.0.1
            {30301, nullptr, "UnlinkSnsAccount"}, // 5.0.0-19.0.1
            {30400, nullptr, "BlockUser"},
            {30401, nullptr, "BlockUserWithApplicationInfoV1"},
            {30402, nullptr, "UnblockUser"},
            {30403, &IFriendService::BlockUserWithApplicationInfoV2, "BlockUserWithApplicationInfoV2"}, // 20.0.0+
            {30500, nullptr, "GetProfileExtraFromFriendCodeV1"},
            {30501, nullptr, "GetProfileExtraFromFriendCodeV2"}, // 19.0.0+
            {30700, nullptr, "DeletePlayHistory"},
            {30701, nullptr, "AddPlayHistoryWithApplication"}, // 19.0.0+
            {30810, nullptr, "ChangePresencePermission"},
            {30811, nullptr, "ChangeFriendRequestReception"},
            {30812, nullptr, "ChangePlayLogPermission"},
            {30820, nullptr, "IssueFriendCode"},
            {30830, nullptr, "ClearPlayLog"},
            {30900, nullptr, "SendFriendInvitationV1"},
            {30901, &IFriendService::SendFriendInvitationV2, "SendFriendInvitationV2"}, // 19.0.0+
            {30910, nullptr, "ReadFriendInvitation"},
            {30911, nullptr, "ReadAllFriendInvitations"},
            {31000, &IFriendService::OpenUser, "OpenUser"}, // 19.0.0+
            {40100, nullptr, "DeleteFriendListCache"},
            {40400, nullptr, "DeleteBlockedUserListCache"},
            {49900, nullptr, "DeleteNetworkServiceAccountCache"},
        };
        // clang-format on

        RegisterHandlers(functions);

        completion_event = service_context.CreateEvent("IFriendService:CompletionEvent");
    }

    ~IFriendService() override {
        service_context.CloseEvent(completion_event);
    }

private:
    enum class PresenceFilter : u32 {
        None = 0,
        Online = 1,
        OnlinePlay = 2,
        OnlineOrOnlinePlay = 3,
    };

    struct SizedFriendFilter {
        PresenceFilter presence;
        u8 is_favorite;
        u8 same_app;
        u8 same_app_played;
        u8 arbitrary_app_played;
        u64 group_id;
    };
    static_assert(sizeof(SizedFriendFilter) == 0x10, "SizedFriendFilter is an invalid size");

    struct FriendsUserSetting {
        Common::UUID uuid;
        u32 presence_permission;
        u32 play_log_permission;
        u64 friend_request_reception;
        char friend_code[0x20];
        u64 friend_code_next_issuable_time;
        u8 unk_x48[0x7B8];
    };
    static_assert(sizeof(FriendsUserSetting) == 0x800, "FriendsUserSetting is an invalid size");

    void GetCompletionEvent(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "called");

        auto& readable_event = completion_event->GetReadableEvent();

        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(readable_event.Signal(system.Kernel()));
        rb.PushCopyObjects(ctx, readable_event);
    }

    void Cancel(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "called");

        completion_event->Signal(system.Kernel());

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetFriendListIds(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto friend_offset = rp.Pop<u32>();
        const auto uuid = rp.PopRaw<Common::UUID>();
        [[maybe_unused]] const auto filter = rp.PopRaw<SizedFriendFilter>();
        const auto pid = rp.Pop<u64>();
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) called, offset={}, uuid=0x{}, pid={}",
                            friend_offset, uuid.RawString(), pid);

        if (ctx.CanWriteBuffer()) {
            std::vector<u8> empty(ctx.GetWriteBufferSize(), 0);
            ctx.WriteBuffer(empty);
        }

        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(uuid.IsValid() ? ResultSuccess : Account::ResultInvalidUserId);
        rb.Push<u32>(0);
    }

    void GetFriendList(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto friend_offset = rp.Pop<u32>();
        const auto uuid = rp.PopRaw<Common::UUID>();
        [[maybe_unused]] const auto filter = rp.PopRaw<SizedFriendFilter>();
        const auto pid = rp.Pop<u64>();
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) called, offset={}, uuid=0x{}, pid={}",
                            friend_offset, uuid.RawString(), pid);

        if (ctx.CanWriteBuffer()) {
            std::vector<u8> empty(ctx.GetWriteBufferSize(), 0);
            ctx.WriteBuffer(empty);
        }

        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(uuid.IsValid() ? ResultSuccess : Account::ResultInvalidUserId);
        rb.Push<u32>(0); // Friend count
    }

    void CheckFriendListAvailability(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto uuid{rp.PopRaw<Common::UUID>()};

        const bool available = uuid.IsValid();
        LOG_DEBUG(Service_Friend, "called, uuid=0x{}, available={}", uuid.RawString(), available);

        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push(available);
    }

    void EnsureFriendListAvailable(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto uuid{rp.PopRaw<Common::UUID>()};

        LOG_DEBUG(Service_Friend, "called, uuid=0x{}", uuid.RawString());

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(uuid.IsValid() ? ResultSuccess : Account::ResultInvalidUserId);
    }

    void GetBlockedUserListIds(HLERequestContext& ctx) {
        // Safe empty blocked list for offline/local play.
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) called");
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0); // Indicates there are no blocked users
    }

    void CheckBlockedUserListAvailability(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto uuid{rp.PopRaw<Common::UUID>()};

        const bool available = uuid.IsValid();
        LOG_DEBUG(Service_Friend, "called, uuid=0x{}, available={}", uuid.RawString(), available);

        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push(available);
    }

    void EnsureBlockedUserListAvailable(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto uuid{rp.PopRaw<Common::UUID>()};

        LOG_DEBUG(Service_Friend, "called, uuid=0x{}", uuid.RawString());

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(uuid.IsValid() ? ResultSuccess : Account::ResultInvalidUserId);
    }

    void DeclareOpenOnlinePlaySession(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto uuid{rp.PopRaw<Common::UUID>()};
        online_play_session_open = true;
        LOG_DEBUG(Service_Friend, "called, uuid=0x{}", uuid.RawString());

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void DeclareCloseOnlinePlaySession(HLERequestContext& ctx) {
        online_play_session_open = false;
        LOG_DEBUG(Service_Friend, "called");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void UpdateUserPresence(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto uuid{rp.PopRaw<Common::UUID>()};
        if (ctx.CanReadBuffer()) {
            const auto in_buf = ctx.ReadBuffer();
            auto& stored = user_presences[uuid];
            stored.fill(0);
            const std::size_t copy_len = (std::min)(stored.size(), in_buf.size());
            std::memcpy(stored.data(), in_buf.data(), copy_len);
        }
        LOG_DEBUG(Service_Friend, "called, uuid=0x{}", uuid.RawString());
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetPlayHistoryRegistrationKey(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto local_play = rp.Pop<bool>();
        const auto uuid = rp.PopRaw<Common::UUID>();

        LOG_DEBUG(Service_Friend, "called, local_play={}, uuid=0x{}", local_play,
                  uuid.RawString());

        if (ctx.CanWriteBuffer()) {
            std::vector<u8> key(ctx.GetWriteBufferSize(), 0);
            if (key.size() >= 0x18) {
                key[0] = local_play ? 1 : 0;
                const u64 h = uuid.Hash();
                std::memcpy(key.data() + 8, &h, sizeof(h));
                const u64 tid = system.GetApplicationProcessProgramID();
                std::memcpy(key.data() + 16, &tid, sizeof(tid));
            }
            ctx.WriteBuffer(key);
        }

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(uuid.IsValid() ? ResultSuccess : Account::ResultInvalidUserId);
    }

    void GetFriendCount(HLERequestContext& ctx) {
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) called");

        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push(0);
    }

    void GetNewlyFriendCount(HLERequestContext& ctx) {
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) called");

        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push(0);
    }

    void RequestSyncFriendList(HLERequestContext& ctx) {
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) called");

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetFriendListForViewer(HLERequestContext& ctx) {
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) called");

        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0);
    }

    void GetReceivedFriendRequestCount(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        [[maybe_unused]] const auto uuid = rp.PopRaw<Common::UUID>();

        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) called");

        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push(0);
        rb.Push(0);
    }

    void GetUserPresenceView(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto uuid = rp.PopRaw<Common::UUID>();
        LOG_DEBUG(Service_Friend, "called, uuid={}", uuid.RawString());

        std::array<u8, 0xe0> buf{};
        if (const auto it = user_presences.find(uuid); it != user_presences.end()) {
            buf = it->second;
        }
        bool room_connected = false;
        if (auto room_member = Network::GetRoomMember().lock()) {
            room_connected = room_member->IsConnected();
        }
        const u32 status = online_play_session_open ? 2U : (room_connected ? 1U : 0U);
        std::memcpy(buf.data() + 0x08, &status, sizeof(status));
        const u64 app_id = system.GetApplicationProcessProgramID();
        std::memcpy(buf.data() + 0x10, &app_id, sizeof(app_id));
        ctx.WriteBuffer(buf);

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetPlayHistoryStatistics(HLERequestContext& ctx) {
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) called");

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void LoadUserSetting(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto uuid = rp.PopRaw<Common::UUID>();

        LOG_DEBUG(Service_Friend, "called, uuid=0x{}", uuid.RawString());

        auto it = user_settings.find(uuid);
        if (it == user_settings.end()) {
            FriendsUserSetting setting{};
            setting.uuid = uuid;
            setting.presence_permission = 2;
            setting.play_log_permission = 5;
            setting.friend_request_reception = 1;
            setting.friend_code_next_issuable_time = 99999999999;
            const u64 h = uuid.Hash();
            const auto code = fmt::format("{:04d}-{:04d}-{:04d}", static_cast<u32>(h % 10000),
                                          static_cast<u32>((h / 10000) % 10000),
                                          static_cast<u32>((h / 100000000ULL) % 10000));
            std::strncpy(setting.friend_code, code.c_str(), sizeof(setting.friend_code) - 1);
            it = user_settings.emplace(uuid, setting).first;
        }
        ctx.WriteBuffer(it->second);

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void RequestListSummaryOverlayNotification(HLERequestContext& ctx) {
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) called");

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetReceivedFriendInvitationCountCache(HLERequestContext& ctx) {
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) called");

        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push(0);
    }

    void ReturnEmptyListV2(HLERequestContext& ctx) {
        if (ctx.CanWriteBuffer()) {
            std::vector<u8> zeros(ctx.GetWriteBufferSize(), 0);
            ctx.WriteBuffer(zeros);
        }
        LOG_DEBUG(Service_Friend, "V2 offline-safe empty response cmd={}", ctx.GetCommand());
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0);
    }

    void GetFriendRequestReceivedNotificationCount(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "GetFriendRequestReceivedNotificationCount");
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0);
    }

    void GetBlockedUserListV2(HLERequestContext& ctx) {
        ReturnEmptyListV2(ctx);
    }

    void GetProfileExtraListV2(HLERequestContext& ctx) {
        ReturnEmptyListV2(ctx);
    }

    void GetPlayHistoryListV2(HLERequestContext& ctx) {
        ReturnEmptyListV2(ctx);
    }

    void GetReceivedFriendInvitationListV2(HLERequestContext& ctx) {
        ReturnEmptyListV2(ctx);
    }

    void SetFriendNote(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u64 target_id = rp.Pop<u64>();
        if (ctx.CanReadBuffer()) {
            const auto note_buf = ctx.ReadBuffer();
            friend_notes[target_id].assign(note_buf.begin(), note_buf.end());
        }
        LOG_DEBUG(Service_Friend, "SetFriendNote target_id={:#x}", target_id);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void RequestUploadPendingNote(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "RequestUploadPendingNote");
        completion_event->Signal(system.Kernel());
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void RequestSyncLocalUpdates(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "RequestSyncLocalUpdates");
        completion_event->Signal(system.Kernel());
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void SendFriendRequestWithApplicationInfoV2(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "SendFriendRequestWithApplicationInfoV2 (offline-safe)");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void BlockUserWithApplicationInfoV2(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "BlockUserWithApplicationInfoV2 (offline-safe)");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void SendFriendInvitationV2(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "SendFriendInvitationV2 (offline-safe)");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void OpenUser(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "OpenUser (offline-safe)");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    KernelHelpers::ServiceContext service_context;

    Kernel::KEvent* completion_event;
    bool online_play_session_open{false};
    std::unordered_map<Common::UUID, FriendsUserSetting> user_settings;
    std::unordered_map<Common::UUID, std::array<u8, 0xe0>> user_presences;
    std::unordered_map<u64, std::vector<u8>> friend_notes;
};

class INotificationService final : public ServiceFramework<INotificationService> {
public:
    explicit INotificationService(Core::System& system_, Common::UUID uuid_)
        : ServiceFramework{system_, "INotificationService"}, uuid{uuid_},
          service_context{system_, "INotificationService"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &INotificationService::GetEvent, "GetEvent"},
            {1, &INotificationService::Clear, "Clear"},
            {2, &INotificationService::Pop, "Pop"}
        };
        // clang-format on

        RegisterHandlers(functions);

        notification_event = service_context.CreateEvent("INotificationService:NotifyEvent");
    }

    ~INotificationService() override {
        service_context.CloseEvent(notification_event);
    }

private:
    void GetEvent(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "called");

        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, notification_event->GetReadableEvent());
    }

    void Clear(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "called");
        while (!notifications.empty()) {
            notifications.pop();
        }
        std::memset(&states, 0, sizeof(States));

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void Pop(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "called");

        if (notifications.empty()) {
            LOG_ERROR(Service_Friend, "No notifications in queue!");
            IPC::ResponseBuilder rb{ctx, 2};
            rb.Push(Account::ResultNoNotifications);
            return;
        }

        const auto notification = notifications.front();
        notifications.pop();

        switch (notification.notification_type) {
        case NotificationTypes::HasUpdatedFriendsList:
            states.has_updated_friends = false;
            break;
        case NotificationTypes::HasReceivedFriendRequest:
            states.has_received_friend_request = false;
            break;
        default:
            // HOS seems not have an error case for an unknown notification
            LOG_WARNING(Service_Friend, "Unknown notification {:08X}",
                        notification.notification_type);
            break;
        }

        IPC::ResponseBuilder rb{ctx, 6};
        rb.Push(ResultSuccess);
        rb.PushRaw<SizedNotificationInfo>(notification);
    }

    enum class NotificationTypes : u32 {
        HasUpdatedFriendsList = 0x65,
        HasReceivedFriendRequest = 0x1
    };

    struct SizedNotificationInfo {
        NotificationTypes notification_type;
        INSERT_PADDING_WORDS(
            1); // TODO(ogniK): This doesn't seem to be used within any IPC returns as of now
        u64_le account_id;
    };
    static_assert(sizeof(SizedNotificationInfo) == 0x10,
                  "SizedNotificationInfo is an incorrect size");

    struct States {
        bool has_updated_friends;
        bool has_received_friend_request;
    };

    Common::UUID uuid;
    KernelHelpers::ServiceContext service_context;

    Kernel::KEvent* notification_event;
    std::queue<SizedNotificationInfo> notifications;
    States states{};
};

void Module::Interface::CreateFriendService(HLERequestContext& ctx) {
    IPC::ResponseBuilder rb{ctx, 2, 0, 1};
    rb.Push(ResultSuccess);
    rb.PushIpcInterface<IFriendService>(ctx, system);
    LOG_DEBUG(Service_Friend, "called");
}

void Module::Interface::CreateNotificationService(HLERequestContext& ctx) {
    IPC::RequestParser rp{ctx};
    auto uuid = rp.PopRaw<Common::UUID>();

    LOG_DEBUG(Service_Friend, "called, uuid=0x{}", uuid.RawString());

    IPC::ResponseBuilder rb{ctx, 2, 0, 1};
    rb.Push(ResultSuccess);
    rb.PushIpcInterface<INotificationService>(ctx, system, uuid);
}

Module::Interface::Interface(std::shared_ptr<Module> module_, Core::System& system_, const char* name)
    : ServiceFramework{system_, name}, module{std::move(module_)}
{}

Module::Interface::~Interface() = default;

class IServiceForApplication final : public ServiceFramework<IServiceForApplication> {
public:
    explicit IServiceForApplication(Core::System& system_)
        : ServiceFramework{system_, "nd:app"}
    {
        static const FunctionInfo functions[] = {
            {0, nullptr, "GetReceivableNeighborInfoCountMax"},
            {10, nullptr, "IsNeighborDetectionEnabled"},
        };
        RegisterHandlers(functions);
    }
};

class IServiceForSystem final : public ServiceFramework<IServiceForSystem> {
public:
    explicit IServiceForSystem(Core::System& system_)
        : ServiceFramework{system_, "nd:sys"}
    {
        static const FunctionInfo functions[] = {
            {0, nullptr, "GetReceivableNeighborInfoCountMax"},
            {10, nullptr, "IsNeighborDetectionEnabled"},
            {200, nullptr, "SetSystemData"},
            {201, nullptr, "ClearSystemData"},
            {203, nullptr, "GetReceivableNeighborInfoCountForSystem"},
            {204, nullptr, "ReceiveNeighborInfoForSystem"},
            {205, nullptr, "SetSender"},
            {206, nullptr, "GetSender"},
            {207, nullptr, "CreateScannerForSystem"},
            {208, nullptr, "CreateReceiveEventHolderForSystem"},
            {223, nullptr, "EnableNeighborDetection"},
            {224, nullptr, "DisableNeighborDetection"},
            {226, nullptr, "EnablePowerSave"},
            {227, nullptr, "DisablePowerSave"},
            {228, nullptr, "IsPowerSaveEnabled"},
            {232, nullptr, "ClearBlockedUsers"},
            {233, nullptr, "GetBlockedUserCount"},
            {234, nullptr, "BlockUserByLocalUserId"},
            {235, nullptr, "BlockUserByNetworkUserId"},
            {236, nullptr, "UnblockUserByLocalUserId"},
            {237, nullptr, "UnblockUserByNetworkUserId"},
            {240, nullptr, "DeleteApplication"},
            {250, nullptr, "InitializeApplicationInfo"},
            {260, nullptr, "CreateAccountSystemSaveDataAccessSuppressor"},
            {300, nullptr, "AddReceivedNeighborInfoForSystemForDebug"},
            {301, nullptr, "GetSendDataForDebug"},
            {302, nullptr, "ClearReceiveCounterForDebug"},
            {303, nullptr, "GetNextReceiveCounterForDebug"},
            {304, nullptr, "ListBlockedUsersForDebug"},
            {305, nullptr, "RefreshSendDataIdForDebug"},
            {306, nullptr, "ReloadFwdbgSettingsForDebug"},
            {307, nullptr, "EnableApplicationForDebug"},
            {308, nullptr, "GetNextReceiveCountersForDebug"},
            {309, nullptr, "ListApplicationInfoForDebug"},
            {310, nullptr, "SetApplicationDataForDebug"},
            {400, nullptr, "GetNetworkUserId"},
            {401, nullptr, "DeleteNetworkUserId"},
        };
        RegisterHandlers(functions);
    }
};

// Session returned by chat:u 0 and 1. Commands 1-4 return events that never fire outside a room.
class IChatSession final : public ServiceFramework<IChatSession> {
public:
    explicit IChatSession(Core::System& system_)
        : ServiceFramework{system_, "nx2:chat:u::0"}, service_context{system_, "IChatSession"} {
        static const FunctionInfo functions[] = {
            {1, &IChatSession::GetEvent, "GetEvent (guessed)"},
            {2, &IChatSession::AttachToChangedEvent, "AttachToRoomInfoChangedEvent"},
            {3, &IChatSession::AttachToChangedEvent, "AttachToLocalCameraImageProcessingModeChangedEvent"},
            {4, &IChatSession::AttachToChangedEvent, "AttachToLocalCameraZoomMagnificationChangedEvent"},
        };
        RegisterHandlers(functions);
        event = service_context.CreateEvent("IChatSession:Event");
        static constexpr std::array<const char*, 3> changed_event_names{
            "IChatSession:RoomInfoChanged",
            "IChatSession:LocalCameraImageProcessingModeChanged",
            "IChatSession:LocalCameraZoomMagnificationChanged",
        };
        for (size_t i = 0; i < changed_events.size(); ++i) {
            changed_events[i] = service_context.CreateEvent(changed_event_names[i]);
        }
    }

    ~IChatSession() override {
        service_context.CloseEvent(event);
        for (auto* changed_event : changed_events) {
            service_context.CloseEvent(changed_event);
        }
    }

private:
    void GetEvent(HLERequestContext& ctx) {
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) chat:u::0 1 [5]={:#x}",
                            ctx.CommandBuffer()[5]);
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, event->GetReadableEvent());
    }

    void AttachToChangedEvent(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "chat:u::0 {}", ctx.GetCommand());
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, changed_events[ctx.GetCommand() - 2]->GetReadableEvent());
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* event;
    std::array<Kernel::KEvent*, 3> changed_events{};
};

// Switch 2 GameChat (chat:u).
class IChatService final : public ServiceFramework<IChatService> {
public:
    explicit IChatService(Core::System& system_) : ServiceFramework{system_, "nx2:chat:u"} {
        static const FunctionInfo functions[] = {
            {0, &IChatService::OpenSession, "OpenSession"},
            {1, &IChatService::OpenSession, "OpenSession (u32)"},
            {2, &IChatService::OpenStubObject, "OpenUserLayoutCustomizationShimScopedObject"},
            {3, &IChatService::OpenStubObject, "OpenVirtualCameraShimScopedObject"},
            {4, &IChatService::OpenStubObject, "OpenUserSelectiveTalkShimScopedObject"},
            {11, &IChatService::GetRoomInfo, "GetRoomInfo"},
        };
        RegisterHandlers(functions);
    }

private:
    void OpenSession(HLERequestContext& ctx) {
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) chat:u {}, returning a chat session",
                            ctx.GetCommand());
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<IChatSession>(ctx, system);
    }

    void GetRoomInfo(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Friend, "called");
        constexpr std::array<u8, 0xF0> room_info{};
        ctx.WriteBuffer(room_info);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void OpenStubObject(HLERequestContext& ctx) {
        static constexpr std::array<const char*, 3> names{
            "nx2:chat:IUserLayoutCustomizationShimScopedObject",
            "nx2:chat:IVirtualCameraShimScopedObject",
            "nx2:chat:IUserSelectiveTalkShimScopedObject",
        };
        const char* name = names[ctx.GetCommand() - 2];
        STORM_LOG_STUB_ONCE(Service_Friend, "(STUBBED) chat:u {}, returning {}", ctx.GetCommand(),
                            name);
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<INx2StubInterface>(ctx, system, name);
    }
};

void LoopProcess(Core::System& system) {
    auto server_manager = std::make_unique<ServerManager>(system);
    auto module = std::make_shared<Module>();

    server_manager->RegisterNamedService("nd:app", std::make_shared<IServiceForApplication>(system));
    server_manager->RegisterNamedService("nd:sys", std::make_shared<IServiceForSystem>(system));

    server_manager->RegisterNamedService("friend:a", std::make_shared<Friend>(module, system, "friend:a"));
    server_manager->RegisterNamedService("friend:m", std::make_shared<Friend>(module, system, "friend:m"));
    server_manager->RegisterNamedService("friend:s", std::make_shared<Friend>(module, system, "friend:s"));
    server_manager->RegisterNamedService("friend:u", std::make_shared<Friend>(module, system, "friend:u"));
    server_manager->RegisterNamedService("friend:v", std::make_shared<Friend>(module, system, "friend:v"));

    // Switch 2 GameChat. Titles block in sm until it exists, so register a stub for now.
    server_manager->RegisterNamedService("chat:u", std::make_shared<IChatService>(system));

    ServerManager::RunServer(std::move(server_manager));
}

} // namespace Service::Friend
