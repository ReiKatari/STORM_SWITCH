// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <exception>
#include <filesystem>
#include <system_error>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <iostream>
#include <memory>
#include <span>
#include <thread>
#include <vector>
#include <bit>
#include <numeric>
#include "common/cityhash.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/memory_detect.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "common/thermal_governor.h"
#include "common/thread.h"
#include "common/thread_worker.h"
#include "core/core.h"
#include "core/perf_bottleneck.h"
#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "shader_recompiler/backend/spirv/spirv_lite_shader_tier.h"
#include "shader_recompiler/environment.h"
#include "shader_recompiler/frontend/maxwell/control_flow.h"
#include "shader_recompiler/frontend/maxwell/translate_program.h"
#include "shader_recompiler/program_header.h"
#include "video_core/dirty_flags.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/memory_manager.h"
#include "video_core/nx2.h"
#include "video_core/oot_network.h"
#include "video_core/renderer_vulkan/async_draw_policy.h"
#include "video_core/renderer_vulkan/fixed_pipeline_state.h"
#include "video_core/renderer_vulkan/maxwell_to_vk.h"
#include "video_core/renderer_vulkan/pipeline_helper.h"
#include "video_core/renderer_vulkan/pipeline_statistics.h"
#include "video_core/renderer_vulkan/vk_compute_pipeline.h"
#include "video_core/renderer_vulkan/vk_descriptor_pool.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache_io.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/vk_state_tracker.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/renderer_vulkan/vk_wave_fp16_policy.h"
#include "video_core/shader_cache.h"
#include "video_core/shader_environment.h"
#include "video_core/shader_notify.h"
#include "video_core/surface.h"
#include "video_core/textures/workers.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"
#include "video_core/gpu_logging/gpu_logging.h"

#ifdef __ANDROID__
#include <time.h>
#include "../../android/app/src/main/jni/android_settings.h"
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Vulkan {

[[maybe_unused]] inline VkImageLayout GetEffectiveLocalReadLayout(const Device& device) {
    return device.IsKhrDynamicRenderingLocalReadSupported() ? VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR
                                                            : VK_IMAGE_LAYOUT_GENERAL;
}

namespace {
using Shader::Backend::SPIRV::EmitSPIRV;
using Shader::Maxwell::ConvertLegacyToGeneric;
using Shader::Maxwell::GenerateGeometryPassthrough;
using Shader::Maxwell::MergeDualVertexPrograms;
using Shader::Maxwell::TranslateProgram;
using VideoCommon::ComputeEnvironment;
using VideoCommon::FileEnvironment;
using VideoCommon::GenericEnvironment;
using VideoCommon::GraphicsEnvironment;

constexpr u32 CACHE_VERSION = 40;
constexpr size_t VULKAN_CACHE_FLUSH_PIPELINES = 200;
constexpr size_t VULKAN_CACHE_FLUSH_MIN_SECONDS = 120;
constexpr std::array<char, 8> VULKAN_CACHE_MAGIC_NUMBER{'y', 'u', 'z', 'u', 'v', 'k', 'c', 'h'};

#pragma pack(push, 1)
struct VulkanDriverPipelineCacheHeader {
    std::array<char, 8> magic_number;
    u32 cache_version;
    u32 vendor_id;
    u32 device_id;
    u32 driver_version;
    std::array<u8, VK_UUID_SIZE> pipeline_cache_uuid;
};
#pragma pack(pop)

template <typename Container>
auto MakeSpan(Container& container) {
    return std::span(container.data(), container.size());
}

Shader::OutputTopology MaxwellToOutputTopology(Maxwell::PrimitiveTopology topology) {
    switch (topology) {
    case Maxwell::PrimitiveTopology::Points:
        return Shader::OutputTopology::PointList;
    case Maxwell::PrimitiveTopology::LineStrip:
        return Shader::OutputTopology::LineStrip;
    default:
        return Shader::OutputTopology::TriangleStrip;
    }
}

Shader::CompareFunction MaxwellToCompareFunction(Maxwell::ComparisonOp comparison) {
    switch (comparison) {
    case Maxwell::ComparisonOp::Never_D3D:
    case Maxwell::ComparisonOp::Never_GL:
        return Shader::CompareFunction::Never;
    case Maxwell::ComparisonOp::Less_D3D:
    case Maxwell::ComparisonOp::Less_GL:
        return Shader::CompareFunction::Less;
    case Maxwell::ComparisonOp::Equal_D3D:
    case Maxwell::ComparisonOp::Equal_GL:
        return Shader::CompareFunction::Equal;
    case Maxwell::ComparisonOp::LessEqual_D3D:
    case Maxwell::ComparisonOp::LessEqual_GL:
        return Shader::CompareFunction::LessThanEqual;
    case Maxwell::ComparisonOp::Greater_D3D:
    case Maxwell::ComparisonOp::Greater_GL:
        return Shader::CompareFunction::Greater;
    case Maxwell::ComparisonOp::NotEqual_D3D:
    case Maxwell::ComparisonOp::NotEqual_GL:
        return Shader::CompareFunction::NotEqual;
    case Maxwell::ComparisonOp::GreaterEqual_D3D:
    case Maxwell::ComparisonOp::GreaterEqual_GL:
        return Shader::CompareFunction::GreaterThanEqual;
    case Maxwell::ComparisonOp::Always_D3D:
    case Maxwell::ComparisonOp::Always_GL:
        return Shader::CompareFunction::Always;
    }
    LOG_ERROR(Render_Vulkan, "Unimplemented comparison op={}", comparison);
    return Shader::CompareFunction::Always;
}

Shader::AttributeType CastAttributeType(const FixedPipelineState::VertexAttribute& attr) {
    if (attr.enabled == 0) {
        return Shader::AttributeType::Disabled;
    }
    switch (attr.Type()) {
    case Maxwell::VertexAttribute::Type::UnusedEnumDoNotUseBecauseItWillGoAway:
        ASSERT_MSG(false, "Invalid vertex attribute type!");
        return Shader::AttributeType::Disabled;
    case Maxwell::VertexAttribute::Type::SNorm:
    case Maxwell::VertexAttribute::Type::UNorm:
    case Maxwell::VertexAttribute::Type::Float:
        return Shader::AttributeType::Float;
    case Maxwell::VertexAttribute::Type::SInt:
        return Shader::AttributeType::SignedInt;
    case Maxwell::VertexAttribute::Type::UInt:
        return Shader::AttributeType::UnsignedInt;
    case Maxwell::VertexAttribute::Type::UScaled:
        return Shader::AttributeType::UnsignedScaled;
    case Maxwell::VertexAttribute::Type::SScaled:
        return Shader::AttributeType::SignedScaled;
    }
    return Shader::AttributeType::Float;
}

Shader::AttributeType AttributeType(const FixedPipelineState& state, size_t index) {
    switch (state.DynamicAttributeType(index)) {
    case 0:
        return Shader::AttributeType::Disabled;
    case 1:
        return Shader::AttributeType::Float;
    case 2:
        return Shader::AttributeType::SignedInt;
    case 3:
        return Shader::AttributeType::UnsignedInt;
    }
    return Shader::AttributeType::Disabled;
}

// Drop generic geometry outputs the fragment shader never reads (stays within 128 output limit).
void PruneUnreadGeometryOutputs(Shader::IR::Program& geometry, const Shader::IR::Program& fragment,
                                const GraphicsPipelineCacheKey& key, bool native_passthrough) {
    const Shader::Info& fs{fragment.info};
    Shader::VaryingState& stores{geometry.info.stores};
    if (fragment.stage != Shader::Stage::Fragment || key.state.xfb_enabled ||
        (geometry.is_geometry_passthrough && native_passthrough) || fs.loads_indexed_attributes ||
        fs.loads.Legacy() || stores.Legacy()) {
        return;
    }
    for (size_t index = 0; index < Shader::IR::NUM_GENERICS; ++index) {
        if (!fs.loads.Generic(index)) {
            for (size_t element = 0; element < 4; ++element) {
                stores.Set(Shader::IR::Attribute::Generic0X + index * 4 + element, false);
            }
        }
    }
}

Shader::RuntimeInfo MakeRuntimeInfo(std::span<const Shader::IR::Program> programs,
                                    const GraphicsPipelineCacheKey& key,
                                    const Shader::IR::Program& program,
                                    const Shader::IR::Program* previous_program,
                                    const Vulkan::Device& device) {
    Shader::RuntimeInfo info;
    if (previous_program) {
        info.previous_stage_stores = previous_program->info.stores;
        info.previous_stage_legacy_stores_mapping = previous_program->info.legacy_stores_mapping;
        if (previous_program->is_geometry_passthrough) {
            info.previous_stage_stores.mask |= previous_program->info.passthrough.mask;
        }
    } else {
        info.previous_stage_stores.mask.set();
    }
    if (previous_program && previous_program->stage == Shader::Stage::Mesh) {
        for (const u32 line : previous_program->mesh.primitive_lines) {
            const auto attribute{static_cast<Shader::IR::Attribute>(line)};
            if (Shader::IR::IsGeneric(attribute)) {
                info.per_primitive_generics.set(Shader::IR::GenericAttributeIndex(attribute));
            }
        }
    }
    const Shader::Stage stage{program.stage};
    info.compat = VideoCommon::GetActiveShaderCompatFlags();
    const bool has_geometry{key.unique_hashes[4] != 0 && !programs[4].is_geometry_passthrough &&
                            device.UseGeometryShaders()};
    const bool gl_ndc{key.state.ndc_minus_one_to_one != 0};
    const float point_size{std::bit_cast<float>(key.state.point_size)};
    switch (stage) {
    case Shader::Stage::VertexB:
        if (!has_geometry) {
            if (key.state.topology == Maxwell::PrimitiveTopology::Points) {
                info.fixed_state_point_size = point_size;
            }
            if (key.state.xfb_enabled) {
                if (device.IsExtTransformFeedbackSupported()) {
                    auto [varyings, count] =
                        VideoCommon::MakeTransformFeedbackVaryings(key.state.xfb_state);
                    info.xfb_varyings = varyings;
                    info.xfb_count = count;
                } else {
                    LOG_WARNING(Render_Vulkan, "XFB requested in pipeline key but device lacks VK_EXT_transform_feedback; ignoring XFB decorations");
                }
            }
            info.convert_depth_mode = gl_ndc;
        }
        if (key.state.dynamic_vertex_input) {
            for (size_t index = 0; index < Maxwell::NumVertexAttributes; ++index) {
                info.generic_input_types[index] = AttributeType(key.state, index);
            }
        } else {
            std::ranges::transform(key.state.attributes, info.generic_input_types.begin(),
                                   &CastAttributeType);
        }
        break;
    case Shader::Stage::TessellationEval:
        info.tess_clockwise = key.state.tessellation_clockwise != 0;
        info.tess_primitive = [&key] {
            const u32 raw{key.state.tessellation_primitive.Value()};
            switch (static_cast<Maxwell::Tessellation::DomainType>(raw)) {
            case Maxwell::Tessellation::DomainType::Isolines:
                return Shader::TessPrimitive::Isolines;
            case Maxwell::Tessellation::DomainType::Triangles:
                return Shader::TessPrimitive::Triangles;
            case Maxwell::Tessellation::DomainType::Quads:
                return Shader::TessPrimitive::Quads;
            }
            ASSERT(false);
            return Shader::TessPrimitive::Triangles;
        }();
        info.tess_spacing = [&] {
            const u32 raw{key.state.tessellation_spacing};
            switch (static_cast<Maxwell::Tessellation::Spacing>(raw)) {
            case Maxwell::Tessellation::Spacing::Integer:
                return Shader::TessSpacing::Equal;
            case Maxwell::Tessellation::Spacing::FractionalOdd:
                return Shader::TessSpacing::FractionalOdd;
            case Maxwell::Tessellation::Spacing::FractionalEven:
                return Shader::TessSpacing::FractionalEven;
            }
            ASSERT(false);
            return Shader::TessSpacing::Equal;
        }();
        break;
    case Shader::Stage::Mesh:
        info.convert_depth_mode = gl_ndc;
        if (program.mesh.topology == 0) {
            info.fixed_state_point_size = point_size;
        }
        break;
    case Shader::Stage::Geometry:
        if (program.output_topology == Shader::OutputTopology::PointList) {
            info.fixed_state_point_size = point_size;
        }
        if (key.state.xfb_enabled != 0) {
            if (device.IsExtTransformFeedbackSupported()) {
                auto [varyings, count] =
                    VideoCommon::MakeTransformFeedbackVaryings(key.state.xfb_state);
                info.xfb_varyings = varyings;
                info.xfb_count = count;
            } else {
                LOG_WARNING(Render_Vulkan, "XFB requested in pipeline key but device lacks VK_EXT_transform_feedback; ignoring XFB decorations");
            }
        }
        info.convert_depth_mode = program.is_geometry_passthrough ? false : gl_ndc;
        break;
    case Shader::Stage::Fragment: {
        info.alpha_test_func = MaxwellToCompareFunction(
            key.state.UnpackComparisonOp(key.state.alpha_test_func.Value()));
        info.alpha_test_reference = std::bit_cast<float>(key.state.alpha_test_ref);

        info.dual_source_blend = key.state.attachment0_dual_source_blend != 0;

        if (device.IsMoltenVK()) {
            for (size_t i = 0; i < 8; ++i) {
                const auto format = static_cast<Tegra::RenderTargetFormat>(key.state.color_formats[i]);
                const auto pixel_format = VideoCore::Surface::PixelFormatFromRenderTargetFormat(format);
                if (VideoCore::Surface::IsPixelFormatInteger(pixel_format)) {
                    if (VideoCore::Surface::IsPixelFormatSignedInteger(pixel_format)) {
                        info.color_output_types[i] = Shader::AttributeType::SignedInt;
                    } else {
                        info.color_output_types[i] = Shader::AttributeType::UnsignedInt;
                    }
                } else {
                    info.color_output_types[i] = Shader::AttributeType::Float;
                }
            }
        }
        break;
    }
    default:
        break;
    }
    switch (key.state.topology) {
    case Maxwell::PrimitiveTopology::Points:
        info.input_topology = Shader::InputTopology::Points;
        break;
    case Maxwell::PrimitiveTopology::Lines:
    case Maxwell::PrimitiveTopology::LineLoop:
    case Maxwell::PrimitiveTopology::LineStrip:
        info.input_topology = Shader::InputTopology::Lines;
        break;
    case Maxwell::PrimitiveTopology::Triangles:
    case Maxwell::PrimitiveTopology::TriangleStrip:
    case Maxwell::PrimitiveTopology::TriangleFan:
    case Maxwell::PrimitiveTopology::Quads:
    case Maxwell::PrimitiveTopology::QuadStrip:
    case Maxwell::PrimitiveTopology::Polygon:
    case Maxwell::PrimitiveTopology::Patches:
        info.input_topology = Shader::InputTopology::Triangles;
        break;
    case Maxwell::PrimitiveTopology::LinesAdjacency:
    case Maxwell::PrimitiveTopology::LineStripAdjacency:
        info.input_topology = Shader::InputTopology::LinesAdjacency;
        break;
    case Maxwell::PrimitiveTopology::TrianglesAdjacency:
    case Maxwell::PrimitiveTopology::TriangleStripAdjacency:
        info.input_topology = Shader::InputTopology::TrianglesAdjacency;
        break;
    }
    info.force_early_z = key.state.early_z != 0;
    info.y_negate = key.state.y_negate != 0;
    return info;
}

size_t GetTotalPipelineWorkers(const Device& device) {
    if (device.HasBrokenParallelShaderCompiling()) {
        return 1ULL;
    }
    const size_t hardware_threads = static_cast<size_t>(std::thread::hardware_concurrency());
    const u32 user_threads = Settings::values.pipeline_worker_threads.GetValue();
    size_t num_workers;
    if (user_threads > 0) {
        num_workers = std::clamp<size_t>(user_threads, 1ULL, std::max<size_t>(1ULL, hardware_threads));
    } else {
        // Scale steady-state worker count with host core count (2..12 on Desktop, 2..4 on Android)
#ifdef __ANDROID__
        const size_t auto_threads = std::clamp<size_t>(hardware_threads / 2ULL, 2ULL, 4ULL);
#else
        const size_t auto_threads = std::clamp<size_t>(hardware_threads / 2ULL, 2ULL, 12ULL);
#endif
        if (Settings::values.storm_lowend_turbo.GetValue()) {
            num_workers = 1ULL;
        } else if (Settings::values.eco_thermal_mode.GetValue()) {
#ifdef __ANDROID__
            num_workers = std::min<size_t>(auto_threads, 2ULL);
#else
            num_workers = std::min<size_t>(auto_threads, 6ULL);
#endif
        } else {
            num_workers = auto_threads;
        }
    }

    if (device.IsMalisx2()) {
        // Mesa kraid/Bifrost compiler in malisx2 is multi-thread safe; allow up to 3 workers on mobile
        num_workers = std::clamp<size_t>(num_workers, 1ULL, 3ULL);
    } else if (device.IsMali() ||
               device.GetDriverID() == VK_DRIVER_ID_ARM_PROPRIETARY ||
               device.GetVendorName() == "ARM" ||
               device.GetDriverName().find("panvk") != std::string::npos) {
        num_workers = std::clamp<size_t>(num_workers, 1ULL, 2ULL);
    }

#ifdef __ANDROID__
    num_workers = std::min<size_t>(num_workers, 4ULL);
#endif
    if (Settings::values.smart_shader_throttle.GetValue()) {
#ifdef __ANDROID__
        num_workers = std::min<size_t>(num_workers, 2ULL);
#else
        num_workers = std::min<size_t>(num_workers, 4ULL);
#endif
    }

    return std::max<size_t>(num_workers, 1ULL);
}

size_t GetMaxPipelineWorkerCapacity(const Device& device) {
    if (device.HasBrokenParallelShaderCompiling()) {
        return 1ULL;
    }
    const size_t hardware_threads = static_cast<size_t>(std::thread::hardware_concurrency());
    const u32 user_threads = Settings::values.pipeline_worker_threads.GetValue();
    if (user_threads > 0) {
        return std::clamp<size_t>(user_threads, 1ULL, std::max<size_t>(1ULL, hardware_threads));
    }
    if (Settings::values.storm_lowend_turbo.GetValue()) {
        return 1ULL;
    }
    if (device.IsMalisx2()) {
        return 3ULL;
    }
    if (device.IsMali() ||
        device.GetDriverID() == VK_DRIVER_ID_ARM_PROPRIETARY ||
        device.GetVendorName() == "ARM" ||
        device.GetDriverName().find("panvk") != std::string::npos) {
        return 2ULL;
    }
#ifdef __ANDROID__
    const size_t burst_cap = Settings::values.eco_thermal_mode.GetValue()
                                 ? 3ULL
                                 : std::clamp<size_t>(hardware_threads > 2 ? hardware_threads - 2 : 2,
                                                      2ULL, 6ULL);
#else
    // Reserve 4 logical threads for emulation CPU/GPU/audio/OS while letting 16-32 thread PCs
    // dynamically scale background shader compilation up to 24 workers when CPU cores are idle.
    const size_t desktop_headroom = hardware_threads > 4 ? (hardware_threads - 4) : hardware_threads;
    const size_t burst_cap = Settings::values.eco_thermal_mode.GetValue()
                                 ? std::clamp<size_t>(hardware_threads / 2ULL, 2ULL, 8ULL)
                                 : std::clamp<size_t>(desktop_headroom, 2ULL, 24ULL);
#endif
    return std::max<size_t>(burst_cap, GetTotalPipelineWorkers(device));
}

[[nodiscard]] bool IsLowRamHost(const Device& device) noexcept {
    if (device.IsLowRamAndroid()) {
        return true;
    }
    const u64 host_ram = Common::GetMemInfo().TotalPhysicalMemory;
    return host_ram > 0 && host_ram <= (4608ULL * 1024ULL * 1024ULL);
}

[[nodiscard]] bool ShouldPreferRelaxedFragmentPrecision(const Device& device) noexcept {
    return device.IsTileBasedGpu() && (device.IsMaliValhallOrNewer() || device.IsQualcomm() || device.IsTurnip()) && !Settings::IsGPULevelHigh() && !Settings::IsGPULevelExtreme();
}
[[nodiscard]] bool ShouldEnableLiteShaderTier() noexcept {
    const auto mode = Settings::values.lite_shader_tier.GetValue();
    return mode == Settings::LiteShaderTierMode::On || (mode == Settings::LiteShaderTierMode::Auto && Common::ThermalGovernor::Instance().Level() >= Common::ThermalLevel::Moderate);
}

std::optional<double> SampleHostCpuUtilizationPct(u64& prev_idle, u64& prev_total) {
#ifdef _WIN32
    u64 idle_ticks = 0;
    u64 total_ticks = 0;
    FILETIME ft_idle{}, ft_kernel{}, ft_user{};
    if (!GetSystemTimes(&ft_idle, &ft_kernel, &ft_user)) {
        return std::nullopt;
    }
    const auto to_u64 = [](const FILETIME& ft) -> u64 {
        return (static_cast<u64>(ft.dwHighDateTime) << 32) | static_cast<u64>(ft.dwLowDateTime);
    };
    idle_ticks = to_u64(ft_idle);
    total_ticks = to_u64(ft_kernel) + to_u64(ft_user);
    const u64 prev_i = prev_idle;
    const u64 prev_t = prev_total;
    prev_idle = idle_ticks;
    prev_total = total_ticks;
    if (prev_t == 0 || total_ticks <= prev_t) {
        return std::nullopt;
    }
    const u64 delta_total = total_ticks - prev_t;
    const u64 delta_idle = idle_ticks >= prev_i ? (idle_ticks - prev_i) : 0;
    const double busy = delta_total > delta_idle
                            ? static_cast<double>(delta_total - delta_idle)
                            : 0.0;
    return std::clamp((busy * 100.0) / static_cast<double>(delta_total), 0.0, 100.0);
#elif defined(__ANDROID__)
    // /proc/stat is SELinux-restricted on Android 8+ (API 26+); measure process CPU time
    // against wall-clock monotonic time normalized by online logical core count.
    struct timespec proc_ts{};
    struct timespec wall_ts{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &proc_ts) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &wall_ts) != 0) {
        return std::nullopt;
    }
    const u64 proc_ns = static_cast<u64>(proc_ts.tv_sec) * 1'000'000'000ULL +
                        static_cast<u64>(proc_ts.tv_nsec);
    const u64 wall_ns = static_cast<u64>(wall_ts.tv_sec) * 1'000'000'000ULL +
                        static_cast<u64>(wall_ts.tv_nsec);
    const u64 prev_proc = prev_idle;
    const u64 prev_wall = prev_total;
    prev_idle = proc_ns;
    prev_total = wall_ns;
    if (prev_wall == 0 || wall_ns <= prev_wall || proc_ns < prev_proc) {
        return std::nullopt;
    }
    const u64 delta_proc = proc_ns - prev_proc;
    const u64 delta_wall = wall_ns - prev_wall;
    const double hw_cores =
        static_cast<double>((std::max)(std::thread::hardware_concurrency(), 1U));
    return std::clamp((static_cast<double>(delta_proc) * 100.0) /
                          (static_cast<double>(delta_wall) * hw_cores),
                      0.0, 100.0);
#elif defined(__linux__)
    u64 idle_ticks = 0;
    u64 total_ticks = 0;
    std::ifstream stat_file("/proc/stat");
    std::string tag;
    u64 user = 0, nice = 0, system = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
    if (!(stat_file >> tag >> user >> nice >> system >> idle >> iowait >> irq >> softirq >> steal) ||
        tag != "cpu") {
        return std::nullopt;
    }
    idle_ticks = idle + iowait;
    total_ticks = user + nice + system + idle + iowait + irq + softirq + steal;
    const u64 prev_i = prev_idle;
    const u64 prev_t = prev_total;
    prev_idle = idle_ticks;
    prev_total = total_ticks;
    if (prev_t == 0 || total_ticks <= prev_t) {
        return std::nullopt;
    }
    const u64 delta_total = total_ticks - prev_t;
    const u64 delta_idle = idle_ticks >= prev_i ? (idle_ticks - prev_i) : 0;
    const double busy = delta_total > delta_idle
                            ? static_cast<double>(delta_total - delta_idle)
                            : 0.0;
    return std::clamp((busy * 100.0) / static_cast<double>(delta_total), 0.0, 100.0);
#else
    (void)prev_idle;
    (void)prev_total;
    return std::nullopt;
#endif
}

