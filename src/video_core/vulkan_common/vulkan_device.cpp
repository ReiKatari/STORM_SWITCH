// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <bitset>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <thread>
#include <ankerl/unordered_dense.h>
#include <string_view>
#include <utility>
#include <vector>

#include <fmt/format.h>

#include "common/assert.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/literals.h"
#include "common/memory_detect.h"
#include <ranges>
#include "common/settings.h"
#include "common/settings_enums.h"
#include "video_core/vulkan_common/nsight_aftermath_tracker.h"
#include "video_core/vulkan_common/vma.h"
#include <mutex>
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"
#include "video_core/gpu_logging/gpu_logging.h"

#if defined(__ANDROID__) && defined(ARCHITECTURE_arm64)
#include <adrenotools/bcenabler.h>
#include <android/api-level.h>
#endif

namespace Vulkan {

static std::mutex s_active_driver_mutex;
static std::string s_active_driver_summary = "System Vulkan";

std::string GetActiveVulkanDriverSummary() {
    std::lock_guard lock(s_active_driver_mutex);
    return s_active_driver_summary;
}

void SetActiveVulkanDriverSummary(std::string summary) {
    std::lock_guard lock(s_active_driver_mutex);
    s_active_driver_summary = std::move(summary);
}

static std::mutex s_custom_driver_mutex;
static std::string s_custom_driver_display_name;

std::string GetCustomDriverDisplayName() {
    std::lock_guard lock(s_custom_driver_mutex);
    return s_custom_driver_display_name;
}

void SetCustomDriverDisplayName(std::string name) {
    std::lock_guard lock(s_custom_driver_mutex);
    s_custom_driver_display_name = std::move(name);
}

} // namespace Vulkan

#ifdef _WIN32
#include <windows.h>
#include <dxgi.h>

namespace Vulkan {

std::string GetGpuMarketingName(u32 vendor_id, u32 device_id) {
    HMODULE h_dxgi = LoadLibraryA("dxgi.dll");
    if (!h_dxgi) {
        return {};
    }
    using PFN_CreateDXGIFactory1 = HRESULT(WINAPI*)(REFIID, void**);
    auto pfn_CreateDXGIFactory1 = reinterpret_cast<PFN_CreateDXGIFactory1>(
        reinterpret_cast<void*>(GetProcAddress(h_dxgi, "CreateDXGIFactory1")));
    if (!pfn_CreateDXGIFactory1) {
        FreeLibrary(h_dxgi);
        return {};
    }

    IDXGIFactory1* factory = nullptr;
    if (FAILED(pfn_CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) || !factory) {
        FreeLibrary(h_dxgi);
        return {};
    }

    std::string result;
    UINT i = 0;
    IDXGIAdapter1* adapter = nullptr;
    while (factory->EnumAdapters1(i++, &adapter) != DXGI_ERROR_NOT_FOUND) {
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc))) {
            if (desc.VendorId == vendor_id && desc.DeviceId == device_id) {
                int size_needed = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nullptr, 0, nullptr, nullptr);
                if (size_needed > 1) {
                    result.resize(size_needed - 1);
                    WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, result.data(), size_needed, nullptr, nullptr);
                }
                adapter->Release();
                break;
            }
        }
        adapter->Release();
    }
    factory->Release();
    FreeLibrary(h_dxgi);
    return result;
}

} // namespace Vulkan
#else
namespace Vulkan {
std::string GetGpuMarketingName([[maybe_unused]] u32 vendor_id, [[maybe_unused]] u32 device_id) {
    return {};
}
} // namespace Vulkan
#endif

namespace Vulkan {
using namespace Common::Literals;
namespace {
namespace Alternatives {
constexpr std::array STENCIL8_UINT{VK_FORMAT_D16_UNORM_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_UNDEFINED};
constexpr std::array DEPTH24_UNORM_STENCIL8_UINT{VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D16_UNORM_S8_UINT, VK_FORMAT_UNDEFINED};
constexpr std::array DEPTH24_UNORM_DONTCARE8{VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM, VK_FORMAT_UNDEFINED};
constexpr std::array DEPTH16_UNORM_STENCIL8_UINT{VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_UNDEFINED};
constexpr std::array B5G6R5_UNORM_PACK16{VK_FORMAT_R5G6B5_UNORM_PACK16, VK_FORMAT_UNDEFINED};
constexpr std::array R4G4_UNORM_PACK8{VK_FORMAT_R8_UNORM, VK_FORMAT_UNDEFINED};
constexpr std::array R16G16B16_SFLOAT{VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_UNDEFINED};
constexpr std::array R16G16B16_SSCALED{VK_FORMAT_R16G16B16A16_SSCALED, VK_FORMAT_UNDEFINED};
constexpr std::array R8G8B8_SSCALED{VK_FORMAT_R8G8B8A8_SSCALED, VK_FORMAT_UNDEFINED};
constexpr std::array VK_FORMAT_R32G32B32_SFLOAT{VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_UNDEFINED};
constexpr std::array VK_FORMAT_A4B4G4R4_UNORM_PACK16{VK_FORMAT_R4G4B4A4_UNORM_PACK16, VK_FORMAT_UNDEFINED};
constexpr std::array B10G11R11_UFLOAT_PACK32{VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_A8B8G8R8_SRGB_PACK32, VK_FORMAT_UNDEFINED};
} // namespace Alternatives

template <typename T>
void SetNext(void**& next, T& data) {
    *next = &data;
    next = &data.pNext;
}

constexpr const VkFormat* GetFormatAlternatives(VkFormat format) {
    switch (format) {
    case VK_FORMAT_S8_UINT:
        return Alternatives::STENCIL8_UINT.data();
    case VK_FORMAT_D24_UNORM_S8_UINT:
        return Alternatives::DEPTH24_UNORM_STENCIL8_UINT.data();
    case VK_FORMAT_X8_D24_UNORM_PACK32:
        return Alternatives::DEPTH24_UNORM_DONTCARE8.data();
    case VK_FORMAT_D16_UNORM_S8_UINT:
        return Alternatives::DEPTH16_UNORM_STENCIL8_UINT.data();
    case VK_FORMAT_B5G6R5_UNORM_PACK16:
        return Alternatives::B5G6R5_UNORM_PACK16.data();
    case VK_FORMAT_R4G4_UNORM_PACK8:
        return Alternatives::R4G4_UNORM_PACK8.data();
    case VK_FORMAT_R16G16B16_SFLOAT:
        return Alternatives::R16G16B16_SFLOAT.data();
    case VK_FORMAT_R16G16B16_SSCALED:
        return Alternatives::R16G16B16_SSCALED.data();
    case VK_FORMAT_R8G8B8_SSCALED:
        return Alternatives::R8G8B8_SSCALED.data();
    case VK_FORMAT_R32G32B32_SFLOAT:
        return Alternatives::VK_FORMAT_R32G32B32_SFLOAT.data();
    case VK_FORMAT_A4B4G4R4_UNORM_PACK16_EXT:
        return Alternatives::VK_FORMAT_A4B4G4R4_UNORM_PACK16.data();
    case VK_FORMAT_B10G11R11_UFLOAT_PACK32:
        return Alternatives::B10G11R11_UFLOAT_PACK32.data();
    default:
        return nullptr;
    }
}

VkFormatFeatureFlags GetFormatFeatures(VkFormatProperties properties, FormatType format_type) {
    switch (format_type) {
    case FormatType::Linear:
        return properties.linearTilingFeatures;
    case FormatType::Optimal:
        return properties.optimalTilingFeatures;
    case FormatType::Buffer:
        return properties.bufferFeatures;
    default:
        return {};
    }
}

#pragma pack(push, 1)
struct FormatPropsCacheHeader {
    std::array<char, 8> magic{'s', 't', 'f', 'm', 't', 'p', 'c', '1'};
    u32 version{1};
    u32 vendor_id{};
    u32 device_id{};
    u32 driver_version{};
    std::array<u8, VK_UUID_SIZE> uuid{};
    u32 entry_count{};
};
struct FormatPropsCacheEntry {
    u32 format{};
    u32 linear_tiling_features{};
    u32 optimal_tiling_features{};
    u32 buffer_features{};
};
#pragma pack(pop)

ankerl::unordered_dense::map<VkFormat, VkFormatProperties> GetFormatProperties(
    vk::PhysicalDevice physical, const VkPhysicalDeviceProperties& props) {
    static constexpr std::array formats{
        VK_FORMAT_A1R5G5B5_UNORM_PACK16, VK_FORMAT_A2B10G10R10_SINT_PACK32, VK_FORMAT_A2B10G10R10_SNORM_PACK32,
        VK_FORMAT_A2B10G10R10_SSCALED_PACK32, VK_FORMAT_A2B10G10R10_UINT_PACK32, VK_FORMAT_A2B10G10R10_UNORM_PACK32,
        VK_FORMAT_A2B10G10R10_USCALED_PACK32, VK_FORMAT_A2R10G10B10_UNORM_PACK32, VK_FORMAT_A8B8G8R8_SINT_PACK32,
        VK_FORMAT_A8B8G8R8_SNORM_PACK32, VK_FORMAT_A8B8G8R8_SRGB_PACK32, VK_FORMAT_A8B8G8R8_UINT_PACK32,
        VK_FORMAT_A8B8G8R8_UNORM_PACK32, VK_FORMAT_ASTC_10x10_SRGB_BLOCK, VK_FORMAT_ASTC_10x10_UNORM_BLOCK,
        VK_FORMAT_ASTC_10x5_SRGB_BLOCK, VK_FORMAT_ASTC_10x5_UNORM_BLOCK, VK_FORMAT_ASTC_10x6_SRGB_BLOCK,
        VK_FORMAT_ASTC_10x6_UNORM_BLOCK, VK_FORMAT_ASTC_10x8_SRGB_BLOCK, VK_FORMAT_ASTC_10x8_UNORM_BLOCK,
        VK_FORMAT_ASTC_12x10_SRGB_BLOCK, VK_FORMAT_ASTC_12x10_UNORM_BLOCK, VK_FORMAT_ASTC_12x12_SRGB_BLOCK,
        VK_FORMAT_ASTC_12x12_UNORM_BLOCK, VK_FORMAT_ASTC_4x4_SRGB_BLOCK, VK_FORMAT_ASTC_4x4_UNORM_BLOCK,
        VK_FORMAT_ASTC_5x4_SRGB_BLOCK, VK_FORMAT_ASTC_5x4_UNORM_BLOCK, VK_FORMAT_ASTC_5x5_SRGB_BLOCK,
        VK_FORMAT_ASTC_5x5_UNORM_BLOCK, VK_FORMAT_ASTC_6x5_SRGB_BLOCK, VK_FORMAT_ASTC_6x5_UNORM_BLOCK,
        VK_FORMAT_ASTC_6x6_SRGB_BLOCK, VK_FORMAT_ASTC_6x6_UNORM_BLOCK, VK_FORMAT_ASTC_8x5_SRGB_BLOCK,
        VK_FORMAT_ASTC_8x5_UNORM_BLOCK, VK_FORMAT_ASTC_8x6_SRGB_BLOCK, VK_FORMAT_ASTC_8x6_UNORM_BLOCK,
        VK_FORMAT_ASTC_8x8_SRGB_BLOCK, VK_FORMAT_ASTC_8x8_UNORM_BLOCK, VK_FORMAT_B10G11R11_UFLOAT_PACK32,
        VK_FORMAT_B4G4R4A4_UNORM_PACK16, VK_FORMAT_B5G5R5A1_UNORM_PACK16, VK_FORMAT_B5G6R5_UNORM_PACK16,
        VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_BC1_RGBA_SRGB_BLOCK,
        VK_FORMAT_BC1_RGBA_UNORM_BLOCK, VK_FORMAT_BC2_SRGB_BLOCK, VK_FORMAT_BC2_UNORM_BLOCK,
        VK_FORMAT_BC3_SRGB_BLOCK, VK_FORMAT_BC3_UNORM_BLOCK, VK_FORMAT_BC4_SNORM_BLOCK,
        VK_FORMAT_BC4_UNORM_BLOCK, VK_FORMAT_BC5_SNORM_BLOCK, VK_FORMAT_BC5_UNORM_BLOCK,
        VK_FORMAT_BC6H_SFLOAT_BLOCK, VK_FORMAT_BC6H_UFLOAT_BLOCK, VK_FORMAT_BC7_SRGB_BLOCK,
        VK_FORMAT_BC7_UNORM_BLOCK, VK_FORMAT_D16_UNORM, VK_FORMAT_D16_UNORM_S8_UINT,
        VK_FORMAT_X8_D24_UNORM_PACK32, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT,
        VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_E5B9G9R9_UFLOAT_PACK32, VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_FORMAT_R16G16B16A16_SINT, VK_FORMAT_R16G16B16A16_SNORM, VK_FORMAT_R16G16B16A16_SSCALED,
        VK_FORMAT_R16G16B16A16_UINT, VK_FORMAT_R16G16B16A16_UNORM, VK_FORMAT_R16G16B16A16_USCALED,
        VK_FORMAT_R16G16B16_SFLOAT, VK_FORMAT_R16G16B16_SINT, VK_FORMAT_R16G16B16_SNORM,
        VK_FORMAT_R16G16B16_SSCALED, VK_FORMAT_R16G16B16_UINT, VK_FORMAT_R16G16B16_UNORM,
        VK_FORMAT_R16G16B16_USCALED, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16_SINT,
        VK_FORMAT_R16G16_SNORM, VK_FORMAT_R16G16_SSCALED, VK_FORMAT_R16G16_UINT,
        VK_FORMAT_R16G16_UNORM, VK_FORMAT_R16G16_USCALED, VK_FORMAT_R16_SFLOAT,
        VK_FORMAT_R16_SINT, VK_FORMAT_R16_SNORM, VK_FORMAT_R16_SSCALED,
        VK_FORMAT_R16_UINT, VK_FORMAT_R16_UNORM, VK_FORMAT_R16_USCALED,
        VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R32G32B32A32_SINT, VK_FORMAT_R32G32B32A32_UINT,
        VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32_SINT, VK_FORMAT_R32G32B32_UINT,
        VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32_SINT, VK_FORMAT_R32G32_UINT,
        VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32_SINT, VK_FORMAT_R32_UINT,
        VK_FORMAT_R4G4B4A4_UNORM_PACK16, VK_FORMAT_A4B4G4R4_UNORM_PACK16_EXT, VK_FORMAT_R4G4_UNORM_PACK8,
        VK_FORMAT_R5G5B5A1_UNORM_PACK16, VK_FORMAT_R5G6B5_UNORM_PACK16, VK_FORMAT_R8G8B8A8_SINT,
        VK_FORMAT_R8G8B8A8_SNORM, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R8G8B8A8_SSCALED,
        VK_FORMAT_R8G8B8A8_UINT, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_USCALED,
        VK_FORMAT_R8G8B8_SINT, VK_FORMAT_R8G8B8_SNORM, VK_FORMAT_R8G8B8_SSCALED,
        VK_FORMAT_R8G8B8_UINT, VK_FORMAT_R8G8B8_UNORM, VK_FORMAT_R8G8B8_USCALED,
        VK_FORMAT_R8G8_SINT, VK_FORMAT_R8G8_SNORM, VK_FORMAT_R8G8_SSCALED,
        VK_FORMAT_R8G8_UINT, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8_USCALED,
        VK_FORMAT_R8_SINT, VK_FORMAT_R8_SNORM, VK_FORMAT_R8_SSCALED,
        VK_FORMAT_R8_UINT, VK_FORMAT_R8_UNORM, VK_FORMAT_R8_USCALED,
        VK_FORMAT_S8_UINT, VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK, VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK,
        VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK, VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK, VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK,
        VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK, VK_FORMAT_EAC_R11_UNORM_BLOCK, VK_FORMAT_EAC_R11_SNORM_BLOCK,
        VK_FORMAT_EAC_R11G11_UNORM_BLOCK, VK_FORMAT_EAC_R11G11_SNORM_BLOCK,
    };
    ankerl::unordered_dense::map<VkFormat, VkFormatProperties> format_properties;
    format_properties.reserve(formats.size());

    std::filesystem::path cache_file;
    const auto cache_dir = Common::FS::GetStormPath(Common::FS::StormPath::CacheDir);
    if (!cache_dir.empty() && Common::FS::CreateDir(cache_dir)) {
        cache_file = cache_dir / fmt::format("vulkan_format_properties_{:04x}_{:04x}.bin",
                                              props.vendorID, props.deviceID);
    }

    const auto expected_bytes = sizeof(FormatPropsCacheHeader) + formats.size() * sizeof(FormatPropsCacheEntry);
    if (!cache_file.empty()) {
        std::ifstream in(cache_file, std::ios::binary | std::ios::ate);
        if (in.is_open() && static_cast<size_t>(in.tellg()) == expected_bytes) {
            in.seekg(0, std::ios::beg);
            FormatPropsCacheHeader hdr{};
            FormatPropsCacheHeader expected{};
            std::vector<FormatPropsCacheEntry> entries(formats.size());
            in.read(reinterpret_cast<char*>(&hdr), sizeof(hdr))
              .read(reinterpret_cast<char*>(entries.data()),
                    static_cast<std::streamsize>(entries.size() * sizeof(FormatPropsCacheEntry)));
            const bool hdr_ok = in.good() && hdr.magic == expected.magic &&
                hdr.version == expected.version && hdr.vendor_id == props.vendorID &&
                hdr.device_id == props.deviceID && hdr.driver_version == props.driverVersion &&
                hdr.entry_count == formats.size() &&
                std::memcmp(hdr.uuid.data(), props.pipelineCacheUUID, VK_UUID_SIZE) == 0;
            bool entries_ok = hdr_ok;
            for (size_t i = 0; entries_ok && i < formats.size(); ++i) {
                entries_ok = entries[i].format == static_cast<u32>(formats[i]);
            }
            if (entries_ok) {
                for (const auto& e : entries) {
                    format_properties.emplace(static_cast<VkFormat>(e.format),
                        VkFormatProperties{e.linear_tiling_features, e.optimal_tiling_features, e.buffer_features});
                }
                return format_properties;
            }
        }
    }

    std::vector<FormatPropsCacheEntry> entries;
    entries.reserve(formats.size());
    for (const auto format : formats) {
        const auto fp = physical.GetFormatProperties(format);
        format_properties.emplace(format, fp);
        entries.push_back({static_cast<u32>(format), fp.linearTilingFeatures,
                           fp.optimalTilingFeatures, fp.bufferFeatures});
    }
    if (!cache_file.empty()) {
        auto tmp = cache_file;
        tmp += ".tmp";
        FormatPropsCacheHeader hdr{};
        hdr.vendor_id = props.vendorID;
        hdr.device_id = props.deviceID;
        hdr.driver_version = props.driverVersion;
        std::memcpy(hdr.uuid.data(), props.pipelineCacheUUID, VK_UUID_SIZE);
        hdr.entry_count = static_cast<u32>(entries.size());
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (out.is_open()) {
            out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr))
               .write(reinterpret_cast<const char*>(entries.data()),
                      static_cast<std::streamsize>(entries.size() * sizeof(FormatPropsCacheEntry)));
            out.close();
            if (out.good()) {
                std::error_code ec;
                std::filesystem::rename(tmp, cache_file, ec);
                if (ec) {
                    Common::FS::RemoveFile(cache_file);
                    ec.clear();
                    std::filesystem::rename(tmp, cache_file, ec);
                    if (ec) {
                        Common::FS::RemoveFile(tmp);
                    }
                }
            } else {
                Common::FS::RemoveFile(tmp);
            }
        }
    }
    return format_properties;
}

