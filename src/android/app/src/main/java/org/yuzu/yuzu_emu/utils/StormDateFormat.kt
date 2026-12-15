// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import java.time.Instant
import java.time.LocalDateTime
import java.time.ZoneId
import java.time.ZonedDateTime
import java.time.format.DateTimeFormatter
import java.util.Locale

/**
 * J-14: Unified thread-safe date and 24-hour time formatter for STORM SWITCH Android UI.
 * Enforces the STORM standard: dd.MM.yyyy for dates and HH:mm for 24-hour time.
 */
object StormDateFormat {
    const val DATE_PATTERN = "dd.MM.yyyy"
    const val TIME_PATTERN = "HH:mm"
    const val DATE_TIME_PATTERN = "dd.MM.yyyy HH:mm"
    const val DATE_TIME_FILE_PATTERN = "dd.MM.yyyy_HH-mm"

    val DATE_FORMATTER: DateTimeFormatter = DateTimeFormatter.ofPattern(DATE_PATTERN, Locale.ROOT)
    val TIME_FORMATTER: DateTimeFormatter = DateTimeFormatter.ofPattern(TIME_PATTERN, Locale.ROOT)
    val DATE_TIME_FORMATTER: DateTimeFormatter = DateTimeFormatter.ofPattern(DATE_TIME_PATTERN, Locale.ROOT)
    val DATE_TIME_FILE_FORMATTER: DateTimeFormatter = DateTimeFormatter.ofPattern(DATE_TIME_FILE_PATTERN, Locale.ROOT)

    fun formatDate(timestampMs: Long = System.currentTimeMillis()): String {
        return Instant.ofEpochMilli(timestampMs).atZone(ZoneId.systemDefault()).format(DATE_FORMATTER)
    }

    fun formatTime(timestampMs: Long = System.currentTimeMillis()): String {
        return Instant.ofEpochMilli(timestampMs).atZone(ZoneId.systemDefault()).format(TIME_FORMATTER)
    }

    fun formatDateTime(timestampMs: Long = System.currentTimeMillis()): String {
        return Instant.ofEpochMilli(timestampMs).atZone(ZoneId.systemDefault()).format(DATE_TIME_FORMATTER)
    }

    fun formatDateTime(dateTime: LocalDateTime): String {
        return dateTime.format(DATE_TIME_FORMATTER)
    }

    fun formatDateTime(zonedDateTime: ZonedDateTime): String {
        return zonedDateTime.format(DATE_TIME_FORMATTER)
    }

    fun formatDateTimeForFilename(timestampMs: Long = System.currentTimeMillis()): String {
        return Instant.ofEpochMilli(timestampMs).atZone(ZoneId.systemDefault()).format(DATE_TIME_FILE_FORMATTER)
    }
}
