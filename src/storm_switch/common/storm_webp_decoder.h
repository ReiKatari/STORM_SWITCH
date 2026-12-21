// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QImage>
#include <QPixmap>

namespace StormImage {

/// Decodes PNG/JPEG/GIF/BMP/ICO via Qt and WebP (RIFF....WEBP: VP8 via bundled FFmpeg
/// libavcodec + libswscale, with Windows WIC fallback for VP8L/VP8X) into a QImage.
QImage DecodeImageBytes(const QByteArray& data);

/// Convenience wrapper returning a QPixmap decoded via DecodeImageBytes().
QPixmap DecodePixmapBytes(const QByteArray& data);

} // namespace StormImage