size_t ComputeDynamicPipelineWorkers(size_t base_workers, size_t max_capacity, size_t floor_workers,
                                     size_t current_workers, double ema_ms,
                                     std::optional<double> cpu_pct, bool has_backlog,
                                     bool allow_burst, bool protect_floor) {
    if (allow_burst && has_backlog && ema_ms <= 24.0 &&
        (cpu_pct.has_value() ? (*cpu_pct < 58.0) : (ema_ms <= 19.0))) {
        const size_t step = (std::max<size_t>)(1, (max_capacity - base_workers) / 3);
        return (std::min)(max_capacity, (std::max)(current_workers, base_workers) + step);
    }
    if (!protect_floor && (ema_ms > 40.0 || (cpu_pct.has_value() && *cpu_pct >= 85.0))) {
        return floor_workers;
    }
    if (!protect_floor && (ema_ms > 32.0 || (cpu_pct.has_value() && *cpu_pct >= 72.0))) {
        return (std::max)(floor_workers, (base_workers * 2) / 3);
    }
    if (current_workers > base_workers && !has_backlog) {
        return current_workers - 1;
    }
    return base_workers;
}

} // Anonymous namespace

size_t ComputePipelineCacheKey::Hash() const noexcept {
    const u64 hash = Common::CityHash64(reinterpret_cast<const char*>(this), sizeof *this);
    return static_cast<size_t>(hash);
}

bool ComputePipelineCacheKey::operator==(const ComputePipelineCacheKey& rhs) const noexcept {
    return std::memcmp(&rhs, this, sizeof *this) == 0;
}

size_t GraphicsPipelineCacheKey::Hash() const noexcept {
    const u64 hash = Common::CityHash64(reinterpret_cast<const char*>(this), Size());
    return static_cast<size_t>(hash);
}

bool GraphicsPipelineCacheKey::operator==(const GraphicsPipelineCacheKey& rhs) const noexcept {
    if (unique_hashes != rhs.unique_hashes) {
        return false;
    }
    return std::memcmp(reinterpret_cast<const char*>(this) + sizeof(unique_hashes),
                       reinterpret_cast<const char*>(&rhs) + sizeof(unique_hashes),
                       Size() - sizeof(unique_hashes)) == 0;
}

