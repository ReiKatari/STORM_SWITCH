// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.InputStream
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.security.SecureRandom
import java.util.Locale

internal data class ParsedSyncKey(
    val ip: String,
    val port: Int,
    val token: String
)

internal data class LanHttpResponse(
    val statusCode: Int,
    val body: ByteArray
) {
    val isSuccessful: Boolean get() = statusCode in 200..299
    fun bodyString(): String = String(body, Charsets.UTF_8)
}

/**
 * Authenticated private-LAN HTTP/1.1 client over raw sockets.
 * Keeps Android <base-config cleartextTrafficPermitted="false"> strictly enforced for all internet
 * domains while permitting authenticated RFC1918/Tailscale LAN save transfers.
 */
internal object StormSaveSyncNetworkHelper {
    private val TOKEN_REGEX = Regex("^[0-9A-Fa-f]{8,64}$")
    private val KEY_REGEX = Regex("^STORM-([0-9A-Fa-f]{8})-([0-9A-Fa-f]{4})(?:-([0-9A-Fa-f]{8,64}))?$", RegexOption.IGNORE_CASE)
    private val secureRandom = SecureRandom()

    fun generateSessionToken(): String {
        val bytes = ByteArray(6)
        secureRandom.nextBytes(bytes)
        return bytes.joinToString("") { "%02X".format(Locale.ROOT, it) }
    }

    fun constantTimeEquals(a: String?, b: String?): Boolean {
        if (a.isNullOrBlank() || b.isNullOrBlank()) return false
        val ba = a.trim().uppercase(Locale.ROOT).toByteArray(Charsets.UTF_8)
        val bb = b.trim().uppercase(Locale.ROOT).toByteArray(Charsets.UTF_8)
        if (ba.size != bb.size) return false
        var diff = 0
        for (i in ba.indices) {
            diff = diff or (ba[i].toInt() xor bb[i].toInt())
        }
        return diff == 0
    }

    fun isValidTokenFormat(token: String?): Boolean =
        token != null && TOKEN_REGEX.matches(token.trim())

    fun isPrivateLanAddress(ipOrHost: String?): Boolean {
        if (ipOrHost.isNullOrBlank()) return false
        val clean = ipOrHost.removePrefix("::ffff:").trim()
        val parts = clean.split(".")
        if (parts.size != 4) return false
        val octets = parts.map { it.toIntOrNull() ?: return false }
        if (octets.any { it !in 0..255 }) return false
        val a = octets[0]
        val b = octets[1]
        return a == 10 || a == 127 ||
            (a == 192 && b == 168) ||
            (a == 172 && b in 16..31) ||
            (a == 100 && b in 64..127) ||
            (a == 169 && b == 254)
    }

    fun isPrivateLanInetAddress(addr: InetAddress?): Boolean {
        if (addr == null) return false
        if (addr is Inet4Address) return isPrivateLanAddress(addr.hostAddress)
        return isPrivateLanAddress(addr.hostAddress)
    }

    fun generateConnectionKey(ipStr: String, port: Int, token: String = ""): String {
        return try {
            val parts = ipStr.split(".").map { it.toInt() }
            val hexIp = String.format(Locale.ROOT, "%02X%02X%02X%02X", parts[0], parts[1], parts[2], parts[3])
            val hexPort = String.format(Locale.ROOT, "%04X", port)
            val base = "STORM-$hexIp-$hexPort"
            if (token.isNotBlank()) "$base-${token.trim().uppercase(Locale.ROOT)}" else base
        } catch (_: Exception) {
            if (token.isNotBlank()) "$ipStr:$port@${token.trim().uppercase(Locale.ROOT)}" else "$ipStr:$port"
        }
    }