#if defined(__ANDROID__) && defined(ARCHITECTURE_arm64)
void OverrideBcnFormats(ankerl::unordered_dense::map<VkFormat, VkFormatProperties>& format_properties) {
    // These properties are extracted from Adreno driver 512.687.0
    constexpr VkFormatFeatureFlags tiling_features{VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                                   VK_FORMAT_FEATURE_BLIT_SRC_BIT |
                                                   VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
                                                   VK_FORMAT_FEATURE_TRANSFER_SRC_BIT |
                                                   VK_FORMAT_FEATURE_TRANSFER_DST_BIT};

    constexpr VkFormatFeatureFlags buffer_features{VK_FORMAT_FEATURE_UNIFORM_TEXEL_BUFFER_BIT};

    static constexpr std::array bcn_formats{
        VK_FORMAT_BC1_RGBA_SRGB_BLOCK, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, VK_FORMAT_BC2_SRGB_BLOCK,
        VK_FORMAT_BC2_UNORM_BLOCK,     VK_FORMAT_BC3_SRGB_BLOCK,       VK_FORMAT_BC3_UNORM_BLOCK,
        VK_FORMAT_BC4_SNORM_BLOCK,     VK_FORMAT_BC4_UNORM_BLOCK,      VK_FORMAT_BC5_SNORM_BLOCK,
        VK_FORMAT_BC5_UNORM_BLOCK,     VK_FORMAT_BC6H_SFLOAT_BLOCK,    VK_FORMAT_BC6H_UFLOAT_BLOCK,
        VK_FORMAT_BC7_SRGB_BLOCK,      VK_FORMAT_BC7_UNORM_BLOCK,
    };

    for (const auto format : bcn_formats) {
        format_properties[format].linearTilingFeatures = tiling_features;
        format_properties[format].optimalTilingFeatures = tiling_features;
        format_properties[format].bufferFeatures = buffer_features;
    }
}
#endif

NvidiaArchitecture GetNvidiaArchitecture(vk::PhysicalDevice physical,
                                        const std::set<std::string, std::less<>>& exts) {
    VkPhysicalDeviceProperties2 physical_properties{};
    physical_properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    physical_properties.pNext = nullptr;

    if (exts.contains(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME)) {
        VkPhysicalDeviceFragmentShadingRatePropertiesKHR shading_rate_props{};
        shading_rate_props.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_PROPERTIES_KHR;
        physical_properties.pNext = &shading_rate_props;
        physical.GetProperties2(physical_properties);
        if (shading_rate_props.primitiveFragmentShadingRateWithMultipleViewports) {
            return NvidiaArchitecture::Arch_AmpereOrNewer;
        }
        return NvidiaArchitecture::Arch_Turing;
    }

    if (exts.contains(VK_EXT_BLEND_OPERATION_ADVANCED_EXTENSION_NAME)) {
        VkPhysicalDeviceBlendOperationAdvancedPropertiesEXT advanced_blending_props{};
        advanced_blending_props.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BLEND_OPERATION_ADVANCED_PROPERTIES_EXT;
        physical_properties.pNext = &advanced_blending_props;
        physical.GetProperties2(physical_properties);
        if (advanced_blending_props.advancedBlendMaxColorAttachments == 1) {
            return NvidiaArchitecture::Arch_Maxwell;
        }

        if (exts.contains(VK_EXT_CONSERVATIVE_RASTERIZATION_EXTENSION_NAME)) {
            VkPhysicalDeviceConservativeRasterizationPropertiesEXT conservative_raster_props{};
            conservative_raster_props.sType =
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONSERVATIVE_RASTERIZATION_PROPERTIES_EXT;
            physical_properties.pNext = &conservative_raster_props;
            physical.GetProperties2(physical_properties);
            if (conservative_raster_props.degenerateLinesRasterized) {
                return NvidiaArchitecture::Arch_Volta;
            }
            return NvidiaArchitecture::Arch_Pascal;
        }
    }

    return NvidiaArchitecture::Arch_KeplerOrOlder;
}

std::vector<const char*> ExtensionListForVulkan(
    const std::set<std::string, std::less<>>& extensions) {
    std::vector<const char*> output;
    output.reserve(extensions.size());
    for (const auto& extension : extensions) {
        output.push_back(extension.c_str());
    }
    return output;
}

constexpr std::array<char, 8> STATIC_CACHE_MAGIC_NUMBER{'e', 'd', 'e', 'n', 's', 't', 'p', 'c'};
constexpr u32 STATIC_CACHE_VERSION = 7;

struct StaticCacheFingerprint {
    u32 vendor_id{};
    u32 device_id{};
    u32 driver_version{};
    std::array<u8, VK_UUID_SIZE> uuid{};
};

std::filesystem::path StaticPipelineCacheFilename() {
    const auto shader_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir);
    if (!Common::FS::CreateDir(shader_dir)) {
        return {};
    }
    return shader_dir / "vulkan_static_pipelines.bin";
}

#if defined(__ANDROID__)
u64 ReadAndroidMemAvailableBytes() noexcept {
    std::ifstream file("/proc/meminfo");
    if (!file.is_open()) {
        return 0ULL;
    }
    std::string line;
    while (std::getline(file, line)) {
        if (line.rfind("MemAvailable:", 0) == 0) {
            const char* p = line.c_str() + 13;
            while (*p == ' ' || *p == '\t') {
                ++p;
            }
            const u64 kib = std::strtoull(p, nullptr, 10);
            return kib * 1024ULL;
        }
    }
    return 0ULL;
}
#endif

} // Anonymous namespace

bool Device::IsMaliValhallOrNewer() const noexcept {
    if (!IsMali()) {
        return false;
    }
    const std::string_view name{properties.properties.deviceName};
    if (name.find("Immortalis") != std::string_view::npos) {
        return true;
    }
    size_t pos = name.find("Mali-G");
    if (pos == std::string_view::npos) {
        pos = name.find("Mali G");
    }
    if (pos == std::string_view::npos) {
        return false;
    }
    pos += 6;
    u32 model = 0;
    size_t digits = 0;
    while (pos < name.size() && name[pos] >= '0' && name[pos] <= '9') {
        model = model * 10U + static_cast<u32>(name[pos] - '0');
        ++pos;
        ++digits;
    }
    if (digits == 0) {
        return false;
    }
    // Valhall: G57, G68, G77, G78, G310, G510, G610, G710, G715; 5th-Gen: G620, G720, G725, G925.
    // Legacy Bifrost (G31, G51, G52, G71, G72, G76) returns false.
    return model == 57U || model == 68U || model == 77U || model == 78U || model >= 310U;
}

void Device::RemoveExtension(bool& extension, const std::string& extension_name) {
    extension = false;
    loaded_extensions.erase(extension_name);
}

void Device::RemoveExtensionIfUnsuitable(bool is_suitable, const std::string& extension_name) {
    if (loaded_extensions.contains(extension_name) && !is_suitable) {
        LOG_WARNING(Render_Vulkan, "Removing unsuitable extension {}", extension_name);
        this->RemoveExtension(is_suitable, extension_name);
    }
}

template <typename Feature>
void Device::RemoveExtensionFeature(bool& extension, Feature& feature,
                                    const std::string& extension_name) {
    // Unload extension.
    this->RemoveExtension(extension, extension_name);

    // Save sType and pNext for chain.
    VkStructureType sType = feature.sType;
    void* pNext = feature.pNext;

    // Clear feature struct and restore chain.
    feature = {};
    feature.sType = sType;
    feature.pNext = pNext;
}

template <typename Feature>
void Device::RemoveExtensionFeatureIfUnsuitable(bool is_suitable, Feature& feature,
                                                const std::string& extension_name) {
    if (loaded_extensions.contains(extension_name) && !is_suitable) {
        LOG_WARNING(Render_Vulkan, "Removing features for unsuitable extension {}", extension_name);
        this->RemoveExtensionFeature(is_suitable, feature, extension_name);
    }
}