PipelineCache::PipelineCache(Tegra::MaxwellDeviceMemoryManager& device_memory_,
                             const Device& device_, Scheduler& scheduler_,
                             DescriptorPool& descriptor_pool_,
                             GuestDescriptorQueue& guest_descriptor_queue_,
                             DescriptorBufferRing& descriptor_buffer_ring_,
                             RenderPassCache& render_pass_cache_, BufferCache& buffer_cache_,
                             TextureCache& texture_cache_, VideoCore::ShaderNotify& shader_notify_)
    : VideoCommon::ShaderCache{device_memory_}, device{device_}, scheduler{scheduler_},
      descriptor_pool{descriptor_pool_}, guest_descriptor_queue{guest_descriptor_queue_},
      descriptor_buffer_ring{descriptor_buffer_ring_},
      render_pass_cache{render_pass_cache_}, buffer_cache{buffer_cache_},
      texture_cache{texture_cache_}, shader_notify{shader_notify_},
      use_asynchronous_shaders{Settings::values.use_asynchronous_shaders.GetValue()},
      use_vulkan_pipeline_cache{Settings::values.use_vulkan_driver_pipeline_cache.GetValue()},
      workers(GetMaxPipelineWorkerCapacity(device),
              "VkPipelineBuilder", {},
              Common::ThreadPlacement::Efficiency),
      base_worker_count{GetTotalPipelineWorkers(device)},
      max_worker_capacity{GetMaxPipelineWorkerCapacity(device)},
      serialization_thread(1, "VkPipelineSerialization", {},
                           Common::ThreadPlacement::Background) {
    workers.SetMaxActiveWorkers(base_worker_count);
    const auto& float_control{device.FloatControlProperties()};
    const VkDriverId driver_id{device.GetDriverID()};
    const VkShaderStageFlags subgroup_stages{device.GetSubgroupSupportedStages()};
    const auto subgroup_stage_bit{[subgroup_stages](VkShaderStageFlags flag, Shader::Stage stage) {
        return (subgroup_stages & flag) != 0 ? (1u << static_cast<u32>(stage)) : 0u;
    }};
    u32 supported_subgroup_stages{
        subgroup_stage_bit(VK_SHADER_STAGE_VERTEX_BIT, Shader::Stage::VertexA) |
        subgroup_stage_bit(VK_SHADER_STAGE_VERTEX_BIT, Shader::Stage::VertexB) |
        subgroup_stage_bit(VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
                           Shader::Stage::TessellationControl) |
        subgroup_stage_bit(VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
                           Shader::Stage::TessellationEval) |
        subgroup_stage_bit(VK_SHADER_STAGE_GEOMETRY_BIT, Shader::Stage::Geometry) |
        subgroup_stage_bit(VK_SHADER_STAGE_FRAGMENT_BIT, Shader::Stage::Fragment) |
        subgroup_stage_bit(VK_SHADER_STAGE_COMPUTE_BIT, Shader::Stage::Compute) |
        subgroup_stage_bit(VK_SHADER_STAGE_TASK_BIT_EXT, Shader::Stage::Task) |
        subgroup_stage_bit(VK_SHADER_STAGE_MESH_BIT_EXT, Shader::Stage::Mesh)};
    if (driver_id == VK_DRIVER_ID_MESA_TURNIP) {
        supported_subgroup_stages &= ~(1u << static_cast<u32>(Shader::Stage::Geometry));
    }
    profile = Shader::Profile{
        .supported_spirv = device.SupportedSpirvVersion(),
        .unified_descriptor_binding = true,
        .support_descriptor_aliasing = device.IsDescriptorAliasingSupported(),
        .support_int8 = device.IsInt8Supported(),
        .support_uniform_and_storage_buffer_8bit =
            device.IsUniformAndStorageBuffer8BitAccessSupported(),
        .support_storage_buffer_8bit = device.IsStorageBuffer8BitAccessSupported(),
        .support_int16 = device.IsShaderInt16Supported(),
        .support_uniform_and_storage_buffer_16bit =
            device.IsUniformAndStorageBuffer16BitAccessSupported(),
        .support_storage_buffer_16bit = device.IsStorageBuffer16BitAccessSupported(),
        .support_int64 = device.IsShaderInt64Supported(),
        .support_vertex_instance_id = false,
        .support_float_controls = device.IsKhrShaderFloatControlsSupported(),
        .support_separate_denorm_behavior =
            float_control.denormBehaviorIndependence == VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_ALL,
        .support_separate_rounding_mode =
            float_control.roundingModeIndependence == VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_ALL,
        .support_fp16_denorm_preserve = float_control.shaderDenormPreserveFloat16 != VK_FALSE,
        .support_fp32_denorm_preserve = float_control.shaderDenormPreserveFloat32 != VK_FALSE,
        .support_fp16_denorm_flush = float_control.shaderDenormFlushToZeroFloat16 != VK_FALSE,
        .support_fp32_denorm_flush = float_control.shaderDenormFlushToZeroFloat32 != VK_FALSE,
        .support_fp16_signed_zero_nan_preserve =
            float_control.shaderSignedZeroInfNanPreserveFloat16 != VK_FALSE,
        .support_fp32_signed_zero_nan_preserve =
            float_control.shaderSignedZeroInfNanPreserveFloat32 != VK_FALSE,
        .support_fp64_signed_zero_nan_preserve =
            float_control.shaderSignedZeroInfNanPreserveFloat64 != VK_FALSE,
        .support_explicit_workgroup_layout = device.IsKhrWorkgroupMemoryExplicitLayoutSupported(),
        .support_workgroup_layout_8bit_access =
            device.IsWorkgroupMemoryExplicitLayout8BitAccessSupported(),
        .support_workgroup_layout_16bit_access =
            device.IsWorkgroupMemoryExplicitLayout16BitAccessSupported(),
        .support_shader_quad_control = device.IsKhrShaderQuadControlSupported(),
        .support_quad_shuffles = device.IsSubgroupFeatureSupported(VK_SUBGROUP_FEATURE_QUAD_BIT),
        .support_vote = device.IsSubgroupFeatureSupported(VK_SUBGROUP_FEATURE_VOTE_BIT),
        .supported_subgroup_stages = supported_subgroup_stages,
        .support_viewport_index_layer_non_geometry =
            device.IsExtShaderViewportIndexLayerSupported(),
        .support_viewport_mask = device.IsNvViewportArray2Supported(),
        .support_typeless_image_loads = device.IsFormatlessImageLoadSupported(),
        .support_demote_to_helper_invocation =
            device.IsExtShaderDemoteToHelperInvocationSupported(),
        .support_int64_atomics = device.IsExtShaderAtomicInt64Supported(),
        .support_shared_int64_atomics = device.IsSharedInt64AtomicsSupported(),
        .support_derivative_control = true,
        .support_geometry_shader_passthrough = device.IsNvGeometryShaderPassthroughSupported(),
        .support_native_ndc = device.IsExtDepthClipControlSupported(),
        .support_scaled_attributes = !device.MustEmulateScaledFormats(),
        .support_multi_viewport = device.SupportsMultiViewport(),
        .support_geometry_streams = device.AreTransformFeedbackGeometryStreamsSupported(),
        .support_sampled_image_array_nonuniform_indexing =
            device.IsSampledImageArrayNonUniformIndexingSupported(),
        .support_storage_image_array_nonuniform_indexing =
            device.IsStorageImageArrayNonUniformIndexingSupported(),
        .support_uniform_texel_buffer_array_nonuniform_indexing =
            device.IsUniformTexelBufferArrayNonUniformIndexingSupported(),
        .support_storage_texel_buffer_array_nonuniform_indexing =
            device.IsStorageTexelBufferArrayNonUniformIndexingSupported(),

        .warp_size_potentially_larger_than_guest = device.IsWarpSizePotentiallyBiggerThanGuest(),

        .lower_left_origin_mode = false,
        .need_declared_frag_colors = false,
        .need_gather_subpixel_offset = driver_id == VK_DRIVER_ID_AMD_PROPRIETARY ||
                                       driver_id == VK_DRIVER_ID_AMD_OPEN_SOURCE ||
                                       driver_id == VK_DRIVER_ID_MESA_RADV ||
                                       driver_id == VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS ||
                                       driver_id == VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA ||
                                       driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY ||
                                       driver_id == VK_DRIVER_ID_MESA_TURNIP,
        .support_texture_gather_offsets = !(device.IsQualcomm() || device.IsMali()),

        .has_broken_spirv_clamp = driver_id == VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS ||
                                  driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY ||
                                  driver_id == VK_DRIVER_ID_MESA_TURNIP ||
                                  driver_id == VK_DRIVER_ID_ARM_PROPRIETARY ||
                                  driver_id == VK_DRIVER_ID_MESA_PANVK,
        .has_broken_spirv_position_input =
            driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY ||
            ((driver_id == VK_DRIVER_ID_ARM_PROPRIETARY ||
              driver_id == VK_DRIVER_ID_MESA_PANVK) && !device.IsMalisx2()),
        .has_broken_unsigned_image_offsets = false,
        .has_broken_signed_operations = false,
        .has_broken_fp16_float_controls = driver_id == VK_DRIVER_ID_NVIDIA_PROPRIETARY ||
                                          driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY ||
                                          driver_id == VK_DRIVER_ID_MESA_TURNIP ||
                                          driver_id == VK_DRIVER_ID_ARM_PROPRIETARY ||
                                          driver_id == VK_DRIVER_ID_MESA_PANVK,
        .has_broken_fp32_denorm_flush = driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY,
        .ignore_nan_fp_comparisons = false,
        .has_broken_spirv_subgroup_mask_vector_extract_dynamic =
            driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY ||
            ((driver_id == VK_DRIVER_ID_ARM_PROPRIETARY ||
              driver_id == VK_DRIVER_ID_MESA_PANVK) && !device.IsMalisx2()),
        .max_subgroup_size =
            device.GetMaxSubgroupSize() > 0U ? device.GetMaxSubgroupSize() : 32U,
        .has_broken_robust =
            device.IsNvidia() && device.GetNvidiaArch() <= NvidiaArchitecture::Arch_Pascal,
        .min_ssbo_alignment = device.GetStorageBufferAlignment(),
        .max_user_clip_distances = device.GetMaxUserClipDistances()
    };
    Apply16BitStorageAndFp16Policy(device, profile);

    host_info = Shader::HostTranslateInfo{
        .min_ssbo_alignment = device.GetStorageBufferAlignment(),
        .max_per_stage_descriptor_sampled_images = device.GetMaxPerStageDescriptorSampledImages(),
        .max_per_stage_resources = device.GetMaxPerStageResources(),
        .max_per_stage_descriptor_storage_buffers = device.GetMaxPerStageDescriptorStorageBuffers(),
        .max_per_stage_descriptor_samplers = device.GetMaxPerStageDescriptorSamplers(),
        .max_descriptor_set_samplers = device.GetMaxDescriptorSetSamplers(),
        .max_descriptor_set_uniform_buffers = device.GetMaxDescriptorSetUniformBuffers(),
        .max_descriptor_set_uniform_buffers_dynamic = device.GetMaxDescriptorSetUniformBuffersDynamic(),
        .max_descriptor_set_storage_buffers = device.GetMaxDescriptorSetStorageBuffers(),
        .max_descriptor_set_storage_buffers_dynamic = device.GetMaxDescriptorSetStorageBuffersDynamic(),
        .max_descriptor_set_sampled_images = device.GetMaxDescriptorSetSampledImages(),
        .max_descriptor_set_storage_images = device.GetMaxDescriptorSetStorageImages(),
        .max_descriptor_set_input_attachements = device.GetMaxDescriptorSetInputAttachments(),
        .support_float64 = device.IsFloat64Supported(),
        .support_float16 = device.IsFloat16Supported() &&
                           (!device.IsMali() || device.IsMaliValhallOrNewer()) &&
                           !(Settings::values.fix_bloom_effects.GetValue() &&
                             (device.IsQualcomm() || device.IsTurnip() ||
                              driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY ||
                              driver_id == VK_DRIVER_ID_MESA_TURNIP)),
        .support_int64 = device.IsShaderInt64Supported(),
        .needs_demote_reorder = driver_id == VK_DRIVER_ID_AMD_PROPRIETARY ||
                                driver_id == VK_DRIVER_ID_AMD_OPEN_SOURCE ||
                                driver_id == VK_DRIVER_ID_MESA_RADV ||
                                driver_id == VK_DRIVER_ID_SAMSUNG_PROPRIETARY,
        .support_snorm_render_buffer = true,
        .support_viewport_index_layer = device.IsExtShaderViewportIndexLayerSupported(),
        .support_geometry_shader_passthrough = device.IsNvGeometryShaderPassthroughSupported(),
        .support_conditional_barrier = device.SupportsConditionalBarriers(),
        .support_attribute_texture_handle = true,
        .support_viewport_mask = device.IsNvViewportArray2Supported(),
    };
    host_info.ApplyDescriptorLimitPolicy();

    if (device.GetMaxVertexInputAttributes() < Maxwell::NumVertexAttributes) {
        LOG_WARNING(Render_Vulkan, "maxVertexInputAttributes is too low: {} < {}",
                    device.GetMaxVertexInputAttributes(), Maxwell::NumVertexAttributes);
    }
    if (device.GetMaxVertexInputBindings() < Maxwell::NumVertexArrays) {
        LOG_WARNING(Render_Vulkan, "maxVertexInputBindings is too low: {} < {}",
                    device.GetMaxVertexInputBindings(), Maxwell::NumVertexArrays);
    }

    LOG_INFO(Render_Vulkan, "DynamicState setting value: {}", u32(Settings::values.dyna_state.GetValue()));

    dynamic_features = {};
    dynamic_features.driver_id = device.GetDriverID();
    dynamic_features.driver_version = device.GetDriverVersion();

    // User granularity enforced in vulkan_device.cpp switch statement:
    //   Level 0: Core Dynamic States only
    //   Level 1: Core + EDS1
    //   Level 2: Core + EDS1 + EDS2 (accumulative)
    //   Level 3: Core + EDS1 + EDS2 + EDS3 (accumulative)
    // Here we only verify if extensions were successfully loaded by the device

    dynamic_features.has_extended_dynamic_state =
        device.IsExtExtendedDynamicStateSupported();

    dynamic_features.has_extended_dynamic_state_2 =
        device.IsExtExtendedDynamicState2Supported();
    dynamic_features.has_extended_dynamic_state_2_logic_op =
        device.IsExtExtendedDynamicState2ExtrasSupported();
    dynamic_features.has_extended_dynamic_state_2_patch_control_points = false;

    dynamic_features.has_extended_dynamic_state_3_blend =
        device.IsExtExtendedDynamicState3BlendingSupported();
    dynamic_features.has_extended_dynamic_state_3_enables =
        device.IsExtExtendedDynamicState3EnablesSupported();
    dynamic_features.has_color_write_enable =
        device.IsExtColorWriteEnableSupported();
    dynamic_features.has_dynamic_state3_depth_clamp_enable =
        dynamic_features.has_extended_dynamic_state_3_enables &&
        device.SupportsDynamicState3DepthClampEnable();
    dynamic_features.has_depth_clip_enable = device.IsExtDepthClipEnableSupported();
    dynamic_features.has_dynamic_state3_logic_op_enable =
        dynamic_features.has_extended_dynamic_state_3_enables &&
        device.SupportsDynamicState3LogicOpEnable();
    dynamic_features.has_dynamic_state3_line_stipple_enable =
        dynamic_features.has_extended_dynamic_state_3_enables &&
        device.SupportsDynamicState3LineStippleEnable();

    // VIDS: Independent toggle (not affected by dyna_state levels), auto-enabled for Switch 2
    dynamic_features.has_dynamic_vertex_input =
        device.IsExtVertexInputDynamicStateSupported() &&
        (Settings::values.vertex_input_dynamic_state.GetValue() ||
         Settings::IsCurrentProgramSwitch2());

    dynamic_features.has_provoking_vertex = device.IsExtProvokingVertexSupported();
    dynamic_features.has_provoking_vertex_first_mode =
        device.SupportsProvokingVertexFirstMode();
    dynamic_features.has_provoking_vertex_last_mode =
        device.SupportsProvokingVertexLastMode();
    dynamic_features.has_provoking_vertex_tf_preserve =
        device.SupportsTransformFeedbackProvokingVertexPreservation();
    has_graphics_pipeline_library = device.IsExtGraphicsPipelineLibrarySupported();
    if (has_graphics_pipeline_library) {
        LOG_INFO(Render_Vulkan, "VK_EXT_graphics_pipeline_library fast-path enabled");
    }
    Shader::Backend::SPIRV::SetPreferRelaxedPrecisionFragment(ShouldPreferRelaxedFragmentPrecision(device));
    Shader::Backend::SPIRV::SetLiteShaderTierActive(ShouldEnableLiteShaderTier());
    compile_gate.SetGameplayLimit(static_cast<u32>(base_worker_count));
    compile_gate.SetGameplayActive(true);
    idle_warmup.Enqueue([this] {
        gpl_library_cache.ReclaimRetired(scheduler);
        if (use_vulkan_pipeline_cache && pipeline_cache_dirty.load(std::memory_order_acquire) && !vulkan_pipeline_cache_filename.empty()) QueueVulkanPipelineCacheFlush();
    });
}

PipelineCache::RuntimeComputePipelineKey PipelineCache::MakeRuntimeComputeKey(
    const ComputePipelineCacheKey& key, u32 fix_bloom_effects,
    u32 nx2_abi_compat) const noexcept {
    return RuntimeComputePipelineKey{
        .key = key,
        .fix_bloom_effects = fix_bloom_effects,
        .nx2_abi_compat = nx2_abi_compat,
        .driver_id = static_cast<u32>(device.GetDriverID()),
        .driver_version = device.GetDriverVersion(),
    };
}

PipelineCache::~PipelineCache() {
    idle_warmup.Cancel();
    Shader::Backend::SPIRV::SetPreferRelaxedPrecisionFragment(false);
    Shader::Backend::SPIRV::SetLiteShaderTierActive(false);
    workers.WaitForRequests();
    serialization_thread.WaitForRequests();
    auto& texture_workers = Tegra::Texture::GetThreadWorkers();
    texture_workers.SetMaxActiveWorkers(texture_workers.TotalWorkers());
    VideoCommon::ClosePipelineCacheFile(pipeline_cache_filename);
    VideoCommon::ClosePipelineCacheFile(mesh_pipeline_cache_filename);
    if (use_vulkan_pipeline_cache && !vulkan_pipeline_cache_filename.empty() && pipeline_cache_dirty.load(std::memory_order_acquire)) {
        size_t cache_size = 0;
        std::vector<char> cache_data;
        { std::scoped_lock lock{vulkan_pipeline_cache_mutex}; if (vulkan_pipeline_cache.Read(&cache_size, nullptr) == VK_SUCCESS && cache_size > sizeof(VkPipelineCacheHeaderVersionOne) + 16) { cache_data.resize(cache_size); if (vulkan_pipeline_cache.Read(&cache_size, cache_data.data()) != VK_SUCCESS) cache_data.clear(); } }
        if (!cache_data.empty()) {
            VulkanDriverPipelineCacheHeader hdr{.magic_number = VULKAN_CACHE_MAGIC_NUMBER, .cache_version = CACHE_VERSION, .vendor_id = device.GetVendorId(), .device_id = device.GetDeviceId(), .driver_version = device.GetDriverVersion(), .pipeline_cache_uuid = {}};
            const auto uuid = device.GetPipelineCacheUUID(); std::memcpy(hdr.pipeline_cache_uuid.data(), uuid.data(), VK_UUID_SIZE);
            std::vector<u8> hbytes(sizeof(hdr)); std::memcpy(hbytes.data(), &hdr, sizeof(hdr));
            AsyncPipelineCacheWriter::Instance().EnqueueWrite(vulkan_pipeline_cache_filename, std::move(hbytes), std::move(cache_data));
        }
    }
}

GraphicsPipeline* PipelineCache::CurrentGraphicsPipeline(bool is_indexed, bool skip_unbuilt) {

    if (!RefreshStages(graphics_key.unique_hashes)) {
        current_pipeline = nullptr;
        return nullptr;
    }
    graphics_key.state.Refresh(*maxwell3d, dynamic_features);
    if (maxwell3d->GetNativeMacroEngine().native_turing && maxwell3d->regs.IsMeshEnabled()) {
        // Mesh pipelines have no vertex input or input assembly; ignore stale vertex-draw state.
        graphics_key.state.xfb_enabled.Assign(0);
        graphics_key.state.patch_control_points_minus_one.Assign(0);
        graphics_key.state.topology.Assign(Maxwell::PrimitiveTopology::Triangles);
        graphics_key.state.attribute_types = 0;
        graphics_key.state.attributes.fill({});
        graphics_key.state.binding_divisors.fill(0);
        graphics_key.state.vertex_strides.fill(0);
    } else if ((graphics_key.unique_hashes[2] != 0 || graphics_key.unique_hashes[3] != 0) &&
               graphics_key.state.topology.Value() != Maxwell::PrimitiveTopology::Patches) {
        graphics_key.state.topology.Assign(Maxwell::PrimitiveTopology::Patches);
    }
    graphics_key.state.depth_range_scale = 0;
    graphics_key.state.depth_range_offset = 0;

    if (current_pipeline) {
        GraphicsPipeline* const next{current_pipeline->Next(graphics_key)};
        if (next) {
            current_pipeline = next;
            const auto& draw_state = maxwell3d->draw_manager.draw_state;
            const u32 draw_size =
                is_indexed ? draw_state.index_buffer.count : draw_state.vertex_buffer.count;
            return BuiltPipeline(current_pipeline, draw_size, skip_unbuilt);
        }
    }
    return CurrentGraphicsPipelineSlowPath(is_indexed, skip_unbuilt);
}

ComputePipeline* PipelineCache::CurrentComputePipeline(u64& native_key) {

    const ShaderInfo* const shader{ComputeShader()};
    if (!shader) {
        return nullptr;
    }
    native_key = shader->native_program_key;
    const auto& qmd{kepler_compute->launch_description};
    const ComputePipelineCacheKey key{
        .unique_hash = shader->unique_hash,
        .shared_memory_size = qmd.shared_alloc,
        .workgroup_size{qmd.block_dim_x, qmd.block_dim_y, qmd.block_dim_z},
    };
    const u32 nx2_compat = (Settings::IsCurrentProgramSwitch2() || VideoCore::Nx2IsActive())
        ? (VideoCommon::NX2_SHADER_ABI_VERSION | (static_cast<u32>(shader_compat.reject_native_tensor_ops) << 16))
        : 0U;
    const RuntimeComputePipelineKey runtime_key = MakeRuntimeComputeKey(
        key, Settings::values.fix_bloom_effects.GetValue() ? 1U : 0U, nx2_compat);
    if (has_last_compute_pipeline && last_compute_key == runtime_key && last_compute_pipeline != nullptr) {
        return last_compute_pipeline;
    }
    {
        std::scoped_lock lock{compute_cache_mutex};
        auto it = compute_cache.find(runtime_key);
        if (it != compute_cache.end()) {
            last_compute_key = runtime_key;
            last_compute_pipeline = it->second.get();
            has_last_compute_pipeline = true;
            return last_compute_pipeline;
        }
    }
    auto pipeline = CreateComputePipeline(key, shader);
    if (!pipeline) {
        return nullptr;
    }
    ComputePipeline* raw_pipeline = pipeline.get();
    {
        std::scoped_lock lock{compute_cache_mutex};
        auto [it, is_new] = compute_cache.try_emplace(runtime_key, std::move(pipeline));
        if (!is_new) {
            raw_pipeline = it->second.get();
        }
    }
    last_compute_key = runtime_key;
    last_compute_pipeline = raw_pipeline;
    has_last_compute_pipeline = true;
    return raw_pipeline;
}

bool PipelineCache::SkipUnbuiltDispatch(ComputePipeline& pipeline,
                                          bool outputs_hold_gpu_data) noexcept {
    if (pipeline.IsBuilt()) {
        return false;
    }
    if (shader_compat.forbid_async_compute_skip) {
        // Active game profile marks compute shaders as generating GPU command/indirect buffers.
        return false;
    }
    if (!use_asynchronous_shaders || !outputs_hold_gpu_data || !has_presented_native_frame) {
        return false;
    }
    if (native_wait_budget_us <= 0 || frame_mandatory_wait_budget_us <= 0) {
        return true;
    }
    const bool burst = shader_notify.InFlightCount() > 4;
    const bool small_burst = shader_notify.InFlightCount() > 0 && shader_notify.InFlightCount() <= 8;
#ifdef __ANDROID__
    const s64 slice_cap =
        burst ? (has_graphics_pipeline_library ? 1800 : 2500) : native_wait_budget_us;
#else
    const bool frame_skip_on = Settings::values.frame_skip.GetValue() > 0;
    const s64 slice_cap =
        burst ? (frame_skip_on ? (small_burst ? 4000 : 1500) : (small_burst ? 12000 : 6000))
              : native_wait_budget_us;
#endif
    s64 step_budget =
        (std::min)({native_wait_budget_us, frame_mandatory_wait_budget_us, slice_cap});
    const s64 prev_step = step_budget;
    const CompileGate::WaitScope wait_scope{&compile_gate};
    scheduler.DispatchWork();
    const bool built = WaitWithinBudget(
        step_budget, native_wait_used_us,
        [&pipeline](std::chrono::microseconds timeout) {
            return pipeline.WaitBuilt(timeout);
        });
    const s64 spent_us = prev_step - step_budget;
    native_wait_budget_us -= spent_us;
    frame_mandatory_wait_budget_us -= spent_us;
    return !built;
}

