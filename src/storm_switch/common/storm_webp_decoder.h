// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QImage>
#include <QPixmap>

namespace StormImage {

/// Decodes PNG/JPEG/GIF/BMP/ICO via Qt and WebP (RIFF....WEBP: VP8 via bundled FFmpeg
/// libavcodec + libswscale, built-in VP8L lossless decoder, VP8X + ALPH alpha combiner,
/// with Windows WIC fallback) into a QImage.
QImage DecodeImageBytes(const QByteArray& data);

/// Convenience wrapper returning a QPixmap decoded via DecodeImageBytes().
QPixmap DecodePixmapBytes(const QByteArray& data);

} // namespace StormImage