Device::Device(VkInstance instance_, vk::PhysicalDevice physical_, VkSurfaceKHR surface,
               const vk::InstanceDispatch& dld_)
    : instance{instance_}, dld{dld_}, physical{physical_} {
    // Get suitability and device properties.
    const bool is_suitable = GetSuitability(surface != VkSurfaceKHR{});
    if (instance_version < VK_API_VERSION_1_1 || !dld.vkGetPhysicalDeviceFeatures2 ||
        !dld.vkGetPhysicalDeviceProperties2) {
        throw vk::Exception(VK_ERROR_INCOMPATIBLE_DRIVER);
    }
    format_properties = GetFormatProperties(physical, properties.properties);

    const VkDriverId driver_id = properties.driver.driverID;

    const bool is_radv = driver_id == VK_DRIVER_ID_MESA_RADV;
    const bool is_amd_driver =
        driver_id == VK_DRIVER_ID_AMD_PROPRIETARY || driver_id == VK_DRIVER_ID_AMD_OPEN_SOURCE;
    const bool is_amd = is_amd_driver || is_radv;

    const bool is_intel_windows = driver_id == VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS;
    const bool is_intel_anv = driver_id == VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA;

    const bool is_nvidia = driver_id == VK_DRIVER_ID_NVIDIA_PROPRIETARY;
    const bool is_mvk = driver_id == VK_DRIVER_ID_MOLTENVK;
    const bool is_qualcomm = driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY;
    const bool is_turnip = driver_id == VK_DRIVER_ID_MESA_TURNIP;
    const std::string_view device_name_sv{properties.properties.deviceName};
    const bool is_adreno = is_turnip || is_qualcomm ||
                           properties.properties.vendorID == 0x5143 ||
                           device_name_sv.find("Adreno") != std::string_view::npos;
    const bool is_adreno_5xx = is_adreno &&
        (device_name_sv.find("Adreno (TM) 5") != std::string_view::npos ||
         device_name_sv.find("Adreno 5") != std::string_view::npos ||
         device_name_sv.find("FD5") != std::string_view::npos ||
         device_name_sv.find("adreno 5") != std::string_view::npos);
    const bool is_adreno_6xx = is_adreno &&
        (device_name_sv.find("Adreno (TM) 6") != std::string_view::npos ||
         device_name_sv.find("Adreno 6") != std::string_view::npos ||
         device_name_sv.find("FD6") != std::string_view::npos ||
         device_name_sv.find("adreno 6") != std::string_view::npos);
    const bool is_adreno_7xx = is_adreno &&
        (device_name_sv.find("Adreno (TM) 7") != std::string_view::npos ||
         device_name_sv.find("Adreno 7") != std::string_view::npos ||
         device_name_sv.find("FD7") != std::string_view::npos ||
         device_name_sv.find("adreno 7") != std::string_view::npos);
    const bool is_adreno_8xx = is_adreno &&
        (device_name_sv.find("Adreno (TM) 8") != std::string_view::npos ||
         device_name_sv.find("Adreno 8") != std::string_view::npos ||
         device_name_sv.find("FD8") != std::string_view::npos ||
         device_name_sv.find("adreno 8") != std::string_view::npos ||
         device_name_sv.find("SM8750") != std::string_view::npos ||
         device_name_sv.find("SM-S938") != std::string_view::npos);
    const bool is_adreno_x1 = is_adreno &&
        (device_name_sv.find("Adreno (TM) X1") != std::string_view::npos ||
         device_name_sv.find("Adreno X1") != std::string_view::npos ||
         device_name_sv.find("Snapdragon X") != std::string_view::npos);
    const bool is_malisx2 = IsMalisx2();
    const bool is_mali = driver_id == VK_DRIVER_ID_ARM_PROPRIETARY ||
                         driver_id == VK_DRIVER_ID_MESA_PANVK ||
                         properties.properties.vendorID == 0x13B5 ||
                         device_name_sv.find("Mali") != std::string_view::npos ||
                         device_name_sv.find("Immortalis") != std::string_view::npos;
    const bool is_xclipse = driver_id == VK_DRIVER_ID_SAMSUNG_PROPRIETARY ||
                            properties.properties.vendorID == 0x144D ||
                            device_name_sv.find("Xclipse") != std::string_view::npos;
    const bool is_powervr = driver_id == VK_DRIVER_ID_IMAGINATION_PROPRIETARY ||
                            properties.properties.vendorID == 0x1010 ||
                            device_name_sv.find("PowerVR") != std::string_view::npos ||
                            device_name_sv.find("IMG ") != std::string_view::npos;

    if (!is_suitable)
        LOG_WARNING(Render_Vulkan, "Unsuitable driver - continuing anyways");

    if (is_nvidia) {
        nvidia_arch = GetNvidiaArchitecture(physical, supported_extensions);
    }

    SetupFamilies(surface);
    const auto queue_cis = GetDeviceQueueCreateInfos();

    // GetSuitability has already configured the linked list of features for us.
    // Reuse it here.
    const void* first_next = &features2;

    VkDeviceDiagnosticsConfigCreateInfoNV diagnostics_nv{};
    const bool use_diagnostics_nv = Settings::values.enable_nsight_aftermath && extensions.device_diagnostics_config;
    if (use_diagnostics_nv) {
        nsight_aftermath_tracker = std::make_unique<NsightAftermathTracker>();

        diagnostics_nv = {
            .sType = VK_STRUCTURE_TYPE_DEVICE_DIAGNOSTICS_CONFIG_CREATE_INFO_NV,
            .pNext = &features2,
            .flags = VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_SHADER_DEBUG_INFO_BIT_NV |
                     VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_RESOURCE_TRACKING_BIT_NV |
                     VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_AUTOMATIC_CHECKPOINTS_BIT_NV,
        };
        first_next = &diagnostics_nv;
    }

    is_blit_depth24_stencil8_supported = TestDepthStencilBlits(VK_FORMAT_D24_UNORM_S8_UINT);
    is_blit_depth32_stencil8_supported = TestDepthStencilBlits(VK_FORMAT_D32_SFLOAT_S8_UINT);
    is_optimal_astc_supported = ComputeIsOptimalAstcSupported();
    LOG_INFO(Render_Vulkan, "ASTC optimal tiling hardware passthrough: {}",
             is_optimal_astc_supported ? "enabled" : "disabled (using software/compute fallback)");
    is_warp_potentially_bigger = !extensions.subgroup_size_control ||
                                 properties.subgroup_size_control.maxSubgroupSize > GuestWarpSize;

    is_integrated = properties.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    is_virtual = properties.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU;
    is_non_gpu = properties.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_OTHER ||
                 properties.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;

    supports_d24_depth =
        IsFormatSupported(VK_FORMAT_D24_UNORM_S8_UINT,
                          VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT, FormatType::Optimal);

    supports_conditional_barriers = !(is_intel_anv || is_intel_windows || is_mali || is_xclipse);

    CollectPhysicalMemoryInfo();
    CollectToolingInfo();

    if (is_qualcomm) {
        must_emulate_scaled_formats = true;
        LOG_INFO(Render_Vulkan, "Qualcomm drivers require scaled vertex format emulation.");
        has_broken_descriptor_aliasing = true;
        LOG_INFO(Render_Vulkan, "Qualcomm drivers have broken descriptor aliasing.");
        LOG_INFO(Render_Vulkan, "Qualcomm drivers have broken color write enable.");
        RemoveExtensionFeature(extensions.color_write_enable, features.color_write_enable,
                               VK_EXT_COLOR_WRITE_ENABLE_EXTENSION_NAME);
        LOG_INFO(Render_Vulkan, "Qualcomm drivers have broken shader atomic int64.");
        RemoveExtensionFeature(extensions.shader_atomic_int64, features.shader_atomic_int64,
                               VK_KHR_SHADER_ATOMIC_INT64_EXTENSION_NAME);
        features.shader_atomic_int64.shaderBufferInt64Atomics = false;
        features.shader_atomic_int64.shaderSharedInt64Atomics = false;
        // Do NOT disable features.features.shaderInt64 - Adreno 6xx/7xx/8xx supports 64-bit integer
        // arithmetic natively, which is required for SPIR-V global memory address calculations in BotW!
        LOG_INFO(Render_Vulkan, "Qualcomm drivers have broken workgroup memory explicit layout.");
        RemoveExtensionFeature(extensions.workgroup_memory_explicit_layout,
                               features.workgroup_memory_explicit_layout,
                               VK_KHR_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_EXTENSION_NAME);

#if defined(__ANDROID__) && defined(ARCHITECTURE_arm64)
        // BCn patching only safe on Android 9+ (API 28+). Older versions crash on driver load.
        const auto major = (properties.properties.driverVersion >> 24) << 2;
        const auto minor = (properties.properties.driverVersion >> 12) & 0xFFFU;
        const auto vendor = properties.properties.vendorID;
        const auto patch_status = adrenotools_get_bcn_type(major, minor, vendor);
        const int api_level = android_get_device_api_level();

        // Never binary-patch Adreno 8xx (Gen 8 / SM8750 / SM8850) hardware, while allowing Adreno 6xx/7xx on 842.x drivers
        bool should_patch_bcn = (api_level >= 28) && !is_adreno_8xx;
        if (Settings::values.patch_old_qcom_drivers.GetValue() && !is_adreno_8xx) {
            should_patch_bcn = true;
        }

        if (patch_status == ADRENOTOOLS_BCN_PATCH) {
            if (should_patch_bcn) {
                LOG_INFO(Render_Vulkan,
                    "Patching Adreno driver to support BCn texture formats "
                    "(Android API {}, Driver {}.{})", api_level, major, minor);
                if (adrenotools_patch_bcn(
                        reinterpret_cast<void*>(dld.vkGetPhysicalDeviceFormatProperties))) {
                    OverrideBcnFormats(format_properties);
                } else {
                    LOG_ERROR(Render_Vulkan, "BCn patch failed! Driver code may now crash");
                }
            } else {
                LOG_WARNING(Render_Vulkan,
                    "BCn texture patching skipped for stability (Android API {} < 28). "
                    "Driver version {}.{} would support patching, but may crash on older Android.",
                    api_level, major, minor);
            }
        } else if (patch_status == ADRENOTOOLS_BCN_BLOB) {
            LOG_INFO(Render_Vulkan, "Adreno driver supports BCn textures natively (no patch needed)");
        } else {
            LOG_INFO(Render_Vulkan,
                "Adreno driver does not support BCn texture patching (Android API {}, Driver {}.{})",
                api_level, major, minor);
        }

        // On Adreno 8xx or driver major >= 800 where patching is skipped, verify native BCn format support
        if (is_adreno_8xx || major >= 800) {
            bool bcn_sampling_supported = true;
            static constexpr std::array bcn_check_formats{
                VK_FORMAT_BC1_RGBA_UNORM_BLOCK,
                VK_FORMAT_BC1_RGBA_SRGB_BLOCK,
                VK_FORMAT_BC2_UNORM_BLOCK,
                VK_FORMAT_BC3_UNORM_BLOCK,
                VK_FORMAT_BC7_UNORM_BLOCK,
            };
            for (const auto format : bcn_check_formats) {
                const auto it = format_properties.find(format);
                if (it == format_properties.end() ||
                    (it->second.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) == 0) {
                    bcn_sampling_supported = false;
                    break;
                }
            }
            if (bcn_sampling_supported) {
                LOG_INFO(Render_Vulkan, "Adreno 8xx: Native BCn texture sampling verified via format properties");
                features.features.textureCompressionBC = true;
            } else {
                LOG_INFO(Render_Vulkan, "Adreno 8xx: Native BCn sampling not supported; falling back to compute BCn decode");
                features.features.textureCompressionBC = false;
            }
        }
#endif
    }

    if (is_nvidia) {
        const auto arch = GetNvidiaArch();
        if (arch >= NvidiaArchitecture::Arch_AmpereOrNewer) {
            LOG_WARNING(Render_Vulkan, "Ampere and newer have broken float16 math");
            features.shader_float16_int8.shaderFloat16 = false;
        }

        // Use hardware depth/stencil blits instead when available
        if (!extensions.shader_stencil_export) {
            LOG_INFO(Render_Vulkan,
                     "NVIDIA: VK_EXT_shader_stencil_export not supported, using hardware blits "
                     "for depth/stencil operations");
            LOG_INFO(Render_Vulkan, "  D24S8 hardware blit support: {}",
                     is_blit_depth24_stencil8_supported);
            LOG_INFO(Render_Vulkan, "  D32S8 hardware blit support: {}",
                     is_blit_depth32_stencil8_supported);

            if (!is_blit_depth24_stencil8_supported && !is_blit_depth32_stencil8_supported) {
                LOG_WARNING(Render_Vulkan,
                            "NVIDIA: Neither shader export nor hardware blits available for "
                            "depth/stencil. Performance may be degraded.");
            }
        }
    }

    sets_per_pool = 256;
    if (is_mali) {
        // Mali drivers have strict descriptor pool memory constraints; lower to 64 sets per pool
        sets_per_pool = 64;
    } else if (is_xclipse) {
        // Samsung Xclipse RDNA mobile drivers prefer 128 sets per pool
        sets_per_pool = 128;
    } else if (is_amd_driver || is_nvidia) {
        // AMD/NVIDIA drivers benefit from a higher amount of Sets per Pool in heavy titles.
        sets_per_pool = 512;

        if (is_amd_driver) {
            const bool amd_lacks_fp16 = !features.shader_float16_int8.shaderFloat16;
            // Disable VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT on AMD GCN4 and lower as it is broken.
            if (amd_lacks_fp16) {
                LOG_WARNING(Render_Vulkan,
                            "AMD GCN4 and earlier have broken VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT");
                has_broken_cube_compatibility = true;
            } else {
                // AMD drivers (2026+) have broken float16 math on DKCR / Switch 2 HDR bloom
                LOG_WARNING(Render_Vulkan, "AMD drivers (2026+) have broken float16 math");
                features.shader_float16_int8.shaderFloat16 = false;
            }
            if (extensions.sampler_filter_minmax && amd_lacks_fp16) {
                LOG_WARNING(Render_Vulkan,
                            "AMD GCN4 and earlier have broken VK_EXT_sampler_filter_minmax");
                RemoveExtension(extensions.sampler_filter_minmax,
                                VK_EXT_SAMPLER_FILTER_MINMAX_EXTENSION_NAME);
            }
        }
    }

    if (features.shader_float16_int8.shaderFloat16 && is_intel_windows) {
        // Intel's compiler crashes when using fp16 on Astral Chain, disable it for the time being.
        LOG_WARNING(Render_Vulkan, "Intel has broken float16 math");
        features.shader_float16_int8.shaderFloat16 = false;
    }
    const bool is_mali_valhall = IsMaliValhallOrNewer();
    if (features.shader_float16_int8.shaderFloat16 &&
        ((is_turnip && Settings::values.fix_bloom_effects.GetValue()) ||
         (!is_turnip && (is_adreno_5xx || (is_mali && !is_mali_valhall) || is_powervr ||
                         is_qualcomm || is_adreno_8xx || is_adreno_x1 || is_xclipse)))) {
        LOG_WARNING(Render_Vulkan, "Mobile GPU auto-optimization: Disabling shaderFloat16 to prevent FP16 lighting and post-process artifacts");
        features.shader_float16_int8.shaderFloat16 = false;
    } else if (is_mali_valhall && features.shader_float16_int8.shaderFloat16) {
        LOG_INFO(Render_Vulkan,
                 "Mali Valhall/5th-Gen GPU detected ('{}'): keeping native shaderFloat16 enabled",
                 properties.properties.deviceName);
    }

    if (is_intel_windows) {
        LOG_WARNING(Render_Vulkan,
                    "Intel proprietary drivers do not support MSAA->MSAA image blits. "
                    "MSAA scaling will use 3D helpers. MSAA resolves work normally.");
        cant_blit_msaa = true;
    }

    has_broken_compute =
        CheckBrokenCompute(properties.driver.driverID, properties.properties.driverVersion) &&
        !Settings::values.enable_compute_pipelines.GetValue();

    if (is_mvk) {
        LOG_WARNING(Render_Vulkan,
                    "MVK driver breaks when using more than 16 vertex attributes/bindings");
        properties.properties.limits.maxVertexInputAttributes =
            (std::min)(properties.properties.limits.maxVertexInputAttributes, 16U);
        properties.properties.limits.maxVertexInputBindings =
            (std::min)(properties.properties.limits.maxVertexInputBindings, 16U);
    }

    if (is_turnip || is_qualcomm) {
        LOG_INFO(Render_Vulkan, "Driver requires higher-than-reported binding limits");
        properties.properties.limits.maxVertexInputBindings = 32;
    }

    // Adreno 6xx/7xx/8xx detection already performed above

    // Enforce 64-byte UBO/SSBO alignment floor for proprietary Adreno 8xx, Adreno X1, and ARM Mali
    if ((!is_turnip && is_adreno_8xx) || is_adreno_x1 || (!is_turnip && is_mali)) {
        properties.properties.limits.minUniformBufferOffsetAlignment =
            (std::max)(properties.properties.limits.minUniformBufferOffsetAlignment, VkDeviceSize{64});
        properties.properties.limits.minStorageBufferOffsetAlignment =
            (std::max)(properties.properties.limits.minStorageBufferOffsetAlignment, VkDeviceSize{64});
    }

    // ARM Mali compute shared memory clamp to prevent vkCreateComputePipelines crash on 32KB hardware limits.
    // Issue #118: Respect bcn_patching_mode (Auto preserves driver BC1-BC7 on malisx2 and Mesa PanVK).
    if (is_mali) {
        properties.properties.limits.maxComputeSharedMemorySize =
            (std::min)(properties.properties.limits.maxComputeSharedMemorySize, 32768U);
    }
    const bool is_panvk = driver_id == VK_DRIVER_ID_MESA_PANVK;
    const auto bcn_mode = Settings::values.bcn_patching_mode.GetValue();
    const bool force_sw_bcn =
        (bcn_mode == Settings::BcnPatchingMode::SoftwareDecode) ||
        (bcn_mode == Settings::BcnPatchingMode::Auto &&
         ((is_mali && !is_malisx2 && !is_panvk) || is_adreno_5xx || is_powervr));
    if (force_sw_bcn) {
        features.features.textureCompressionBC = false;
    }
    if (is_mali || is_panvk || is_adreno_5xx || is_powervr) {
        LOG_INFO(Render_Vulkan,
                 "BCn patching mode={} (panvk={}, malisx2={}): textureCompressionBC={}",
                 static_cast<int>(bcn_mode), is_panvk, is_malisx2,
                 features.features.textureCompressionBC != 0);
    }

    use_etc2_bcn_transcode = false;
    if (!IsOptimalBcnSupported() && IsOptimalEtc2Supported()) {
        constexpr VkFormatFeatureFlags req_etc2 =
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
            VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        use_etc2_bcn_transcode =
            IsFormatSupported(VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK, req_etc2, FormatType::Optimal) &&
            IsFormatSupported(VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK, req_etc2, FormatType::Optimal) &&
            IsFormatSupported(VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK, req_etc2, FormatType::Optimal) &&
            IsFormatSupported(VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK, req_etc2, FormatType::Optimal) &&
            IsFormatSupported(VK_FORMAT_EAC_R11_UNORM_BLOCK, req_etc2, FormatType::Optimal) &&
            IsFormatSupported(VK_FORMAT_EAC_R11_SNORM_BLOCK, req_etc2, FormatType::Optimal) &&
            IsFormatSupported(VK_FORMAT_EAC_R11G11_UNORM_BLOCK, req_etc2, FormatType::Optimal) &&
            IsFormatSupported(VK_FORMAT_EAC_R11G11_SNORM_BLOCK, req_etc2, FormatType::Optimal);
        if (use_etc2_bcn_transcode) {
            LOG_INFO(Render_Vulkan,
                     "Hardware ETC2/EAC BCn transcoding enabled (BC1-BC5 -> ETC2/EAC)");
        }
    }

    const auto dyna_state = Settings::values.dyna_state.GetValue();
    auto effective_dyna_state = dyna_state;

    // B-11: Mobile EDS whitelist - enable up to EDS1 only on verified stable mobile drivers:
    // Mesa Turnip, malisx2, and Qualcomm proprietary on Adreno 7xx with driver >= 512.744.
    // All other mobile GPUs/drivers (Adreno 5xx/6xx/8xx/X1 proprietary, stock Mali, Xclipse, PowerVR)
    // force ExtendedDynamicState::Disabled for hardware pipeline stability.
    const u32 qcom_major = (properties.properties.driverVersion >> 24) << 2;
    const u32 qcom_minor = (properties.properties.driverVersion >> 12) & 0xFFFU;
    const bool is_verified_adreno_7xx_qcom =
        is_qualcomm && is_adreno_7xx && !is_adreno_8xx && !is_adreno_x1 &&
        (qcom_major > 512U || (qcom_major == 512U && qcom_minor >= 744U));
    const bool is_mobile_gpu =
        is_adreno_5xx || is_adreno_6xx || is_adreno_7xx || is_adreno_8xx || is_adreno_x1 ||
        is_qualcomm || is_turnip || is_mali || is_xclipse || is_powervr;
    const bool is_whitelisted_mobile_eds =
        !is_adreno_x1 && (is_turnip || is_malisx2 || is_verified_adreno_7xx_qcom);

    if (is_mobile_gpu && !is_whitelisted_mobile_eds) {
        LOG_INFO(Render_Vulkan,
                 "Mobile GPU / driver not in EDS whitelist (driver={}.{}): ExtendedDynamicState disabled for hardware pipeline stability",
                 qcom_major, qcom_minor);
        effective_dyna_state = Settings::ExtendedDynamicState::Disabled;
    } else if ((is_whitelisted_mobile_eds || is_intel_windows) &&
               effective_dyna_state > Settings::ExtendedDynamicState::EDS1) {
        LOG_INFO(Render_Vulkan,
                 "Whitelisted mobile GPU / Intel Windows GPU auto-optimization: Clamping ExtendedDynamicState to EDS1 to ensure pipeline stability");
        effective_dyna_state = Settings::ExtendedDynamicState::EDS1;
    }

    switch (effective_dyna_state) {
    case Settings::ExtendedDynamicState::Disabled:
        // Level 0: Disable all extended dynamic state extensions
        RemoveExtensionFeature(extensions.extended_dynamic_state, features.extended_dynamic_state,
                              VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME);
        RemoveExtensionFeature(extensions.extended_dynamic_state2, features.extended_dynamic_state2,
                              VK_EXT_EXTENDED_DYNAMIC_STATE_2_EXTENSION_NAME);
        RemoveExtensionFeature(extensions.extended_dynamic_state3, features.extended_dynamic_state3,
                              VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME);
        dynamic_state3_blending = false;
        dynamic_state3_enables = false;
        break;
    case Settings::ExtendedDynamicState::EDS1:
        // Level 1: Enable EDS1, disable EDS2 and EDS3
        RemoveExtensionFeature(extensions.extended_dynamic_state2, features.extended_dynamic_state2,
                              VK_EXT_EXTENDED_DYNAMIC_STATE_2_EXTENSION_NAME);
        RemoveExtensionFeature(extensions.extended_dynamic_state3, features.extended_dynamic_state3,
                              VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME);
        dynamic_state3_blending = false;
        dynamic_state3_enables = false;
        break;
    case Settings::ExtendedDynamicState::EDS2:
        // Level 2: Enable EDS1 + EDS2, disable EDS3
        RemoveExtensionFeature(extensions.extended_dynamic_state3, features.extended_dynamic_state3,
                              VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME);
        dynamic_state3_blending = false;
        dynamic_state3_enables = false;
        break;
    case Settings::ExtendedDynamicState::EDS3:
    default:
        // Level 3: Enable all (EDS1 + EDS2 + EDS3)
        break;
    }

    // VK_EXT_vertex_input_dynamic_state - auto-enable for Switch 2 on supported GPUs, broken on Adreno 5xx/6xx/8xx/X1, Qualcomm proprietary, Mali, Xclipse, PowerVR
    const bool enable_vids =
        Settings::values.vertex_input_dynamic_state.GetValue() ||
        Settings::IsCurrentProgramSwitch2();
    if (!enable_vids || is_adreno_5xx || is_adreno_6xx || is_adreno_8xx || is_adreno_x1 || is_qualcomm || is_mali || is_xclipse || is_powervr) {
        RemoveExtensionFeature(extensions.vertex_input_dynamic_state, features.vertex_input_dynamic_state, VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME);
    }

    if (!is_turnip && (is_adreno_8xx || is_qualcomm)) {
        RemoveExtensionFeature(extensions.depth_clip_enable, features.depth_clip_enable,
                               VK_EXT_DEPTH_CLIP_ENABLE_EXTENSION_NAME);
    }

    LOG_INFO(Render_Vulkan,
             "STORM GPU Matrix Profile: vendor={:#06x} ({}) device='{}' driverID={} driverVer={:#x} "
             "driverInfo='{}' [malisx2={}, MSAA={}, EDS={}, VIDS={}, XFB={}, BCn={}, ASTC={}, FP16={}]",
             properties.properties.vendorID, GetDriverName(),
             properties.properties.deviceName, static_cast<u32>(properties.driver.driverID),
             properties.properties.driverVersion,
             properties.driver.driverInfo,
             is_malisx2,
             IsMsaaSupported(),
             effective_dyna_state > Settings::ExtendedDynamicState::Disabled,
             extensions.vertex_input_dynamic_state,
             extensions.transform_feedback,
             IsOptimalBcnSupported(),
             is_optimal_astc_supported,
             features.shader_float16_int8.shaderFloat16);

    // Descriptors feature list
    {
        auto& descriptor_indexing = features.descriptor_indexing;
        descriptor_indexing.shaderInputAttachmentArrayDynamicIndexing = false;
        descriptor_indexing.shaderUniformTexelBufferArrayDynamicIndexing = false;
        descriptor_indexing.shaderStorageTexelBufferArrayDynamicIndexing = false;
        descriptor_indexing.shaderUniformBufferArrayNonUniformIndexing = false;
        descriptor_indexing.shaderStorageBufferArrayNonUniformIndexing = false;
        descriptor_indexing.shaderInputAttachmentArrayNonUniformIndexing = false;
        descriptor_indexing.descriptorBindingUniformBufferUpdateAfterBind = false;
        descriptor_indexing.descriptorBindingSampledImageUpdateAfterBind = false;
        descriptor_indexing.descriptorBindingStorageImageUpdateAfterBind = false;
        descriptor_indexing.descriptorBindingStorageBufferUpdateAfterBind = false;
        descriptor_indexing.descriptorBindingUniformTexelBufferUpdateAfterBind = false;
        descriptor_indexing.descriptorBindingStorageTexelBufferUpdateAfterBind = false;
        descriptor_indexing.descriptorBindingUpdateUnusedWhilePending = false;
        descriptor_indexing.descriptorBindingVariableDescriptorCount = false;
        descriptor_indexing.runtimeDescriptorArray = false;
    }

    // VK_EXT_descriptor_buffer requires VK_KHR_buffer_device_address
    if (extensions.descriptor_buffer && !features.buffer_device_address.bufferDeviceAddress) {
        LOG_WARNING(Render_Vulkan, "Descriptor buffer needs buffer device address, disabling.");
        RemoveExtensionFeature(extensions.descriptor_buffer, features.descriptor_buffer,
                               VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME);
    }
    if (!extensions.descriptor_buffer && !extensions.acceleration_structure) {
        RemoveExtensionFeature(extensions.buffer_device_address, features.buffer_device_address,
                               VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME);
    }

#if defined(__ANDROID__)
    std::string vkinit_marker_path;
    if (const char* driver_dir = std::getenv("STORM_DRIVER_DIR");
        driver_dir != nullptr && *driver_dir != '\0') {
        vkinit_marker_path = std::string(driver_dir);
        if (!vkinit_marker_path.empty() && vkinit_marker_path.back() != '/') {
            vkinit_marker_path.push_back('/');
        }
        vkinit_marker_path += ".driver_inflight_vkinit";
        if (std::ofstream f{vkinit_marker_path, std::ios::binary | std::ios::trunc}; f.is_open()) {
            f << "vkCreateDevice\n";
            f.flush();
        }
    }
#endif

    try {
        logical = vk::Device::Create(physical, queue_cis, ExtensionListForVulkan(loaded_extensions), first_next, dld);
    } catch (const vk::Exception& err) {
        if (err.GetResult() != VK_ERROR_EXTENSION_NOT_PRESENT &&
            err.GetResult() != VK_ERROR_FEATURE_NOT_PRESENT &&
            err.GetResult() != VK_ERROR_INITIALIZATION_FAILED) {
            throw;
        }
#include "video_core/vulkan_common/vulkan_device_retry.inl"
    }
    if (!extensions.synchronization2) {
        // Prevent vkCmdPipelineBarrier2 / vkQueueSubmit2 calls when synchronization2 feature is disabled (e.g. Mali proprietary drivers)
        dld.vkCmdPipelineBarrier2 = nullptr;
        dld.vkQueueSubmit2 = nullptr;
    }
    if (dld.vkGetDeviceProcAddr) {
        const auto get_proc = [&](const char* name) { return dld.vkGetDeviceProcAddr(*logical, name); };
        if (extensions.mesh_shader) {
            cmd_draw_mesh_tasks_indirect = reinterpret_cast<PFN_vkCmdDrawMeshTasksIndirectEXT>(get_proc("vkCmdDrawMeshTasksIndirectEXT"));
            cmd_draw_mesh_tasks_indirect_count = reinterpret_cast<PFN_vkCmdDrawMeshTasksIndirectCountEXT>(get_proc("vkCmdDrawMeshTasksIndirectCountEXT"));
        }
        if (extensions.fragment_shading_rate) {
            cmd_set_fragment_shading_rate = reinterpret_cast<PFN_vkCmdSetFragmentShadingRateKHR>(get_proc("vkCmdSetFragmentShadingRateKHR"));
        }
        if (extensions.hdr_metadata) {
            set_hdr_metadata = reinterpret_cast<PFN_vkSetHdrMetadataEXT>(get_proc("vkSetHdrMetadataEXT"));
        }
    }

    graphics_queue = logical.GetQueue(graphics_family);
    present_queue = logical.GetQueue(present_family);
    transfer_queue = (transfer_family == graphics_family) ? graphics_queue
                                                          : logical.GetQueue(transfer_family);
    compute_queue = (compute_family == graphics_family) ? graphics_queue
                                                        : logical.GetQueue(compute_family);

    VmaVulkanFunctions functions{};
    functions.vkGetInstanceProcAddr = dld.vkGetInstanceProcAddr;
    functions.vkGetDeviceProcAddr = dld.vkGetDeviceProcAddr;

    VmaAllocatorCreateFlags flags = 0;
    if (extensions.memory_budget) {
        flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;
    }
    if (extensions.buffer_device_address) {
        flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
    }
#ifdef __ANDROID__
    const u64 host_ram_vma = Common::GetMemInfo().TotalPhysicalMemory;
    is_low_ram_android = host_ram_vma > 0 && host_ram_vma <= (4608ULL * 1024ULL * 1024ULL);
    const bool is_mid_ram_android = host_ram_vma > 0 && host_ram_vma <= (6656ULL * 1024ULL * 1024ULL);
    const VkDeviceSize large_heap_block_size =
        is_low_ram_android ? (4u * 1024u * 1024u)
                           : (is_mid_ram_android ? (8u * 1024u * 1024u) : (16u * 1024u * 1024u));
#else
    is_low_ram_android = false;
    const VkDeviceSize large_heap_block_size =
        is_integrated ? (64u * 1024u * 1024u) : (256u * 1024u * 1024u);
#endif
    const VmaAllocatorCreateInfo allocator_info{
            .flags = flags,
            .physicalDevice = physical,
            .device = *logical,
            .preferredLargeHeapBlockSize = large_heap_block_size,
            .pAllocationCallbacks = nullptr,
            .pDeviceMemoryCallbacks = nullptr,
            .pHeapSizeLimit = nullptr,
            .pVulkanFunctions = &functions,
            .instance = instance,
            .vulkanApiVersion = ApiVersion(),
            .pTypeExternalMemoryHandleTypes = nullptr,
    };

    vk::Check(vmaCreateAllocator(&allocator_info, &allocator));

    owns_static_pipeline_cache = surface != VkSurfaceKHR{};
    LoadStaticPipelineCache();

#if defined(__ANDROID__)
    if (!vkinit_marker_path.empty()) {
        std::error_code ec;
        std::filesystem::remove(vkinit_marker_path, ec);
    }
#endif

    // Initialize GPU logging if enabled
    InitializeGPULogging();
}