bool PipelineCache::WaitComputePipelineBuilt(ComputePipeline& pipeline) const noexcept {
    if (pipeline.IsBuilt()) {
        return pipeline.IsBound();
    }
    if (!use_asynchronous_shaders || !has_presented_native_frame ||
        shader_compat.forbid_async_compute_skip) {
        const CompileGate::WaitScope wait_scope{&compile_gate};
        return pipeline.WaitBuiltOnEmulationThread(scheduler);
    }
    if (frame_mandatory_wait_budget_us <= 0) {
        return false;
    }
    const auto timeout_ms = std::chrono::milliseconds{(std::min<s64>)(
        2000, (std::max<s64>)(1, (frame_mandatory_wait_budget_us + 999) / 1000))};
    const CompileGate::WaitScope wait_scope{&compile_gate};
    const auto begin = std::chrono::steady_clock::now();
    const bool built = pipeline.WaitBuiltOnEmulationThread(scheduler, timeout_ms);
    const s64 spent_us = std::chrono::duration_cast<std::chrono::microseconds>(
                             std::chrono::steady_clock::now() - begin)
                             .count();
    frame_mandatory_wait_budget_us -= spent_us;
    return built;
}

bool PipelineCache::WaitGraphicsPipelineBuilt(GraphicsPipeline* pipeline) const noexcept {
    if (pipeline->IsBuilt()) {
        return pipeline->HasPipeline();
    }
    if (!use_asynchronous_shaders || !has_presented_native_frame) {
        const CompileGate::WaitScope wait_scope{&compile_gate};
        return pipeline->WaitBuiltOnEmulationThread();
    }
    if (frame_mandatory_wait_budget_us <= 0) {
        return false;
    }
    const auto timeout_ms = std::chrono::milliseconds{(std::min<s64>)(
        2000, (std::max<s64>)(1, (frame_mandatory_wait_budget_us + 999) / 1000))};
    const CompileGate::WaitScope wait_scope{&compile_gate};
    const auto begin = std::chrono::steady_clock::now();
    const bool built = pipeline->WaitBuiltOnEmulationThread(timeout_ms);
    const s64 spent_us = std::chrono::duration_cast<std::chrono::microseconds>(
                             std::chrono::steady_clock::now() - begin)
                             .count();
    frame_mandatory_wait_budget_us -= spent_us;
    return built;
}

void PipelineCache::TrimMemory() {
    {
        std::scoped_lock lock{spirv_cache_mutex};
        compiled_spirv_cache.clear();
        compiled_spirv_order.clear();
        compiled_compute_spirv_cache.clear();
        compiled_compute_spirv_order.clear();
    }
    gpl_library_cache.ReclaimRetired(scheduler);
}

void PipelineCache::NotifyFrameTimeMs(double frame_time_ms) {
    gpl_library_cache.ReclaimRetired(scheduler);
    idle_warmup.Tick(workers, shader_notify.InFlightCount(), frame_time_ms);

    auto& governor = Common::ThermalGovernor::Instance();
    governor.Poll();
    const auto thermal_level = governor.Level();
    // Dynamically refresh LiteShaderTier as thermals escalate or recover.
    const bool want_lite = ShouldEnableLiteShaderTier() ||
                           (Settings::values.lite_shader_tier.GetValue() == Settings::LiteShaderTierMode::Auto &&
                            thermal_level >= Common::ThermalLevel::Severe);
    Shader::Backend::SPIRV::SetLiteShaderTierActive(want_lite);
    const bool eco_active = Settings::values.eco_thermal_mode.GetValue() || Settings::values.eco_frame_pacing.GetValue();
    if (base_worker_count <= 1) { base_worker_count = GetTotalPipelineWorkers(device); max_worker_capacity = (std::min)(workers.TotalWorkers(), GetMaxPipelineWorkerCapacity(device)); }
    const bool protect_floor = (Settings::IsCurrentProgramSwitch2() || shader_notify.InFlightCount() > 4) && thermal_level < Common::ThermalLevel::Moderate;
    if (!Settings::values.adaptive_pipeline_workers.GetValue() && thermal_level < Common::ThermalLevel::Moderate && !eco_active) {
        if (workers.MaxActiveWorkers() != base_worker_count) workers.SetMaxActiveWorkers(base_worker_count);
        compile_gate.SetGameplayLimit(static_cast<u32>(base_worker_count));
        auto& texture_workers = Tegra::Texture::GetThreadWorkers();
        if (texture_workers.MaxActiveWorkers() != texture_workers.TotalWorkers()) texture_workers.SetMaxActiveWorkers(texture_workers.TotalWorkers());
        return;
    }
    ema_frame_time_ms = ema_frame_time_ms * 0.85 + std::clamp(frame_time_ms, 1.0, 200.0) * 0.15;

    const auto now = std::chrono::steady_clock::now();
    if (last_worker_adjust_time.time_since_epoch().count() != 0 &&
        now - last_worker_adjust_time < std::chrono::milliseconds(250)) {
        return;
    }
    last_worker_adjust_time = now;

    const size_t floor_workers =
        (std::min)(base_worker_count, (std::max<size_t>)(2, base_worker_count / 2));
    const size_t cur = workers.MaxActiveWorkers();
    const bool has_backlog = shader_notify.InFlightCount() > 0 || workers.PendingCount() > 0;
    const bool allow_burst = Settings::values.pipeline_worker_threads.GetValue() == 0 &&
                             !Settings::values.storm_lowend_turbo.GetValue() &&
                             !eco_active &&
                             thermal_level == Common::ThermalLevel::Nominal &&
                             max_worker_capacity > base_worker_count;
    const auto cpu = SampleHostCpuUtilizationPct(prev_cpu_idle_ticks, prev_cpu_total_ticks);
    size_t target = ComputeDynamicPipelineWorkers(
        base_worker_count, max_worker_capacity, floor_workers, cur, ema_frame_time_ms, cpu,
        has_backlog, allow_burst, protect_floor);
    if (thermal_level == Common::ThermalLevel::Severe) {
        target = 1ULL;
    } else if (thermal_level == Common::ThermalLevel::Moderate) {
        target = (std::min<size_t>)(target, (std::min<size_t>)(base_worker_count, 2ULL));
    } else if (thermal_level == Common::ThermalLevel::Light || eco_active) {
        target = (std::min)(target, base_worker_count);
    }
    if (cur != target) {
        workers.SetMaxActiveWorkers(target);
    }
    const bool clamp_gate = (cpu.has_value() && *cpu >= 80.0) || ema_frame_time_ms > 24.0 ||
                            thermal_level >= Common::ThermalLevel::Moderate || eco_active;
    u32 gate_limit = clamp_gate
                         ? (std::max<u32>)(1U, static_cast<u32>(base_worker_count / 2))
                         : static_cast<u32>(target);
    if (thermal_level >= Common::ThermalLevel::Moderate) {
        gate_limit = 1U;
    }
    compile_gate.SetGameplayLimit(gate_limit);
    // Coordinate unified texture workers with D-10 pipeline scheduler: clamp background texture
    // decode concurrency when host CPU is saturated, frame times spike, thermal rises, or
    // shader compilation bursts.
    auto& texture_workers = Tegra::Texture::GetThreadWorkers();
    const size_t total_texture_workers = texture_workers.TotalWorkers();
    const size_t min_texture_workers =
        (std::min)(total_texture_workers, (std::max<size_t>)(size_t{2}, total_texture_workers / 2));
    const bool is_switch2 = Settings::IsCurrentProgramSwitch2();
    const bool throttle_texture_workers =
        thermal_level >= Common::ThermalLevel::Moderate || eco_active ||
        (is_switch2 ? (cpu.has_value() && *cpu >= 92.0 && has_backlog)
                    : ((cpu.has_value() && *cpu >= 82.0) || ema_frame_time_ms > 22.0 ||
                       (has_backlog && target > base_worker_count)));
    size_t desired_texture_workers =
        throttle_texture_workers ? min_texture_workers : total_texture_workers;
    if (thermal_level == Common::ThermalLevel::Severe) {
        desired_texture_workers = 1ULL;
    }
    if (texture_workers.MaxActiveWorkers() != desired_texture_workers) {
        texture_workers.SetMaxActiveWorkers(desired_texture_workers);
    }
}

void PipelineCache::HandleLiveResolutionChange() {
    const u32 new_up = Settings::values.resolution_info.up_scale;
    const u32 new_down = Settings::values.resolution_info.down_shift;
    if (new_up == last_res_up_scale && new_down == last_res_down_shift) {
        return;
    }
    LOG_INFO(Render_Vulkan, "Live resolution scale changed ({}/{} -> {}/{}); rebuilding shader pipelines",
             last_res_up_scale, 1U << last_res_down_shift, new_up, 1U << new_down);
    last_res_up_scale = new_up;
    last_res_down_shift = new_down;

    workers.WaitForRequests();
    scheduler.Finish();
    scheduler.InvalidateState();

    current_pipeline = nullptr;
    last_compute_pipeline = nullptr;
    has_last_compute_pipeline = false;
    graphics_key.unique_hashes = {};
    last_shaders_valid = false;
    shader_infos.fill(nullptr);
    const auto mark_dirty = [](auto& dirty) {
        dirty.flags[VideoCommon::Dirty::Shaders] = true;
        dirty.flags[Dirty::VertexInput] = true;
        dirty.flags[Dirty::ViewportSwizzles] = true;
        dirty.flags[Dirty::Blending] = true;
    };
    for (size_t c : active_channel_ids) {
        mark_dirty(channel_storage[c].maxwell3d.dirty);
    }
    if (maxwell3d) {
        mark_dirty(maxwell3d->dirty);
    }
    {
        std::scoped_lock lock{cache_mutex};
        serialized_graphics_keys.reserve(serialized_graphics_keys.size() + graphics_cache.size());
        for (const auto& [k, _] : graphics_cache) {
            serialized_graphics_keys.insert(k);
        }
        graphics_cache.clear();
        failed_graphics_keys.clear();
    }
    {
        std::scoped_lock lock{compute_cache_mutex};
        serialized_compute_keys.reserve(serialized_compute_keys.size() + compute_cache.size());
        for (const auto& [k, _] : compute_cache) {
            serialized_compute_keys.insert(k.key);
        }
        compute_cache.clear();
    }
    {
        std::scoped_lock lock{spirv_cache_mutex};
        compiled_spirv_cache.clear();
        compiled_spirv_order.clear();
        compiled_compute_spirv_cache.clear();
        compiled_compute_spirv_order.clear();
    }
}

