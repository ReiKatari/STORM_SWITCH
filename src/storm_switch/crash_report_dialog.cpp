// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTextEdit>
#include <QUrl>
#include <QVBoxLayout>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#endif

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "storm_switch/crash_report_dialog.h"
#include "storm_switch/render/bottleneck_inspector_widget.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"

namespace {

bool IsProcessAliveByPid(qint64 pid) {
    if (pid <= 0) {
        return false;
    }
    if (pid == QCoreApplication::applicationPid()) {
        return true;
    }
#ifdef _WIN32
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!handle) {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    DWORD exit_code = 0;
    const BOOL ok = GetExitCodeProcess(handle, &exit_code);
    CloseHandle(handle);
    return ok && exit_code == STILL_ACTIVE;
#else
    return kill(static_cast<pid_t>(pid), 0) == 0;
#endif
}

QString SessionSentinelPath() {
    const auto dir = Common::FS::GetStormPath(Common::FS::StormPath::CrashDumpsDir);
    if (dir.empty()) {
        return {};
    }
    const QString qdir = QString::fromStdString(Common::FS::PathToUTF8String(dir));
    QDir().mkpath(qdir);
    return QDir(qdir).filePath(QStringLiteral(".session_active"));
}

} // namespace

CrashReportDialog::CrashReportDialog(QWidget* parent, const CrashReportInfo& info)
    : QDialog(parent), m_info{info} {
    setWindowTitle(tr("STORM SWITCH - Критический сбой игры"));
    resize(920, 620);
    setMinimumSize(760, 500);

    setProperty("_stormDialogThemed", true);
    const auto cr_pal = StormTheme::GetThemePalette();
    setStyleSheet(StormDesign::BuildDialogStylesheet(cr_pal) + QStringLiteral(
        "QTextEdit { background-color: %1; border: 1px solid %2; border-radius: 6px; color: %3; font-family: 'Consolas', 'Courier New', monospace; font-size: 11px; padding: 8px; }"
    ).arg(cr_pal.inputBg, cr_pal.border, cr_pal.textPrimary));

    SetupUI(info);
    StormUI::StructureEngine::ModernizeForm(this);
    StormUI::StructureEngine::InstallEscDismiss(this);
}

CrashReportDialog::~CrashReportDialog() = default;

