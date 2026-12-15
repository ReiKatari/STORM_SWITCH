// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.network

import android.content.Context
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.features.settings.model.StringSetting
import java.net.InetAddress

object NetDataValidators {
    fun roomName(s: String): Boolean {
        return s.length in 3..20
    }

    fun notEmpty(s: String): Boolean {
        return s.isNotEmpty()
    }

    fun token(s: String?): Boolean {
        return s?.matches(Regex("[a-z]{48}")) == true
    }

    fun token(): Boolean {
        return token(StringSetting.WEB_TOKEN.getString())
    }

    fun roomVisibility(s: String, context: Context): Boolean {
        if (s != context.getString(R.string.multiplayer_public_visibility)) {
            return true
        }

        return token()
    }

    fun ipAddress(s: String): Boolean {
        return try {
            InetAddress.getByName(s)
            s.length >= 7
        } catch (_: Exception) {
            false
        }
    }

    fun username(s: String?): Boolean {
        return s?.matches(Regex("^[ a-zA-Z0-9._-]{4,20}$")) == true
    }

    fun username(): Boolean {
        return username(StringSetting.WEB_USERNAME.getString())
    }

    fun port(s: String): Boolean {
        return s.toIntOrNull() in 1..65535
    }

    fun nx2OnlineServer(s: String): Boolean {
        val trimmed = s.trim()
        if (trimmed.isEmpty()) {
            return true
        }
        val colonIdx = trimmed.indexOf(':')
        val ipPart: String
        if (colonIdx >= 0) {
            if (trimmed.indexOf(':', colonIdx + 1) >= 0) {
                return false
            }
            val portPart = trimmed.substring(colonIdx + 1)
            if (portPart.isEmpty() || portPart.length > 5 || (portPart.length > 1 && portPart[0] == '0')) {
                return false
            }
            val portVal = portPart.toIntOrNull() ?: return false
            if (portVal !in 1..65535) {
                return false
            }
            ipPart = trimmed.substring(0, colonIdx)
        } else {
            ipPart = trimmed
        }
        val parts = ipPart.split('.')
        if (parts.size != 4) {
            return false
        }
        val octets = IntArray(4)
        for (i in 0 until 4) {
            val part = parts[i]
            if (part.isEmpty() || part.length > 3 || (part.length > 1 && part[0] == '0')) {
                return false
            }
            if (!part.all { it in '0'..'9' }) {
                return false
            }
            val v = part.toIntOrNull() ?: return false
            if (v !in 0..255) {
                return false
            }
            octets[i] = v
        }
        return octets[0] in 1..223
    }

    private fun isValidDomainLabel(label: String): Boolean {
        if (label.isEmpty() || label.length > 63) {
            return false
        }
        val first = label.first()
        val last = label.last()
        if (!(first in 'a'..'z' || first in '0'..'9') || !(last in 'a'..'z' || last in '0'..'9')) {
            return false
        }
        return label.all { it in 'a'..'z' || it in '0'..'9' || it == '-' }
    }

    private fun isValidWhitelistPattern(raw: String): Boolean {
        var norm = raw.trim().lowercase()
        if (norm.endsWith('.')) {
            norm = norm.dropLast(1)
        }
        if (norm.isEmpty() || norm.length > 253) {
            return false
        }
        val fqdn = if (norm.startsWith("*.")) {
            norm.substring(2)
        } else {
            norm
        }
        if (fqdn.contains('*')) {
            return false
        }
        val labels = fqdn.split('.')
        if (labels.size < 2 || labels.any { !isValidDomainLabel(it) }) {
            return false
        }
        val tld = labels.last()
        return tld.length >= 2 && tld.any { it in 'a'..'z' }
    }

    fun nx2OnlineHosts(s: String): Boolean {
        val tokens = s.split(',', ';', '\n', '\r')
            .map { it.trim() }
            .filter { it.isNotEmpty() }
        if (tokens.size > 64) {
            return false
        }
        return tokens.all { isValidWhitelistPattern(it) }
    }
}
