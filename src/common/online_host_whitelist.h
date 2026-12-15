// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"

namespace Common::OnlineHostWhitelist {

inline constexpr std::size_t kMaxWhitelistEntries = 64;
inline constexpr std::size_t kMaxHostnameLength = 253;
inline constexpr std::size_t kMaxLabelLength = 63;

inline std::string TrimAscii(std::string_view sv) {
    std::size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start])) != 0) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1])) != 0) {
        --end;
    }
    return std::string{sv.substr(start, end - start)};
}

inline std::string NormalizeHostnameToken(std::string_view raw) {
    std::string out = TrimAscii(raw);
    if (!out.empty() && out.back() == '.') {
        out.pop_back();
    }
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return out;
}

inline bool IsAsciiAlpha(char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

inline bool IsAsciiAlnum(char ch) {
    return IsAsciiAlpha(ch) || (ch >= '0' && ch <= '9');
}

inline bool IsValidDomainLabel(std::string_view label) {
    if (label.empty() || label.size() > kMaxLabelLength) {
        return false;
    }
    if (!IsAsciiAlnum(label.front()) || !IsAsciiAlnum(label.back())) {
        return false;
    }
    for (const char ch : label) {
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) {
            return false;
        }
    }
    return true;
}

inline bool IsValidFqdnNormalized(std::string_view fqdn) {
    if (fqdn.empty() || fqdn.size() > kMaxHostnameLength) {
        return false;
    }
    std::size_t label_count = 0;
    std::string_view last_label{};
    std::size_t start = 0;
    while (start <= fqdn.size()) {
        const std::size_t dot = fqdn.find('.', start);
        const std::string_view label =
            (dot == std::string_view::npos) ? fqdn.substr(start) : fqdn.substr(start, dot - start);
        if (!IsValidDomainLabel(label)) {
            return false;
        }
        ++label_count;
        last_label = label;
        if (dot == std::string_view::npos) {
            break;
        }
        start = dot + 1;
    }
    // Require at least two labels (domain + TLD) and a valid non-numeric TLD of length >= 2.
    if (label_count < 2 || last_label.size() < 2) {
        return false;
    }
    bool tld_has_alpha = false;
    for (const char ch : last_label) {
        if (ch >= 'a' && ch <= 'z') {
            tld_has_alpha = true;
            break;
        }
    }
    return tld_has_alpha;
}

/// Validates a single whitelist pattern.
/// Allowed forms:
///   - Exact FQDN with at least two domain labels (e.g. "api.srv.nintendo.net")
///   - Domain-anchored wildcard "*.domain.tld" with at least two labels after "*."
/// Explicitly rejects bare "*", "*.", TLD-only wildcards ("*.com"), multiple wildcards,
/// raw IP literals, whitespace, and non-RFC-1035 characters.
inline bool IsValidWhitelistPattern(std::string_view raw_pattern) {
    const std::string norm = NormalizeHostnameToken(raw_pattern);
    if (norm.empty() || norm.size() > kMaxHostnameLength) {
        return false;
    }
    if (norm.starts_with("*.")) {
        const std::string_view base = std::string_view{norm}.substr(2);
        if (base.find('*') != std::string_view::npos) {
            return false;
        }
        return IsValidFqdnNormalized(base);
    }
    if (norm.find('*') != std::string_view::npos) {
        return false;
    }
    return IsValidFqdnNormalized(norm);
}

inline std::vector<std::string> ParseOnlineHostWhitelist(
    std::string_view raw_list, std::vector<std::string>* rejected_out = nullptr) {
    std::vector<std::string> valid;
    if (rejected_out != nullptr) {
        rejected_out->clear();
    }
    std::size_t start = 0;
    while (start < raw_list.size()) {
        const std::size_t end = raw_list.find_first_of(",;\r\n", start);
        const std::string_view raw_token =
            (end == std::string_view::npos) ? raw_list.substr(start)
                                            : raw_list.substr(start, end - start);
        const std::string trimmed = TrimAscii(raw_token);
        if (!trimmed.empty()) {
            const std::string norm = NormalizeHostnameToken(trimmed);
            if (IsValidWhitelistPattern(norm)) {
                if (valid.size() < kMaxWhitelistEntries &&
                    std::find(valid.begin(), valid.end(), norm) == valid.end()) {
                    valid.push_back(norm);
                } else if (valid.size() >= kMaxWhitelistEntries && rejected_out != nullptr) {
                    rejected_out->push_back(trimmed);
                }
            } else if (rejected_out != nullptr) {
                rejected_out->push_back(trimmed);
            }
        }
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    return valid;
}

inline std::string SanitizeOnlineHostWhitelist(std::string_view raw_list,
                                               std::vector<std::string>* rejected_out = nullptr) {
    const auto entries = ParseOnlineHostWhitelist(raw_list, rejected_out);
    std::string joined;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i > 0) {
            joined.push_back(',');
        }
        joined += entries[i];
    }
    return joined;
}

