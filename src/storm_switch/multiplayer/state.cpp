// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: Copyright 2018 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <QAction>
#include <QApplication>
#include <QIcon>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QStandardItemModel>
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_lang.h"
#include "common/announce_multiplayer_room.h"
#include "common/logging.h"
#include "core/core.h"
#include "qt_common/config/uisettings.h"
#include "storm_switch/game/game_list.h"
#include "storm_switch/multiplayer/client_room.h"
#include "storm_switch/multiplayer/direct_connect.h"
#include "storm_switch/multiplayer/host_room.h"
#include "storm_switch/multiplayer/lobby.h"
#include "storm_switch/multiplayer/message.h"
#include "storm_switch/multiplayer/state.h"

MultiplayerState::MultiplayerState(QWidget* parent, QStandardItemModel* game_list_model_,
                                   QAction* leave_room_, QAction* show_room_, Core::System& system_)
    : QWidget(parent), game_list_model(game_list_model_), leave_room(leave_room_),
      show_room(show_room_), system{system_} {
    if (auto member = Network::GetRoomMember().lock()) {
        // register the network structs to use in slots and signals
        state_callback_handle = member->BindOnStateChanged(
            [this](const Network::RoomMember::State& state) { emit NetworkStateChanged(state); });
        connect(this, &MultiplayerState::NetworkStateChanged, this,
                &MultiplayerState::OnNetworkStateChanged);
        error_callback_handle = member->BindOnError(
            [this](const Network::RoomMember::Error& error) { emit NetworkError(error); });
        connect(this, &MultiplayerState::NetworkError, this, &MultiplayerState::OnNetworkError);
    }

    qRegisterMetaType<Network::RoomMember::State>();
    qRegisterMetaType<Network::RoomMember::Error>();
    qRegisterMetaType<WebService::WebResult>();
    announce_multiplayer_session = std::make_shared<Core::AnnounceMultiplayerSession>();
    announce_multiplayer_session->BindErrorCallback(
        [this](const WebService::WebResult& result) { emit AnnounceFailed(result); });
    connect(this, &MultiplayerState::AnnounceFailed, this, &MultiplayerState::OnAnnounceFailed);

    status_button = new QPushButton(this);
    status_button->setObjectName(QStringLiteral("NetworkStatusButton"));
    status_button->setFocusPolicy(Qt::NoFocus);
    status_button->setCursor(Qt::PointingHandCursor);
    status_button->setIconSize(QSize(15, 15));

    connect(status_button, &QPushButton::clicked, this, &MultiplayerState::OnOpenNetworkRoom);

    connect(static_cast<QApplication*>(QApplication::instance()), &QApplication::focusChanged, this,
            [this](QWidget* /*old*/, QWidget* now) {
                if (client_room && client_room->isAncestorOf(now)) {
                    HideNotification();
                }
            });

    retranslateUi();
}

MultiplayerState::~MultiplayerState() = default;

void MultiplayerState::Close() {
    if (state_callback_handle) {
        if (auto member = Network::GetRoomMember().lock()) {
            member->Unbind(state_callback_handle);
        }
    }

    if (error_callback_handle) {
        if (auto member = Network::GetRoomMember().lock()) {
            member->Unbind(error_callback_handle);
        }
    }
    if (host_room) {
        host_room->close();
    }
    if (direct_connect) {
        direct_connect->close();
    }
    if (client_room) {
        client_room->close();
    }
    if (lobby) {
        lobby->close();
    }
}

void MultiplayerState::retranslateUi() {
    if (status_button) {
        status_button->setToolTip(StormLang(
            QStringLiteral("Текущий статус сетевого подключения"),
            QStringLiteral("Current network connection status"),
            QStringLiteral("Aktueller Netzwerkverbindungsstatus"),
            QStringLiteral("État actuel de la connexion réseau"),
            QStringLiteral("当前网络连接状态"),
            QStringLiteral("現在のネットワーク接続状態")));
    }

    UpdateNotificationStatus();

    if (lobby) {
        lobby->RetranslateUi();
    }
    if (host_room) {
        host_room->RetranslateUi();
    }
    if (client_room) {
        client_room->RetranslateUi();
    }
    if (direct_connect) {
        direct_connect->RetranslateUi();
    }
}

void MultiplayerState::SetNotificationStatus(NotificationStatus status) {
    notification_status = status;
    UpdateNotificationStatus();
}