void CrashReportDialog::SetupUI(const CrashReportInfo& info) {
    const auto cr_pal = StormTheme::GetThemePalette();
    auto* main_layout = new QVBoxLayout(this);
    main_layout->setContentsMargins(14, 14, 14, 14);
    main_layout->setSpacing(10);

    // Header error banner
    auto* header_layout = new QHBoxLayout();
    auto* title_box = new QVBoxLayout();
    title_box->setSpacing(2);
    auto* title_lbl = new QLabel(
        QStringLiteral("<b>%1</b>").arg(tr("Критический сбой процесса эмуляции")), this);
    title_lbl->setStyleSheet(QStringLiteral("font-size: 15px; color: %1; font-weight: bold;")
        .arg(cr_pal.is_light ? QStringLiteral("#B91C1C") : QStringLiteral("#F87171")));
    title_box->addWidget(title_lbl);

    QString game_desc;
    if (info.game_name.isEmpty()) {
        game_desc = QStringLiteral("Title ID: 0x%1").arg(info.title_id, 16, 16, QLatin1Char('0')).toUpper();
    } else if (info.title_id == 0) {
        game_desc = info.game_name;
    } else {
        game_desc = QStringLiteral("%1 (0x%2)").arg(info.game_name).arg(info.title_id, 16, 16, QLatin1Char('0')).toUpper();
    }
    auto* game_lbl = new QLabel(game_desc, this);
    game_lbl->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(cr_pal.textPrimary));
    title_box->addWidget(game_lbl);

    header_layout->addLayout(title_box, 1);
    main_layout->addLayout(header_layout);

    // Error details box
    QString err_str = info.error_code.isEmpty() ? tr("Необработанное исключение гостевого ядра") : tr("Код ошибки: %1").arg(info.error_code);
    if (!info.error_description.isEmpty()) {
        err_str += QStringLiteral("\n") + info.error_description;
    }
    auto* err_box = new QLabel(err_str, this);
    err_box->setWordWrap(true);
    err_box->setStyleSheet(QStringLiteral("background: rgba(239, 68, 68, 0.12); border: 1px solid %2; border-radius: 6px; padding: 8px; color: %1; font-weight: 500;")
        .arg(cr_pal.is_light ? QStringLiteral("#991B1B") : QStringLiteral("#FCA5A5"),
             cr_pal.is_light ? QStringLiteral("#DC2626") : QStringLiteral("#EF4444")));
    main_layout->addWidget(err_box);

    // Recommendations banner
    QString rec = info.recommended_action;
    if (rec.isEmpty()) {
        rec = QStringList{
            tr("• Проверьте совместимость установленных модов LayeredFS и отключите конфликтующие."),
            tr("• Переключите точность GPU Accuracy в режим High."),
            tr("• Включите «Авиарежим», если игра пытается выполнить сетевой запрос к отключенным серверам."),
            tr("• Очистите шейдерный кэш игры (ПКМ по игре в списке -> Очистить кэш шейдеров)."),
        }.join(QStringLiteral("<br>"));
    }
    auto* rec_box = new QLabel(
        QStringLiteral("<b>%1</b><br>%2").arg(tr("Рекомендации по устранению сбоя:"), rec), this);
    const QColor cr_acc(cr_pal.accent);
    rec_box->setStyleSheet(QStringLiteral("background: rgba(%1, %2, %3, 0.15); border: 1px solid %4; border-radius: 6px; padding: 8px; color: %5;")
        .arg(cr_acc.red()).arg(cr_acc.green()).arg(cr_acc.blue()).arg(cr_pal.accent).arg(cr_pal.textPrimary));
    main_layout->addWidget(rec_box);

    // Registers and Callstack
    auto* reg_header = new QLabel(tr("Дамп регистров CPU ARM64 и стек вызовов:"), this);
    reg_header->setStyleSheet(QStringLiteral("font-weight: bold; color: %1;").arg(cr_pal.textPrimary));
    main_layout->addWidget(reg_header);

    m_register_view = new QTextEdit(this);
    m_register_view->setReadOnly(true);
    m_register_view->setText(info.register_dump.isEmpty() ? tr("[Регистры сохранены в локальный JSON-файл]") : info.register_dump);
    main_layout->addWidget(m_register_view, 1);

    // Buttons layout
    auto* btn_layout = new QHBoxLayout();
    btn_layout->setSpacing(8);

    m_btn_copy = new QPushButton(tr("Скопировать отчет"), this);
    m_btn_copy->setCursor(Qt::PointingHandCursor);
    connect(m_btn_copy, &QPushButton::clicked, this, &CrashReportDialog::OnCopyReport);
    btn_layout->addWidget(m_btn_copy);

    m_btn_open_folder = new QPushButton(tr("Папка отчетов"), this);
    m_btn_open_folder->setCursor(Qt::PointingHandCursor);
    connect(m_btn_open_folder, &QPushButton::clicked, this, &CrashReportDialog::OnOpenDumpFolder);
    btn_layout->addWidget(m_btn_open_folder);

    m_btn_clear_cache = new QPushButton(tr("Очистить кэш шейдеров"), this);
    m_btn_clear_cache->setCursor(Qt::PointingHandCursor);
    connect(m_btn_clear_cache, &QPushButton::clicked, this, &CrashReportDialog::OnClearShaderCache);
    m_btn_clear_cache->setVisible(info.title_id != 0);
    btn_layout->addWidget(m_btn_clear_cache);

    auto* btn_bundle = new QPushButton(tr("Чистый Bug Bundle..."), this);
    btn_bundle->setCursor(Qt::PointingHandCursor);
    connect(btn_bundle, &QPushButton::clicked, this, [this] {
        BottleneckInspectorDialog::ExportCleanBundleInteractive(this, m_info.title_id, {});
    });
    btn_layout->addWidget(btn_bundle);

    btn_layout->addStretch(1);

    m_btn_restart = new QPushButton(tr("Перезапустить игру"), this);
    m_btn_restart->setProperty("primary", true);
    m_btn_restart->setCursor(Qt::PointingHandCursor);
    connect(m_btn_restart, &QPushButton::clicked, this, &CrashReportDialog::OnRestart);
    m_btn_restart->setVisible(info.title_id != 0);
    btn_layout->addWidget(m_btn_restart);

    m_btn_close = new QPushButton(tr("Закрыть"), this);
    m_btn_close->setCursor(Qt::PointingHandCursor);
    connect(m_btn_close, &QPushButton::clicked, this, &QDialog::reject);
    btn_layout->addWidget(m_btn_close);

    main_layout->addLayout(btn_layout);
}

