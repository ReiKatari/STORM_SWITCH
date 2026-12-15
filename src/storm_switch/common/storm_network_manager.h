// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QCoreApplication>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QThread>

namespace StormNetwork {

/// Returns the single application-wide QNetworkAccessManager on the GUI/main thread.
/// Sharing one manager across MainWindow and all dialogs reuses a single HTTP/2 and
/// keep-alive connection pool, TLS session cache, and DNS cache without redundant handshakes.
inline QNetworkAccessManager* SharedManager() {
    static QPointer<QNetworkAccessManager> instance;
    if (!instance) {
        QCoreApplication* app = QCoreApplication::instance();
        Q_ASSERT(app == nullptr || QThread::currentThread() == app->thread());
        instance = new QNetworkAccessManager(app);
        instance->setAutoDeleteReplies(true);
    }
    return instance.data();
}

/// Clears cached credentials/access state and idle keep-alive connections on the shared manager.
inline void ClearCaches() {
    if (auto* nam = SharedManager(); nam != nullptr) {
        nam->clearAccessCache();
        nam->clearConnectionCache();
    }
}

} // namespace StormNetwork