Device::~Device() {
    SaveStaticPipelineCache();
    ShutdownGPULogging();
    vmaDestroyAllocator(allocator);
}

void Device::LoadStaticPipelineCache() {
    const auto create = [this](size_t size, const void* data) {
        static_pipeline_cache = logical.CreatePipelineCache({
            .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .initialDataSize = size,
            .pInitialData = data,
        });
    };
    if (!owns_static_pipeline_cache) {
        create(0, nullptr);
        return;
    }
    const auto filename = StaticPipelineCacheFilename();
    if (filename.empty()) {
        create(0, nullptr);
        return;
    }
    std::vector<char> data;
    try {
        std::ifstream file(filename, std::ios::binary | std::ios::ate);
        if (!file.is_open()) {
            create(0, nullptr);
            return;
        }
        file.exceptions(std::ifstream::failbit | std::ifstream::badbit);
        const size_t total = static_cast<size_t>(file.tellg());
        file.seekg(0, std::ios::beg);
        std::array<char, 8> magic{};
        u32 version{};
        StaticCacheFingerprint fp{};
        constexpr size_t prefix_size = magic.size() + sizeof(version) + sizeof(fp);
        if (total < prefix_size + sizeof(VkPipelineCacheHeaderVersionOne)) {
            file.close();
            Common::FS::RemoveFile(filename);
            create(0, nullptr);
            return;
        }
        file.read(magic.data(), magic.size())
            .read(reinterpret_cast<char*>(&version), sizeof(version))
            .read(reinterpret_cast<char*>(&fp), sizeof(fp));
        const bool fingerprint_matches =
            fp.vendor_id == properties.properties.vendorID &&
            fp.device_id == properties.properties.deviceID &&
            fp.driver_version == properties.properties.driverVersion &&
            std::memcmp(fp.uuid.data(), properties.properties.pipelineCacheUUID, VK_UUID_SIZE) == 0;
        if (magic != STATIC_CACHE_MAGIC_NUMBER || version != STATIC_CACHE_VERSION ||
            !fingerprint_matches) {
            file.close();
            Common::FS::RemoveFile(filename);
            create(0, nullptr);
            return;
        }
        data.resize(total - prefix_size);
        file.read(data.data(), static_cast<std::streamsize>(data.size()));
        if (data.size() < sizeof(VkPipelineCacheHeaderVersionOne)) {
            file.close();
            Common::FS::RemoveFile(filename);
            create(0, nullptr);
            return;
        }
        VkPipelineCacheHeaderVersionOne vk_hdr{};
        std::memcpy(&vk_hdr, data.data(), sizeof(vk_hdr));
        const bool vk_hdr_valid =
            vk_hdr.headerSize >= sizeof(VkPipelineCacheHeaderVersionOne) &&
            vk_hdr.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
            vk_hdr.vendorID == properties.properties.vendorID &&
            vk_hdr.deviceID == properties.properties.deviceID &&
            std::memcmp(vk_hdr.pipelineCacheUUID, properties.properties.pipelineCacheUUID,
                        VK_UUID_SIZE) == 0;
        if (!vk_hdr_valid) {
            file.close();
            Common::FS::RemoveFile(filename);
            create(0, nullptr);
            return;
        }
    } catch (const std::ios_base::failure&) {
        Common::FS::RemoveFile(filename);
        create(0, nullptr);
        return;
    }
    create(data.size(), data.empty() ? nullptr : data.data());
}

void Device::SaveStaticPipelineCache() const {
    if (!owns_static_pipeline_cache || !static_pipeline_cache) {
        return;
    }
    const auto filename = StaticPipelineCacheFilename();
    if (filename.empty()) {
        return;
    }
    size_t size = 0;
    std::vector<char> data;
    static_pipeline_cache.Read(&size, nullptr);
    if (size < sizeof(VkPipelineCacheHeaderVersionOne)) {
        return;
    }
    data.resize(size);
    static_pipeline_cache.Read(&size, data.data());
    if (size < sizeof(VkPipelineCacheHeaderVersionOne)) {
        return;
    }
    VkPipelineCacheHeaderVersionOne vk_hdr{};
    std::memcpy(&vk_hdr, data.data(), sizeof(vk_hdr));
    if (vk_hdr.headerVersion != VK_PIPELINE_CACHE_HEADER_VERSION_ONE ||
        vk_hdr.vendorID != properties.properties.vendorID ||
        vk_hdr.deviceID != properties.properties.deviceID) {
        return;
    }
    StaticCacheFingerprint fp{};
    fp.vendor_id = properties.properties.vendorID;
    fp.device_id = properties.properties.deviceID;
    fp.driver_version = properties.properties.driverVersion;
    std::memcpy(fp.uuid.data(), properties.properties.pipelineCacheUUID, VK_UUID_SIZE);
    auto tmp_filename = filename;
    tmp_filename += ".tmp";
    try {
        {
            std::ofstream file(tmp_filename, std::ios::binary | std::ios::trunc);
            file.exceptions(std::ofstream::failbit);
            if (!file.is_open()) {
                return;
            }
            file.write(STATIC_CACHE_MAGIC_NUMBER.data(), STATIC_CACHE_MAGIC_NUMBER.size())
                .write(reinterpret_cast<const char*>(&STATIC_CACHE_VERSION),
                       sizeof(STATIC_CACHE_VERSION))
                .write(reinterpret_cast<const char*>(&fp), sizeof(fp))
                .write(data.data(), static_cast<std::streamsize>(size));
            file.flush();
        }
        std::error_code ec;
        std::filesystem::rename(tmp_filename, filename, ec);
        if (ec) {
            Common::FS::RemoveFile(tmp_filename);
        }
    } catch (const std::ios_base::failure&) {
        Common::FS::RemoveFile(tmp_filename);
    }
}