static QPixmap MakeNetworkNotificationPixmap() {
    QPixmap pm = StormIcons::GetPixmap(StormIcons::IconId::NetworkOnline, 16);
    if (!pm.isNull()) {
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(QColor(QStringLiteral("#0B1120")), 1.0));
        p.setBrush(QColor(QStringLiteral("#F59E0B")));
        p.drawEllipse(QRectF(10.5, 0.5, 5.0, 5.0));
    }
    return pm;
}

void MultiplayerState::UpdateNotificationStatus() {
    if (!status_button) {
        return;
    }
    switch (notification_status) {
    case NotificationStatus::Uninitialized:
        status_button->setIcon(StormIcons::Get(StormIcons::IconId::NetworkOffline, 15));
        status_button->setText(StormLangStorm11(
            QStringLiteral("Сеть: Оффлайн"), QStringLiteral("Network: Offline"),
            QStringLiteral("Netzwerk: Offline"), QStringLiteral("Réseau : Hors ligne"),
            QStringLiteral("网络: 离线"), QStringLiteral("네트워크: 오프라인"),
            QStringLiteral("ネットワーク: オフライン"), QStringLiteral("Red: Desconectado"),
            QStringLiteral("Rete: Offline"), QStringLiteral("Rede: Offline"),
            QStringLiteral("नेटवर्क: ऑफ़लाइन")));
        status_button->setToolTip(StormLang(
            QStringLiteral("Не подключено. Нажмите для поиска комнаты!"),
            QStringLiteral("Not connected. Click to browse rooms!"),
            QStringLiteral("Nicht verbunden. Klicken, um Räume zu suchen!"),
            QStringLiteral("Non connecté. Cliquer pour parcourir les salons !"),
            QStringLiteral("未连接。点击浏览房间！"),
            QStringLiteral("未接続です。クリックしてルームを検索！")));
        StormDesign::ApplyDynamicProperty(status_button, "stormStatusState", QString{});
        leave_room->setEnabled(false);
        show_room->setEnabled(false);
        break;
    case NotificationStatus::Disconnected:
        status_button->setIcon(StormIcons::Get(StormIcons::IconId::NetworkOffline, 15));
        status_button->setText(StormLangStorm11(
            QStringLiteral("Сеть: Оффлайн"), QStringLiteral("Network: Offline"),
            QStringLiteral("Netzwerk: Offline"), QStringLiteral("Réseau : Hors ligne"),
            QStringLiteral("网络: 离线"), QStringLiteral("네트워크: 오프라인"),
            QStringLiteral("ネットワーク: オフライン"), QStringLiteral("Red: Desconectado"),
            QStringLiteral("Rete: Offline"), QStringLiteral("Rede: Offline"),
            QStringLiteral("नेटवर्क: ऑफ़लाइन")));
        status_button->setToolTip(StormLang(
            QStringLiteral("Не подключено"), QStringLiteral("Not connected"),
            QStringLiteral("Nicht verbunden"), QStringLiteral("Non connecté"),
            QStringLiteral("未连接"), QStringLiteral("未接続")));
        StormDesign::ApplyDynamicProperty(status_button, "stormStatusState", QString{});
        leave_room->setEnabled(false);
        show_room->setEnabled(false);
        break;
    case NotificationStatus::Connected:
        status_button->setIcon(StormIcons::Get(StormIcons::IconId::NetworkOnline, 15));
        status_button->setText(StormLangStorm11(
            QStringLiteral("Сеть: Онлайн"), QStringLiteral("Network: Online"),
            QStringLiteral("Netzwerk: Online"), QStringLiteral("Réseau : En ligne"),
            QStringLiteral("网络: 在线"), QStringLiteral("네트워크: 온라인"),
            QStringLiteral("ネットワーク: オンライン"), QStringLiteral("Red: En línea"),
            QStringLiteral("Rete: Online"), QStringLiteral("Rede: Online"),
            QStringLiteral("नेटवर्क: ऑनलाइन")));
        status_button->setToolTip(StormLang(
            QStringLiteral("Подключено к комнате"), QStringLiteral("Connected to room"),
            QStringLiteral("Mit Raum verbunden"), QStringLiteral("Connecté au salon"),
            QStringLiteral("已连接到房间"), QStringLiteral("ルームに接続済み")));
        StormDesign::ApplyDynamicProperty(status_button, "stormStatusState",
                                          QStringLiteral("ok"));
        leave_room->setEnabled(true);
        show_room->setEnabled(true);
        break;
    case NotificationStatus::Notification:
        status_button->setIcon(QIcon(MakeNetworkNotificationPixmap()));
        status_button->setText(StormLangStorm11(
            QStringLiteral("Сеть: Сообщение"), QStringLiteral("Network: Message"),
            QStringLiteral("Netzwerk: Nachricht"), QStringLiteral("Réseau : Message"),
            QStringLiteral("网络: 新消息"), QStringLiteral("네트워크: 메시지"),
            QStringLiteral("ネットワーク: メッセージ"), QStringLiteral("Red: Mensaje"),
            QStringLiteral("Rete: Messaggio"), QStringLiteral("Rede: Mensagem"),
            QStringLiteral("नेटवर्क: संदेश")));
        status_button->setToolTip(StormLang(
            QStringLiteral("Получены новые сообщения"), QStringLiteral("New messages received"),
            QStringLiteral("Neue Nachrichten erhalten"), QStringLiteral("Nouveaux messages reçus"),
            QStringLiteral("收到新消息"), QStringLiteral("新しいメッセージを受信しました")));
        StormDesign::ApplyDynamicProperty(status_button, "stormStatusState",
                                          QStringLiteral("active"));
        leave_room->setEnabled(true);
        show_room->setEnabled(true);
        break;
    }

    StormDesign::EnsureButtonTextFit(status_button);
    emit StatusButtonUpdated();
}

