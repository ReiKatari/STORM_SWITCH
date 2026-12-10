#include "common/settings.h"
#include <cctype>
#include <cstdio>
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <string_view>
#include <utility>
#include <vector>

#include "common/string_util.h"
#include "common/swap.h"
#include "core/core.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/sockets/sfdnsres.h"
#include "core/hle/service/sockets/sockets.h"
#include "core/hle/service/sockets/sockets_translate.h"
#include "core/internal_network/network.h"
#include "core/memory.h"

namespace Service::Sockets {

SFDNSRES::SFDNSRES(Core::System& system_) : ServiceFramework{system_, "sfdnsres"} {
    static const FunctionInfo functions[] = {
        {0, nullptr, "SetDnsAddressesPrivateRequest"},
        {1, nullptr, "GetDnsAddressPrivateRequest"},
        {2, &SFDNSRES::GetHostByNameRequest, "GetHostByNameRequest"},
        {3, nullptr, "GetHostByAddrRequest"},
        {4, nullptr, "GetHostStringErrorRequest"},
        {5, &SFDNSRES::GetGaiStringErrorRequest, "GetGaiStringErrorRequest"},
        {6, &SFDNSRES::GetAddrInfoRequest, "GetAddrInfoRequest"},
        {7, &SFDNSRES::GetNameInfoRequest, "GetNameInfoRequest"},
        {8, &SFDNSRES::RequestCancelHandleRequest, "RequestCancelHandleRequest"},
        {9, &SFDNSRES::CancelRequest, "CancelRequest"},
        {10, &SFDNSRES::GetHostByNameRequestWithOptions, "GetHostByNameRequestWithOptions"},
        {11, &SFDNSRES::GetHostByAddrRequestWithOptions, "GetHostByAddrRequestWithOptions"},
        {12, &SFDNSRES::GetAddrInfoRequestWithOptions, "GetAddrInfoRequestWithOptions"},
        {13, &SFDNSRES::GetNameInfoRequestWithOptions, "GetNameInfoRequestWithOptions"},
        {14, &SFDNSRES::ResolverSetOptionRequest, "ResolverSetOptionRequest"},
        {15, &SFDNSRES::ResolverGetOptionRequest, "ResolverGetOptionRequest"},
        {16, &SFDNSRES::ReportTelemetry, "ReportTelemetry"}, // [23.0.0+]
        {100, &SFDNSRES::QueryAddrInfoRequestWithOptions, "QueryAddrInfoRequestWithOptions"}, // [23.0.0+]
        {102, &SFDNSRES::FetchAddrInfoRequestWithOptions, "FetchAddrInfoRequestWithOptions"}, // [23.0.0+]
        {104, &SFDNSRES::CancelQuery, "CancelQuery"}, // [23.0.0+]
    };
    RegisterHandlers(functions);
}

SFDNSRES::~SFDNSRES() = default;

enum class NetDbError : s32 {
    Internal = -1,
    Success = 0,
    HostNotFound = 1,
    TryAgain = 2,
    NoRecovery = 3,
    NoData = 4,
};

static const constexpr std::array blockedDomains = {
    "srv.nintendo.net", //obvious
    "nintendo.es",
    "nintendowifi.net",
    "nintendo-europe.com",
    "nintendo.com.hk",
    "nintendo.com.au",
    "nintendo.co.kr",
    "nintendo.co.uk",
    "nintendo.co.jp",
    "nintendo.co.nz",
    "nintendo.co.za",
    "nintendo.com",
    "nintendo.jp",
    "nintendo.tw",
    "nintendo.at",
    "nintendo.be",
    "nintendo.dk",
    "nintendo.de",
    "nintendo.fi",
    "nintendo.fr",
    "nintendo.gr",
    "nintendo.hu",
    "nintendo.it",
    "nintendo.nl",
    "nintendo.no",
    "nintendo.pt",
    "nintendo.ru",
    "nintendo.ch",
    "nintendo.se",
    "nintendoswitch.com.cn",
    "nintendoswitch.com",
    "sun.hac.lp1.d4c.nintendo.net",
    "phoenix-api.wbagora.com", //hogwarts legacy
    "battle.net",
    "microsoft.com", // Minecraft dungeons + other games
    "mojang.com",
    "xboxlive.com",
    "api.epicgames.dev", // marvel cosmic invasion +?
    "minecraftservices.com",
    "508223012e5a5ff19f30a391b2bdadc0.my.2k.com", // Civilization 5
};

static bool IsBlockedHost(const std::string& host) {
    if (!Settings::values.block_nintendo_telemetry.GetValue()) {
        return false;
    }
    return std::any_of(
        blockedDomains.begin(), blockedDomains.end(),
        [&host](const std::string& domain) { return host.find(domain) != std::string::npos; });
}

static NetDbError GetAddrInfoErrorToNetDbError(GetAddrInfoError result) {
    // These combinations have been verified on console (but are not
    // exhaustive).
    switch (result) {
    case GetAddrInfoError::SUCCESS:
        return NetDbError::Success;
    case GetAddrInfoError::AGAIN:
        return NetDbError::TryAgain;
    case GetAddrInfoError::NODATA:
        return NetDbError::HostNotFound;
    case GetAddrInfoError::SERVICE:
        return NetDbError::Success;
    default:
        return NetDbError::HostNotFound;
    }
}

static Errno GetAddrInfoErrorToErrno(GetAddrInfoError result) {
    // These combinations have been verified on console (but are not
    // exhaustive).
    switch (result) {
    case GetAddrInfoError::SUCCESS:
        // Note: Sometimes a successful lookup sets errno to EADDRNOTAVAIL for
        // some reason, but that doesn't seem useful to implement.
        return Errno::SUCCESS;
    case GetAddrInfoError::AGAIN:
        return Errno::SUCCESS;
    case GetAddrInfoError::NODATA:
        return Errno::SUCCESS;
    case GetAddrInfoError::SERVICE:
        return Errno::INVAL;
    default:
        return Errno::SUCCESS;
    }
}

template <typename T>
static void Append(std::vector<u8>& vec, T t) {
    const size_t offset = vec.size();
    vec.resize(offset + sizeof(T));
    std::memcpy(vec.data() + offset, &t, sizeof(T));
}

static void AppendNulTerminated(std::vector<u8>& vec, std::string_view str) {
    const size_t offset = vec.size();
    vec.resize(offset + str.size() + 1);
    std::memmove(vec.data() + offset, str.data(), str.size());
}

// We implement gethostbyname using the host's getaddrinfo rather than the
// host's gethostbyname, because it simplifies portability: e.g., getaddrinfo
// behaves the same on Unix and Windows, unlike gethostbyname where Windows
// doesn't implement h_errno.
static std::vector<u8> SerializeAddrInfoAsHostEnt(const std::vector<Network::AddrInfo>& vec,
                                                  std::string_view host) {

    std::vector<u8> data;
    // h_name: use the input hostname (append nul-terminated)
    AppendNulTerminated(data, host);
    // h_aliases: leave empty

    Append<u32_be>(data, 0); // count of h_aliases
    // (If the count were nonzero, the aliases would be appended as nul-terminated here.)
    Append<u16_be>(data, static_cast<u16>(Domain::INET)); // h_addrtype
    Append<u16_be>(data, sizeof(Network::IPv4Address));   // h_length
    // h_addr_list:
    size_t count = vec.size();
    ASSERT(count <= UINT32_MAX);
    Append<u32_be>(data, static_cast<uint32_t>(count));
    for (const Network::AddrInfo& addrinfo : vec) {
        // On the Switch, this is passed through htonl despite already being
        // big-endian, so it ends up as little-endian.
        Append<u32_le>(data, Network::IPv4AddressToInteger(addrinfo.addr.ip));

        LOG_INFO(Service, "Resolved host '{}' to IPv4 address {}", host,
                 Network::IPv4AddressToString(addrinfo.addr.ip));
    }
    return data;
}


static bool MatchWildcardHost(std::string_view str, std::string_view pattern) {
    if (pattern.empty()) return str.empty();
    if (pattern == "*") return true;
    if (pattern.starts_with("*.")) {
        std::string_view suffix = pattern.substr(1);
        if (str.size() >= suffix.size() &&
            str.compare(str.size() - suffix.size(), suffix.size(), suffix) == 0) {
            return true;
        }
        std::string_view base = pattern.substr(2);
        return str == base;
    }
    return str == pattern;
}

static std::string GetNx2OnlineServer() {
    if (const char* env = std::getenv("STORM_NX2_ONLINE_SERVER")) {
        if (env[0] != '\0') return env;
    }
    if (const char* env = std::getenv("EDEN_NX2_ONLINE_SERVER")) {
        if (env[0] != '\0') return env;
    }
    return Settings::values.nx2_online_server.GetValue();
}

static std::string GetNx2OnlineHosts() {
    if (const char* env = std::getenv("STORM_NX2_ONLINE_HOSTS")) {
        if (env[0] != '\0') return env;
    }
    if (const char* env = std::getenv("EDEN_NX2_ONLINE_HOSTS")) {
        if (env[0] != '\0') return env;
    }
    return Settings::values.nx2_online_hosts.GetValue();
}

static std::optional<Network::IPv4Address> GetNx2RedirectAddress(const std::string& host) {
    const std::string server = GetNx2OnlineServer();
    if (server.empty()) {
        return std::nullopt;
    }
    const std::string hosts_str = GetNx2OnlineHosts();
    if (hosts_str.empty()) {
        return std::nullopt;
    }

    std::string_view sv{hosts_str};
    bool matched = false;
    size_t start = 0;
    while (start < sv.size()) {
        const size_t end = sv.find_first_of(",;", start);
        std::string_view token = (end == std::string_view::npos) ? sv.substr(start) : sv.substr(start, end - start);
        while (!token.empty() && std::isspace(static_cast<unsigned char>(token.front()))) token.remove_prefix(1);
        while (!token.empty() && std::isspace(static_cast<unsigned char>(token.back()))) token.remove_suffix(1);
        if (!token.empty() && MatchWildcardHost(host, token)) {
            matched = true;
            break;
        }
        if (end == std::string_view::npos) break;
        start = end + 1;
    }

    if (!matched) {
        return std::nullopt;
    }

    std::string ip_str = server;
    const size_t colon = ip_str.find(':');
    if (colon != std::string::npos) {
        ip_str = ip_str.substr(0, colon);
    }

    unsigned int b0 = 0, b1 = 0, b2 = 0, b3 = 0;
    if (std::sscanf(ip_str.c_str(), "%u.%u.%u.%u", &b0, &b1, &b2, &b3) == 4 &&
        b0 <= 255 && b1 <= 255 && b2 <= 255 && b3 <= 255) {
        return Network::IPv4Address{static_cast<u8>(b0), static_cast<u8>(b1), static_cast<u8>(b2), static_cast<u8>(b3)};
    }
    return Network::IPv4Address{127, 0, 0, 1};
}

static std::pair<u32, GetAddrInfoError> GetHostByNameRequestImpl(HLERequestContext& ctx) {
    struct InputParameters {
        u8 use_nsd_resolve;
        u32 cancel_handle;
        u64 process_id;
    };
    static_assert(sizeof(InputParameters) == 0x10);

    IPC::RequestParser rp{ctx};
    const auto parameters = rp.PopRaw<InputParameters>();

    LOG_DEBUG(
        Service,
        "called with ignored parameters: use_nsd_resolve={}, cancel_handle={}, process_id={}",
        parameters.use_nsd_resolve, parameters.cancel_handle, parameters.process_id);

    const auto host_buffer = ctx.ReadBuffer(0);
    const std::string host = Common::StringFromBuffer(host_buffer);
    // For now, ignore options, which are in input buffer 1 for GetHostByNameRequestWithOptions.

    // Check Switch 2 / NPLN loopback and stand-in redirection
    if (auto redirect_ip = GetNx2RedirectAddress(host)) {
        LOG_INFO(Service, "NPLN Loopback redirecting '{}' to {}.{}.{}.{}", host,
                 (*redirect_ip)[0], (*redirect_ip)[1], (*redirect_ip)[2], (*redirect_ip)[3]);
        std::vector<Network::AddrInfo> fake_vec{
            Network::AddrInfo{
                .family = Network::Domain::INET,
                .socket_type = Network::Type::STREAM,
                .protocol = Network::Protocol::TCP,
                .addr = Network::SockAddrIn{
                    .family = Network::Domain::INET,
                    .ip = *redirect_ip,
                    .portno = 0,
                },
                .canon_name = host,
            }
        };
        const std::vector<u8> data = SerializeAddrInfoAsHostEnt(fake_vec, host);
        const u32 data_size = u32(data.size());
        ctx.WriteBuffer(data, 0);
        return {data_size, GetAddrInfoError::SUCCESS};
    }

    // Prevent resolution of Nintendo servers and telemetry
    if (IsBlockedHost(host)) {
        LOG_DEBUG(Network, "Resolution of hostname {} requested, returning EAI_NODATA", host);
        return {0, GetAddrInfoError::NODATA};
    }

    auto res_v = Network::GetAddressInfo(host, /*service*/ std::nullopt);
    if (auto* res = std::get_if<std::vector<Network::AddrInfo>>(&res_v)) {
        const std::vector<u8> data = SerializeAddrInfoAsHostEnt(*res, host);
        const u32 data_size = u32(data.size());
        ctx.WriteBuffer(data, 0);
        return {data_size, GetAddrInfoError::SUCCESS};
    }
    auto* err = std::get_if<Network::GetAddrInfoError>(&res_v);
    return {0, Translate(*err)};
}

void SFDNSRES::GetHostByNameRequest(HLERequestContext& ctx) {
    auto [data_size, emu_gai_err] = GetHostByNameRequestImpl(ctx);

    struct OutputParameters {
        NetDbError netdb_error;
        Errno bsd_errno;
        u32 data_size;
    };
    static_assert(sizeof(OutputParameters) == 0xc);

    IPC::ResponseBuilder rb{ctx, 5};
    rb.Push(ResultSuccess);
    rb.PushRaw(OutputParameters{
        .netdb_error = GetAddrInfoErrorToNetDbError(emu_gai_err),
        .bsd_errno = GetAddrInfoErrorToErrno(emu_gai_err),
        .data_size = data_size,
    });
}

void SFDNSRES::GetHostByNameRequestWithOptions(HLERequestContext& ctx) {
    auto [data_size, emu_gai_err] = GetHostByNameRequestImpl(ctx);

    struct OutputParameters {
        u32 data_size;
        NetDbError netdb_error;
        Errno bsd_errno;
    };
    static_assert(sizeof(OutputParameters) == 0xc);

    IPC::ResponseBuilder rb{ctx, 5};
    rb.Push(ResultSuccess);
    rb.PushRaw(OutputParameters{
        .data_size = data_size,
        .netdb_error = GetAddrInfoErrorToNetDbError(emu_gai_err),
        .bsd_errno = GetAddrInfoErrorToErrno(emu_gai_err),
    });
}

static std::vector<u8> SerializeAddrInfo(const std::vector<Network::AddrInfo>& vec,
                                         std::string_view host) {
    // Adapted from
    // https://github.com/switchbrew/libnx/blob/c5a9a909a91657a9818a3b7e18c9b91ff0cbb6e3/nx/source/runtime/resolver.c#L190
    std::vector<u8> data;

    for (const Network::AddrInfo& addrinfo : vec) {
        // serialized addrinfo:
        Append<u32_be>(data, 0xBEEFCAFE);                                        // magic
        Append<u32_be>(data, 0);                                                 // ai_flags
        Append<u32_be>(data, static_cast<u32>(Translate(addrinfo.family)));      // ai_family
        Append<u32_be>(data, static_cast<u32>(Translate(addrinfo.socket_type))); // ai_socktype
        Append<u32_be>(data, static_cast<u32>(Translate(addrinfo.protocol)));    // ai_protocol
        Append<u32_be>(data, 16); // ai_addrlen
        // ^ *not* sizeof(SerializedSockAddrIn), not that it matters since they're the same size

        // ai_addr:
        Append<u16_be>(data, static_cast<u16>(Translate(addrinfo.addr.family))); // sin_family
        // On the Switch, the following fields are passed through htonl despite
        // already being big-endian, so they end up as little-endian.
        Append<u16_le>(data, addrinfo.addr.portno);                            // sin_port
        Append<u32_le>(data, Network::IPv4AddressToInteger(addrinfo.addr.ip)); // sin_addr
        data.resize(data.size() + 8, 0);                                       // sin_zero

        if (addrinfo.canon_name.has_value()) {
            AppendNulTerminated(data, *addrinfo.canon_name);
        } else {
            data.push_back(0);
        }

        LOG_INFO(Service, "Resolved host '{}' to IPv4 address {}", host,
                 Network::IPv4AddressToString(addrinfo.addr.ip));
    }

    data.resize(data.size() + 4, 0); // 4-byte sentinel value

    return data;
}

static std::pair<u32, GetAddrInfoError> GetAddrInfoRequestImpl(HLERequestContext& ctx) {
    struct InputParameters {
        u8 use_nsd_resolve;
        u32 cancel_handle;
        u64 process_id;
    };
    static_assert(sizeof(InputParameters) == 0x10);

    IPC::RequestParser rp{ctx};
    const auto parameters = rp.PopRaw<InputParameters>();

    LOG_DEBUG(
        Service,
        "called with ignored parameters: use_nsd_resolve={}, cancel_handle={}, process_id={}",
        parameters.use_nsd_resolve, parameters.cancel_handle, parameters.process_id);

    // TODO: If use_nsd_resolve is true, pass the name through NSD::Resolve
    // before looking up.

    const auto host_buffer = ctx.ReadBuffer(0);
    const std::string host = Common::StringFromBuffer(host_buffer);

    // Check Switch 2 / NPLN loopback and stand-in redirection
    if (auto redirect_ip = GetNx2RedirectAddress(host)) {
        LOG_INFO(Service, "NPLN Loopback redirecting '{}' to {}.{}.{}.{}", host,
                 (*redirect_ip)[0], (*redirect_ip)[1], (*redirect_ip)[2], (*redirect_ip)[3]);
        std::vector<Network::AddrInfo> fake_vec{
            Network::AddrInfo{
                .family = Network::Domain::INET,
                .socket_type = Network::Type::STREAM,
                .protocol = Network::Protocol::TCP,
                .addr = Network::SockAddrIn{
                    .family = Network::Domain::INET,
                    .ip = *redirect_ip,
                    .portno = 0,
                },
                .canon_name = host,
            }
        };
        const std::vector<u8> data = SerializeAddrInfo(fake_vec, host);
        const u32 data_size = u32(data.size());
        ctx.WriteBuffer(data, 0);
        return {data_size, GetAddrInfoError::SUCCESS};
    }

    // Prevent resolution of Nintendo servers
    if (IsBlockedHost(host)) {
        LOG_DEBUG(Network, "Resolution of hostname {} requested, returning EAI_AGAIN", host);
        return {0, GetAddrInfoError::AGAIN};
    }

    std::optional<std::string> service = std::nullopt;
    if (ctx.CanReadBuffer(1)) {
        const std::span<const u8> service_buffer = ctx.ReadBuffer(1);
        service = Common::StringFromBuffer(service_buffer);
    }

    if (Network::IPv4Address literal_ip; Network::TryParseIPv4Literal(host, literal_ip)) {
        u32 requested_type = 0;
        u32 requested_protocol = 0;
        if (ctx.CanReadBuffer(2)) {
            const auto hints = ctx.ReadBuffer(2);
            if (hints.size() >= 24) {
                std::array<u32_be, 6> header{};
                std::memcpy(header.data(), hints.data(), sizeof(header));
                if (header[0] == 0xBEEFCAFE) {
                    requested_type = header[3];
                    requested_protocol = header[4];
                }
            }
        }
        const bool udp = requested_type == static_cast<u32>(Type::DGRAM) ||
                         requested_protocol == static_cast<u32>(Protocol::UDP);
        u16 literal_port = 0;
        if (service.has_value() && !service->empty()) {
            const char* const first = service->data();
            const char* const last = first + service->size();
            const auto [end, ec] = std::from_chars(first, last, literal_port);
            if (ec != std::errc{} || end != last) {
                return {0, GetAddrInfoError::SERVICE};
            }
        }
        LOG_DEBUG(Service, "[Nextendo] Host '{}' is already a literal address: returned as-is",
                  host);
        Network::AddrInfo entry{};
        entry.family = Network::Domain::INET;
        entry.socket_type = udp ? Network::Type::DGRAM : Network::Type::STREAM;
        entry.protocol = udp ? Network::Protocol::UDP : Network::Protocol::TCP;
        entry.addr.family = Network::Domain::INET;
        entry.addr.ip = literal_ip;
        entry.addr.portno = literal_port;
        entry.canon_name = host;
        const std::vector<u8> data = SerializeAddrInfo({entry}, host);
        const u32 data_size = u32(data.size());
        ctx.WriteBuffer(data, 0);
        return {data_size, GetAddrInfoError::SUCCESS};
    }

    // Serialized hints are also passed in a buffer, but are ignored for now.

    auto res_v = Network::GetAddressInfo(host, service);
    if (auto* res = std::get_if<std::vector<Network::AddrInfo>>(&res_v)) {
        const std::vector<u8> data = SerializeAddrInfo(*res, host);
        const u32 data_size = u32(data.size());
        ctx.WriteBuffer(data, 0);
        return {data_size, GetAddrInfoError::SUCCESS};
    }
    auto* err = std::get_if<Network::GetAddrInfoError>(&res_v);
    return {0, Translate(*err)};
}

void SFDNSRES::GetAddrInfoRequest(HLERequestContext& ctx) {
    auto [data_size, emu_gai_err] = GetAddrInfoRequestImpl(ctx);

    struct OutputParameters {
        Errno bsd_errno;
        GetAddrInfoError gai_error;
        u32 data_size;
    };
    static_assert(sizeof(OutputParameters) == 0xc);

    IPC::ResponseBuilder rb{ctx, 5};
    rb.Push(ResultSuccess);
    rb.PushRaw(OutputParameters{
        .bsd_errno = GetAddrInfoErrorToErrno(emu_gai_err),
        .gai_error = emu_gai_err,
        .data_size = data_size,
    });
}

void SFDNSRES::GetGaiStringErrorRequest(HLERequestContext& ctx) {
    struct InputParameters {
        GetAddrInfoError gai_errno;
    };
    IPC::RequestParser rp{ctx};
    auto input = rp.PopRaw<InputParameters>();

    const std::string result = Translate(input.gai_errno);
    ctx.WriteBuffer(result);

    IPC::ResponseBuilder rb{ctx, 2};
    rb.Push(ResultSuccess);
}

void SFDNSRES::GetAddrInfoRequestWithOptions(HLERequestContext& ctx) {
    // Additional options are ignored
    auto [data_size, emu_gai_err] = GetAddrInfoRequestImpl(ctx);

    struct OutputParameters {
        u32 data_size;
        GetAddrInfoError gai_error;
        NetDbError netdb_error;
        Errno bsd_errno;
    };
    static_assert(sizeof(OutputParameters) == 0x10);

    IPC::ResponseBuilder rb{ctx, 6};
    rb.Push(ResultSuccess);
    rb.PushRaw(OutputParameters{
        .data_size = data_size,
        .gai_error = emu_gai_err,
        .netdb_error = GetAddrInfoErrorToNetDbError(emu_gai_err),
        .bsd_errno = GetAddrInfoErrorToErrno(emu_gai_err),
    });
}

void SFDNSRES::GetNameInfoRequest(HLERequestContext& ctx) {
    LOG_DEBUG(Service, "called");

    if (ctx.CanWriteBuffer(0)) {
        ctx.WriteBuffer(std::string_view("127.0.0.1"), 0);
    }
    if (ctx.CanWriteBuffer(1)) {
        ctx.WriteBuffer(std::string_view(""), 1);
    }

    struct OutputParameters {
        Errno bsd_errno;
        GetAddrInfoError gai_error;
    };
    static_assert(sizeof(OutputParameters) == 0x8);

    IPC::ResponseBuilder rb{ctx, 4};
    rb.Push(ResultSuccess);
    rb.PushRaw(OutputParameters{
        .bsd_errno = Errno::SUCCESS,
        .gai_error = GetAddrInfoError::SUCCESS,
    });
}

void SFDNSRES::GetNameInfoRequestWithOptions(HLERequestContext& ctx) {
    LOG_DEBUG(Service, "called");

    if (ctx.CanWriteBuffer(0)) {
        ctx.WriteBuffer(std::string_view("127.0.0.1"), 0);
    }
    if (ctx.CanWriteBuffer(1)) {
        ctx.WriteBuffer(std::string_view(""), 1);
    }

    struct OutputParameters {
        u32 host_len;
        u32 serv_len;
        NetDbError netdb_error;
        Errno bsd_errno;
    };
    static_assert(sizeof(OutputParameters) == 0x10);

    IPC::ResponseBuilder rb{ctx, 6};
    rb.Push(ResultSuccess);
    rb.PushRaw(OutputParameters{
        .host_len = 9,
        .serv_len = 0,
        .netdb_error = NetDbError::Success,
        .bsd_errno = Errno::SUCCESS,
    });
}

void SFDNSRES::ResolverSetOptionRequest(HLERequestContext& ctx) {
    LOG_DEBUG(Service, "(STUBBED) called");

    IPC::ResponseBuilder rb{ctx, 3};

    rb.Push(ResultSuccess);
    rb.Push<s32>(0); // bsd errno
}

void SFDNSRES::RequestCancelHandleRequest(HLERequestContext& ctx) {
    LOG_DEBUG(Service, "(STUBBED) called");

    IPC::ResponseBuilder rb{ctx, 4};
    rb.Push(ResultSuccess);
    rb.Push<u32>(1); // cancel handle
    rb.Push<s32>(0); // bsd errno
}

void SFDNSRES::CancelRequest(HLERequestContext& ctx) {
    LOG_DEBUG(Service, "(STUBBED) called");

    IPC::ResponseBuilder rb{ctx, 3};
    rb.Push(ResultSuccess);
    rb.Push<s32>(0); // bsd errno
}

void SFDNSRES::GetHostByAddrRequestWithOptions(HLERequestContext& ctx) {
    LOG_DEBUG(Service, "(STUBBED) called");

    struct OutputParameters {
        u32 data_size;
        NetDbError netdb_error;
        Errno bsd_errno;
    };
    static_assert(sizeof(OutputParameters) == 0xc);

    IPC::ResponseBuilder rb{ctx, 5};
    rb.Push(ResultSuccess);
    rb.PushRaw(OutputParameters{
        .data_size = 0,
        .netdb_error = NetDbError::HostNotFound,
        .bsd_errno = Errno::SUCCESS,
    });
}

void SFDNSRES::ResolverGetOptionRequest(HLERequestContext& ctx) {
    LOG_DEBUG(Service, "(STUBBED) called");

    IPC::ResponseBuilder rb{ctx, 4};
    rb.Push(ResultSuccess);
    rb.Push<s32>(0); // option value
    rb.Push<s32>(0); // bsd errno
}

void SFDNSRES::ReportTelemetry(HLERequestContext& ctx) {
    LOG_DEBUG(Service, "(HOS 23.0.0+) ReportTelemetry called");
    IPC::ResponseBuilder rb{ctx, 2};
    rb.Push(ResultSuccess);
}

void SFDNSRES::QueryAddrInfoRequestWithOptions(HLERequestContext& ctx) {
    LOG_DEBUG(Service, "(HOS 23.0.0+ c-ares) QueryAddrInfoRequestWithOptions called");
    GetAddrInfoRequestWithOptions(ctx);
}

void SFDNSRES::FetchAddrInfoRequestWithOptions(HLERequestContext& ctx) {
    LOG_DEBUG(Service, "(HOS 23.0.0+ c-ares) FetchAddrInfoRequestWithOptions called");
    IPC::ResponseBuilder rb{ctx, 6};
    rb.Push(ResultSuccess);
    rb.Push<u32>(0); // data_size
    rb.Push<s32>(0); // netdb_error = 0 (Success)
    rb.Push<s32>(0); // errno = 0
    rb.Push<u32>(0);
}

void SFDNSRES::CancelQuery(HLERequestContext& ctx) {
    LOG_DEBUG(Service, "(HOS 23.0.0+ c-ares) CancelQuery called");
    IPC::ResponseBuilder rb{ctx, 2};
    rb.Push(ResultSuccess);
}

} // namespace Service::Sockets