VkFormat Device::GetSupportedFormat(VkFormat wanted_format, VkFormatFeatureFlags wanted_usage,
                                    FormatType format_type) const {
    if (IsFormatSupported(wanted_format, wanted_usage, format_type)) {
        return wanted_format;
    }
    // The wanted format is not supported by hardware, search for alternatives
    const VkFormat* alternatives = GetFormatAlternatives(wanted_format);
    if (alternatives == nullptr) {
        LOG_ERROR(Render_Vulkan,
                  "Format={} with usage={} and type={} has no defined alternatives and host "
                  "hardware does not support it",
                  wanted_format, wanted_usage, format_type);
        return wanted_format;
    }

    std::size_t i = 0;
    for (VkFormat alternative = *alternatives; alternative; alternative = alternatives[++i]) {
        if (!IsFormatSupported(alternative, wanted_usage, format_type)) {
            continue;
        }
        LOG_DEBUG(Render_Vulkan,
                  "Emulating format={} with alternative format={} with usage={} and type={}",
                  wanted_format, alternative, wanted_usage, format_type);
        return alternative;
    }

    // No alternatives found, panic
    LOG_ERROR(Render_Vulkan,
              "Format={} with usage={} and type={} is not supported by the host hardware and "
              "doesn't support any of the alternatives",
              wanted_format, wanted_usage, format_type);
    return wanted_format;
}

void Device::ReportLoss(std::string_view source) const {
    is_lost.store(true, std::memory_order_release);
    if (source.empty()) {
        LOG_CRITICAL(Render_Vulkan, "Device loss occurred!");
    } else {
        LOG_CRITICAL(Render_Vulkan, "Device loss occurred! Source: {}", source);
    }

    if (nsight_aftermath_tracker) {
        // Wait for the log to flush and for Nsight Aftermath to dump the results
        std::this_thread::sleep_for(std::chrono::seconds{15});
    } else {
        std::this_thread::sleep_for(std::chrono::milliseconds{200});
    }
}

void Device::SaveShader(std::span<const u32> spirv) const {
    if (nsight_aftermath_tracker) {
        nsight_aftermath_tracker->SaveShader(spirv);
    }
}

bool Device::ComputeIsOptimalAstcSupported() const {
    static constexpr std::array<VkFormat, 28> astc_formats = {
        VK_FORMAT_ASTC_4x4_UNORM_BLOCK,   VK_FORMAT_ASTC_4x4_SRGB_BLOCK,
        VK_FORMAT_ASTC_5x4_UNORM_BLOCK,   VK_FORMAT_ASTC_5x4_SRGB_BLOCK,
        VK_FORMAT_ASTC_5x5_UNORM_BLOCK,   VK_FORMAT_ASTC_5x5_SRGB_BLOCK,
        VK_FORMAT_ASTC_6x5_UNORM_BLOCK,   VK_FORMAT_ASTC_6x5_SRGB_BLOCK,
        VK_FORMAT_ASTC_6x6_UNORM_BLOCK,   VK_FORMAT_ASTC_6x6_SRGB_BLOCK,
        VK_FORMAT_ASTC_8x5_UNORM_BLOCK,   VK_FORMAT_ASTC_8x5_SRGB_BLOCK,
        VK_FORMAT_ASTC_8x6_UNORM_BLOCK,   VK_FORMAT_ASTC_8x6_SRGB_BLOCK,
        VK_FORMAT_ASTC_8x8_UNORM_BLOCK,   VK_FORMAT_ASTC_8x8_SRGB_BLOCK,
        VK_FORMAT_ASTC_10x5_UNORM_BLOCK,  VK_FORMAT_ASTC_10x5_SRGB_BLOCK,
        VK_FORMAT_ASTC_10x6_UNORM_BLOCK,  VK_FORMAT_ASTC_10x6_SRGB_BLOCK,
        VK_FORMAT_ASTC_10x8_UNORM_BLOCK,  VK_FORMAT_ASTC_10x8_SRGB_BLOCK,
        VK_FORMAT_ASTC_10x10_UNORM_BLOCK, VK_FORMAT_ASTC_10x10_SRGB_BLOCK,
        VK_FORMAT_ASTC_12x10_UNORM_BLOCK, VK_FORMAT_ASTC_12x10_SRGB_BLOCK,
        VK_FORMAT_ASTC_12x12_UNORM_BLOCK, VK_FORMAT_ASTC_12x12_SRGB_BLOCK,
    };
    if (!features.features.textureCompressionASTC_LDR) {
        return false;
    }
    const VkFormatFeatureFlags format_feature_usage{
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
        VK_FORMAT_FEATURE_TRANSFER_DST_BIT};
    for (const auto format : astc_formats) {
        const auto it = format_properties.find(format);
        const auto physical_format_properties =
            it != format_properties.end() ? it->second : physical.GetFormatProperties(format);
        if ((physical_format_properties.optimalTilingFeatures & format_feature_usage) !=
            format_feature_usage) {
            return false;
        }
    }
    return true;
}

bool Device::TestDepthStencilBlits(VkFormat format) const {
    static constexpr VkFormatFeatureFlags required_features =
        VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    const auto test_features = [](VkFormatProperties props) {
        return (props.optimalTilingFeatures & required_features) == required_features;
    };
    const auto it = format_properties.find(format);
    if (it == format_properties.end()) {
        return false;
    }
    return test_features(it->second);
}

bool Device::IsFormatSupported(VkFormat wanted_format, VkFormatFeatureFlags wanted_usage,
                               FormatType format_type) const {
    const auto it = format_properties.find(wanted_format);
    if (it == format_properties.end()) {
        LOG_DEBUG(Render_Vulkan, "Unimplemented format query={}", wanted_format);
        return false;
    }
    const auto supported_usage = GetFormatFeatures(it->second, format_type);
    return (supported_usage & wanted_usage) == wanted_usage;
}

std::string Device::GetDriverName() const {
    return vk::GetDriverName(properties.driver);
}

bool Device::ShouldBoostClocks() const {
    const bool is_debugging = this->HasDebuggingToolAttached();
    return !is_debugging;
}

bool Device::HasTimelineSemaphore() const {
    if (GetDriverID() == VK_DRIVER_ID_MESA_TURNIP) {
        return false;
    }
    return features.timeline_semaphore.timelineSemaphore;
}

bool Device::MustEmulateBGR565() const {
    return Settings::values.emulate_bgr565.GetValue();
}