    fun parseConnectionKey(rawKey: String): ParsedSyncKey? {
        var key = rawKey.trim()
        if (key.startsWith("http://", ignoreCase = true)) key = key.substring(7)
        else if (key.startsWith("https://", ignoreCase = true)) key = key.substring(8)
        while (key.endsWith("/")) key = key.substring(0, key.length - 1).trim()
        if (key.isEmpty()) return null

        val match = KEY_REGEX.matchEntire(key)
        if (match != null) {
            val hexIp = match.groupValues[1]
            val hexPort = match.groupValues[2]
            val tok = match.groupValues[3].uppercase(Locale.ROOT)
            val ip = "${hexIp.substring(0, 2).toInt(16)}.${hexIp.substring(2, 4).toInt(16)}.${hexIp.substring(4, 6).toInt(16)}.${hexIp.substring(6, 8).toInt(16)}"
            val port = hexPort.toInt(16)
            return if (port in 1..65535) ParsedSyncKey(ip, port, tok) else null
        }

        var tokenPart = ""
        val atIdx = key.indexOf('@')
        if (atIdx != -1) {
            tokenPart = key.substring(atIdx + 1).trim().uppercase(Locale.ROOT)
            key = key.substring(0, atIdx).trim()
        }
        if (key.contains(":")) {
            val lastColon = key.lastIndexOf(':')
            val host = key.substring(0, lastColon).trim()
            val port = key.substring(lastColon + 1).trim().toIntOrNull() ?: 28443
            return if (host.isNotEmpty() && port in 1..65535) ParsedSyncKey(host, port, tokenPart) else null
        }
        return if (key.isNotEmpty() && !key.contains(" ")) ParsedSyncKey(key, 28443, tokenPart) else null
    }

    fun executeLanRequest(
        ip: String,
        port: Int,
        method: String,
        pathAndQuery: String,
        token: String,
        contentType: String? = null,
        bodyBytes: ByteArray? = null,
        readTimeoutMs: Int = 30_000,
        streamConsumer: ((InputStream) -> Unit)? = null
    ): LanHttpResponse {
        if (!isPrivateLanAddress(ip) || port !in 1..65535) {
            throw SecurityException("Blocked non-LAN save sync target: $ip:$port")
        }
        Socket().use { sock ->
            sock.connect(InetSocketAddress(ip, port), 8_000)
            sock.soTimeout = readTimeoutMs
            val out = sock.getOutputStream()
            val sb = StringBuilder()
            sb.append("$method $pathAndQuery HTTP/1.1\r\n")
            sb.append("Host: $ip:$port\r\n")
            sb.append("User-Agent: ${org.yuzu.yuzu_emu.utils.StormNetwork.USER_AGENT}\r\n")
            if (token.isNotBlank()) {
                sb.append("Authorization: Bearer $token\r\n")
                sb.append("X-Storm-Sync-Token: $token\r\n")
            }
            if (contentType != null) {
                sb.append("Content-Type: $contentType\r\n")
            }
            if (bodyBytes != null) {
                sb.append("Content-Length: ${bodyBytes.size}\r\n")
            } else if (method == "POST") {
                sb.append("Content-Length: 0\r\n")
            }
            sb.append("Connection: close\r\n\r\n")
            out.write(sb.toString().toByteArray(Charsets.UTF_8))
            if (bodyBytes != null && bodyBytes.isNotEmpty()) {
                out.write(bodyBytes)
            }
            out.flush()

            val bis = BufferedInputStream(sock.getInputStream())
            val headerBuf = ByteArrayOutputStream()
            var state = 0
            while (true) {
                val b = bis.read()
                if (b == -1) break
                headerBuf.write(b)
                if (headerBuf.size() > 65_536) throw IllegalStateException("LAN response headers too large")
                if (state == 0 || state == 2) state = if (b == 13) state + 1 else 0
                else if (state == 1) state = if (b == 10) 2 else if (b == 13) 1 else 0
                else if (state == 3) {
                    if (b == 10) break
                    state = if (b == 13) 1 else 0
                }
            }
            val headLines = String(headerBuf.toByteArray(), Charsets.UTF_8).split("\r\n")
            val statusCode = headLines.firstOrNull()?.split(" ")?.getOrNull(1)?.toIntOrNull() ?: 500
            if (streamConsumer != null && statusCode in 200..299) {
                streamConsumer(bis)
                return LanHttpResponse(statusCode, ByteArray(0))
            }
            val bodyOut = ByteArrayOutputStream()
            val buf = ByteArray(16_384)
            while (true) {
                val n = bis.read(buf)
                if (n <= 0) break
                bodyOut.write(buf, 0, n)
            }
            return LanHttpResponse(statusCode, bodyOut.toByteArray())
        }
    }
}
