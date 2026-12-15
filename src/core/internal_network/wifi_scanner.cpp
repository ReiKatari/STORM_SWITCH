// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <wlanapi.h>
#ifdef _MSC_VER
#pragma comment(lib, "wlanapi.lib")
#endif
#elif defined(__linux__) && !defined(__ANDROID__)
#include <iwlib.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#elif defined(__FreeBSD__)
#include <sys/types.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <net/if.h>
#include <net/ethernet.h>
#include <net80211/ieee80211_ioctl.h>
#endif

#include "common/logging.h"
#include "core/internal_network/network_interface.h"
#include "core/internal_network/wifi_scanner.h"

namespace Network {
#ifdef _WIN32
namespace {

u8 QualityToPercent(DWORD q) {
    return static_cast<u8>((std::min)(q, DWORD{100}));
}

struct WlanScanNotifyContext {
    HANDLE scan_complete_event{nullptr};
    std::atomic<s32> pending_scans{0};
};

VOID WINAPI WlanScanNotificationCallback(PWLAN_NOTIFICATION_DATA data, PVOID context) {
    if (data == nullptr || context == nullptr) {
        return;
    }
    if (data->NotificationSource != WLAN_NOTIFICATION_SOURCE_ACM) {
        return;
    }
    if (data->NotificationCode == wlan_notification_acm_scan_complete ||
        data->NotificationCode == wlan_notification_acm_scan_fail) {
        auto* ctx = static_cast<WlanScanNotifyContext*>(context);
        if (ctx->pending_scans.fetch_sub(1, std::memory_order_acq_rel) <= 1) {
            SetEvent(ctx->scan_complete_event);
        }
    }
}

void CollectAvailableNetworks(HANDLE hClient, PWLAN_INTERFACE_INFO_LIST ifs,
                              std::vector<Network::ScanData>& out) {
    out.clear();
    for (DWORD i = 0; i < ifs->dwNumberOfItems; ++i) {
        PWLAN_AVAILABLE_NETWORK_LIST list{};
        if (WlanGetAvailableNetworkList(hClient, &ifs->InterfaceInfo[i].InterfaceGuid,
                                        WLAN_AVAILABLE_NETWORK_INCLUDE_ALL_ADHOC_PROFILES,
                                        nullptr, &list) != ERROR_SUCCESS ||
            list == nullptr) {
            continue;
        }

        for (DWORD n = 0; n < list->dwNumberOfItems; ++n) {
            const auto& nw = list->Network[n];
            Network::ScanData sd{};
            sd.ssid_len = static_cast<u8>((std::min)(nw.dot11Ssid.uSSIDLength, ULONG{0x20}));
            std::memcpy(sd.ssid, nw.dot11Ssid.ucSSID, sd.ssid_len);
            sd.quality = QualityToPercent(nw.wlanSignalQuality);
            if (nw.bNetworkConnectable) {
                sd.flags |= 1;
            }
            if (nw.bSecurityEnabled) {
                sd.flags |= 2;
            }
            out.emplace_back(sd);

            LOG_DEBUG(Network, "[WifiScan] +{} \"{}\" quality={} flags={:#X}", sd.ssid_len,
                      std::string_view{sd.ssid, sd.ssid_len}, sd.quality, sd.flags);
        }
        WlanFreeMemory(list);
    }
}

} // namespace

std::vector<Network::ScanData> ScanWifiNetworks(std::chrono::milliseconds deadline) {
    std::vector<Network::ScanData> out;

    HANDLE hClient{};
    DWORD ver{};
    if (WlanOpenHandle(2, nullptr, &ver, &hClient) != ERROR_SUCCESS) {
        return out;
    }

    PWLAN_INTERFACE_INFO_LIST ifs{};
    if (WlanEnumInterfaces(hClient, nullptr, &ifs) != ERROR_SUCCESS || ifs == nullptr ||
        ifs->dwNumberOfItems == 0) {
        if (ifs != nullptr) {
            WlanFreeMemory(ifs);
        }
        WlanCloseHandle(hClient, nullptr);
        return out;
    }

    // H-05: Event-driven wait via WlanRegisterNotification + WaitForSingleObject (no 100ms sleep loop).
    HANDLE scan_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    WlanScanNotifyContext notify_ctx{
        .scan_complete_event = scan_event,
        .pending_scans = 0,
    };

    bool registered = false;
    if (scan_event != nullptr) {
        registered =
            WlanRegisterNotification(hClient, WLAN_NOTIFICATION_SOURCE_ACM, TRUE,
                                     &WlanScanNotificationCallback, &notify_ctx, nullptr,
                                     nullptr) == ERROR_SUCCESS;
    }

    if (registered) {
        // Reserve baseline count so fast callbacks cannot prematurely signal before all scans launch.
        notify_ctx.pending_scans.store(1, std::memory_order_release);
        s32 launched = 0;
        for (DWORD i = 0; i < ifs->dwNumberOfItems; ++i) {
            notify_ctx.pending_scans.fetch_add(1, std::memory_order_acq_rel);
            if (WlanScan(hClient, &ifs->InterfaceInfo[i].InterfaceGuid, nullptr, nullptr,
                         nullptr) == ERROR_SUCCESS) {
                ++launched;
            } else {
                notify_ctx.pending_scans.fetch_sub(1, std::memory_order_acq_rel);
            }
        }
        const s32 remaining = notify_ctx.pending_scans.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (launched > 0 && remaining > 0) {
            const auto clamped_ms =
                (std::max)(std::chrono::milliseconds{0}, deadline).count();
            const DWORD wait_ms = static_cast<DWORD>(
                (std::min)(clamped_ms, static_cast<long long>(INFINITE - 1)));
            WaitForSingleObject(scan_event, wait_ms);
        }
        // Unregister BEFORE closing event or destroying notify_ctx to guarantee no late callback UAF.
        WlanRegisterNotification(hClient, WLAN_NOTIFICATION_SOURCE_NONE, TRUE, nullptr, nullptr,
                                 nullptr, nullptr);
    } else {
        for (DWORD i = 0; i < ifs->dwNumberOfItems; ++i) {
            WlanScan(hClient, &ifs->InterfaceInfo[i].InterfaceGuid, nullptr, nullptr, nullptr);
        }
    }

    if (scan_event != nullptr) {
        CloseHandle(scan_event);
    }

    CollectAvailableNetworks(hClient, ifs, out);

    WlanFreeMemory(ifs);
    WlanCloseHandle(hClient, nullptr);
    return out;
}
#elif defined(__linux__) && !defined(__ANDROID__)
static u8 QualityToPercent(const iwrange& r, const wireless_scan* ws) {
    const iw_quality qual = ws->stats.qual;
    const int lvl = qual.level;
    const int max = r.max_qual.level ? r.max_qual.level : 100;
    return u8(std::clamp(100 * lvl / max, 0, 100));
}

static void FreeWirelessScanList(wireless_scan* node) {
    while (node != nullptr) {
        auto* next = node->next;
        std::free(node);
        node = next;
    }
}

// TODO(crueter, Maufeat): Check if driver supports wireless extensions, fallback to nl80211 if not
std::vector<Network::ScanData> ScanWifiNetworks(std::chrono::milliseconds deadline) {
    std::vector<Network::ScanData> out;
    int sock = iw_sockets_open();
    if (sock < 0) {
        LOG_ERROR(Network, "iw_sockets_open() failed");
        return out;
    }

    char ifname[IFNAMSIZ] = {0};
    char* args[1] = {ifname};

    iw_enum_devices(sock, [](int skfd, char* dev_name, char* cb_args[], int count) -> int {
        (void)count;
        iwrange range;
        int res = iw_get_range_info(skfd, dev_name, &range);
        LOG_DEBUG(Network, "ifname {} returned {} on iw_get_range_info", dev_name, res);
        if (res >= 0) {
            std::strncpy(cb_args[0], dev_name, IFNAMSIZ - 1);
            cb_args[0][IFNAMSIZ - 1] = 0;
            return 1;
        }
        return 0;
    }, args, 0);

    if (std::strlen(ifname) == 0) {
        LOG_WARNING(Network, "No wireless interface found");
        iw_sockets_close(sock);
        return out;
    }

    iwrange range{};
    if (iw_get_range_info(sock, ifname, &range) < 0) {
        LOG_WARNING(Network, "iw_get_range_info failed on {}", ifname);
        iw_sockets_close(sock);
        return out;
    }

    // H-05: Event-driven wait via NETLINK_ROUTE (RTMGRP_LINK) + poll() instead of 100ms sleep loop.
    int nl_sock = socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (nl_sock >= 0) {
        sockaddr_nl addr{};
        addr.nl_family = AF_NETLINK;
        addr.nl_groups = RTMGRP_LINK;
        if (bind(nl_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
            close(nl_sock);
            nl_sock = -1;
        }
    }

    const auto end_time = std::chrono::steady_clock::now() + deadline;
    bool have = false;

    while (!have) {
        wireless_scan_head head{};
        if (iw_scan(sock, ifname, range.we_version_compiled, &head) == 0) {
            out.clear();
            for (auto* ws = head.result; ws; ws = ws->next) {
                if (ws->b.has_essid) {
                    Network::ScanData sd{};
                    sd.ssid_len = static_cast<u8>((std::min)<int>(ws->b.essid_len, 0x20));
                    std::memcpy(sd.ssid, ws->b.essid, sd.ssid_len);
                    sd.quality = QualityToPercent(range, ws);
                    sd.flags |= 1;
                    if (ws->b.has_key) {
                        sd.flags |= 2;
                    }
                    out.emplace_back(sd);
                }
            }
            FreeWirelessScanList(head.result);
            have = !out.empty();
            if (have) {
                break;
            }
        }

        const auto now = std::chrono::steady_clock::now();
        if (now >= end_time) {
            break;
        }
        const auto remaining_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(end_time - now).count();
        if (nl_sock >= 0) {
            pollfd pfd{.fd = nl_sock, .events = POLLIN, .revents = 0};
            const int prc = poll(&pfd, 1, static_cast<int>((std::min)(remaining_ms, 500LL)));
            if (prc > 0 && (pfd.revents & POLLIN) != 0) {
                char drain[1024];
                while (recv(nl_sock, drain, sizeof(drain), MSG_DONTWAIT) > 0) {}
            } else if (prc == 0) {
                break;
            }
        } else {
            break;
        }
    }

    if (nl_sock >= 0) {
        close(nl_sock);
    }
    iw_sockets_close(sock);
    return out;
}
#elif defined(__FreeBSD__)
std::vector<Network::ScanData> ScanWifiNetworks(std::chrono::milliseconds deadline) {
    (void)deadline;
    return {}; // disabled, pretend no results
}
#else
std::vector<Network::ScanData> ScanWifiNetworks(std::chrono::milliseconds deadline) {
    (void)deadline;
    return {}; // disabled, pretend no results
}
#endif

} // namespace Network