bool Device::GetSuitability(bool requires_swapchain) {
    // Assume we will be suitable.
    bool suitable = true;

    // Configure properties.
    VkPhysicalDeviceVulkan12Features features_1_2{};
    VkPhysicalDeviceVulkan13Features features_1_3{};

    // Configure properties.
    properties.properties = physical.GetProperties();
#ifdef _WIN32
    if (std::string_view(properties.properties.deviceName).find("Graphics Device") != std::string_view::npos ||
        properties.properties.deviceName[0] == '\0') {
        const std::string marketing_name = GetGpuMarketingName(properties.properties.vendorID, properties.properties.deviceID);
        if (!marketing_name.empty()) {
            strncpy_s(properties.properties.deviceName, marketing_name.c_str(), sizeof(properties.properties.deviceName) - 1);
        }
    }
#endif

    // Set instance version.
    instance_version = properties.properties.apiVersion;

    // Minimum of API version 1.1 is required. Return unsuitable gracefully on legacy Android 8.x.
    if (instance_version < VK_API_VERSION_1_1) {
        LOG_ERROR(Render_Vulkan,
                  "Physical device Vulkan API version {}.{}.{} is below required 1.1.0",
                  VK_VERSION_MAJOR(instance_version), VK_VERSION_MINOR(instance_version),
                  VK_VERSION_PATCH(instance_version));
        return false;
    }

    // Get available extensions.
    auto extension_properties = physical.EnumerateDeviceExtensionProperties();

    // Get the set of supported extensions.
    supported_extensions.clear();
    for (const VkExtensionProperties& property : extension_properties) {
        supported_extensions.insert(property.extensionName);
    }

    // Generate list of extensions to load.
    loaded_extensions.clear();

#define EXTENSION(prefix, macro_name, var_name)                                                    \
    if (supported_extensions.contains(VK_##prefix##_##macro_name##_EXTENSION_NAME)) {              \
            loaded_extensions.insert(VK_##prefix##_##macro_name##_EXTENSION_NAME);                     \
            extensions.var_name = true;                                                                \
    }
#define FEATURE_EXTENSION(prefix, struct_name, macro_name, var_name)                               \
    if (supported_extensions.contains(VK_##prefix##_##macro_name##_EXTENSION_NAME)) {              \
            loaded_extensions.insert(VK_##prefix##_##macro_name##_EXTENSION_NAME);                     \
            extensions.var_name = true;                                                                \
    }

    if (instance_version < VK_API_VERSION_1_2) {
        FOR_EACH_VK_FEATURE_1_2(FEATURE_EXTENSION);
    }
    if (instance_version < VK_API_VERSION_1_3) {
        FOR_EACH_VK_FEATURE_1_3(FEATURE_EXTENSION);
    }

    FOR_EACH_VK_FEATURE_EXT(FEATURE_EXTENSION);
    FOR_EACH_VK_EXTENSION(EXTENSION);
#ifdef VK_GOOGLE_display_timing
    if (extensions.swapchain) { EXTENSION(GOOGLE, DISPLAY_TIMING, google_display_timing); }
#endif
#ifdef VK_KHR_SHADER_BFLOAT16_EXTENSION_NAME
    EXTENSION(KHR, SHADER_BFLOAT16, shader_bfloat16);
#endif
#ifdef VK_EXT_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME
    if (extensions.swapchain) { EXTENSION(EXT, PRESENT_MODE_FIFO_LATEST_READY, present_mode_fifo_latest_ready); }
#endif
#ifdef VK_KHR_PRESENT_WAIT_EXTENSION_NAME
    if (extensions.swapchain) { EXTENSION(KHR, PRESENT_WAIT, present_wait); }
#endif
    const bool allow_vulkan_video = Settings::values.use_vulkan_video_decode.GetValue() &&
                                    (instance_version >= VK_API_VERSION_1_3 || extensions.synchronization2);
#ifdef VK_KHR_VIDEO_QUEUE_EXTENSION_NAME
    if (allow_vulkan_video) { EXTENSION(KHR, VIDEO_QUEUE, video_queue); }
#endif
#ifdef VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME
    if (extensions.video_queue) { EXTENSION(KHR, VIDEO_DECODE_QUEUE, video_decode_queue); }
#endif
#ifdef VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME
    if (extensions.video_decode_queue) { EXTENSION(KHR, VIDEO_DECODE_H264, video_decode_h264); }
#endif
#ifdef VK_KHR_VIDEO_DECODE_H265_EXTENSION_NAME
    if (extensions.video_decode_queue) { EXTENSION(KHR, VIDEO_DECODE_H265, video_decode_h265); }
#endif
#ifdef VK_KHR_VIDEO_DECODE_VP9_EXTENSION_NAME
    if (extensions.video_decode_queue) { EXTENSION(KHR, VIDEO_DECODE_VP9, video_decode_vp9); }
#endif
    if (supported_extensions.contains(VK_KHR_ROBUSTNESS_2_EXTENSION_NAME)) {
        loaded_extensions.erase(VK_EXT_ROBUSTNESS_2_EXTENSION_NAME);
        loaded_extensions.insert(VK_KHR_ROBUSTNESS_2_EXTENSION_NAME);
        extensions.robustness_2 = true;
    } else if (supported_extensions.contains(VK_EXT_ROBUSTNESS_2_EXTENSION_NAME)) {
        loaded_extensions.insert(VK_EXT_ROBUSTNESS_2_EXTENSION_NAME);
        extensions.robustness_2 = true;
    } else {
        extensions.robustness_2 = false;
    }
#undef FEATURE_EXTENSION
#undef EXTENSION
#define CHECK_EXTENSION(extension_name)                                                            \
    if (!loaded_extensions.contains(extension_name)) {                                             \
        LOG_ERROR(Render_Vulkan, "Missing required extension {}", extension_name); suitable = false; }
#define LOG_EXTENSION(extension_name)                                                              \
    if (!loaded_extensions.contains(extension_name)) {                                             \
        LOG_INFO(Render_Vulkan, "Device doesn't support extension {}", extension_name); }
    FOR_EACH_VK_RECOMMENDED_EXTENSION(LOG_EXTENSION);
    FOR_EACH_VK_MANDATORY_EXTENSION(CHECK_EXTENSION);
    if (requires_swapchain) { CHECK_EXTENSION(VK_KHR_SWAPCHAIN_EXTENSION_NAME); }
    if (instance_version < VK_API_VERSION_1_2) { CHECK_EXTENSION(VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME); }
#undef LOG_EXTENSION
#undef CHECK_EXTENSION

    // Generate the linked list of features to test.
    features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;

    // Set next pointer.
    void** next = &features2.pNext;

    // Vulkan 1.2 and 1.3 features
    if (instance_version >= VK_API_VERSION_1_2) {
        features_1_2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        features_1_3.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;

        features_1_2.pNext = &features_1_3;

        *next = &features_1_2;
    }

// Test all features we know about. If the feature is not available in core at our
// current API version, and was not enabled by an extension, skip testing the feature.
// We set the structure sType explicitly here as it is zeroed by the constructor.
#define FEATURE(prefix, struct_name, macro_name, var_name)                                         \
    features.var_name.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_##macro_name##_FEATURES;           \
        SetNext(next, features.var_name);

#define EXT_FEATURE(prefix, struct_name, macro_name, var_name)                                     \
    if (extensions.var_name) {                                                                     \
            features.var_name.sType =                                                                  \
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_##macro_name##_FEATURES_##prefix;                    \
            SetNext(next, features.var_name);                                                          \
    }

    FOR_EACH_VK_FEATURE_1_1(FEATURE);
    FOR_EACH_VK_FEATURE_EXT(EXT_FEATURE);
    if (instance_version >= VK_API_VERSION_1_2) {
        FOR_EACH_VK_FEATURE_1_2(FEATURE);
    } else {
        FOR_EACH_VK_FEATURE_1_2(EXT_FEATURE);
    }
    if (instance_version >= VK_API_VERSION_1_3) {
        FOR_EACH_VK_FEATURE_1_3(FEATURE);
    } else {
        FOR_EACH_VK_FEATURE_1_3(EXT_FEATURE);
    }

#ifdef VK_KHR_SHADER_BFLOAT16_EXTENSION_NAME
    EXT_FEATURE(KHR, ShaderBfloat16, SHADER_BFLOAT16, shader_bfloat16)
#endif
#ifdef VK_EXT_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME
    EXT_FEATURE(EXT, PresentModeFifoLatestReady, PRESENT_MODE_FIFO_LATEST_READY, present_mode_fifo_latest_ready)
#endif
#ifdef VK_KHR_PRESENT_WAIT_EXTENSION_NAME
    EXT_FEATURE(KHR, PresentWait, PRESENT_WAIT, present_wait)
#endif
#undef EXT_FEATURE
#undef FEATURE

    // Perform the feature test.
    if (!dld.vkGetPhysicalDeviceFeatures2) {
        LOG_ERROR(Render_Vulkan, "Missing vkGetPhysicalDeviceFeatures2 dispatch function");
        return false;
    }
    physical.GetFeatures2(features2);

    // Base Vulkan 1.0 features are always valid regardless of instance version.
    features.features = features2.features;

// Some features are mandatory. Check those.
#define CHECK_FEATURE(feature, name)                                                               \
    if (!features.feature.name) {                                                                  \
        if (IsMoltenVK() && (strcmp(#name, "geometryShader") == 0 ||                               \
                            strcmp(#name, "logicOp") == 0 ||                                       \
                            strcmp(#name, "shaderCullDistance") == 0 ||                            \
                            strcmp(#name, "wideLines") == 0)) {                                    \
            LOG_INFO(Render_Vulkan, "MoltenVK missing feature {} - using fallback", #name);       \
        } else {                                                                                    \
            LOG_ERROR(Render_Vulkan, "Missing required feature {}", #name);                        \
            suitable = false;                                                                       \
        }                                                                                           \
    }

#define LOG_FEATURE(feature, name)                                                                 \
    if (!features.feature.name) {                                                                  \
            LOG_INFO(Render_Vulkan, "Device doesn't support feature {}", #name);                       \
    }

// Optional features are enabled silently without any logging
#define OPTIONAL_FEATURE(feature, name) (void)features.feature.name;

    FOR_EACH_VK_OPTIONAL_FEATURE(OPTIONAL_FEATURE);
    FOR_EACH_VK_RECOMMENDED_FEATURE(LOG_FEATURE);
    FOR_EACH_VK_MANDATORY_FEATURE(CHECK_FEATURE);

#undef OPTIONAL_FEATURE
#undef LOG_FEATURE
#undef CHECK_FEATURE

    // Generate linked list of properties.
    properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;

    // Set next pointer.
    next = &properties2.pNext;

    // Get driver info.
    properties.driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
    SetNext(next, properties.driver);

    // Retrieve subgroup properties.
    properties.subgroup_properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    SetNext(next, properties.subgroup_properties);

    // Retrieve relevant extension properties.
    if (extensions.shader_float_controls) {
        properties.float_controls.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES;
        SetNext(next, properties.float_controls);
    }
    if (extensions.push_descriptor) {
        properties.push_descriptor.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR;
        SetNext(next, properties.push_descriptor);
    }
    if (extensions.descriptor_buffer) {
        properties.descriptor_buffer.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_PROPERTIES_EXT;
        SetNext(next, properties.descriptor_buffer);
    }
    if (extensions.subgroup_size_control || features.subgroup_size_control.subgroupSizeControl) {
        properties.subgroup_size_control.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES;
        SetNext(next, properties.subgroup_size_control);
    }
    if (extensions.transform_feedback) {
        properties.transform_feedback.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_PROPERTIES_EXT;
        SetNext(next, properties.transform_feedback);
    }
    properties.maintenance3.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES;
    SetNext(next, properties.maintenance3);
    if (extensions.maintenance5) {
        properties.maintenance5.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_PROPERTIES_KHR;
        SetNext(next, properties.maintenance5);
    }
    if (extensions.custom_border_color) {
        properties.custom_border_color.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_PROPERTIES_EXT;
        SetNext(next, properties.custom_border_color);
    }
    if (extensions.texel_buffer_alignment || instance_version >= VK_API_VERSION_1_3) {
        properties.texel_buffer_alignment.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXEL_BUFFER_ALIGNMENT_PROPERTIES;
        SetNext(next, properties.texel_buffer_alignment);
    }
    if (extensions.conservative_rasterization) {
        properties.conservative_rasterization.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONSERVATIVE_RASTERIZATION_PROPERTIES_EXT;
        SetNext(next, properties.conservative_rasterization);
    }
    if (extensions.fragment_shading_rate) {
        properties.fragment_shading_rate.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_PROPERTIES_KHR;
        SetNext(next, properties.fragment_shading_rate);
    }
    if (extensions.graphics_pipeline_library) {
        properties.graphics_pipeline_library.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_PROPERTIES_EXT;
        SetNext(next, properties.graphics_pipeline_library);
    }
    VkPhysicalDeviceExternalMemoryHostPropertiesEXT ext_mem_host_props{};
    if (extensions.external_memory_host) {
        ext_mem_host_props.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT;
        SetNext(next, ext_mem_host_props);
    }

    // Perform the property fetch.
    if (!dld.vkGetPhysicalDeviceProperties2) {
        LOG_ERROR(Render_Vulkan, "Missing vkGetPhysicalDeviceProperties2 dispatch function");
        return false;
    }
    physical.GetProperties2(properties2);

    if (extensions.external_memory_host) {
        min_imported_host_pointer_alignment = ext_mem_host_props.minImportedHostPointerAlignment;
    }
    // Store base properties
    properties.properties = properties2.properties;
    const std::string marketing_name2 = GetGpuMarketingName(properties.properties.vendorID, properties.properties.deviceID);
    if (!marketing_name2.empty()) {
        std::memset(properties.properties.deviceName, 0, sizeof(properties.properties.deviceName));
        std::strncpy(properties.properties.deviceName, marketing_name2.c_str(), sizeof(properties.properties.deviceName) - 1);
    }

    // Unload extensions if feature support is insufficient.
    RemoveUnsuitableExtensions();

    // Check limits.
    struct Limit {
        u32 minimum;
        u32 value;
        const char* name;
    };

    const VkPhysicalDeviceLimits& limits{properties.properties.limits};
    const std::array limits_report{
                                   Limit{65536, limits.maxUniformBufferRange, "maxUniformBufferRange"},
                                   Limit{1, limits.maxViewports, "maxViewports"},
                                   Limit{8, limits.maxColorAttachments, "maxColorAttachments"},
                                   Limit{8, limits.maxClipDistances, "maxClipDistances"},
                                   };

    for (const auto& [min, value, name] : limits_report) {
        if (value < min) {
            LOG_ERROR(Render_Vulkan, "{} has to be {} or greater but it is {}", name, min, value);
            suitable = false;
        }
    }

    // VK_DYNAMIC_STATE

    // Driver detection variables for workarounds in GetSuitability
    const VkDriverId driver_id = properties.driver.driverID;
    const bool is_qualcomm_suit = driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY;
    const std::string_view dev_name_suit{properties.properties.deviceName};
    const bool is_mali_suitability = driver_id == VK_DRIVER_ID_ARM_PROPRIETARY ||
                                    driver_id == VK_DRIVER_ID_MESA_PANVK ||
                                    properties.properties.vendorID == 0x13B5 ||
                                    dev_name_suit.find("Mali") != std::string_view::npos ||
                                    dev_name_suit.find("Immortalis") != std::string_view::npos;
    const bool is_xclipse_suit = driver_id == VK_DRIVER_ID_SAMSUNG_PROPRIETARY ||
                                properties.properties.vendorID == 0x144D ||
                                dev_name_suit.find("Xclipse") != std::string_view::npos;
    const bool is_powervr_suit = driver_id == VK_DRIVER_ID_IMAGINATION_PROPRIETARY ||
                                properties.properties.vendorID == 0x1010 ||
                                dev_name_suit.find("PowerVR") != std::string_view::npos ||
                                dev_name_suit.find("IMG ") != std::string_view::npos;

    // VK_EXT_image_compression_control
    extensions.image_compression_control =
        features.image_compression_control.imageCompressionControl != VK_FALSE;
    RemoveExtensionFeatureIfUnsuitable(extensions.image_compression_control,
                                       features.image_compression_control,
                                       VK_EXT_IMAGE_COMPRESSION_CONTROL_EXTENSION_NAME);

    // VK_EXT_extended_dynamic_state2 below this will appear drivers that need workarounds.

    // VK_EXT_extended_dynamic_state3 below this will appear drivers that need workarounds.

    // Samsung, Qualcomm, Mali, and PowerVR: Broken extendedDynamicState3ColorBlendEquation / ColorBlendEnable
    // Disable blend equation dynamic state, force static pipeline state
    if (extensions.extended_dynamic_state3 &&
        (is_xclipse_suit || is_qualcomm_suit || is_mali_suitability || is_powervr_suit)) {
        LOG_WARNING(Render_Vulkan,
                    "Mobile GPU Matrix: Disabling broken extendedDynamicState3ColorBlendEquation and ColorBlendEnable");
        features.extended_dynamic_state3.extendedDynamicState3ColorBlendEnable = false;
        features.extended_dynamic_state3.extendedDynamicState3ColorBlendEquation = false;
    }

    // Disable VertexInputDynamicState on Intel (< 27.20.100.0), old NVIDIA (< 550), Qualcomm, Mali, Xclipse, PowerVR
    if (extensions.vertex_input_dynamic_state) {
        bool is_broken = false;
        if (driver_id == VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS) {
            const u32 raw_version = properties.properties.driverVersion;
            const u32 intel_major = raw_version >> 14;
            const u32 intel_minor = raw_version & 0x3FFFU;
            // Intel Windows encodes Vulkan driverVersion as (major << 14) | minor, e.g. 100.xxxx or 101.xxxx.
            is_broken = (intel_major < 100U) || (intel_major == 100U && intel_minor == 0U);
        } else if (driver_id == VK_DRIVER_ID_NVIDIA_PROPRIETARY) {
            const u32 major_ver = properties.properties.driverVersion >> 22;
            is_broken = major_ver < 550;
        } else if (is_qualcomm_suit || is_xclipse_suit || is_mali_suitability || is_powervr_suit) {
            is_broken = true;
        }
        if (is_broken) {
            LOG_WARNING(Render_Vulkan, "Disabling broken VK_EXT_vertex_input_dynamic_state");
            RemoveExtensionFeature(extensions.vertex_input_dynamic_state, features.vertex_input_dynamic_state, VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME);
        }
    }

    if (u32(Settings::values.dyna_state.GetValue()) == 0) {
        LOG_INFO(Render_Vulkan, "Extended Dynamic State disabled by user setting, clearing all EDS features");
        features.extended_dynamic_state.extendedDynamicState = false;
        features.extended_dynamic_state2.extendedDynamicState2 = false;
        features.extended_dynamic_state3.extendedDynamicState3ColorBlendEnable = false;
        features.extended_dynamic_state3.extendedDynamicState3ColorBlendEquation = false;
        features.extended_dynamic_state3.extendedDynamicState3ColorWriteMask = false;
        features.extended_dynamic_state3.extendedDynamicState3DepthClampEnable = false;
        features.extended_dynamic_state3.extendedDynamicState3LogicOpEnable = false;
    }

    // Return whether we were suitable.
    return suitable;
}

void Device::RemoveUnsuitableExtensions() {
    // VK_EXT_color_write_enable
    extensions.color_write_enable = features.color_write_enable.colorWriteEnable;
    RemoveExtensionFeatureIfUnsuitable(extensions.color_write_enable, features.color_write_enable,
                                       VK_EXT_COLOR_WRITE_ENABLE_EXTENSION_NAME);

    // VK_EXT_custom_border_color
    if (extensions.custom_border_color) {
        extensions.custom_border_color =
            features.custom_border_color.customBorderColors &&
            features.custom_border_color.customBorderColorWithoutFormat &&
            GetDriverID() != VK_DRIVER_ID_QUALCOMM_PROPRIETARY &&
            (GetDriverID() != VK_DRIVER_ID_ARM_PROPRIETARY || IsMalisx2()); // Qualcomm and Arm proprietary blobs have broken custom border color interpolation
    }
    RemoveExtensionFeatureIfUnsuitable(extensions.custom_border_color, features.custom_border_color,
                                       VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME);

    // VK_EXT_border_color_swizzle
    if (extensions.border_color_swizzle) {
        extensions.border_color_swizzle =
            extensions.custom_border_color &&
            features.border_color_swizzle.borderColorSwizzle &&
            features.border_color_swizzle.borderColorSwizzleFromImage;
    }
    RemoveExtensionFeatureIfUnsuitable(extensions.border_color_swizzle,
                                       features.border_color_swizzle,
                                       VK_EXT_BORDER_COLOR_SWIZZLE_EXTENSION_NAME);

    // VK_EXT_depth_bias_control
    extensions.depth_bias_control =
        features.depth_bias_control.depthBiasControl &&
        features.depth_bias_control.leastRepresentableValueForceUnormRepresentation;
    RemoveExtensionFeatureIfUnsuitable(extensions.depth_bias_control, features.depth_bias_control,
                                       VK_EXT_DEPTH_BIAS_CONTROL_EXTENSION_NAME);

    // VK_EXT_depth_clip_control
    extensions.depth_clip_control = features.depth_clip_control.depthClipControl;
    RemoveExtensionFeatureIfUnsuitable(extensions.depth_clip_control, features.depth_clip_control,
                                       VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME);

    // VK_EXT_depth_clip_enable
    extensions.depth_clip_enable = features.depth_clip_enable.depthClipEnable;
    RemoveExtensionFeatureIfUnsuitable(extensions.depth_clip_enable, features.depth_clip_enable,
                                       VK_EXT_DEPTH_CLIP_ENABLE_EXTENSION_NAME);

    // VK_EXT_descriptor_buffer (unstable on Intel Arc proprietary Windows drivers -> black screen)
    extensions.descriptor_buffer =
        features.descriptor_buffer.descriptorBuffer &&
        GetDriverID() != VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS;
    RemoveExtensionFeatureIfUnsuitable(extensions.descriptor_buffer, features.descriptor_buffer,
                                       VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME);

    // VK_EXT_extended_dynamic_state
    extensions.extended_dynamic_state = features.extended_dynamic_state.extendedDynamicState;
    RemoveExtensionFeatureIfUnsuitable(extensions.extended_dynamic_state,
                                       features.extended_dynamic_state,
                                       VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME);

    // VK_EXT_extended_dynamic_state2
    extensions.extended_dynamic_state2 = features.extended_dynamic_state2.extendedDynamicState2;
    RemoveExtensionFeatureIfUnsuitable(extensions.extended_dynamic_state2,
                                       features.extended_dynamic_state2,
                                       VK_EXT_EXTENDED_DYNAMIC_STATE_2_EXTENSION_NAME);

    // VK_EXT_extended_dynamic_state3
    const bool supports_color_blend_enable =
        features.extended_dynamic_state3.extendedDynamicState3ColorBlendEnable;
    const bool supports_color_blend_equation =
        features.extended_dynamic_state3.extendedDynamicState3ColorBlendEquation;
    const bool supports_color_write_mask =
        features.extended_dynamic_state3.extendedDynamicState3ColorWriteMask;
    dynamic_state3_blending = supports_color_blend_enable && supports_color_blend_equation &&
                              supports_color_write_mask;

    const bool supports_depth_clamp_enable =
        features.extended_dynamic_state3.extendedDynamicState3DepthClampEnable;
    const bool supports_logic_op_enable =
        features.extended_dynamic_state3.extendedDynamicState3LogicOpEnable;
    const bool supports_line_raster_mode =
        features.extended_dynamic_state3.extendedDynamicState3LineRasterizationMode &&
        extensions.line_rasterization && features.line_rasterization.rectangularLines;
    const bool supports_conservative_raster_mode =
        features.extended_dynamic_state3.extendedDynamicState3ConservativeRasterizationMode &&
        extensions.conservative_rasterization;
    const bool supports_line_stipple_enable =
        features.extended_dynamic_state3.extendedDynamicState3LineStippleEnable &&
        extensions.line_rasterization && features.line_rasterization.stippledRectangularLines;
    const bool supports_alpha_to_coverage =
        features.extended_dynamic_state3.extendedDynamicState3AlphaToCoverageEnable;
    const bool supports_alpha_to_one =
        features.extended_dynamic_state3.extendedDynamicState3AlphaToOneEnable &&
        features.features.alphaToOne;

    dynamic_state3_depth_clamp_enable = supports_depth_clamp_enable;
    dynamic_state3_logic_op_enable = supports_logic_op_enable;
    dynamic_state3_line_raster_mode = supports_line_raster_mode;
    dynamic_state3_conservative_raster_mode = supports_conservative_raster_mode;
    dynamic_state3_line_stipple_enable = supports_line_stipple_enable;
    dynamic_state3_alpha_to_coverage = supports_alpha_to_coverage;
    dynamic_state3_alpha_to_one = supports_alpha_to_one;

    dynamic_state3_enables = dynamic_state3_depth_clamp_enable || dynamic_state3_logic_op_enable ||
                             dynamic_state3_line_raster_mode ||
                             dynamic_state3_conservative_raster_mode ||
                             dynamic_state3_line_stipple_enable ||
                             dynamic_state3_alpha_to_coverage || dynamic_state3_alpha_to_one;

    extensions.extended_dynamic_state3 = dynamic_state3_blending || dynamic_state3_enables;
    if (!extensions.extended_dynamic_state3) {
        dynamic_state3_blending = false;
        dynamic_state3_enables = false;
        dynamic_state3_depth_clamp_enable = false;
        dynamic_state3_logic_op_enable = false;
        dynamic_state3_line_raster_mode = false;
        dynamic_state3_conservative_raster_mode = false;
        dynamic_state3_line_stipple_enable = false;
        dynamic_state3_alpha_to_coverage = false;
        dynamic_state3_alpha_to_one = false;
    }
    RemoveExtensionFeatureIfUnsuitable(extensions.extended_dynamic_state3,
                                       features.extended_dynamic_state3,
                                       VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME);

    // S2-GPU-24/45/46/47/48: Probe/validate Switch 2 Ampere & Present extensions before mesh shader check
    extensions.graphics_pipeline_library =
        extensions.pipeline_library &&
        features.graphics_pipeline_library.graphicsPipelineLibrary != VK_FALSE;
    RemoveExtensionFeatureIfUnsuitable(extensions.graphics_pipeline_library, features.graphics_pipeline_library, VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME);
    const bool has_rp2 = instance_version >= VK_API_VERSION_1_2 || extensions.create_renderpass_2;
    extensions.fragment_shading_rate = has_rp2 &&
        (features.fragment_shading_rate.pipelineFragmentShadingRate || features.fragment_shading_rate.primitiveFragmentShadingRate || features.fragment_shading_rate.attachmentFragmentShadingRate);
    RemoveExtensionFeatureIfUnsuitable(extensions.fragment_shading_rate, features.fragment_shading_rate, VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME);
    extensions.cooperative_matrix = features.cooperative_matrix.cooperativeMatrix != VK_FALSE;
    RemoveExtensionFeatureIfUnsuitable(extensions.cooperative_matrix, features.cooperative_matrix, VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME);
#ifdef VK_KHR_SHADER_BFLOAT16_EXTENSION_NAME
    extensions.shader_bfloat16 = features.shader_bfloat16.shaderBFloat16Type != VK_FALSE;
    RemoveExtensionFeatureIfUnsuitable(extensions.shader_bfloat16, features.shader_bfloat16, VK_KHR_SHADER_BFLOAT16_EXTENSION_NAME);
#endif
    extensions.deferred_host_operations = loaded_extensions.contains(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
    RemoveExtensionIfUnsuitable(extensions.deferred_host_operations, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
    extensions.acceleration_structure = extensions.deferred_host_operations && features.buffer_device_address.bufferDeviceAddress && features.acceleration_structure.accelerationStructure;
    RemoveExtensionFeatureIfUnsuitable(extensions.acceleration_structure, features.acceleration_structure, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
    extensions.ray_query = extensions.acceleration_structure && features.ray_query.rayQuery;
    RemoveExtensionFeatureIfUnsuitable(extensions.ray_query, features.ray_query, VK_KHR_RAY_QUERY_EXTENSION_NAME);
    extensions.hdr_metadata = loaded_extensions.contains(VK_EXT_HDR_METADATA_EXTENSION_NAME);
    RemoveExtensionIfUnsuitable(extensions.hdr_metadata, VK_EXT_HDR_METADATA_EXTENSION_NAME);
    const bool disable_wsi_wait_for_mali = IsMali() && !IsMalisx2();
    extensions.present_id =
        extensions.swapchain && features.present_id.presentId && !disable_wsi_wait_for_mali;
    if (disable_wsi_wait_for_mali && features.present_id.presentId) {
        LOG_INFO(Render_Vulkan,
                 "Legacy Mali/PanVK driver detected: disabling VK_KHR_present_id/present_wait for stability");
    }
    RemoveExtensionFeatureIfUnsuitable(extensions.present_id, features.present_id, VK_KHR_PRESENT_ID_EXTENSION_NAME);
#ifdef VK_EXT_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME
    extensions.present_mode_fifo_latest_ready =
        extensions.swapchain && features.present_mode_fifo_latest_ready.presentModeFifoLatestReady &&
        !disable_wsi_wait_for_mali;
    RemoveExtensionFeatureIfUnsuitable(extensions.present_mode_fifo_latest_ready, features.present_mode_fifo_latest_ready, VK_EXT_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME);
#endif
#ifdef VK_KHR_PRESENT_WAIT_EXTENSION_NAME
    extensions.present_wait =
        extensions.present_id && features.present_wait.presentWait && !disable_wsi_wait_for_mali;
    RemoveExtensionFeatureIfUnsuitable(extensions.present_wait, features.present_wait, VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
#endif

    // VK_EXT_mesh_shader (S2-GPU-31): keep meshShaderQueries and VRS mesh shading rate when supported
    features.mesh_shader.multiviewMeshShader = VK_FALSE;
    if (!extensions.fragment_shading_rate || !features.fragment_shading_rate.primitiveFragmentShadingRate) {
        features.mesh_shader.primitiveFragmentShadingRateMeshShader = VK_FALSE;
    }
    extensions.mesh_shader = features.mesh_shader.taskShader && features.mesh_shader.meshShader;
    RemoveExtensionFeatureIfUnsuitable(extensions.mesh_shader, features.mesh_shader, VK_EXT_MESH_SHADER_EXTENSION_NAME);

    const auto clear_eds3 = [&] {
        dynamic_state3_blending = false;
        dynamic_state3_enables = false;
        dynamic_state3_depth_clamp_enable = false;
        dynamic_state3_logic_op_enable = false;
        dynamic_state3_line_raster_mode = false;
        dynamic_state3_conservative_raster_mode = false;
        dynamic_state3_line_stipple_enable = false;
        dynamic_state3_alpha_to_coverage = false;
        dynamic_state3_alpha_to_one = false;
    };
    const auto dyna_setting = Settings::values.dyna_state.GetValue();
    if (dyna_setting == Settings::ExtendedDynamicState::Disabled) {
        RemoveExtensionFeature(extensions.extended_dynamic_state, features.extended_dynamic_state, VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME);
    }
    if (dyna_setting <= Settings::ExtendedDynamicState::EDS1) {
        RemoveExtensionFeature(extensions.extended_dynamic_state2, features.extended_dynamic_state2, VK_EXT_EXTENDED_DYNAMIC_STATE_2_EXTENSION_NAME);
    }
    if (dyna_setting <= Settings::ExtendedDynamicState::EDS2) {
        RemoveExtensionFeature(extensions.extended_dynamic_state3, features.extended_dynamic_state3, VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME);
        clear_eds3();
    }

    // VK_EXT_robustness2
    features.robustness2.robustBufferAccess2 = VK_FALSE;
    features.robustness2.robustImageAccess2 = VK_FALSE;
    extensions.robustness_2 = features.robustness2.nullDescriptor;

    const char* robustness2_extension_name =
        loaded_extensions.contains(VK_KHR_ROBUSTNESS_2_EXTENSION_NAME)
            ? VK_KHR_ROBUSTNESS_2_EXTENSION_NAME
            : VK_EXT_ROBUSTNESS_2_EXTENSION_NAME;

    RemoveExtensionFeatureIfUnsuitable(extensions.robustness_2, features.robustness2,
                                       robustness2_extension_name);

    // Image robustness
    extensions.robust_image_access = features.robust_image_access.robustImageAccess;
    RemoveExtensionFeatureIfUnsuitable(extensions.robust_image_access,
                                       features.robust_image_access,
                                       VK_EXT_IMAGE_ROBUSTNESS_EXTENSION_NAME);

    // VK_KHR_shader_atomic_int64
    extensions.shader_atomic_int64 = features.shader_atomic_int64.shaderBufferInt64Atomics &&
                                     features.shader_atomic_int64.shaderSharedInt64Atomics;
    RemoveExtensionFeatureIfUnsuitable(extensions.shader_atomic_int64, features.shader_atomic_int64,
                                       VK_KHR_SHADER_ATOMIC_INT64_EXTENSION_NAME);

    // VK_EXT_shader_demote_to_helper_invocation
    extensions.shader_demote_to_helper_invocation =
        features.shader_demote_to_helper_invocation.shaderDemoteToHelperInvocation;
    RemoveExtensionFeatureIfUnsuitable(extensions.shader_demote_to_helper_invocation,
                                       features.shader_demote_to_helper_invocation,
                                       VK_EXT_SHADER_DEMOTE_TO_HELPER_INVOCATION_EXTENSION_NAME);

    // VK_EXT_texel_buffer_alignment
    extensions.texel_buffer_alignment = features.texel_buffer_alignment.texelBufferAlignment;
    RemoveExtensionFeatureIfUnsuitable(extensions.texel_buffer_alignment,
                                       features.texel_buffer_alignment,
                                       VK_EXT_TEXEL_BUFFER_ALIGNMENT_EXTENSION_NAME);

    // VK_EXT_subgroup_size_control
    extensions.subgroup_size_control =
        features.subgroup_size_control.subgroupSizeControl &&
        properties.subgroup_size_control.minSubgroupSize <= GuestWarpSize &&
        properties.subgroup_size_control.maxSubgroupSize >= GuestWarpSize;
    RemoveExtensionFeatureIfUnsuitable(extensions.subgroup_size_control,
                                       features.subgroup_size_control,
                                       VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME);

    // VK_EXT_transform_feedback
    const VkDriverId driver_id = properties.driver.driverID;
    const bool is_qualcomm = driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY;
    const std::string_view dev_name{properties.properties.deviceName};
    const bool is_mali = driver_id == VK_DRIVER_ID_ARM_PROPRIETARY ||
                         driver_id == VK_DRIVER_ID_MESA_PANVK ||
                         properties.properties.vendorID == 0x13B5 ||
                         dev_name.find("Mali") != std::string_view::npos ||
                         dev_name.find("Immortalis") != std::string_view::npos;
    const bool is_powervr = driver_id == VK_DRIVER_ID_IMAGINATION_PROPRIETARY ||
                            properties.properties.vendorID == 0x1010 ||
                            dev_name.find("PowerVR") != std::string_view::npos ||
                            dev_name.find("IMG ") != std::string_view::npos;

    extensions.transform_feedback =
        features.transform_feedback.transformFeedback &&
        properties.transform_feedback.maxTransformFeedbackBuffers > 0;
    if (is_qualcomm || is_mali || is_powervr) {
        LOG_INFO(Render_Vulkan, "Mobile GPU Matrix: Disabling transform feedback to prevent multi-stream XFB driver crashes");
        extensions.transform_feedback = false;
        features.transform_feedback.transformFeedback = false;
    }
    RemoveExtensionFeatureIfUnsuitable(extensions.transform_feedback, features.transform_feedback,
                                       VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME);

    // VK_EXT_vertex_input_dynamic_state
    extensions.vertex_input_dynamic_state =
        features.vertex_input_dynamic_state.vertexInputDynamicState;
    RemoveExtensionFeatureIfUnsuitable(extensions.vertex_input_dynamic_state,
                                       features.vertex_input_dynamic_state,
                                       VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME);

    // VK_KHR_pipeline_executable_properties
    if (Settings::values.renderer_shader_feedback.GetValue()) {
        extensions.pipeline_executable_properties =
            features.pipeline_executable_properties.pipelineExecutableInfo;
        RemoveExtensionFeatureIfUnsuitable(extensions.pipeline_executable_properties,
                                           features.pipeline_executable_properties,
                                           VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);
    } else {
        RemoveExtensionFeature(extensions.pipeline_executable_properties,
                               features.pipeline_executable_properties,
                               VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);
    }

    // VK_KHR_shader_quad_control
    extensions.shader_quad_control = features.shader_quad_control.shaderQuadControl;
    RemoveExtensionFeatureIfUnsuitable(extensions.shader_quad_control, features.shader_quad_control,
                                       VK_KHR_SHADER_QUAD_CONTROL_EXTENSION_NAME);

    // VK_KHR_workgroup_memory_explicit_layout
    extensions.workgroup_memory_explicit_layout =
        features.workgroup_memory_explicit_layout.workgroupMemoryExplicitLayout &&
        features.workgroup_memory_explicit_layout.workgroupMemoryExplicitLayoutScalarBlockLayout;
    RemoveExtensionFeatureIfUnsuitable(extensions.workgroup_memory_explicit_layout,
                                       features.workgroup_memory_explicit_layout,
                                       VK_KHR_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_EXTENSION_NAME);

    extensions.maintenance1 = loaded_extensions.contains(VK_KHR_MAINTENANCE_1_EXTENSION_NAME);
    RemoveExtensionIfUnsuitable(extensions.maintenance1, VK_KHR_MAINTENANCE_1_EXTENSION_NAME);
    extensions.maintenance2 = loaded_extensions.contains(VK_KHR_MAINTENANCE_2_EXTENSION_NAME);
    RemoveExtensionIfUnsuitable(extensions.maintenance2, VK_KHR_MAINTENANCE_2_EXTENSION_NAME);
    extensions.maintenance3 = loaded_extensions.contains(VK_KHR_MAINTENANCE_3_EXTENSION_NAME);
    RemoveExtensionIfUnsuitable(extensions.maintenance3, VK_KHR_MAINTENANCE_3_EXTENSION_NAME);

    // VK_KHR_maintenance4
    extensions.maintenance4 = features.maintenance4.maintenance4;
    RemoveExtensionFeatureIfUnsuitable(extensions.maintenance4, features.maintenance4,
                                       VK_KHR_MAINTENANCE_4_EXTENSION_NAME);

    // VK_KHR_maintenance5
    extensions.maintenance5 = features.maintenance5.maintenance5;
    RemoveExtensionFeatureIfUnsuitable(extensions.maintenance5, features.maintenance5,
                                       VK_KHR_MAINTENANCE_5_EXTENSION_NAME);

    // VK_KHR_maintenance6
    extensions.maintenance6 = features.maintenance6.maintenance6;
    RemoveExtensionFeatureIfUnsuitable(extensions.maintenance6, features.maintenance6,
                                       VK_KHR_MAINTENANCE_6_EXTENSION_NAME);

    // VK_KHR_maintenance7
    extensions.maintenance7 = loaded_extensions.contains(VK_KHR_MAINTENANCE_7_EXTENSION_NAME);
    RemoveExtensionIfUnsuitable(extensions.maintenance7, VK_KHR_MAINTENANCE_7_EXTENSION_NAME);

    // VK_KHR_maintenance8
    extensions.maintenance8 = loaded_extensions.contains(VK_KHR_MAINTENANCE_8_EXTENSION_NAME);
    RemoveExtensionIfUnsuitable(extensions.maintenance8, VK_KHR_MAINTENANCE_8_EXTENSION_NAME);

    // VK_EXT_swapchain_maintenance1
    extensions.swapchain_maintenance_1 = loaded_extensions.contains(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
    RemoveExtensionIfUnsuitable(extensions.swapchain_maintenance_1, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);

    // VK_KHR_synchronization2
    // Issue #113: Disable synchronization2 on legacy Arm Mali proprietary drivers (e.g. Mali-G77)
    // to prevent driver regressions; malisx2 keeps it enabled.
    const bool is_legacy_mali_sync2 = is_mali && !IsMalisx2();
    extensions.synchronization2 = features.synchronization2.synchronization2 && !is_legacy_mali_sync2;
    if (is_legacy_mali_sync2 && features.synchronization2.synchronization2) {
        LOG_INFO(Render_Vulkan,
                 "Legacy Mali driver detected: disabling VK_KHR_synchronization2 for stability");
    }
    RemoveExtensionFeatureIfUnsuitable(extensions.synchronization2, features.synchronization2,
                                       VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME);
}

void Device::SetupFamilies(VkSurfaceKHR surface) {
    const std::vector queue_family_properties = physical.GetQueueFamilyProperties();
    std::optional<u32> graphics;
    std::optional<u32> present;
    std::optional<u32> dedicated_transfer;
    std::optional<u32> alt_transfer;
    std::optional<u32> dedicated_compute;
    std::optional<u32> video_decode;
    for (u32 index = 0; index < static_cast<u32>(queue_family_properties.size()); ++index) {
        const VkQueueFamilyProperties& queue_family = queue_family_properties[index];
        if (queue_family.queueCount == 0) continue;
        const VkQueueFlags flags = queue_family.queueFlags;
        const bool has_gfx = (flags & VK_QUEUE_GRAPHICS_BIT) != 0;
        const bool has_compute = (flags & VK_QUEUE_COMPUTE_BIT) != 0;
        const bool has_transfer = (flags & VK_QUEUE_TRANSFER_BIT) != 0;
#ifdef VK_QUEUE_VIDEO_DECODE_BIT_KHR
        if (!video_decode && (flags & VK_QUEUE_VIDEO_DECODE_BIT_KHR) != 0) video_decode = index;
#endif
        if (has_gfx && (!graphics || (surface && physical.GetSurfaceSupportKHR(index, surface)))) graphics = index;
        if (surface && !present && physical.GetSurfaceSupportKHR(index, surface)) present = index;
        if (has_transfer && !has_gfx && !has_compute && !dedicated_transfer) dedicated_transfer = index;
        else if (has_transfer && !has_gfx && !alt_transfer) alt_transfer = index;
        if (has_compute && !has_gfx && !dedicated_compute) dedicated_compute = index;
    }
    if (!graphics) {
        LOG_ERROR(Render_Vulkan, "Device lacks a graphics queue");
        throw vk::Exception(VK_ERROR_FEATURE_NOT_PRESENT);
    }
    if (surface && !present) {
        LOG_WARNING(Render_Vulkan, "Device lacks a dedicated present queue, falling back to graphics queue");
        present = graphics;
    }
    graphics_family = *graphics;
    graphics_queue_supports_sparse = (queue_family_properties[graphics_family].queueFlags & VK_QUEUE_SPARSE_BINDING_BIT) != 0;
    present_family = present ? *present : graphics_family;
    transfer_family = dedicated_transfer ? *dedicated_transfer : (alt_transfer ? *alt_transfer : graphics_family);
    has_dedicated_transfer_queue = dedicated_transfer.has_value() || alt_transfer.has_value();
    compute_family = dedicated_compute ? *dedicated_compute : graphics_family;
    has_dedicated_compute_queue = dedicated_compute.has_value();
    video_decode_family = video_decode.value_or(0U);
    has_video_decode_queue = video_decode.has_value();

    LOG_INFO(Render_Vulkan,
             "Queue families: graphics={} present={} transfer={} (dedicated={}) compute={} (dedicated={})",
             graphics_family, present_family, transfer_family, has_dedicated_transfer_queue,
             compute_family, has_dedicated_compute_queue);
}

bool Device::TryReserveCustomBorderColorSamplers(size_t count) const {
    const size_t limit = properties.custom_border_color.maxCustomBorderColorSamplers;
    if (limit == 0) {
        return true;
    }
    size_t used = custom_border_color_samplers_used.load(std::memory_order_relaxed);
    while (used + count <= limit) {
        if (custom_border_color_samplers_used.compare_exchange_weak(
                used, used + count, std::memory_order_relaxed, std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}

void Device::ReleaseCustomBorderColorSamplers(size_t count) const {
    if (count == 0) {
        return;
    }
    custom_border_color_samplers_used.fetch_sub(count, std::memory_order_relaxed);
}

u64 Device::GetDeviceMemoryUsage() const {
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget;
    budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
    budget.pNext = nullptr;
    physical.GetMemoryProperties(&budget);
    u64 result{};
    for (const size_t heap : valid_heap_memory) {
        result += budget.heapUsage[heap];
    }
    return result;
}

u64 Device::GetDeviceMemoryBudget() const {
    if (!extensions.memory_budget) {
        return device_physical_memory;
    }
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
    budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
    budget.pNext = nullptr;
    physical.GetMemoryProperties(&budget);
    u64 result{};
    for (const size_t heap : valid_heap_memory) {
        result += budget.heapBudget[heap];
    }
    return result;
}

void Device::CollectPhysicalMemoryInfo() {
    // Calculate limits using memory budget
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
    budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
    const auto mem_info =
        physical.GetMemoryProperties(extensions.memory_budget ? &budget : nullptr);
    const auto& mem_properties = mem_info.memoryProperties;
    const size_t num_properties = mem_properties.memoryHeapCount;
    device_access_memory = 0;
    u64 device_initial_usage = 0;
    device_physical_memory = 0;
    for (size_t element = 0; element < num_properties; ++element) {
        const bool is_heap_local =
            (mem_properties.memoryHeaps[element].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
        if (!is_integrated && !is_heap_local) {
            continue;
        }
        valid_heap_memory.push_back(element);
        if (is_heap_local) {
            device_physical_memory += mem_properties.memoryHeaps[element].size;
        }
        if (extensions.memory_budget) {
            device_initial_usage += budget.heapUsage[element];
            // On integrated devices (mobile/iGPU), use dynamic heapBudget to avoid system LMK kills.
            if (is_integrated) {
                device_access_memory += budget.heapBudget[element];
                continue;
            }
        }
        // On discrete GPUs (such as NVIDIA GeForce RTX 3080 Ti 20GB), utilize full physical device local VRAM!
        device_access_memory += mem_properties.memoryHeaps[element].size;
    }
    if (is_integrated) {
        const s64 available_memory = static_cast<s64>(device_access_memory > device_initial_usage ? (device_access_memory - device_initial_usage) : device_access_memory);
        u64 memory_size = 4_GiB;
        switch (Settings::values.vram_usage_mode.GetValue()) {
        case Settings::VramUsageMode::Conservative:
            memory_size = (Settings::IsCurrentProgramSwitch2() && available_memory > static_cast<s64>(6_GiB))
                              ? (std::min<u64>)(static_cast<u64>(available_memory) * 4ULL / 5ULL, 8_GiB)
                              : 3_GiB;
            break;
        case Settings::VramUsageMode::Normal:
            memory_size = 5_GiB;
            break;
        case Settings::VramUsageMode::Aggressive:
            memory_size = 7_GiB;
            break;
        }
#if defined(__ANDROID__)
        // Mobile Android integrated GPU memory cap: keep 4-6 GiB on <=8 GB phones to avoid LMKD OOM,
        // but allow higher VRAM budgets on 12/16+ GB devices when heapBudget reports ample memory.
        const auto vram_mode = Settings::values.vram_usage_mode.GetValue();
        const bool is_switch2 = Settings::IsCurrentProgramSwitch2();
        const u64 host_ram_vk = Common::GetMemInfo().TotalPhysicalMemory;
        const bool is_low_ram_4gb = host_ram_vk > 0 && host_ram_vk <= (4608ULL * 1024ULL * 1024ULL);
        const bool is_low_ram_android_cap =
            host_ram_vk > 0 && host_ram_vk < (5500ULL * 1024ULL * 1024ULL);
        const u64 avail_u64 = available_memory > 0 ? static_cast<u64>(available_memory) : 0ULL;
        const u64 live_avail_ram = ReadAndroidMemAvailableBytes();
        u64 max_mobile_cap = 4_GiB;
        if (is_low_ram_4gb) {
            const u64 ram_basis =
                live_avail_ram > 0 ? live_avail_ram : (avail_u64 > 0 ? avail_u64 : host_ram_vk);
            max_mobile_cap = std::clamp<u64>((ram_basis * 35ULL) / 100ULL, 256_MiB, 768_MiB);
            LOG_INFO(Render_Vulkan,
                     "Low-RAM Android (<= 4.5 GiB): MemAvailable={} MiB -> VRAM cap={} MiB",
                     live_avail_ram >> 20, max_mobile_cap >> 20);
        } else if (is_low_ram_android_cap) {
            max_mobile_cap = 1536ULL * 1024ULL * 1024ULL;
        } else {
            if (vram_mode == Settings::VramUsageMode::Aggressive) {
                max_mobile_cap = (avail_u64 > 8_GiB)
                                     ? (std::min<u64>)((avail_u64 * 3ULL) / 4ULL, 10_GiB)
                                     : 6_GiB;
            } else if (vram_mode == Settings::VramUsageMode::Normal) {
                if (avail_u64 > 7_GiB) {
                    max_mobile_cap = is_switch2
                                         ? (std::min<u64>)((avail_u64 * 2ULL) / 3ULL, 8_GiB)
                                         : 6_GiB;
                }
            } else if (is_switch2 && avail_u64 > 8_GiB) {
                max_mobile_cap = 5_GiB;
            }
        }
        memory_size = (std::min<u64>)(memory_size, max_mobile_cap);
        const s64 min_clamp_mem = is_low_ram_4gb
                                      ? static_cast<s64>(256_MiB)
                                      : (is_low_ram_android_cap ? static_cast<s64>(512_MiB)
                                                                : static_cast<s64>(2_GiB));
#else
        const s64 min_clamp_mem = static_cast<s64>(2_GiB);
#endif
        if (available_memory > 0) {
            device_access_memory = static_cast<u64>(std::clamp<s64>(available_memory, min_clamp_mem, static_cast<s64>(memory_size)));
        } else {
            device_access_memory = static_cast<u64>((std::min<u64>)(memory_size, 4_GiB));
        }
#if defined(__ANDROID__)
        device_access_memory = (std::min<u64>)(device_access_memory, max_mobile_cap);
#endif
        if (device_access_memory == 0) {
            device_access_memory = 4_GiB;
        }
    } else {
        if (Settings::values.vram_usage_mode.GetValue() == Settings::VramUsageMode::Conservative) {
            u64 conservative_memory = 4_GiB;
            if (Settings::IsCurrentProgramSwitch2() && device_physical_memory > 6_GiB) {
                conservative_memory = (std::max<u64>)(4_GiB, (std::min<u64>)((device_physical_memory * 4ULL) / 5ULL, 8_GiB));
            }
            const u64 scaler_memory = 512_MiB * Settings::values.resolution_info.ScaleUp(1);
            device_access_memory = (std::min<u64>)(device_access_memory, conservative_memory + scaler_memory);
        } else if (Settings::values.vram_usage_mode.GetValue() == Settings::VramUsageMode::Normal) {
            // On discrete GPUs in Normal mode, reserve a small buffer (max 1 GiB) for Windows DWM and OS compositor, unlocking the rest of the VRAM (e.g. 19 GiB on a 20GB card)
            const u64 reserve_memory = std::min<u64>(device_access_memory / 16, 1_GiB);
            device_access_memory -= reserve_memory;
        }
        // In Aggressive mode for discrete GPUs, 100% of physical dedicated VRAM is utilized without deductions!
    }
}

void Device::CollectToolingInfo() {
    if (!extensions.tooling_info) {
        return;
    }
    auto tools{physical.GetPhysicalDeviceToolProperties()};
    for (const VkPhysicalDeviceToolProperties& tool : tools) {
        const std::string_view name = tool.name;
        LOG_INFO(Render_Vulkan, "Attached debugging tool: {}", name);
        has_renderdoc = has_renderdoc || name == "RenderDoc";
        has_nsight_graphics = has_nsight_graphics || name == "NVIDIA Nsight Graphics";
        has_radeon_gpu_profiler = has_radeon_gpu_profiler || name == "Radeon GPU Profiler";
    }
#ifdef _WIN32
    if (has_renderdoc) {
        LOG_INFO(Render_Vulkan,
                 "Windows default RenderDoc output folder: %LOCALAPPDATA%\\Temp\\RenderDoc");
    }
#endif
}

std::vector<VkDeviceQueueCreateInfo> Device::GetDeviceQueueCreateInfos() const {
    static constexpr float QUEUE_PRIORITY = 1.0f;

    ankerl::unordered_dense::set<u32> unique_queue_families{graphics_family, present_family,
                                                            transfer_family, compute_family};
    if (has_video_decode_queue && extensions.video_decode_queue) {
        unique_queue_families.insert(video_decode_family);
    }
    std::vector<VkDeviceQueueCreateInfo> queue_cis;
    queue_cis.reserve(unique_queue_families.size());

    for (const u32 queue_family : unique_queue_families) {
        auto& ci = queue_cis.emplace_back(VkDeviceQueueCreateInfo{
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .queueFamilyIndex = queue_family,
            .queueCount = 1,
            .pQueuePriorities = nullptr,
        });
        ci.pQueuePriorities = &QUEUE_PRIORITY;
    }

    return queue_cis;
}

void Device::InitializeGPULogging() {
    // Get log level from settings - Off is the disable.
    const auto log_level = static_cast<GPU::Logging::LogLevel>(
        static_cast<u32>(Settings::values.gpu_log_level.GetValue()));
    if (log_level == GPU::Logging::LogLevel::Off) {
        GPU::Logging::RefreshRuntimeFlags();
        return;
    }

    // Detect driver type
    const auto driver_id = GetDriverID();
    GPU::Logging::DriverType detected_driver = GPU::Logging::DriverType::Unknown;

    if (driver_id == VK_DRIVER_ID_MESA_TURNIP) {
        detected_driver = GPU::Logging::DriverType::Turnip;
    } else if (driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY) {
        detected_driver = GPU::Logging::DriverType::Qualcomm;
    }

    // Initialize GPU logger
    GPU::Logging::GPULogger::GetInstance().Initialize(log_level, detected_driver);

    // Configure feature flags
    const bool log_vulkan_calls = Settings::values.gpu_log_vulkan_calls.GetValue();
    GPU::Logging::GPULogger::GetInstance().EnableVulkanCallTracking(log_vulkan_calls);
#if !STORM_ENABLE_GPU_CALL_LOGGING
    if (log_vulkan_calls) {
        LOG_INFO(Render_Vulkan,
                 "[GPU Logging] Per-draw Vulkan call logging is disabled in Release builds "
                 "(build Debug or pass -DSTORM_ENABLE_GPU_CALL_LOGGING=ON to enable)");
    }
#endif
    GPU::Logging::GPULogger::GetInstance().EnableMemoryTracking(
        Settings::values.gpu_log_memory_tracking.GetValue());
    GPU::Logging::GPULogger::GetInstance().EnableDriverDebugInfo(
        Settings::values.gpu_log_driver_debug.GetValue());
    GPU::Logging::GPULogger::GetInstance().SetRingBufferSize(
        Settings::values.gpu_log_ring_buffer_size.GetValue());

    // Log comprehensive driver and extension information
    if (Settings::values.gpu_log_driver_debug.GetValue()) {
        std::string driver_info;

        // Device information
        const auto& props = properties.properties;
        driver_info += fmt::format("Device: {}\n", props.deviceName);
        driver_info += fmt::format("Driver Name: {}\n", properties.driver.driverName);
        driver_info += fmt::format("Driver Info: {}\n", properties.driver.driverInfo);

        // Version information
        const u32 driver_version = props.driverVersion;
        const u32 api_version = props.apiVersion;
        driver_info += fmt::format("Driver Version: {}.{}.{}\n",
            VK_API_VERSION_MAJOR(driver_version),
            VK_API_VERSION_MINOR(driver_version),
            VK_API_VERSION_PATCH(driver_version));
        driver_info += fmt::format("Vulkan API Version: {}.{}.{}\n",
            VK_API_VERSION_MAJOR(api_version),
            VK_API_VERSION_MINOR(api_version),
            VK_API_VERSION_PATCH(api_version));
        driver_info += fmt::format("Driver ID: {}\n", static_cast<u32>(driver_id));

        // Vendor and device IDs
        driver_info += fmt::format("Vendor ID: {:#04x}\n", props.vendorID);
        driver_info += fmt::format("Device ID: {:#04x}\n", props.deviceID);

        // Extensions - separate QCOM extensions from others
        driver_info += "\n=== Loaded Vulkan Extensions ===\n";
        std::vector<std::string> qcom_exts;
        std::vector<std::string> other_exts;

        for (const auto& ext : loaded_extensions) {
            if (ext.find("QCOM") != std::string::npos || ext.find("qcom") != std::string::npos) {
                qcom_exts.push_back(ext);
            } else {
                other_exts.push_back(ext);
            }
        }

        // Log QCOM extensions first
        if (!qcom_exts.empty()) {
            driver_info += "\nQualcomm Proprietary Extensions:\n";
            for (const auto& ext : qcom_exts) {
                driver_info += fmt::format("  - {}\n", ext);
            }
        }

        // Log other extensions
        if (!other_exts.empty()) {
            driver_info += "\nStandard Extensions:\n";
            for (const auto& ext : other_exts) {
                driver_info += fmt::format("  - {}\n", ext);
            }
        }

        driver_info += fmt::format("\nTotal Extensions Loaded: {}\n", loaded_extensions.size());

        GPU::Logging::GPULogger::GetInstance().LogDriverDebugInfo(driver_info);
    }
}

void Device::ShutdownGPULogging() {
    if (GPU::Logging::GPULogger::GetInstance().IsInitialized()) {
        GPU::Logging::GPULogger::GetInstance().Shutdown();
    }
}

} // namespace Vulkan