void PipelineCache::LoadDiskResources(u64 title_id, std::stop_token stop_loading,
                                      const VideoCore::DiskResourceLoadCallback& callback) {
    if (title_id == 0) {
        return;
    }
    // Re-sync runtime flags in case GameSettings::LoadOverrides / ReapplyVendorOverrides updated them
    RefreshShaderCompatFlags();
    use_asynchronous_shaders = Settings::values.use_asynchronous_shaders.GetValue();
    use_vulkan_pipeline_cache = Settings::values.use_vulkan_driver_pipeline_cache.GetValue();
    const bool current_fix_bloom = Settings::values.fix_bloom_effects.GetValue();
    const VkDriverId current_driver_id = device.GetDriverID();
    host_info.support_float16 = device.IsFloat16Supported() && (!device.IsMali() || device.IsMaliValhallOrNewer()) && !(current_fix_bloom && (device.IsQualcomm() || device.IsTurnip() || current_driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY || current_driver_id == VK_DRIVER_ID_MESA_TURNIP));
    Shader::Backend::SPIRV::SetPreferRelaxedPrecisionFragment(ShouldPreferRelaxedFragmentPrecision(device));
    Shader::Backend::SPIRV::SetLiteShaderTierActive(ShouldEnableLiteShaderTier());
    base_worker_count = GetTotalPipelineWorkers(device);
    max_worker_capacity = (std::min)(workers.TotalWorkers(), GetMaxPipelineWorkerCapacity(device));
    if (!Settings::values.adaptive_pipeline_workers.GetValue() && workers.MaxActiveWorkers() != base_worker_count) workers.SetMaxActiveWorkers(base_worker_count);
    dynamic_features.has_dynamic_vertex_input =
        device.IsExtVertexInputDynamicStateSupported() &&
        (Settings::values.vertex_input_dynamic_state.GetValue() ||
         Settings::IsCurrentProgramSwitch2());

    const auto shader_dir{Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir)};
    const auto base_dir{shader_dir / fmt::format("{:016x}", title_id)};
    if (!Common::FS::CreateDir(shader_dir) || !Common::FS::CreateDir(base_dir)) {
        LOG_ERROR(Common_Filesystem, "Failed to create pipeline cache directories");
        return;
    }
    const bool is_switch2_title = (title_id >> 52) == 0x040ULL || Settings::IsCurrentProgramSwitch2();
    has_graphics_pipeline_library = device.IsExtGraphicsPipelineLibrarySupported();
    pipeline_cache_filename = base_dir / (is_switch2_title ? "vulkan_nx2.bin" : "vulkan.bin");
    mesh_pipeline_cache_filename = base_dir / (is_switch2_title ? "vulkan_nx2_mesh.bin" : "vulkan_mesh.bin");
    vulkan_pipeline_cache_filename = base_dir / (is_switch2_title ? "vulkan_nx2_pipelines.bin" : "vulkan_pipelines.bin");

    // D-01: Track driver UUID, driver version, and compiler tag separately from guest shader inputs.
    // vulkan.bin and vulkan_mesh.bin contain driver-independent guest shader environments that are
    // recompiled into fresh SPIR-V and driver pipelines on boot; only vulkan_pipelines.bin is purged
    // when the GPU driver or shader compiler changes. fix_bloom_effects is part of the pipeline key.
    const auto driver_tag_file = base_dir / "driver.tag";
    const auto current_uuid = device.GetPipelineCacheUUID();
    const u32 current_driver_ver = device.GetDriverVersion();
    constexpr u8 STORM_COMPILER_TAG = 2;
    const u8 current_compiler_byte = static_cast<u8>(STORM_COMPILER_TAG << 4);
    bool driver_changed = false;
    bool compiler_changed = false;
    bool tag_needs_write = false;
    u8 saved_compiler_tag = 0;
    if (std::ifstream tag{driver_tag_file, std::ios::binary}) {
        u32 saved_ver{};
        std::array<u8, VK_UUID_SIZE> saved_uuid{};
        u8 saved_tag_byte = 0xFF;
        tag.read(reinterpret_cast<char*>(&saved_ver), sizeof(saved_ver));
        tag.read(reinterpret_cast<char*>(saved_uuid.data()), saved_uuid.size());
        tag.read(reinterpret_cast<char*>(&saved_tag_byte), sizeof(saved_tag_byte));
        saved_compiler_tag = static_cast<u8>(saved_tag_byte >> 4);
        if (!tag || saved_ver != current_driver_ver ||
            !std::ranges::equal(saved_uuid, current_uuid)) {
            driver_changed = true;
            tag_needs_write = true;
        } else if (saved_compiler_tag != STORM_COMPILER_TAG) {
            compiler_changed = true;
            tag_needs_write = true;
        } else if (saved_tag_byte != current_compiler_byte) {
            // Migrate legacy tag byte (which packed fix_bloom_effects in bit 0) without purging cache.
            tag_needs_write = true;
        }
    } else {
        driver_changed = true;
        tag_needs_write = true;
    }
    if (driver_changed || compiler_changed) {
        if (driver_changed) {
            LOG_INFO(Render_Vulkan,
                     "Driver or GPU update detected for title {:016x}; purging vulkan_pipelines.bin while preserving guest shader cache (vulkan.bin / vulkan_mesh.bin)",
                     title_id);
        } else {
            LOG_INFO(Render_Vulkan,
                     "Shader compiler update detected (tag {} -> {}) for title {:016x}; purging vulkan_pipelines.bin and rebuilding from preserved vulkan.bin / vulkan_mesh.bin",
                     saved_compiler_tag, STORM_COMPILER_TAG, title_id);
        }
        Common::FS::RemoveFile(vulkan_pipeline_cache_filename);
    }
    if (tag_needs_write) {
        std::ofstream tag{driver_tag_file, std::ios::binary | std::ios::trunc};
        tag.write(reinterpret_cast<const char*>(&current_driver_ver), sizeof(current_driver_ver));
        tag.write(reinterpret_cast<const char*>(current_uuid.data()), current_uuid.size());
        tag.write(reinterpret_cast<const char*>(&current_compiler_byte), sizeof(current_compiler_byte));
    }
    // Invalidate stale shader/pipeline caches when game update or DLC changes the main build ID.
    const auto current_build_id = Settings::GetCurrentProgramBuildID();
    const bool has_build_id =
        std::ranges::any_of(current_build_id, [](u8 b) { return b != 0; });
    if (has_build_id) {
        const auto content_ver_file = base_dir / "content_build.ver";
        std::array<u8, 32> saved_build_id{};
        bool had_saved_build = false;
        if (std::ifstream bf{content_ver_file, std::ios::binary}) {
            bf.read(reinterpret_cast<char*>(saved_build_id.data()), saved_build_id.size());
            had_saved_build = bf.good() || static_cast<size_t>(bf.gcount()) == saved_build_id.size();
        }
        if (had_saved_build && !std::ranges::equal(saved_build_id, current_build_id)) {
            LOG_INFO(Render_Vulkan,
                     "Invalidated stale shader cache after game update/DLC change for title {:016x}",
                     title_id);
            Common::FS::RemoveFile(pipeline_cache_filename);
            Common::FS::RemoveFile(mesh_pipeline_cache_filename);
            Common::FS::RemoveFile(vulkan_pipeline_cache_filename);
            Common::FS::RemoveFile(base_dir / "vulkan_driver.bin");
        }
        if (!had_saved_build || !std::ranges::equal(saved_build_id, current_build_id)) {
            std::ofstream bf{content_ver_file, std::ios::binary | std::ios::trunc};
            bf.write(reinterpret_cast<const char*>(current_build_id.data()), current_build_id.size());
        }
    }

    constexpr u32 CURRENT_NX2_CACHE_VER = 13;
    static_assert(CURRENT_NX2_CACHE_VER == VideoCommon::NX2_SHADER_ABI_VERSION);
    bool nx2_abi_migrated = false;
    if ((title_id >> 52) == 0x040ULL) {
        const auto nx2_ver_file = base_dir / "nx2_cache.ver";
        u32 saved_nx2_ver{};
        if (std::ifstream nf{nx2_ver_file, std::ios::binary}) {
            nf.read(reinterpret_cast<char*>(&saved_nx2_ver), sizeof(saved_nx2_ver));
        }
        if (saved_nx2_ver != CURRENT_NX2_CACHE_VER) {
            nx2_abi_migrated = true;
            LOG_INFO(Render_Vulkan,
                     "Switch 2 shader ABI updated (v{} -> v{}) for title {:016x}; purging vulkan_pipelines.bin and rebuilding from preserved guest environments",
                     saved_nx2_ver, CURRENT_NX2_CACHE_VER, title_id);
            Common::FS::RemoveFile(vulkan_pipeline_cache_filename);
            std::ofstream nf{nx2_ver_file, std::ios::binary | std::ios::trunc};
            nf.write(reinterpret_cast<const char*>(&CURRENT_NX2_CACHE_VER), sizeof(CURRENT_NX2_CACHE_VER));
        }
    }

    pipeline_cache_dirty.store(false, std::memory_order_release);
    bool has_warm_driver_cache = false;
    if (use_vulkan_pipeline_cache) {
        vulkan_pipeline_cache = LoadVulkanPipelineCache(
            vulkan_pipeline_cache_filename, CACHE_VERSION, &has_warm_driver_cache);
    }

    struct LoadingState {
        std::mutex mutex;
        std::condition_variable_any cv;
        size_t total{};
        size_t built{};
        size_t sync_target{};
        size_t sync_done{};
        std::atomic_bool has_loaded{false};
        std::atomic_bool is_background{false};
        std::atomic_bool migration_compaction_queued{false};
        std::atomic<size_t> nx2_relowered{0};
        std::atomic<size_t> nx2_skipped_legacy{0};
        VideoCore::DiskResourceLoadCallback callback;
        std::stop_token stop_loading;
        std::unique_ptr<PipelineStatistics> statistics;
    };
    auto state = std::make_shared<LoadingState>();
    state->callback = callback;
    state->stop_loading = stop_loading;
    const auto maybe_queue_migration_compaction = [this, is_switch2_title](
                                                      const std::shared_ptr<LoadingState>& st) {
        if (!is_switch2_title || !st || !st->has_loaded.load(std::memory_order_acquire) ||
            st->stop_loading.stop_requested()) {
            return;
        }
        if (st->built < st->total) {
            return;
        }
        if (st->nx2_relowered.load(std::memory_order_relaxed) == 0 &&
            st->nx2_skipped_legacy.load(std::memory_order_relaxed) == 0) {
            return;
        }
        if (st->migration_compaction_queued.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        const auto p_file = pipeline_cache_filename;
        const auto m_file = mesh_pipeline_cache_filename;
        serialization_thread.QueueWork([p_file, m_file]() {
            try {
                VideoCommon::MigrateSwitch2PipelinesFile(
                    p_file, CACHE_VERSION, CURRENT_NX2_CACHE_VER, false,
                    sizeof(ComputePipelineCacheKey), sizeof(GraphicsPipelineCacheKey));
                if (!m_file.empty()) {
                    VideoCommon::MigrateSwitch2PipelinesFile(
                        m_file, CACHE_VERSION, CURRENT_NX2_CACHE_VER, true,
                        sizeof(ComputePipelineCacheKey), sizeof(GraphicsPipelineCacheKey));
                }
            } catch (const std::exception& e) {
                LOG_WARNING(Render_Vulkan, "Switch 2 cache migration compaction failed: {}",
                            e.what());
            }
        });
    };

    if (device.IsKhrPipelineExecutablePropertiesEnabled()) {
        state->statistics = std::make_unique<PipelineStatistics>(device);
    }
    // Unified priority-scheduled pipeline worker pool: boost active concurrency on the existing
    // `workers` pool for the synchronous boot preload batch instead of spawning a second
    // oversubscribing thread pool, then restore `base_worker_count` before gameplay begins.
    const size_t hardware_threads = static_cast<size_t>(std::thread::hardware_concurrency());
    const size_t max_non_starving = hardware_threads > 1 ? (hardware_threads - 1ULL) : 1ULL;
    const size_t perf_cores = Common::GetPerformanceCoreCount();
    const size_t eff_cores = Common::GetEfficiencyCoreCount();
    const bool low_ram_or_narrow_big =
        IsLowRamHost(device) || (perf_cores > 0 && perf_cores < 4);
    size_t preload_threads = 1ULL;
    if (!device.HasBrokenParallelShaderCompiling()) {
        if (low_ram_or_narrow_big) {
            const size_t eff_pool =
                eff_cores > 0 ? eff_cores : (hardware_threads > 2 ? hardware_threads - 2 : 2ULL);
            preload_threads = std::clamp<size_t>(eff_pool / 2ULL, 1ULL, 3ULL);
        } else {
#ifdef __ANDROID__
            // Big.LITTLE thread cap: leave >= 1 free core and avoid oversubscription
            preload_threads =
                std::clamp<size_t>(hardware_threads > 2 ? hardware_threads - 2 : 2, 2ULL, 6ULL);
#else
            preload_threads =
                std::clamp<size_t>(hardware_threads > 2 ? hardware_threads - 2 : 2, 4ULL, 12ULL);
#endif
        }
        if (Settings::values.eco_thermal_mode.GetValue() ||
            Common::ThermalGovernor::Instance().Level() >= Common::ThermalLevel::Moderate) {
            preload_threads = (std::min<size_t>)(preload_threads, 2ULL);
        }
        preload_threads = (std::min)(preload_threads, max_non_starving);
    }
    workers.SetMaxActiveWorkers((std::min)(preload_threads, workers.TotalWorkers()));
    compile_gate.SetGameplayActive(false);
    auto& texture_workers = Tegra::Texture::GetThreadWorkers();
    const size_t safe_texture_workers = device.HasBrokenParallelShaderCompiling()
        ? size_t{1}
        : std::clamp<size_t>(hardware_threads / 2ULL, 2ULL, 4ULL);
    texture_workers.SetMaxActiveWorkers((std::min)(safe_texture_workers, texture_workers.TotalWorkers()));
    SCOPE_EXIT {
        texture_workers.SetMaxActiveWorkers(texture_workers.TotalWorkers());
        workers.SetMaxActiveWorkers(base_worker_count);
        compile_gate.SetGameplayLimit(static_cast<u32>(base_worker_count));
        compile_gate.SetGameplayActive(true);
    };
    const u32 nx2_compat = is_switch2_title
        ? (VideoCommon::NX2_SHADER_ABI_VERSION | (static_cast<u32>(shader_compat.reject_native_tensor_ops) << 16))
        : 0U;
    const size_t CRITICAL_BATCH_SIZE = has_warm_driver_cache
        ? (is_switch2_title ? 64ULL : 256ULL)
        : (is_switch2_title ? 128ULL : 512ULL);
    // Switch 2 always enables two-phase background shader warmup (prefetch on workers after the
    // critical batch); unbuilt mandatory draws wait on the GPU emulation thread with timeout,
    // never on the Vulkan scheduler submission thread.
    const bool async_shaders =
        Settings::values.use_asynchronous_shaders.GetValue() || is_switch2_title;

    ankerl::unordered_dense::set<ComputePipelineCacheKey> queued_compute_keys;
    ankerl::unordered_dense::set<GraphicsPipelineCacheKey> queued_graphics_keys;
    const u32 bloom_key_flag = current_fix_bloom ? 1U : 0U;

    const auto claim_slot = [&](auto& key_set, const auto& key, bool& is_sync_task) {
        std::scoped_lock lock{state->mutex};
        if (!key_set.insert(key).second) {
            return false;
        }
        is_sync_task = !async_shaders || state->total < CRITICAL_BATCH_SIZE;
        if (is_sync_task) {
            ++state->sync_target;
        }
        ++state->total;
        return true;
    };
    const auto task_priority = [async_shaders](bool is_sync) {
        return is_sync ? (async_shaders ? Common::ThreadWorker::Priority::Critical
                                         : Common::ThreadWorker::Priority::Preload)
                       : Common::ThreadWorker::Priority::Background;
    };
    const auto finish_worker_item = [this, maybe_queue_migration_compaction](
                                        const std::shared_ptr<LoadingState>& st, bool is_sync) {
        if (!st) {
            return;
        }
        bool trigger_bg_flush = false;
        bool check_compaction = false;
        {
            std::scoped_lock lock{st->mutex};
            if (is_sync) {
                ++st->sync_done;
            }
            if (!st->stop_loading.stop_requested()) {
                ++st->built;
                if (st->has_loaded.load(std::memory_order_acquire) &&
                    !st->is_background.load(std::memory_order_acquire)) {
                    st->callback(VideoCore::LoadCallbackStage::Build, st->built, st->total);
                }
                if (st->is_background.load(std::memory_order_acquire) &&
                    st->built >= st->total && st->total > 0) {
                    trigger_bg_flush = true;
                }
                if (st->has_loaded.load(std::memory_order_acquire) && st->built >= st->total) {
                    check_compaction = true;
                }
            }
            st->cv.notify_all();
        }
        if (check_compaction) {
            maybe_queue_migration_compaction(st);
        }
        if (trigger_bg_flush && use_vulkan_pipeline_cache &&
            pipeline_cache_dirty.load(std::memory_order_acquire) &&
            !vulkan_pipeline_cache_filename.empty() &&
            !flush_in_flight.exchange(true, std::memory_order_acq_rel)) {
            const s64 now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count();
            last_flush_ns.store(now_ns, std::memory_order_release);
            serialization_thread.QueueWork([this]() {
                SCOPE_EXIT { flush_in_flight.store(false, std::memory_order_release); };
                try {
                    if (!SerializeVulkanPipelineCache(vulkan_pipeline_cache_filename,
                                                      vulkan_pipeline_cache, CACHE_VERSION)) {
                        last_flush_ns.store(0, std::memory_order_release);
                    }
                } catch (const std::exception& e) {
                    last_flush_ns.store(0, std::memory_order_release);
                    LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught exception: {}",
                                 e.what());
                } catch (...) {
                    last_flush_ns.store(0, std::memory_order_release);
                    LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught unknown exception");
                }
            });
        }
    };

    const auto load_compute{[&](std::istream& file, FileEnvironment env) {
        ComputePipelineCacheKey key;
        file.read(reinterpret_cast<char*>(&key), sizeof(key));
        const bool is_force_emulated_tensor = (env.NativeLoweringFlags() & 64U) != 0U;
        if (is_force_emulated_tensor && shader_compat.reject_native_tensor_ops) {
            return;
        }
        bool is_sync_task = false;
        if (!claim_slot(queued_compute_keys, key, is_sync_task)) {
            return;
        }
        workers.QueueWork([this, key, bloom_key_flag, nx2_compat, is_sync_task, nx2_abi_migrated,
                           has_warm_driver_cache, env_ = std::move(env), state,
                           finish_worker_item]() mutable {
            SCOPE_EXIT { finish_worker_item(state, is_sync_task); };
            try {
                if (state->stop_loading.stop_requested()) {
                    return;
                }
                std::optional<u64> updated_hash;
                if (!env_.PrepareNativeForAbi(CURRENT_NX2_CACHE_VER, nx2_abi_migrated,
                                              updated_hash)) {
                    state->nx2_skipped_legacy.fetch_add(1, std::memory_order_relaxed);
                    return;
                }
                if (updated_hash.has_value()) {
                    key.unique_hash = *updated_hash;
                    state->nx2_relowered.fetch_add(1, std::memory_order_relaxed);
                }
                const RuntimeComputePipelineKey runtime_key =
                    MakeRuntimeComputeKey(key, bloom_key_flag, nx2_compat);
                if (updated_hash.has_value()) {
                    std::scoped_lock lock{compute_cache_mutex};
                    if (compute_cache.contains(runtime_key)) {
                        return;
                    }
                }
                thread_local ShaderPools pools;
                pools.ReleaseContents();
                SCOPE_EXIT { pools.ReleaseContents(); };
                auto pipeline{
                    CreateComputePipeline(pools, key, env_, state->statistics.get(), false, true)};
                if (pipeline) {
                    std::scoped_lock lock{compute_cache_mutex};
                    if (compute_cache.try_emplace(runtime_key, std::move(pipeline)).second &&
                        !has_warm_driver_cache && use_vulkan_pipeline_cache) {
                        pipeline_cache_dirty.store(true, std::memory_order_release);
                    }
                    serialized_compute_keys.insert(key);
                }
            } catch (const std::exception& e) {
                LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught exception: {}", e.what());
            } catch (...) {
                LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught unknown exception");
            }
        }, task_priority(is_sync_task));
    }};
    const auto queue_graphics{[&](std::istream& file, std::vector<FileEnvironment> envs,
                                  bool allow_mesh) {
        GraphicsPipelineCacheKey key;
        file.read(reinterpret_cast<char*>(&key), sizeof(key));

        // Normalize driver identity and bloom mode on preserved guest shader entries so keys loaded
        // from an older driver or toggled fix_bloom_effects match runtime lookups cleanly.
        key.state.driver_id = dynamic_features.driver_id;
        key.state.driver_version = dynamic_features.driver_version;
        key.state.fix_bloom_effects.Assign(bloom_key_flag);

        const bool has_mesh_stage = std::ranges::any_of(envs, [](const FileEnvironment& env) {
            return env.ShaderStage() == Shader::Stage::Task ||
                   env.ShaderStage() == Shader::Stage::Mesh;
        });
        if ((!allow_mesh && has_mesh_stage) ||
            (allow_mesh && has_mesh_stage && !device.IsExtMeshShaderSupported())) {
            return;
        }
        const auto& df = dynamic_features;
        const auto& ks = key.state;
        if ((ks.extended_dynamic_state != 0) != df.has_extended_dynamic_state ||
            (ks.extended_dynamic_state_2 != 0) != df.has_extended_dynamic_state_2 ||
            (ks.extended_dynamic_state_2_logic_op != 0) != df.has_extended_dynamic_state_2_logic_op ||
            (ks.extended_dynamic_state_3_blend != 0) != df.has_extended_dynamic_state_3_blend ||
            (ks.extended_dynamic_state_3_enables != 0) != df.has_extended_dynamic_state_3_enables ||
            (ks.color_write_enable_dynamic != 0) != df.has_color_write_enable ||
            (ks.dynamic_vertex_input != 0) != df.has_dynamic_vertex_input ||
            (ks.provoking_vertex_last != 0 && !df.has_provoking_vertex_last_mode) ||
            (ks.xfb_enabled != 0 && ks.provoking_vertex_last != 0 && !df.has_provoking_vertex_tf_preserve)) {
            return;
        }

        bool is_sync_task = false;
        if (!claim_slot(queued_graphics_keys, key, is_sync_task)) {
            return;
        }
        workers.QueueWork([this, key, is_sync_task, nx2_abi_migrated, has_warm_driver_cache,
                           envs_ = std::move(envs), state, finish_worker_item]() mutable {
            SCOPE_EXIT { finish_worker_item(state, is_sync_task); };
            try {
                if (state->stop_loading.stop_requested()) {
                    return;
                }
                size_t env_idx = 0;
                bool stage_relowered = false;
                for (size_t slot = 0; slot < Maxwell::MaxShaderProgram; ++slot) {
                    if (key.unique_hashes[slot] == 0) {
                        continue;
                    }
                    if (env_idx >= envs_.size()) {
                        return;
                    }
                    std::optional<u64> updated_hash;
                    if (!envs_[env_idx].PrepareNativeForAbi(CURRENT_NX2_CACHE_VER, nx2_abi_migrated,
                                                            updated_hash)) {
                        state->nx2_skipped_legacy.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                    if (updated_hash.has_value()) {
                        key.unique_hashes[slot] = *updated_hash;
                        stage_relowered = true;
                    }
                    ++env_idx;
                }
                if (stage_relowered) {
                    state->nx2_relowered.fetch_add(1, std::memory_order_relaxed);
                    std::scoped_lock lock{cache_mutex};
                    if (graphics_cache.contains(key)) {
                        return;
                    }
                }
                thread_local ShaderPools pools;
                pools.ReleaseContents();
                SCOPE_EXIT { pools.ReleaseContents(); };
                boost::container::static_vector<Shader::Environment*, 5> env_ptrs;
                for (auto& env : envs_) {
                    env_ptrs.push_back(&env);
                }
                auto pipeline{CreateGraphicsPipeline(pools, key, MakeSpan(env_ptrs),
                                                     state->statistics.get(), false, nullptr, true)};
                if (pipeline) {
                    std::scoped_lock lock{cache_mutex};
                    if (graphics_cache.try_emplace(key, std::move(pipeline)).second &&
                        !has_warm_driver_cache && use_vulkan_pipeline_cache) {
                        pipeline_cache_dirty.store(true, std::memory_order_release);
                    }
                    serialized_graphics_keys.insert(key);
                }
            } catch (const std::exception& e) {
                LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught exception: {}", e.what());
            } catch (...) {
                LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught unknown exception");
            }
        }, task_priority(is_sync_task));
    }};
    if (!mesh_pipeline_cache_filename.empty()) {
        serialization_thread.QueueWork([&] {
            try {
                VideoCommon::LoadMeshPipelines(
                    stop_loading, mesh_pipeline_cache_filename, CACHE_VERSION,
                    [&](std::istream& file, std::vector<FileEnvironment> envs) {
                        queue_graphics(file, std::move(envs), true);
                    });
            } catch (const std::exception& e) {
                LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught exception: {}", e.what());
            } catch (...) {
                LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught unknown exception");
            }
        });
    }
    VideoCommon::LoadPipelines(
        stop_loading, pipeline_cache_filename, CACHE_VERSION, load_compute,
        [&](std::istream& file, std::vector<FileEnvironment> envs) {
            queue_graphics(file, std::move(envs), false);
        });
    serialization_thread.WaitForRequests();

    LOG_INFO(Render_Vulkan, "Total Pipeline Count: {} (warm_driver_cache={})",
             state->total, has_warm_driver_cache);
    const size_t relowered = state->nx2_relowered.load(std::memory_order_relaxed);
    const size_t skipped_legacy = state->nx2_skipped_legacy.load(std::memory_order_relaxed);
    if (relowered > 0 || skipped_legacy > 0) {
        LOG_INFO(Render_Vulkan,
                 "Switch 2 shader cache migration: re-lowered {} pipelines from guest source, skipped {} unversioned legacy records",
                 relowered, skipped_legacy);
    }

    {
        std::unique_lock lock{state->mutex};
        if (!stop_loading.stop_requested()) {
            callback(VideoCore::LoadCallbackStage::Build, state->built, state->total);
        }
        state->has_loaded.store(true, std::memory_order_release);
    }

    const auto wait_sync_batch = [&] {
        std::unique_lock lock{state->mutex};
        if (async_shaders && is_switch2_title) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{15};
            const bool done = state->cv.wait_until(lock, stop_loading, deadline, [&] {
                return state->sync_done >= state->sync_target;
            });
            if (!done && !stop_loading.stop_requested()) {
                LOG_WARNING(Render_Vulkan,
                            "LoadDiskResources sync batch timed out after 15s ({}/{} ready); "
                            "continuing boot with remaining pipelines compiling in background",
                            state->sync_done, state->sync_target);
            }
            return;
        }
        state->cv.wait(lock, stop_loading, [&] {
            return state->sync_done >= state->sync_target;
        });
    };
    if (async_shaders && state->total > CRITICAL_BATCH_SIZE) {
        // Compile the first critical batch synchronously on the unified priority pool for instant
        // boot, allowing remaining low-priority pipelines to finish progressively in background.
        wait_sync_batch();
        state->is_background.store(true, std::memory_order_release);
        if (!stop_loading.stop_requested()) {
            callback(VideoCore::LoadCallbackStage::Build, state->built, state->total);
        }
    } else {
        // Compile 100% of cached graphics, compute, & mesh pipelines on the unified pool before gameplay.
        wait_sync_batch();
        std::unique_lock lock{state->mutex};
        state->is_background.store(false, std::memory_order_release);
        if (!stop_loading.stop_requested()) {
            callback(VideoCore::LoadCallbackStage::Build, state->total, state->total);
        }
    }
    maybe_queue_migration_compaction(state);

    if (use_vulkan_pipeline_cache && state->total > 0 && !has_warm_driver_cache &&
        !flush_in_flight.exchange(true, std::memory_order_acq_rel)) {
        const s64 now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count();
        last_flush_ns.store(now_ns, std::memory_order_release);
        serialization_thread.QueueWork([this]() {
            SCOPE_EXIT { flush_in_flight.store(false, std::memory_order_release); };
            try {
                if (!SerializeVulkanPipelineCache(vulkan_pipeline_cache_filename,
                                                  vulkan_pipeline_cache, CACHE_VERSION)) {
                    last_flush_ns.store(0, std::memory_order_release);
                }
            } catch (const std::exception& e) {
                last_flush_ns.store(0, std::memory_order_release);
                LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught exception: {}", e.what());
            } catch (...) {
                last_flush_ns.store(0, std::memory_order_release);
                LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught unknown exception");
            }
        });
    }

    if (state->statistics) {
        state->statistics->Report();
    }
}