void MultiplayerState::OnNetworkStateChanged(const Network::RoomMember::State& state) {
    LOG_DEBUG(Frontend, "Network State: {}", Network::GetStateStr(state));
    if (state == Network::RoomMember::State::Joined ||
        state == Network::RoomMember::State::Moderator) {

        OnOpenNetworkRoom();
        SetNotificationStatus(NotificationStatus::Connected);
    } else {
        SetNotificationStatus(NotificationStatus::Disconnected);
    }

    current_state = state;
}

void MultiplayerState::OnNetworkError(const Network::RoomMember::Error& error) {
    LOG_DEBUG(Frontend, "Network Error: {}", Network::GetErrorStr(error));
    switch (error) {
    case Network::RoomMember::Error::LostConnection:
        NetworkMessage::ErrorManager::ShowError(NetworkMessage::ErrorManager::LOST_CONNECTION);
        break;
    case Network::RoomMember::Error::HostKicked:
        NetworkMessage::ErrorManager::ShowError(NetworkMessage::ErrorManager::HOST_KICKED);
        break;
    case Network::RoomMember::Error::CouldNotConnect:
        NetworkMessage::ErrorManager::ShowError(NetworkMessage::ErrorManager::UNABLE_TO_CONNECT);
        break;
    case Network::RoomMember::Error::NameCollision:
        NetworkMessage::ErrorManager::ShowError(
            NetworkMessage::ErrorManager::USERNAME_NOT_VALID_SERVER);
        break;
    case Network::RoomMember::Error::IpCollision:
        NetworkMessage::ErrorManager::ShowError(NetworkMessage::ErrorManager::IP_COLLISION);
        break;
    case Network::RoomMember::Error::RoomIsFull:
        NetworkMessage::ErrorManager::ShowError(NetworkMessage::ErrorManager::ROOM_IS_FULL);
        break;
    case Network::RoomMember::Error::WrongPassword:
        NetworkMessage::ErrorManager::ShowError(NetworkMessage::ErrorManager::WRONG_PASSWORD);
        break;
    case Network::RoomMember::Error::WrongVersion:
        NetworkMessage::ErrorManager::ShowError(NetworkMessage::ErrorManager::WRONG_VERSION);
        break;
    case Network::RoomMember::Error::HostBanned:
        NetworkMessage::ErrorManager::ShowError(NetworkMessage::ErrorManager::HOST_BANNED);
        break;
    case Network::RoomMember::Error::UnknownError:
        NetworkMessage::ErrorManager::ShowError(NetworkMessage::ErrorManager::UNABLE_TO_CONNECT);
        break;
    case Network::RoomMember::Error::PermissionDenied:
        NetworkMessage::ErrorManager::ShowError(NetworkMessage::ErrorManager::PERMISSION_DENIED);
        break;
    case Network::RoomMember::Error::NoSuchUser:
        NetworkMessage::ErrorManager::ShowError(NetworkMessage::ErrorManager::NO_SUCH_USER);
        break;
    }
}