void CrashReportDialog::OnCopyReport() {
    QString report;
    report += QStringLiteral("=== STORM SWITCH CRASH REPORT ===\n");
    report += QStringLiteral("Title ID: 0x%1\n").arg(m_info.title_id, 16, 16, QLatin1Char('0')).toUpper();
    report += QStringLiteral("Game: %1\n").arg(m_info.game_name);
    report += QStringLiteral("Error Code: %1\n").arg(m_info.error_code);
    report += QStringLiteral("Description: %1\n\n").arg(m_info.error_description);
    report += m_info.register_dump;

    QGuiApplication::clipboard()->setText(report);
    m_btn_copy->setText(tr("Отчет скопирован!"));
    StormDesign::EnsureButtonTextFit(m_btn_copy);
}

void CrashReportDialog::OnOpenDumpFolder() {
    QString folder = m_info.json_dump_path;
    const QFileInfo fi(folder);
    if (folder.isEmpty() || !fi.exists()) {
        if (m_info.title_id == 0) {
            folder = QString::fromStdString(Common::FS::PathToUTF8String(
                Common::FS::GetStormPath(Common::FS::StormPath::CrashDumpsDir)));
            QDir().mkpath(folder);
        } else {
            const QString dump_root = QString::fromStdString(Common::FS::PathToUTF8String(
                Common::FS::GetStormPath(Common::FS::StormPath::StormDir) / "crash_reports"));
            const QString tid_str = QStringLiteral("%1").arg(m_info.title_id, 16, 16, QLatin1Char('0')).toUpper();
            folder = QDir(dump_root).filePath(tid_str);
            QDir().mkpath(folder);
        }
    } else {
        folder = fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath();
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

void CrashReportDialog::OnClearShaderCache() {
    if (m_info.title_id == 0) {
        return;
    }
    const QString shader_root = QString::fromStdString(
        Common::FS::PathToUTF8String(Common::FS::GetStormPath(Common::FS::StormPath::ShaderDir)));
    const QString tid_lower =
        QStringLiteral("%1").arg(m_info.title_id, 16, 16, QLatin1Char('0')).toLower();
    const QString target_dir = QDir(shader_root).filePath(tid_lower);
    if (QDir(target_dir).exists()) {
        QDir(target_dir).removeRecursively();
    }
    if (m_btn_clear_cache) {
        m_btn_clear_cache->setEnabled(false);
        m_btn_clear_cache->setText(tr("Кэш шейдеров очищен"));
        StormDesign::EnsureButtonTextFit(m_btn_clear_cache);
    }
}

void CrashReportDialog::OnRestart() {
    m_restart_requested = true;
    accept();
}

void CrashReportDialog::MarkSessionActive(u64 title_id) {
    const QString path = SessionSentinelPath();
    if (path.isEmpty()) {
        return;
    }
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        const QString content =
            QStringLiteral("%1\n%2\n%3\n")
                .arg(QCoreApplication::applicationPid())
                .arg(title_id, 16, 16, QLatin1Char('0'))
                .arg(QDateTime::currentMSecsSinceEpoch());
        file.write(content.toUtf8());
        file.flush();
        file.close();
    }
}

void CrashReportDialog::ClearSessionActive() {
    const QString path = SessionSentinelPath();
    if (!path.isEmpty() && QFile::exists(path)) {
        QFile::remove(path);
    }
}

QString CrashReportDialog::PerformSafeRecoveryIfNeeded(u64* out_title_id) {
    const QString path = SessionSentinelPath();
    if (path.isEmpty() || !QFile::exists(path)) {
        return {};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    file.close();

    bool pid_ok = false;
    const qint64 pid = lines.isEmpty() ? 0 : lines.first().trimmed().toLongLong(&pid_ok);
    if (pid_ok && IsProcessAliveByPid(pid)) {
        return {};
    }

    u64 title_id = 0;
    if (lines.size() > 1) {
        bool tid_ok = false;
        const u64 parsed = lines.at(1).trimmed().toULongLong(&tid_ok, 16);
        if (tid_ok) {
            title_id = parsed;
        }
    }
    if (out_title_id) {
        *out_title_id = title_id;
    }

    int removed_tmp = 0;
    const auto shader_path = Common::FS::GetStormPath(Common::FS::StormPath::ShaderDir);
    if (!shader_path.empty()) {
        const QString shader_root = QString::fromStdString(Common::FS::PathToUTF8String(shader_path));
        QDirIterator it(shader_root,
                        QStringList{QStringLiteral("*.tmp"), QStringLiteral("*.lock"),
                                    QStringLiteral("*.bin.tmp")},
                        QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            if (QFile::remove(it.next())) {
                ++removed_tmp;
            }
        }
    }

    bool restored_config = false;
    const auto config_dir = Common::FS::GetStormPath(Common::FS::StormPath::ConfigDir);
    if (!config_dir.empty()) {
        const QString qcfg = QDir(QString::fromStdString(Common::FS::PathToUTF8String(config_dir)))
                                 .filePath(QStringLiteral("qt-config.ini"));
        const QString qbak = qcfg + QStringLiteral(".bak");
        const QFileInfo cfg_fi(qcfg);
        const QFileInfo bak_fi(qbak);
        if ((!cfg_fi.exists() || cfg_fi.size() < 64) && bak_fi.exists() && bak_fi.size() >= 64) {
            QFile::remove(qcfg);
            restored_config = QFile::copy(qbak, qcfg);
        }
    }

    QFile::remove(path);

    QStringList actions;
    if (removed_tmp > 0) {
        actions.append(tr("Удалено поврежденных временных файлов кэша: %1").arg(removed_tmp));
    }
    if (restored_config) {
        actions.append(tr("Конфигурация qt-config.ini восстановлена из резервной копии"));
    }
    return actions.join(QStringLiteral("\n"));
}

void CrashReportDialog::CheckAndShowPendingCrashReport(QWidget* parent) {
    u64 recovered_title_id = 0;
    const QString recovery_summary = PerformSafeRecoveryIfNeeded(&recovered_title_id);

    std::vector<QString> candidate_dirs;
    auto add_dir = [&candidate_dirs](const std::filesystem::path& p) {
        if (p.empty()) {
            return;
        }
        const QString qpath = QString::fromStdString(Common::FS::PathToUTF8String(p));
        const QFileInfo fi(qpath);
        if (!fi.exists() || !fi.isDir()) {
            return;
        }
        const QString canonical = fi.canonicalFilePath().isEmpty() ? fi.absoluteFilePath() : fi.canonicalFilePath();
        if (std::find(candidate_dirs.cbegin(), candidate_dirs.cend(), canonical) == candidate_dirs.cend()) {
            candidate_dirs.push_back(canonical);
        }
    };

    add_dir(Common::FS::GetStormPath(Common::FS::StormPath::CrashDumpsDir));
    const auto log_dir = Common::FS::GetStormPath(Common::FS::StormPath::LogDir);
    if (!log_dir.empty()) {
        add_dir(log_dir.parent_path() / "crash_dumps");
    }
#ifdef _WIN32
    add_dir(Common::FS::GetExeDirectory() / "user" / "crash_dumps");
#endif

    QString best_dir;
    QFileInfo best_report_fi;
    QFileInfo best_dmp_fi;
    qint64 best_mtime_ms = 0;
    QString best_name;

    struct DirStamp {
        QString dir_path;
        qint64 newest_ms{0};
        QString newest_name;
        QFileInfo report_fi;
    };
    std::vector<DirStamp> dirs_to_ack;

    for (const QString& dir_path : candidate_dirs) {
        const QDir dir(dir_path);
        const QFileInfo report_fi(dir.filePath(QStringLiteral("crash_report.txt")));
        const QFileInfoList raw_dmps = dir.entryInfoList(
            QStringList{QStringLiteral("*.dmp")}, QDir::Files | QDir::Readable, QDir::Time);
        QFileInfoList dmp_files;
        for (const QFileInfo& df : raw_dmps) {
            if (df.size() > 0) {
                dmp_files.append(df);
            }
        }

        qint64 dir_newest_ms = 0;
        QString dir_newest_name;
        if (report_fi.exists() && report_fi.isFile() && report_fi.size() > 0) {
            dir_newest_ms = report_fi.lastModified().toMSecsSinceEpoch();
            dir_newest_name = report_fi.fileName();
        }
        if (!dmp_files.isEmpty()) {
            const qint64 dmp_ms = dmp_files.first().lastModified().toMSecsSinceEpoch();
            if (dmp_ms > dir_newest_ms) {
                dir_newest_ms = dmp_ms;
                dir_newest_name = dmp_files.first().fileName();
            }
        }
        if (dir_newest_ms <= 0) {
            continue;
        }

        // Check .last_shown stamp so the same crash is never shown twice
        const QString stamp_path = dir.filePath(QStringLiteral(".last_shown"));
        QFile stamp_file(stamp_path);
        if (stamp_file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString stamp_content = QString::fromUtf8(stamp_file.readAll()).trimmed();
            stamp_file.close();
            const QStringList lines = stamp_content.split(QLatin1Char('\n'));
            bool ok = false;
            const qint64 last_ms = lines.isEmpty() ? 0 : lines.first().trimmed().toLongLong(&ok);
            const QString last_name = lines.size() > 1 ? lines.at(1).trimmed() : QString{};
            if (ok && (last_ms > dir_newest_ms ||
                       (last_ms == dir_newest_ms && last_name == dir_newest_name))) {
                continue;
            }
        }

        dirs_to_ack.push_back(DirStamp{dir_path, dir_newest_ms, dir_newest_name, report_fi});

        if (dir_newest_ms > best_mtime_ms) {
            best_mtime_ms = dir_newest_ms;
            best_dir = dir_path;
            best_report_fi = report_fi;
            best_dmp_fi = dmp_files.isEmpty() ? QFileInfo{} : dmp_files.first();
            best_name = dir_newest_name;
        }
    }

    if (best_dir.isEmpty() || best_mtime_ms <= 0) {
        return;
    }

    CrashReportInfo info{};
    info.title_id = recovered_title_id;
    info.game_name = tr("STORM SWITCH - Предыдущий запуск (%1)")
                         .arg(QDateTime::fromMSecsSinceEpoch(best_mtime_ms)
                                  .toString(QStringLiteral("dd.MM.yyyy HH:mm:ss")));
    if (!recovery_summary.isEmpty()) {
        info.error_description = recovery_summary;
    }

    QString report_text;
    if (best_report_fi.exists() && best_report_fi.isFile() && best_report_fi.size() > 0) {
        QFile report_file(best_report_fi.absoluteFilePath());
        if (report_file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            report_text = QString::fromUtf8(report_file.read(65536));
            report_file.close();
        }
        info.json_dump_path = best_report_fi.absoluteFilePath();

        const QStringList lines = report_text.split(QLatin1Char('\n'));
        for (const QString& raw_line : lines) {
            const QString line = raw_line.trimmed();
            if (line.startsWith(QStringLiteral("Exception Code:"))) {
                info.error_code = line.mid(QStringLiteral("Exception Code:").length()).trimmed();
            } else if (line.startsWith(QStringLiteral("Faulting Module:")) ||
                       line.startsWith(QStringLiteral("C++ Exception:")) ||
                       line.startsWith(QStringLiteral("std::terminate"))) {
                if (!info.error_description.isEmpty()) {
                    info.error_description += QLatin1Char('\n');
                }
                info.error_description += line;
            }
        }
    }

    // Acknowledge all candidate dirs and archive live crash_report.txt so it never loops on restart.
    const QString ack_ts = QDateTime::fromMSecsSinceEpoch(best_mtime_ms)
                               .toString(QStringLiteral("yyyyMMdd_HHmmss"));
    for (const auto& ds : dirs_to_ack) {
        const QDir d(ds.dir_path);
        QFile stamp_file(d.filePath(QStringLiteral(".last_shown")));
        if (stamp_file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            const QByteArray stamp_data =
                (QString::number(ds.newest_ms) + QLatin1Char('\n') + ds.newest_name + QLatin1Char('\n'))
                    .toUtf8();
            stamp_file.write(stamp_data);
            stamp_file.close();
        }
        if (ds.report_fi.exists() && ds.report_fi.isFile()) {
            const QString ack_dir = d.filePath(QStringLiteral("acknowledged"));
            QDir().mkpath(ack_dir);
            const QString archived = QDir(ack_dir).filePath(
                QStringLiteral("crash_report_%1.txt").arg(ack_ts));
            if (QFile::exists(archived)) {
                QFile::remove(archived);
            }
            if (QFile::rename(ds.report_fi.absoluteFilePath(), archived)) {
                if (ds.dir_path == best_dir) {
                    info.json_dump_path = archived;
                }
            } else {
                QFile::copy(ds.report_fi.absoluteFilePath(), archived);
                QFile::remove(ds.report_fi.absoluteFilePath());
                if (ds.dir_path == best_dir) {
                    info.json_dump_path = archived;
                }
            }
        }
    }

    if (best_dmp_fi.exists() && best_dmp_fi.isFile()) {
        if (info.json_dump_path.isEmpty()) {
            info.json_dump_path = best_dmp_fi.absoluteFilePath();
        }
        if (!report_text.isEmpty()) {
            report_text += QStringLiteral("\n\n");
        }
        report_text += tr("Файл minidump: %1 (%2 байт)")
                           .arg(best_dmp_fi.fileName())
                           .arg(best_dmp_fi.size());
        if (info.error_code.isEmpty()) {
            info.error_code = tr("Аварийное завершение (Minidump)");
        }
    }

    info.register_dump = report_text;
    CrashReportDialog dlg(parent, info);
    dlg.exec();
}