void PipelineCache::QueueVulkanPipelineCacheFlush() {
    if (!use_vulkan_pipeline_cache || vulkan_pipeline_cache_filename.empty()) {
        return;
    }
    const s64 now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    const size_t prev_bytes = last_cache_size.load(std::memory_order_relaxed);
    const auto megabytes = prev_bytes / (1024 * 1024);
    const s64 interval_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::seconds{
                                    std::max<size_t>(VULKAN_CACHE_FLUSH_MIN_SECONDS, megabytes)})
                                .count();
    const size_t min_pipelines = (prev_bytes <= 64) ? 64 : VULKAN_CACHE_FLUSH_PIPELINES;
    const size_t pending = ++pipelines_since_flush;
    if (pending < min_pipelines) {
        return;
    }
    const s64 prev_flush_ns = last_flush_ns.load(std::memory_order_acquire);
    if (prev_flush_ns != 0 && now_ns - prev_flush_ns < interval_ns) {
        return;
    }
    if (flush_in_flight.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    pipelines_since_flush = 0;
    last_flush_ns.store(now_ns, std::memory_order_release);
    serialization_thread.QueueWork([this] {
        SCOPE_EXIT { flush_in_flight.store(false, std::memory_order_release); };
        try {
            if (!SerializeVulkanPipelineCache(vulkan_pipeline_cache_filename,
                                              vulkan_pipeline_cache, CACHE_VERSION)) {
                last_flush_ns.store(0, std::memory_order_release);
            }
        } catch (const std::exception& e) {
            last_flush_ns.store(0, std::memory_order_release);
            LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught exception: {}", e.what());
        } catch (...) {
            last_flush_ns.store(0, std::memory_order_release);
            LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught unknown exception");
        }
    });
}

GraphicsPipeline* PipelineCache::CurrentGraphicsPipelineSlowPath(bool is_indexed,
                                                                bool skip_unbuilt) {
    const auto& draw_state = maxwell3d->draw_manager.draw_state;
    const u32 draw_size =
        is_indexed ? draw_state.index_buffer.count : draw_state.vertex_buffer.count;
    {
        std::scoped_lock lock{cache_mutex};
        if (failed_graphics_keys.contains(graphics_key)) {
            return nullptr;
        }
        auto it = graphics_cache.find(graphics_key);
        if (it != graphics_cache.end()) {
            if (current_pipeline) {
                current_pipeline->AddTransition(it->second.get());
            }
            current_pipeline = it->second.get();
            return BuiltPipeline(current_pipeline, draw_size, skip_unbuilt);
        }
    }

    bool shader_failed = false;
    auto pipeline = CreateGraphicsPipeline(&shader_failed);
    if (!pipeline) {
        if (shader_failed) {
            std::scoped_lock lock{cache_mutex};
            failed_graphics_keys.insert(graphics_key);
        }
        return nullptr;
    }
    GraphicsPipeline* raw_pipeline = pipeline.get();
    {
        std::scoped_lock lock{cache_mutex};
        auto [it, is_new] = graphics_cache.try_emplace(graphics_key, std::move(pipeline));
        if (!is_new) {
            raw_pipeline = it->second.get();
        }
    }
    if (current_pipeline) {
        current_pipeline->AddTransition(raw_pipeline);
    }
    current_pipeline = raw_pipeline;
    return BuiltPipeline(current_pipeline, draw_size, skip_unbuilt);
}

GraphicsPipeline* PipelineCache::BuiltPipeline(GraphicsPipeline* pipeline, u32 draw_size,
                                               bool skip_unbuilt) const noexcept {
    if (pipeline->IsBuilt()) {
        return pipeline->HasPipeline() ? pipeline : nullptr;
    }
    const auto wait_mandatory = [this, pipeline]() noexcept -> GraphicsPipeline* {
        return WaitGraphicsPipelineBuilt(pipeline) ? pipeline : nullptr;
    };
    if (!use_asynchronous_shaders) {
        return wait_mandatory();
    }
    // Draws into small off-screen targets often build something used for a long time (lookup
    // tables, noise or fog textures, generated once): skipping one loses it for the session
    // (Super Mario Odyssey's fog, missing after a fresh shader cache). Wait for those; only skip
    // draws into scene-sized targets, where a skipped draw costs one frame.
    // A draw that writes memory (vertex data computed in a vertex shader, transform feedback, a
    // draw with the rasterizer off) is used by later draws: skipping it breaks them for the
    // session, not one frame (Super Mario Party Jamboree's characters after a fresh shader cache).
    const auto& regs = maxwell3d->regs;
    const auto& draw_state = maxwell3d->draw_manager.draw_state;
    const bool side_effects{pipeline->HasSideEffects() || regs.transform_feedback_enabled != 0 ||
                            regs.rasterize_enable == 0};
    if (side_effects) {
        return wait_mandatory();
    }
    if (skip_unbuilt && !pipeline->HasPipeline()) {
        return nullptr;
    }
    const bool native = maxwell3d->GetNativeMacroEngine().native_turing;
    if (native) {
        // S2-GPU-24/25: never drop first native frame or mesh pipelines.
        if (!has_presented_native_frame || pipeline->IsMeshPipeline()) {
            return wait_mandatory();
        }
        const auto writes_color = [&regs](u32 rt_index) {
            return rt_index < Maxwell::NumRenderTargets &&
                   regs.rt[rt_index].format != Tegra::RenderTargetFormat::NONE &&
                   regs.color_mask[regs.color_mask_common ? 0 : rt_index].raw != 0;
        };
        const u32 rt_count = (std::min)(static_cast<u32>(regs.rt_control.count),
                                        static_cast<u32>(Maxwell::NumRenderTargets));
        const bool color_history = ColorWritesHaveHistory(
            rt_count, [&regs](u32 i) { return regs.rt_control.Map(i); }, writes_color,
            [this](u32 rt_index) { return texture_cache.ColorTargetWrittenBeforeThisFrame(rt_index); });
        const bool depth_tested =
            regs.zeta_enable != 0 && regs.depth_test_enable != 0 && color_history;
        const auto& rt0 = regs.rt[0];
        const bool is_fullscreen_quad = draw_size <= 6;
        const bool rt0_blended = regs.blend.enable[0] != 0;
        const bool screen_sized_overlay =
            rt0_blended && color_history && !is_fullscreen_quad && rt0.width >= 640 &&
            rt0.height >= 360 && rt0.depth <= 1 && rt0.width != rt0.height;
        const bool optional_overlay_skip = shader_compat.allow_async_screen_overlay_skip && screen_sized_overlay;
        const bool oot_scene_load = VideoCommon::OotNetwork::IsProfileActive();
        const bool few_pending = shader_notify.InFlightCount() <= 2;
        const bool allow_discard_native = !oot_scene_load && !few_pending;
        const bool can_discard = CanDiscardPendingDraw(
            true, depth_tested || optional_overlay_skip,
            draw_state.index_buffer.count, draw_state.vertex_buffer.count, allow_discard_native);
        switch (DecideNativePending(NativePendingMode::Bounded, can_discard,
                                    native_wait_budget_us)) {
        case NativeDrawAction::Wait:
            return wait_mandatory();
        case NativeDrawAction::Skip:
            return nullptr;
        case NativeDrawAction::WaitTimed: {
            if (frame_mandatory_wait_budget_us <= 0) {
                return nullptr;
            }
            const bool burst = shader_notify.InFlightCount() > 4;
            const bool small_burst =
                shader_notify.InFlightCount() > 0 && shader_notify.InFlightCount() <= 8;
#ifdef __ANDROID__
            const s64 slice_cap =
                burst ? (has_graphics_pipeline_library ? 1800 : 2500) : native_wait_budget_us;
#else
            const bool frame_skip_on = Settings::values.frame_skip.GetValue() > 0;
            const s64 slice_cap =
                burst ? (frame_skip_on ? (small_burst ? 4000 : 1500)
                                       : (small_burst ? 12000 : 6000))
                      : native_wait_budget_us;
#endif
            s64 step_budget =
                (std::min)({native_wait_budget_us, frame_mandatory_wait_budget_us, slice_cap});
            const s64 prev_step = step_budget;
            const CompileGate::WaitScope wait_scope{&compile_gate};
            scheduler.DispatchWork();
            const bool built = WaitWithinBudget(step_budget, native_wait_used_us,
                [pipeline](std::chrono::microseconds timeout) { return pipeline->WaitBuilt(timeout); });
            const s64 spent_us = prev_step - step_budget;
            native_wait_budget_us -= spent_us;
            frame_mandatory_wait_budget_us -= spent_us;
            return (built && pipeline->HasPipeline()) ? pipeline : nullptr;
        }
        }
    }
    {
        const auto& rt0 = regs.rt[0];
        const u64 area = u64{rt0.width} * u64{rt0.height};
        if (rt0.width != 0 && (area < u64{640} * 360 || rt0.depth > 1 || rt0.width == rt0.height)) {
            return wait_mandatory();
        }
    }
    // If games are using a small draw count, we can assume these are full screen quads.
    // Usually these shaders are only used once for building textures so we can assume they
    // can't be built async
    if (draw_size <= 6) {
        return wait_mandatory();
    }
    // 2D UI & Font Atlas pass: do not skip draw calls when rendering into a 2D color target without depth
    const auto& key = pipeline->Key();
    const bool has_tess_or_geom = key.unique_hashes[2] != 0 || key.unique_hashes[3] != 0 || key.unique_hashes[4] != 0;
    size_t num_color_targets = 0;
    for (size_t i = 0; i < Maxwell::NumRenderTargets; ++i) {
        if (key.state.color_formats[i] != 0) {
            num_color_targets++;
        }
    }
    const bool is_2d_ui_or_font = !has_tess_or_geom && key.state.depth_enabled == 0 && num_color_targets <= 1;
    const bool is_switch2_title = Settings::IsCurrentProgramSwitch2();
    if (is_2d_ui_or_font &&
        (!has_presented_native_frame || is_switch2_title || frame_mandatory_wait_budget_us > 0)) {
        return wait_mandatory();
    }
    if ((VideoCommon::OotNetwork::IsProfileActive() || shader_notify.InFlightCount() <= 2) &&
        frame_mandatory_wait_budget_us > 0) {
        return wait_mandatory();
    }
    return nullptr;
}

