// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <functional>
#include <QString>
#include <QStringList>

class QObject;

namespace QtCommon::Mod {

using ExtractProgressCallback = std::function<void(int percent)>;
using ExtractFinishedCallback =
    std::function<void(const QString& extracted_dir, const QString& error_message)>;

QStringList GetModFolders(const QString& root, const QString& fallbackName);

const QString ExtractMod(const QString& path);

/// A-15: Asynchronous archive extraction (7z -> tar -> QuaZip fallback) with live progress
/// reporting and cancellation via deleting the returned QObject handle (parented to `context`).
QObject* ExtractModAsync(QObject* context, const QString& path,
                         ExtractFinishedCallback on_finished,
                         ExtractProgressCallback on_progress = {});

bool OrganizeModStructure(const std::filesystem::path& source_dir, const std::filesystem::path& target_dir);

} // namespace QtCommon::Mod