inline bool MatchOnlineHostPattern(std::string_view raw_host, std::string_view raw_pattern) {
    const std::string host = NormalizeHostnameToken(raw_host);
    const std::string pattern = NormalizeHostnameToken(raw_pattern);
    if (!IsValidFqdnNormalized(host) || !IsValidWhitelistPattern(pattern)) {
        return false;
    }
    if (pattern.starts_with("*.")) {
        const std::string_view base = std::string_view{pattern}.substr(2);
        if (host == base) {
            return true;
        }
        const std::string_view suffix = std::string_view{pattern}.substr(1); // ".domain.tld"
        return host.size() > suffix.size() &&
               host.compare(host.size() - suffix.size(), suffix.size(), suffix) == 0;
    }
    return host == pattern;
}

inline bool MatchOnlineHostWhitelist(std::string_view raw_host, std::string_view raw_whitelist,
                                     std::vector<std::string>* rejected_out = nullptr) {
    const std::string host = NormalizeHostnameToken(raw_host);
    if (!IsValidFqdnNormalized(host)) {
        return false;
    }
    const auto entries = ParseOnlineHostWhitelist(raw_whitelist, rejected_out);
    for (const auto& pattern : entries) {
        if (MatchOnlineHostPattern(host, pattern)) {
            return true;
        }
    }
    return false;
}

/// Strictly parses a unicast IPv4 stand-in server address with optional ":port" (1..65535).
/// Rejects malformed strings, leading-zero octets, trailing garbage, unspecified (0.x.x.x),
/// multicast (224.x.x.x+), and broadcast (255.255.255.255). Never falls back to 127.0.0.1.
inline std::optional<std::array<u8, 4>> ParseOnlineServerIPv4(std::string_view raw_server) {
    const std::string trimmed = TrimAscii(raw_server);
    if (trimmed.empty() || trimmed.size() > 21) {
        return std::nullopt;
    }
    std::string_view ip_part = trimmed;
    const std::size_t colon = trimmed.find(':');
    if (colon != std::string::npos) {
        if (trimmed.find(':', colon + 1) != std::string::npos) {
            return std::nullopt;
        }
        const std::string_view port_part = std::string_view{trimmed}.substr(colon + 1);
        if (port_part.empty() || port_part.size() > 5) {
            return std::nullopt;
        }
        u32 port_val = 0;
        for (const char ch : port_part) {
            if (ch < '0' || ch > '9') {
                return std::nullopt;
            }
            port_val = port_val * 10U + static_cast<u32>(ch - '0');
        }
        if (port_val < 1U || port_val > 65535U || (port_part.size() > 1 && port_part.front() == '0')) {
            return std::nullopt;
        }
        ip_part = std::string_view{trimmed}.substr(0, colon);
    }

    std::array<u8, 4> octets{};
    std::size_t start = 0;
    for (std::size_t idx = 0; idx < 4; ++idx) {
        const std::size_t dot = ip_part.find('.', start);
        if ((idx < 3 && dot == std::string_view::npos) ||
            (idx == 3 && dot != std::string_view::npos)) {
            return std::nullopt;
        }
        const std::string_view part =
            (dot == std::string_view::npos) ? ip_part.substr(start) : ip_part.substr(start, dot - start);
        if (part.empty() || part.size() > 3) {
            return std::nullopt;
        }
        if (part.size() > 1 && part.front() == '0') {
            return std::nullopt;
        }
        u32 value = 0;
        for (const char ch : part) {
            if (ch < '0' || ch > '9') {
                return std::nullopt;
            }
            value = value * 10U + static_cast<u32>(ch - '0');
        }
        if (value > 255U) {
            return std::nullopt;
        }
        octets[idx] = static_cast<u8>(value);
        start = (dot == std::string_view::npos) ? ip_part.size() : dot + 1;
    }

    // Reject unspecified 0.0.0.0/8 and multicast/reserved/broadcast >= 224.0.0.0.
    if (octets[0] == 0U || octets[0] >= 224U) {
        return std::nullopt;
    }
    return octets;
}

inline bool IsLocalOrPrivateIPv4(const std::array<u8, 4>& ip) {
    if (ip[0] == 127U) {
        return true; // Loopback 127.0.0.0/8
    }
    if (ip[0] == 10U) {
        return true; // RFC 1918 10.0.0.0/8
    }
    if (ip[0] == 172U && ip[1] >= 16U && ip[1] <= 31U) {
        return true; // RFC 1918 172.16.0.0/12
    }
    if (ip[0] == 192U && ip[1] == 168U) {
        return true; // RFC 1918 192.168.0.0/16
    }
    if (ip[0] == 169U && ip[1] == 254U) {
        return true; // Link-local 169.254.0.0/16
    }
    if (ip[0] == 100U && ip[1] >= 64U && ip[1] <= 127U) {
        return true; // CGNAT / Tailscale 100.64.0.0/10
    }
    return false;
}

} // namespace Common::OnlineHostWhitelist