std::unique_ptr<GraphicsPipeline> PipelineCache::CreateGraphicsPipeline(
    ShaderPools& pools, const GraphicsPipelineCacheKey& key,
    std::span<Shader::Environment* const> envs, PipelineStatistics* statistics,
    bool build_in_parallel, bool* shader_failed, bool is_file_env) try {
    auto hash = key.Hash();
    LOG_DEBUG(Render_Vulkan, "{:#016x}", hash);
    size_t env_index{0};
    std::array<Shader::IR::Program, Maxwell::MaxShaderProgram> programs;
    const bool uses_vertex_a{key.unique_hashes[0] != 0};
    const bool uses_vertex_b{key.unique_hashes[1] != 0};

    // Layer passthrough generation for devices without VK_EXT_shader_viewport_index_layer
    Shader::IR::Program* layer_source_program{};
    const bool allow_geometry_shaders = device.UseGeometryShaders();
    const bool can_cache_spirv =
        !key.state.xfb_enabled && !Settings::values.dump_guest_shaders && !device.IsMoltenVK();
    const bool any_native_env = std::ranges::any_of(
        envs, [](const Shader::Environment* e) { return e != nullptr && e->IsNativeProgram(); });
    const auto make_spirv_key = [&]() {
        CompiledGraphicsSpirvKey sk{};
        sk.unique_hashes = key.unique_hashes;
        for (size_t i = 0; i < Maxwell::NumVertexAttributes; ++i) {
            const u32 attr_val = static_cast<u32>(
                key.state.dynamic_vertex_input ? AttributeType(key.state, i)
                                               : CastAttributeType(key.state.attributes[i]));
            sk.attribute_types[i / 21] |= (u64{attr_val & 7U} << ((i % 21) * 3));
        }
        sk.topology = static_cast<u32>(key.state.topology.Value());
        sk.point_size = key.state.point_size;
        sk.alpha_test_ref = key.state.alpha_test_ref;
        sk.flags =
            (u32{key.state.ndc_minus_one_to_one != 0} << 0) |
            (u32{key.state.dynamic_vertex_input != 0} << 1) |
            (u32{key.state.tessellation_clockwise != 0} << 2) |
            ((key.state.tessellation_primitive.Value() & 3U) << 3) |
            ((key.state.tessellation_spacing.Value() & 3U) << 5) |
            ((key.state.alpha_test_func.Value() & 7U) << 7) |
            (u32{key.state.attachment0_dual_source_blend != 0} << 10) |
            (u32{key.state.early_z != 0} << 11) |
            (u32{key.state.y_negate != 0} << 12) |
            (u32{allow_geometry_shaders} << 13) |
            (u32{key.state.fix_bloom_effects != 0} << 14) |
            (u32{any_native_env} << 15);
        sk.res_flags =
            (Settings::values.resolution_info.up_scale & 0xFFU) |
            ((Settings::values.resolution_info.down_shift & 0xFFU) << 8) |
            (u32{Settings::values.resolution_info.active} << 16) |
            (u32{Settings::values.rescale_hack.GetValue()} << 17);
        const bool is_nx2 =
            Settings::IsCurrentProgramSwitch2() || VideoCore::Nx2IsActive() || any_native_env;
        sk.nx2_abi_compat = is_nx2 ? (VideoCommon::NX2_SHADER_ABI_VERSION |
            (static_cast<u32>(shader_compat.disable_native_geometry_stage) << 16) |
            (static_cast<u32>(shader_compat.reject_native_tensor_ops) << 17)) : 0U;
        sk.driver_id = static_cast<u32>(device.GetDriverID());
        sk.driver_version = device.GetDriverVersion();
        return sk;
    };
    CompiledGraphicsSpirvKey spirv_key{};
    if (can_cache_spirv) {
        spirv_key = make_spirv_key();
        std::shared_ptr<const CompiledGraphicsSpirvEntry> cached;
        {
            std::scoped_lock lock{spirv_cache_mutex};
            if (const auto it = compiled_spirv_cache.find(spirv_key);
                it != compiled_spirv_cache.end()) {
                cached = it->second;
            }
        }
        if (cached) {
            bool env_matched = true;
            size_t check_env_idx{0};
            for (size_t index = 0; index < Maxwell::MaxShaderProgram; ++index) {
                if (key.unique_hashes[index] == 0) {
                    continue;
                }
                if (index == static_cast<u32>(Maxwell::ShaderType::Geometry) &&
                    !allow_geometry_shaders) {
                    ++check_env_idx;
                    continue;
                }
                if (check_env_idx >= envs.size() || envs[check_env_idx] == nullptr ||
                    !VideoCommon::MatchesEnvSnapshot(*envs[check_env_idx], cached->env_snapshots[index],
                                                       &cached->native_extras[index])) {
                    env_matched = false;
                    break;
                }
                ++check_env_idx;
            }
            if (env_matched) {
                std::array<const Shader::Info*, Maxwell::MaxShaderStage> infos{};
                std::array<vk::ShaderModule, Maxwell::MaxShaderStage> modules;
                for (size_t stage_index = 0; stage_index < Maxwell::MaxShaderStage; ++stage_index) {
                    if ((cached->active_stage_mask & (1U << stage_index)) == 0) {
                        continue;
                    }
                    infos[stage_index] = &cached->infos[stage_index];
                    modules[stage_index] = BuildShader(device, cached->spirv[stage_index]);
                    if (device.HasDebuggingToolAttached()) {
                        const std::string name{
                            fmt::format("Shader {:016x}", key.unique_hashes[stage_index + 1])};
                        modules[stage_index].SetObjectNameEXT(name.c_str());
                    }
                }
                Common::ThreadWorker* const thread_worker{build_in_parallel ? &workers : nullptr};
                VideoCore::ShaderNotify* const notify_ptr{thread_worker ? &shader_notify : nullptr};
                return std::make_unique<GraphicsPipeline>(
                    scheduler, buffer_cache, texture_cache, vulkan_pipeline_cache, notify_ptr, device,
                    descriptor_pool, guest_descriptor_queue, descriptor_buffer_ring, thread_worker,
                    statistics, render_pass_cache, key, std::move(modules), infos,
                    &gpl_library_cache, &compile_gate);
            }
        }
    }
    bool has_native_program = false;
    bool can_store_spirv = can_cache_spirv;
    std::array<Shader::EnvSnapshot, Maxwell::MaxShaderProgram> env_snapshots{};
    std::array<VideoCommon::NativeEnvExtra, Maxwell::MaxShaderProgram> native_extras{};

    for (size_t index = 0; index < Maxwell::MaxShaderProgram; ++index) {
        if (index == static_cast<u32>(Maxwell::ShaderType::Geometry) && !allow_geometry_shaders) {
            if (key.unique_hashes[index] != 0) {
                ++env_index;
            }
            continue;
        }
        const bool is_emulated_stage = layer_source_program != nullptr &&
                                       index == static_cast<u32>(Maxwell::ShaderType::Geometry);
        if (key.unique_hashes[index] == 0 && is_emulated_stage) {
            auto topology = MaxwellToOutputTopology(key.state.topology);
            programs[index] = GenerateGeometryPassthrough(pools.inst, pools.block, host_info,
                                                          *layer_source_program, topology);
            continue;
        }
        if (key.unique_hashes[index] == 0) {
            continue;
        }
        if (index == static_cast<size_t>(Maxwell::ShaderType::Geometry) &&
            !device.IsGeometryShaderSupported() && maxwell3d != nullptr &&
            maxwell3d->GetNativeMacroEngine().native_turing) {
            static std::atomic<bool> logged{};
            if (!logged.exchange(true)) {
                LOG_WARNING(Render_Vulkan, "Skipping native geometry shader pipelines: device lacks geometry shaders");
            }
            return nullptr;
        }
        Shader::Environment& env{*envs[env_index]};
        if ((env.ShaderStage() == Shader::Stage::Task || env.ShaderStage() == Shader::Stage::Mesh) &&
            !device.IsExtMeshShaderSupported()) {
            static std::atomic<bool> logged_mesh{};
            if (!logged_mesh.exchange(true, std::memory_order_relaxed)) {
                LOG_WARNING(Render_Vulkan,
                            "Skipping task/mesh shader pipeline: device lacks VK_EXT_mesh_shader");
            }
            return nullptr;
        }
        has_native_program |= env.IsNativeProgram();
        ++env_index;

        const u32 cfg_offset{static_cast<u32>(env.StartAddress() + sizeof(Shader::ProgramHeader))};
        if (!uses_vertex_a || index != 1) {
            // Normal path
            Shader::Maxwell::Flow::CFG cfg(env, pools.flow_block, cfg_offset, index == 0);
            programs[index] = TranslateProgram(pools.inst, pools.block, env, cfg, host_info);
        } else {
            // VertexB path when VertexA is present.
            Shader::Maxwell::Flow::CFG cfg(env, pools.flow_block, cfg_offset, false);
            auto& program_va{programs[0]};
            auto program_vb{TranslateProgram(pools.inst, pools.block, env, cfg, host_info)};
            programs[index] = MergeDualVertexPrograms(program_va, program_vb, env);
        }

        if (can_store_spirv) {
            env_snapshots[index] = env.CaptureEnvSnapshot();
            if (env.IsNativeProgram()) {
                native_extras[index] = VideoCommon::CaptureNativeEnvExtra(env, is_file_env);
            }
            if (!env_snapshots[index].cacheable) {
                can_store_spirv = false;
            }
        }

        if (Settings::values.dump_guest_shaders) {
            env.Dump(hash, key.unique_hashes[index]);
        }

        if (programs[index].info.requires_layer_emulation && allow_geometry_shaders) {
            layer_source_program = &programs[index];
        }
    }
    std::array<const Shader::Info*, Maxwell::MaxShaderStage> infos{};
    std::array<vk::ShaderModule, Maxwell::MaxShaderStage> modules;
    std::shared_ptr<CompiledGraphicsSpirvEntry> cached_entry =
        can_store_spirv ? std::make_shared<CompiledGraphicsSpirvEntry>() : nullptr;

    const Shader::IR::Program* previous_stage{};
    Shader::Backend::Bindings binding;
    for (size_t index = uses_vertex_a && uses_vertex_b ? 1 : 0; index < Maxwell::MaxShaderProgram;
         ++index) {
        if (index == static_cast<u32>(Maxwell::ShaderType::Geometry) && !allow_geometry_shaders) {
            continue;
        }
        const bool is_emulated_stage = layer_source_program != nullptr &&
                                       index == static_cast<u32>(Maxwell::ShaderType::Geometry);
        if (key.unique_hashes[index] == 0 && !is_emulated_stage) {
            continue;
        }
        if (index == 0) {
            LOG_ERROR(Render_Vulkan, "Unexpected standalone shader stage at index 0");
            continue;
        }

        Shader::IR::Program& program{programs[index]};
        const size_t stage_index{index - 1};
        infos[stage_index] = &program.info;

        if (program.is_geometry_passthrough && previous_stage != nullptr &&
            !device.IsNvGeometryShaderPassthroughSupported()) {
            Shader::Maxwell::TrimGeometryPassthrough(program, previous_stage->info.stores);
        }
        const auto runtime_info{MakeRuntimeInfo(programs, key, program, previous_stage, device)};
        ConvertLegacyToGeneric(program, runtime_info);
        if ((VideoCore::Nx2IsActive() || Settings::IsCurrentProgramSwitch2() || has_native_program) &&
            index == static_cast<size_t>(Maxwell::ShaderType::Geometry)) {
            PruneUnreadGeometryOutputs(
                program, programs[static_cast<size_t>(Maxwell::ShaderType::Pixel)], key,
                device.IsNvGeometryShaderPassthroughSupported());
        }
        const auto compile_start = std::chrono::steady_clock::now();
        const std::vector<u32> code{EmitSPIRV(profile, runtime_info, program, binding)};
        device.SaveShader(code);
        if (cached_entry) {
            cached_entry->spirv[stage_index] = code;
            cached_entry->infos[stage_index] = program.info;
            cached_entry->active_stage_mask |= (1U << stage_index);
        }
        modules[stage_index] = BuildShader(device, code);
        Core::PerfBottleneck::Instance().AddShaderCompileUs(static_cast<u64>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - compile_start)
                .count()));

        // Text log + .spv dump. Text log is gated by gpu_log_level != Off; .spv dump
        // is independent and gated only by gpu_log_shader_dumps.
        const bool should_log = GPU::Logging::IsActive();
        const bool should_dump = Settings::values.gpu_log_shader_dumps.GetValue();
        if (should_log || should_dump) {
            static constexpr std::array stage_names{"vertex", "tess_control", "tess_eval", "geometry", "fragment"};
            const std::string shader_name = fmt::format("shader_{:016x}_{}", key.unique_hashes[index], stage_names[stage_index]);
            if (should_log) {
                const std::string shader_info = fmt::format("SPIR-V size: {} bytes, hash: {:016x}",
                    code.size() * sizeof(u32), key.unique_hashes[index]);
                GPU::Logging::GPULogger::GetInstance().LogShaderCompilation(shader_name, shader_info);
            }
            if (should_dump) {
                GPU::Logging::DumpSpirvShader(key.unique_hashes[index],
                                              std::span<const u32>(code.data(), code.size()));
            }
        }

        if (device.HasDebuggingToolAttached()) {
            const std::string name{fmt::format("Shader {:016x}", key.unique_hashes[index])};
            modules[stage_index].SetObjectNameEXT(name.c_str());
        }
        previous_stage = &program;
    }
    if (cached_entry) {
        cached_entry->env_snapshots = std::move(env_snapshots);
        cached_entry->native_extras = std::move(native_extras);
        std::scoped_lock lock{spirv_cache_mutex};
        const bool low_ram = IsLowRamHost(device);
#ifdef __ANDROID__
        const size_t MAX_GRAPHICS_SPIRV_CACHE = low_ram ? 32ULL : 256ULL;
        const size_t EVICT_GRAPHICS_SPIRV_BATCH = low_ram ? 16ULL : 64ULL;
#else
        const size_t MAX_GRAPHICS_SPIRV_CACHE = low_ram ? 32ULL : 1024ULL;
        const size_t EVICT_GRAPHICS_SPIRV_BATCH = low_ram ? 16ULL : 256ULL;
#endif
        if (compiled_spirv_cache.size() >= MAX_GRAPHICS_SPIRV_CACHE) {
            for (size_t i = 0; i < EVICT_GRAPHICS_SPIRV_BATCH && !compiled_spirv_order.empty(); ++i) {
                compiled_spirv_cache.erase(compiled_spirv_order.front());
                compiled_spirv_order.pop_front();
            }
            if (compiled_spirv_cache.size() >= MAX_GRAPHICS_SPIRV_CACHE) {
                compiled_spirv_cache.clear();
                compiled_spirv_order.clear();
            }
        }
        if (compiled_spirv_cache.try_emplace(spirv_key, std::move(cached_entry)).second) {
            compiled_spirv_order.push_back(spirv_key);
        }
    }
    Common::ThreadWorker* const thread_worker{build_in_parallel ? &workers : nullptr};
    VideoCore::ShaderNotify* const notify_ptr{build_in_parallel ? &shader_notify : nullptr};
    return std::make_unique<GraphicsPipeline>(
        scheduler, buffer_cache, texture_cache, vulkan_pipeline_cache, notify_ptr, device,
        descriptor_pool, guest_descriptor_queue, descriptor_buffer_ring, thread_worker, statistics,
        render_pass_cache, key, std::move(modules), infos, &gpl_library_cache, &compile_gate);

} catch (const Shader::Exception& exception) {
    auto hash = key.Hash();
    size_t env_index{0};
    for (size_t index = 0; index < Maxwell::MaxShaderProgram; ++index) {
        if (key.unique_hashes[index] == 0) {
            continue;
        }
        Shader::Environment& env{*envs[env_index]};
        ++env_index;

        // Do not rebuild the CFG here: it re-walks the code that just threw, on a block pool the
        // unwind left mid-allocation.
        env.Dump(hash, key.unique_hashes[index]);
    }
    LOG_ERROR(Render_Vulkan, "{}", exception.what());
    if (shader_failed) {
        *shader_failed = true;
    }
    return nullptr;
}

std::unique_ptr<GraphicsPipeline> PipelineCache::CreateGraphicsPipeline(bool* shader_failed) {
    GraphicsEnvironments environments;
    GetGraphicsEnvironments(environments, graphics_key.unique_hashes);
    const size_t expected_stages = static_cast<size_t>(std::ranges::count_if(
        graphics_key.unique_hashes, [](u64 h) { return h != 0; }));
    if (environments.Span().size() != expected_stages) {
        if (shader_failed) *shader_failed = true;
        return nullptr;
    }

    main_pools.ReleaseContents();
    auto pipeline{CreateGraphicsPipeline(main_pools, graphics_key, environments.Span(), nullptr,
                                         true, shader_failed)};
    if (pipeline && use_vulkan_pipeline_cache) {
        pipeline_cache_dirty.store(true, std::memory_order_release);
    }
    if (!pipeline || pipeline_cache_filename.empty()) {
        return pipeline;
    }
    const bool is_mesh = pipeline->IsMeshPipeline();
    const std::filesystem::path target_file =
        is_mesh ? mesh_pipeline_cache_filename : pipeline_cache_filename;
    if (target_file.empty()) {
        return pipeline;
    }
    bool should_serialize = false;
    {
        std::scoped_lock lock{cache_mutex};
        should_serialize = serialized_graphics_keys.insert(graphics_key).second;
    }
    if (should_serialize) {
        serialization_thread.QueueWork(
            [key = graphics_key, envs = std::move(environments.envs), target_file, is_mesh] {
                try {
                    boost::container::static_vector<const GenericEnvironment*,
                                                    Maxwell::MaxShaderProgram>
                        env_ptrs;
                    for (size_t index = 0; index < Maxwell::MaxShaderProgram; ++index) {
                        if (key.unique_hashes[index] != 0) {
                            env_ptrs.push_back(&envs[index]);
                        }
                    }
                    if (is_mesh) {
                        SerializeMeshPipeline(key, env_ptrs, target_file, CACHE_VERSION);
                    } else {
                        SerializePipeline(key, env_ptrs, target_file, CACHE_VERSION);
                    }
                } catch (const std::exception& e) {
                    LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught exception: {}",
                                 e.what());
                } catch (...) {
                    LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught unknown exception");
                }
            });
        QueueVulkanPipelineCacheFlush();
    }
    return pipeline;
}