void MultiplayerState::OnAnnounceFailed(const WebService::WebResult& result) {
    announce_multiplayer_session->Stop();
    QMessageBox::warning(this, tr("Error"),
                         tr("Failed to update the room information. Please check your Internet "
                            "connection and try hosting the room again.\nDebug Message: ") +
                             QString::fromStdString(result.result_string),
                         QMessageBox::Ok);
}

void MultiplayerState::OnSaveConfig() {
    emit SaveConfig();
}

void MultiplayerState::UpdateThemedIcons() {
    if (status_button) {
        if (show_notification) {
            status_button->setIcon(QIcon(MakeNetworkNotificationPixmap()));
        } else if (current_state == Network::RoomMember::State::Joined ||
                   current_state == Network::RoomMember::State::Moderator) {
            status_button->setIcon(StormIcons::Get(StormIcons::IconId::NetworkOnline, 15));
        } else {
            status_button->setIcon(StormIcons::Get(StormIcons::IconId::NetworkOffline, 15));
        }
        StormDesign::EnsureButtonTextFit(status_button);
    }
    if (client_room)
        client_room->UpdateIconDisplay();
}

static void BringWidgetToFront(QWidget* widget) {
    widget->show();
    widget->activateWindow();
    widget->raise();
}

void MultiplayerState::OnViewLobby() {
    if (lobby == nullptr) {
        lobby = new Lobby(this, game_list_model, announce_multiplayer_session, system);
        connect(lobby, &Lobby::SaveConfig, this, &MultiplayerState::OnSaveConfig);
    }
    lobby->RefreshLobby();
    BringWidgetToFront(lobby);
}

void MultiplayerState::OnCreateRoom() {
    if (host_room == nullptr) {
        host_room = new HostRoomWindow(this, game_list_model, announce_multiplayer_session, system);
        connect(host_room, &HostRoomWindow::SaveConfig, this, &MultiplayerState::OnSaveConfig);
    }
    BringWidgetToFront(host_room);
}

bool MultiplayerState::OnCloseRoom() {
    if (!NetworkMessage::WarnCloseRoom())
        return false;
    if (auto room = Network::GetRoom().lock()) {
        // if you are in a room, leave it
        if (auto member = Network::GetRoomMember().lock()) {
            member->Leave();
            LOG_DEBUG(Frontend, "Left the room (as a client)");
        }

        // if you are hosting a room, also stop hosting
        if (room->GetState() != Network::Room::State::Open) {
            return true;
        }
        // Save ban list
        UISettings::values.multiplayer_ban_list = room->GetBanList();

        room->Destroy();
        announce_multiplayer_session->Stop();
        LOG_DEBUG(Frontend, "Closed the room (as a server)");
    }
    return true;
}

void MultiplayerState::ShowNotification() {
    if (client_room && client_room->isAncestorOf(QApplication::focusWidget()))
        return; // Do not show notification if the chat window currently has focus
    show_notification = true;
    QApplication::alert(nullptr);
    QApplication::beep();
    SetNotificationStatus(NotificationStatus::Notification);
}

void MultiplayerState::HideNotification() {
    show_notification = false;
    SetNotificationStatus(NotificationStatus::Connected);
}

void MultiplayerState::OnOpenNetworkRoom() {
    if (auto member = Network::GetRoomMember().lock()) {
        if (member->IsConnected()) {
            if (client_room == nullptr) {
                client_room = new ClientRoomWindow(this);
                connect(client_room, &ClientRoomWindow::ShowNotification, this,
                        &MultiplayerState::ShowNotification);
            }
            BringWidgetToFront(client_room);
            return;
        }
    }
    // If the user is not a member of a room, show the lobby instead.
    // This is currently only used on the clickable label in the status bar
    OnViewLobby();
}

void MultiplayerState::OnDirectConnectToRoom() {
    if (direct_connect == nullptr) {
        direct_connect = new DirectConnectWindow(system, this);
        connect(direct_connect, &DirectConnectWindow::SaveConfig, this,
                &MultiplayerState::OnSaveConfig);
    }
    BringWidgetToFront(direct_connect);
}

bool MultiplayerState::IsHostingPublicRoom() const {
    return announce_multiplayer_session->IsRunning();
}

void MultiplayerState::UpdateCredentials() {
    announce_multiplayer_session->UpdateCredentials();
}

void MultiplayerState::UpdateGameList(QStandardItemModel* game_list) {
    game_list_model = game_list;
    if (lobby) {
        lobby->UpdateGameList(game_list);
    }
    if (host_room) {
        host_room->UpdateGameList(game_list);
    }
}