std::unique_ptr<ComputePipeline> PipelineCache::CreateComputePipeline(
    const ComputePipelineCacheKey& key, const ShaderInfo* shader) {
    ComputeEnvironment env;
    if (!TakeStagedComputeEnvironment(shader->unique_hash, env)) {
        const GPUVAddr program_base{kepler_compute->regs.code_loc.Address()};
        const auto& qmd{kepler_compute->launch_description};
        try {
            env = ComputeEnvironment{*kepler_compute, *gpu_memory, program_base, qmd.program_start,
                                     {}, kepler_compute->AllowEmulatedTensorOps()};
            env.SetCachedSize(shader->size_bytes);
        } catch (const Shader::Exception& error) {
            LOG_WARNING(Render_Vulkan, "Compute environment capture skipped: {}", error.what());
            return nullptr;
        }
    }

    main_pools.ReleaseContents();
    auto pipeline{CreateComputePipeline(main_pools, key, env, nullptr, true)};
    if (pipeline && use_vulkan_pipeline_cache) {
        pipeline_cache_dirty.store(true, std::memory_order_release);
    }
    if (!pipeline || pipeline_cache_filename.empty()) {
        return pipeline;
    }
    bool should_serialize = false;
    {
        std::scoped_lock lock{compute_cache_mutex};
        should_serialize = serialized_compute_keys.insert(key).second;
    }
    if (should_serialize) {
        serialization_thread.QueueWork([this, key, env_ = std::move(env)] {
            try {
                SerializePipeline(key, std::array<const GenericEnvironment*, 1>{&env_},
                                  pipeline_cache_filename, CACHE_VERSION);
            } catch (const std::exception& e) {
                LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught exception: {}", e.what());
            } catch (...) {
                LOG_CRITICAL(Render_Vulkan, "PipelineCache worker caught unknown exception");
            }
        });
        QueueVulkanPipelineCacheFlush();
    }
    return pipeline;
}

std::unique_ptr<ComputePipeline> PipelineCache::CreateComputePipeline(
    ShaderPools& pools, const ComputePipelineCacheKey& key, Shader::Environment& env,
    PipelineStatistics* statistics, bool build_in_parallel, bool is_file_env) try {
    auto hash = key.Hash();
    if (device.HasBrokenCompute()) {
        LOG_ERROR(Render_Vulkan, "Skipping {:#016x}", hash);
        return nullptr;
    }

    LOG_DEBUG(Render_Vulkan, "{:#016x}", hash);

    const bool can_cache_compute_spirv = !Settings::values.dump_guest_shaders;
    const u32 nx2_compat = (Settings::IsCurrentProgramSwitch2() || VideoCore::Nx2IsActive() || env.IsNativeProgram())
        ? (VideoCommon::NX2_SHADER_ABI_VERSION | (static_cast<u32>(shader_compat.reject_native_tensor_ops) << 16))
        : 0U;
    const RuntimeComputePipelineKey compute_spirv_key = MakeRuntimeComputeKey(
        key, Settings::values.fix_bloom_effects.GetValue() ? 1U : 0U, nx2_compat);
    if (can_cache_compute_spirv) {
        std::shared_ptr<const CompiledComputeSpirvEntry> cached;
        {
            std::scoped_lock lock{spirv_cache_mutex};
            if (const auto it = compiled_compute_spirv_cache.find(compute_spirv_key);
                it != compiled_compute_spirv_cache.end()) {
                cached = it->second;
            }
        }
        if (cached && VideoCommon::MatchesEnvSnapshot(env, cached->env_snapshot, &cached->native_extra)) {
            vk::ShaderModule spv_module{BuildShader(device, cached->spirv)};
            if (device.HasDebuggingToolAttached()) {
                const auto name{fmt::format("Shader {:016x}", key.unique_hash)};
                spv_module.SetObjectNameEXT(name.c_str());
            }
            Common::ThreadWorker* const thread_worker{build_in_parallel ? &workers : nullptr};
            VideoCore::ShaderNotify* const notify_ptr{build_in_parallel ? &shader_notify : nullptr};
            return std::make_unique<ComputePipeline>(
                device, scheduler, vulkan_pipeline_cache, descriptor_pool, guest_descriptor_queue,
                descriptor_buffer_ring, thread_worker, statistics, notify_ptr, cached->info,
                std::move(spv_module), key.unique_hash, &compile_gate);
        }
    }

    Shader::Maxwell::Flow::CFG cfg{env, pools.flow_block, env.StartAddress()};

    // Dump it before error.
    if (Settings::values.dump_guest_shaders) {
        env.Dump(hash, key.unique_hash);
    }

    auto program{TranslateProgram(pools.inst, pools.block, env, cfg, host_info)};
    const VkDriverIdKHR driver_id = device.GetDriverID();
    const bool needs_shared_mem_clamp =
        driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY ||
        driver_id == VK_DRIVER_ID_ARM_PROPRIETARY;
    const u32 max_shared_memory = device.GetMaxComputeSharedMemorySize();
    if (needs_shared_mem_clamp && program.shared_memory_size > max_shared_memory) {
        LOG_WARNING(Render_Vulkan,
                    "Compute shader {:#016x} requests {}KB shared memory but device max is {}KB - clamping",
                    key.unique_hash,
                    program.shared_memory_size / 1024,
                    max_shared_memory / 1024);
        program.shared_memory_size = max_shared_memory;
    }
    const std::vector<u32> code{EmitSPIRV(profile, program)};
    device.SaveShader(code);
    if (can_cache_compute_spirv) {
        auto env_snapshot = env.CaptureEnvSnapshot();
        if (env_snapshot.cacheable) {
            auto native_extra = env.IsNativeProgram()
                ? VideoCommon::CaptureNativeEnvExtra(env, is_file_env)
                : VideoCommon::NativeEnvExtra{};
            auto entry = std::make_shared<CompiledComputeSpirvEntry>(
                CompiledComputeSpirvEntry{code, program.info, std::move(env_snapshot), std::move(native_extra)});
            std::scoped_lock lock{spirv_cache_mutex};
            const bool low_ram = IsLowRamHost(device);
#ifdef __ANDROID__
            const size_t MAX_COMPUTE_SPIRV_CACHE = low_ram ? 32ULL : 256ULL;
            const size_t EVICT_COMPUTE_SPIRV_BATCH = low_ram ? 16ULL : 64ULL;
#else
            const size_t MAX_COMPUTE_SPIRV_CACHE = low_ram ? 32ULL : 1024ULL;
            const size_t EVICT_COMPUTE_SPIRV_BATCH = low_ram ? 16ULL : 256ULL;
#endif
            if (compiled_compute_spirv_cache.size() >= MAX_COMPUTE_SPIRV_CACHE) {
                for (size_t i = 0; i < EVICT_COMPUTE_SPIRV_BATCH && !compiled_compute_spirv_order.empty(); ++i) {
                    compiled_compute_spirv_cache.erase(compiled_compute_spirv_order.front());
                    compiled_compute_spirv_order.pop_front();
                }
                if (compiled_compute_spirv_cache.size() >= MAX_COMPUTE_SPIRV_CACHE) {
                    compiled_compute_spirv_cache.clear();
                    compiled_compute_spirv_order.clear();
                }
            }
            if (compiled_compute_spirv_cache.try_emplace(compute_spirv_key, std::move(entry)).second) {
                compiled_compute_spirv_order.push_back(compute_spirv_key);
            }
        }
    }
    vk::ShaderModule spv_module{BuildShader(device, code)};

    // Text log + .spv dump. Same split as the graphics path.
    const bool should_log = GPU::Logging::IsActive();
    const bool should_dump = Settings::values.gpu_log_shader_dumps.GetValue();
    if (should_log || should_dump) {
        const std::string shader_name = fmt::format("shader_{:016x}_compute", key.unique_hash);
        if (should_log) {
            const std::string shader_info = fmt::format("SPIR-V size: {} bytes, hash: {:016x}",
                code.size() * sizeof(u32), key.unique_hash);
            GPU::Logging::GPULogger::GetInstance().LogShaderCompilation(shader_name, shader_info);
        }
        if (should_dump) {
            GPU::Logging::DumpSpirvShader(key.unique_hash,
                                          std::span<const u32>(code.data(), code.size()));
        }
    }

    if (device.HasDebuggingToolAttached()) {
        const auto name{fmt::format("Shader {:016x}", key.unique_hash)};
        spv_module.SetObjectNameEXT(name.c_str());
    }
    Common::ThreadWorker* const thread_worker{build_in_parallel ? &workers : nullptr};
    VideoCore::ShaderNotify* const notify_ptr{build_in_parallel ? &shader_notify : nullptr};
    return std::make_unique<ComputePipeline>(device, scheduler, vulkan_pipeline_cache, descriptor_pool,
                                             guest_descriptor_queue, descriptor_buffer_ring,
                                             thread_worker, statistics,
                                             notify_ptr, program.info, std::move(spv_module),
                                             key.unique_hash, &compile_gate);

} catch (const Shader::Exception& exception) {
    LOG_ERROR(Render_Vulkan, "{}", exception.what());
    return nullptr;
}

bool PipelineCache::SerializeVulkanPipelineCache(const std::filesystem::path& filename,
                                                 const vk::PipelineCache& pipeline_cache,
                                                 u32 cache_version) {
    if (!pipeline_cache) {
        return false;
    }
    const bool clear_dirty = pipeline_cache_dirty.load(std::memory_order_acquire) &&
                             workers.PendingCount() == 0 && shader_notify.InFlightCount() == 0;
    if (clear_dirty) {
        pipeline_cache_dirty.store(false, std::memory_order_release);
    }
    auto fail_dirty = [&] {
        if (clear_dirty) {
            pipeline_cache_dirty.store(true, std::memory_order_release);
        }
        return false;
    };
    size_t cache_size = 0;
    std::vector<char> cache_data;
    {
        std::scoped_lock lock{vulkan_pipeline_cache_mutex};
        const VkResult size_res = pipeline_cache.Read(&cache_size, nullptr);
        if (size_res != VK_SUCCESS || cache_size <= sizeof(VkPipelineCacheHeaderVersionOne) + 16)
            return fail_dirty();
        cache_data.resize(cache_size);
        const VkResult data_res = pipeline_cache.Read(&cache_size, cache_data.data());
        if (data_res != VK_SUCCESS || cache_size <= sizeof(VkPipelineCacheHeaderVersionOne) + 16)
            return fail_dirty();
    }

    std::filesystem::path temp_path = filename;
    temp_path += ".tmp";
    try {
        std::ofstream file(temp_path, std::ios::binary | std::ios::trunc);
        file.exceptions(std::ofstream::failbit | std::ofstream::badbit);
        if (!file.is_open()) {
            LOG_ERROR(Common_Filesystem, "Failed to open temp Vulkan driver pipeline cache file {}",
                      Common::FS::PathToUTF8String(temp_path));
            return fail_dirty();
        }

        VulkanDriverPipelineCacheHeader header{
            .magic_number = VULKAN_CACHE_MAGIC_NUMBER,
            .cache_version = cache_version,
            .vendor_id = device.GetVendorId(),
            .device_id = device.GetDeviceId(),
            .driver_version = device.GetDriverVersion(),
            .pipeline_cache_uuid = {},
        };
        const auto current_uuid = device.GetPipelineCacheUUID();
        std::memcpy(header.pipeline_cache_uuid.data(), current_uuid.data(), VK_UUID_SIZE);

        file.write(reinterpret_cast<const char*>(&header), sizeof(header));
        file.write(cache_data.data(), static_cast<std::streamsize>(cache_size));
        file.flush();
        file.close();

        std::error_code ec;
        std::filesystem::rename(temp_path, filename, ec);
        if (ec) {
            Common::FS::RemoveFile(filename);
            ec.clear();
            std::filesystem::rename(temp_path, filename, ec);
        }
        if (ec) {
            LOG_ERROR(Common_Filesystem, "Failed to replace Vulkan driver pipeline cache {}: {}",
                      Common::FS::PathToUTF8String(filename), ec.message());
            Common::FS::RemoveFile(temp_path);
            return fail_dirty();
        }

        last_cache_size.store(cache_size, std::memory_order_relaxed);
        LOG_INFO(Render_Vulkan, "Vulkan driver pipelines cached at: {} ({} bytes)",
                 Common::FS::PathToUTF8String(filename), cache_size);
        return true;
    } catch (const std::ios_base::failure& e) {
        LOG_ERROR(Common_Filesystem, "{}", e.what());
        Common::FS::RemoveFile(temp_path);
        return fail_dirty();
    }
}

vk::PipelineCache PipelineCache::LoadVulkanPipelineCache(const std::filesystem::path& filename,
                                                         u32 expected_cache_version,
                                                         bool* loaded_from_disk) {
    AsyncPipelineCacheWriter::Instance().DrainPath(filename); if (loaded_from_disk != nullptr) { *loaded_from_disk = false; }
    const auto create_pipeline_cache = [this](size_t data_size, const void* data) {
        VkPipelineCacheCreateInfo pipeline_cache_ci = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .initialDataSize = data_size,
            .pInitialData = data};
        return device.GetLogical().CreatePipelineCache(pipeline_cache_ci);
    };
    try {
        MappedFileView mapped;
        const bool use_mmap = Settings::values.use_mmap_pipeline_cache.GetValue() && mapped.Open(filename);
        std::vector<char> fallback_file;
        const u8* file_bytes = nullptr;
        size_t file_size = 0;
        if (use_mmap) {
            file_bytes = mapped.Data(); file_size = mapped.Size();
        } else {
            std::ifstream file(filename, std::ios::binary | std::ios::ate);
            if (!file.is_open()) return create_pipeline_cache(0, nullptr);
            file_size = static_cast<size_t>(file.tellg()); file.seekg(0, std::ios::beg);
            fallback_file.resize(file_size); file.read(fallback_file.data(), static_cast<std::streamsize>(file_size));
            if (!file) return create_pipeline_cache(0, nullptr);
            file_bytes = reinterpret_cast<const u8*>(fallback_file.data());
        }
        if (file_size < sizeof(VulkanDriverPipelineCacheHeader)) { mapped.Close(); Common::FS::RemoveFile(filename); return create_pipeline_cache(0, nullptr); }
        VulkanDriverPipelineCacheHeader header{};
        std::memcpy(&header, file_bytes, sizeof(header));
        if (header.magic_number != VULKAN_CACHE_MAGIC_NUMBER || header.cache_version != expected_cache_version) { mapped.Close(); Common::FS::RemoveFile(filename); return create_pipeline_cache(0, nullptr); }
        const auto current_uuid = device.GetPipelineCacheUUID();
        if (header.vendor_id != device.GetVendorId() || header.device_id != device.GetDeviceId() || header.driver_version != device.GetDriverVersion() || std::memcmp(header.pipeline_cache_uuid.data(), current_uuid.data(), VK_UUID_SIZE) != 0) { mapped.Close(); Common::FS::RemoveFile(filename); return create_pipeline_cache(0, nullptr); }
        const size_t cache_size = file_size - sizeof(VulkanDriverPipelineCacheHeader);
        if (cache_size < sizeof(VkPipelineCacheHeaderVersionOne)) { mapped.Close(); if (cache_size > 0) Common::FS::RemoveFile(filename); return create_pipeline_cache(0, nullptr); }
        const u8* payload = file_bytes + sizeof(VulkanDriverPipelineCacheHeader);
        const auto* vk_header = reinterpret_cast<const VkPipelineCacheHeaderVersionOne*>(payload);
        if (vk_header->headerVersion != VK_PIPELINE_CACHE_HEADER_VERSION_ONE || vk_header->vendorID != device.GetVendorId() || vk_header->deviceID != device.GetDeviceId() || std::memcmp(vk_header->pipelineCacheUUID, current_uuid.data(), VK_UUID_SIZE) != 0) { mapped.Close(); Common::FS::RemoveFile(filename); return create_pipeline_cache(0, nullptr); }
        LOG_INFO(Render_Vulkan, "Loaded valid Vulkan driver pipeline cache ({} bytes, mmap={}): {}", cache_size, use_mmap, Common::FS::PathToUTF8String(filename));
        try {
            auto cache = create_pipeline_cache(cache_size, payload);
            if (!cache) { mapped.Close(); Common::FS::RemoveFile(filename); return create_pipeline_cache(0, nullptr); }
            if (loaded_from_disk != nullptr) *loaded_from_disk = true;
            last_cache_size.store(cache_size, std::memory_order_relaxed);
            return cache;
        } catch (const std::exception& e) {
            LOG_WARNING(Render_Vulkan, "Failed to load corrupted Vulkan driver pipeline cache ({}), purging: {}",
                        e.what(), Common::FS::PathToUTF8String(filename));
            mapped.Close();
            Common::FS::RemoveFile(filename);
            return create_pipeline_cache(0, nullptr);
        }

    } catch (const std::ios_base::failure& e) {
        LOG_ERROR(Common_Filesystem, "{}", e.what());
        if (!Common::FS::RemoveFile(filename)) {
            LOG_ERROR(Common_Filesystem, "Failed to delete Vulkan driver pipeline cache file {}",
                      Common::FS::PathToUTF8String(filename));
        }

        return create_pipeline_cache(0, nullptr);
    }
}

} // namespace Vulkan
