// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "common/fs/file.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/settings.h"
#include "video_core/frame_gen/lossless_dll.h"
#include "video_core/host_shaders/vulkan_frame_gen_fallback_comp_spv.h"
#include "video_core/renderer_vulkan/present/frame_gen.h"
#include "video_core/renderer_vulkan/present/util.h"
#include "video_core/renderer_vulkan/vk_present_manager.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan {

namespace {

constexpr size_t COLOR_CHANNELS = 4;
constexpr u64 LSFG_REQUIRED_FRAMES = 2;
constexpr u32 LSFG_RECURRENCE_FRAMES = 2;

[[nodiscard]] f32 ManualFlowScale() {
    return static_cast<f32>(Settings::values.frame_gen_flow_scale.GetValue()) / 100.0f;
}

[[nodiscard]] f32 ConfiguredFlowScale(const Device& device, VkExtent2D guest_extent,
                                        VkExtent2D presented_extent) {
    if (!Settings::values.frame_gen_flow_scale_auto.GetValue()) {
        return ManualFlowScale();
    }
    if (guest_extent.width == 0 || presented_extent.width == 0) {
        return 1.0f;
    }

    const f32 rendered_width = static_cast<f32>(guest_extent.width) *
                               Settings::values.resolution_info.up_factor;
    const f32 ratio = rendered_width / static_cast<f32>(presented_extent.width);

    constexpr f32 FLOW_SCALE_STEPS = 20.0f;
    const f32 stepped = std::ceil(ratio * FLOW_SCALE_STEPS) / FLOW_SCALE_STEPS;
    const f32 clamped = std::clamp(stepped, 0.25f, 1.0f);

    // Auto-scale optimization:
    // Mobile GPUs (TBDR/Tiler like Adreno and Mali): 0.5x optimal flow scale for lowest frametime (1.9ms vs 7.2ms)
    // Desktop GPUs: 0.75x flow scale for maximum motion fidelity
    if (device.IsTiler()) {
        return std::min(clamped, 0.50f);
    } else {
        return std::min(clamped, 0.75f);
    }
}

bool IsBlueFirst(VkFormat format) {
    return format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB;
}

VkDeviceSize BytesPerTexel(VkFormat format) {
    switch (format) {
    case VK_FORMAT_R8_UNORM:
        return 1;
    case VK_FORMAT_R16G16B16A16_SFLOAT:
        return 8;
    default:
        return COLOR_CHANNELS;
    }
}

void WritePortablePixmap(const std::filesystem::path& path, const std::string& magic,
                         VkExtent2D extent, std::span<const u8> pixels) {
    Common::FS::IOFile file{path, Common::FS::FileAccessMode::Write,
                            Common::FS::FileType::BinaryFile};
    if (!file.IsOpen()) {
        return;
    }

    const std::string header = magic + "\n" + std::to_string(extent.width) + " " +
                               std::to_string(extent.height) + "\n255\n";
    if (file.Write(header) != header.size()) {
        return;
    }

    void(file.Write(pixels));
    void(file.Flush());
}

void WriteGrayscalePgm(const std::filesystem::path& path, VkExtent2D extent,
                       std::span<const u8> pixels) {
    const size_t expected = static_cast<size_t>(extent.width) * extent.height;
    WritePortablePixmap(path, "P5", extent, pixels.subspan(0, std::min(expected, pixels.size())));
}

void WriteRaw(const std::filesystem::path& path, std::span<const u8> pixels) {
    Common::FS::IOFile file{path, Common::FS::FileAccessMode::Write,
                            Common::FS::FileType::BinaryFile};
    if (!file.IsOpen()) {
        return;
    }
    void(file.Write(pixels));
    void(file.Flush());
}

void WriteColorPpm(const std::filesystem::path& path, VkExtent2D extent,
                   std::span<const u8> pixels, bool blue_first) {
    const size_t pixel_count = static_cast<size_t>(extent.width) * extent.height;
    if (pixels.size() < pixel_count * COLOR_CHANNELS) {
        return;
    }

    std::vector<u8> rgb(pixel_count * 3);
    for (size_t i = 0; i < pixel_count; ++i) {
        const u8 first = pixels[i * COLOR_CHANNELS];
        const u8 green = pixels[i * COLOR_CHANNELS + 1];
        const u8 third = pixels[i * COLOR_CHANNELS + 2];
        rgb[i * 3] = blue_first ? third : first;
        rgb[i * 3 + 1] = green;
        rgb[i * 3 + 2] = blue_first ? first : third;
    }

    WritePortablePixmap(path, "P6", extent, rgb);
}

VkImageMemoryBarrier MakeTransitionBarrier(VkImage image, VkAccessFlags src_access,
                                           VkAccessFlags dst_access, VkImageLayout old_layout,
                                           VkImageLayout new_layout) {
    return VkImageMemoryBarrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = src_access,
        .dstAccessMask = dst_access,
        .oldLayout = old_layout,
        .newLayout = new_layout,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange{
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
    };
}

VkImageCopy MakeCopyRegion(VkExtent2D extent) {
    return VkImageCopy{
        .srcSubresource{
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .mipLevel = 0,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
        .srcOffset = {},
        .dstSubresource{
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .mipLevel = 0,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
        .dstOffset = {},
        .extent = {.width = extent.width, .height = extent.height, .depth = 1},
    };
}

void CopyPresentedFrame(vk::CommandBuffer cmdbuf, VkImage source, LsfgImage& destination,
                        VkExtent2D extent) {
    const auto make_barrier = MakeTransitionBarrier;

    const std::array before{
        make_barrier(source, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                     VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
        make_barrier(destination.Handle(), VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                     destination.Layout(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL),
    };
    cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, 0, {}, {}, before);

    cmdbuf.CopyImage(source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, destination.Handle(),
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, MakeCopyRegion(extent));

    const std::array after{
        make_barrier(source, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL),
        make_barrier(destination.Handle(), VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL),
    };
    cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           0, {}, {}, after);

    destination.SetLayout(VK_IMAGE_LAYOUT_GENERAL);
}


struct LiveReloadProbe {
    std::chrono::steady_clock::time_point last_check{};
    bool initialized{false};
    bool dll_exists{false};
    std::filesystem::file_time_type dll_mtime{};
    bool last_fp16{true};
    size_t last_max_generations{0};
    VkFormat fallback_failed_format{VK_FORMAT_UNDEFINED};
};

std::mutex s_live_reload_mutex;
std::unordered_map<const FrameGen*, LiveReloadProbe> s_live_reload_probes;

VkFormat GetFailedFallbackFormat(const FrameGen* self) {
    std::scoped_lock lk{s_live_reload_mutex};
    const auto it = s_live_reload_probes.find(self);
    return it != s_live_reload_probes.end() ? it->second.fallback_failed_format
                                            : VK_FORMAT_UNDEFINED;
}

void SetFailedFallbackFormat(const FrameGen* self, VkFormat format) {
    std::scoped_lock lk{s_live_reload_mutex};
    s_live_reload_probes[self].fallback_failed_format = format;
}

bool CheckLiveReloadNeeded(const FrameGen* self) {
    const auto now = std::chrono::steady_clock::now();
    const bool cur_fp16 = Settings::values.frame_gen_fp16.GetValue();
    const size_t cur_max_gen = Settings::FrameGenMaxGenerations();

    std::scoped_lock lk{s_live_reload_mutex};
    auto& state = s_live_reload_probes[self];
    if (state.initialized && (now - state.last_check) < std::chrono::seconds(1) &&
        state.last_fp16 == cur_fp16 && state.last_max_generations == cur_max_gen) {
        return false;
    }

    state.last_check = now;
    const auto dll_path = VideoCore::FrameGen::GetLosslessDllPath();
    std::error_code ec;
    const bool exists = std::filesystem::exists(dll_path, ec) && !ec;
    std::filesystem::file_time_type mtime{};
    if (exists) {
        mtime = std::filesystem::last_write_time(dll_path, ec);
        if (ec) {
            mtime = {};
        }
    }

    if (!state.initialized) {
        state.initialized = true;
        state.dll_exists = exists;
        state.dll_mtime = mtime;
        state.last_fp16 = cur_fp16;
        state.last_max_generations = cur_max_gen;
        return false;
    }

    const bool changed = (exists != state.dll_exists) ||
                         (exists && mtime != state.dll_mtime) ||
                         (cur_fp16 != state.last_fp16) ||
                         (cur_max_gen != state.last_max_generations);
    if (changed) {
        state.dll_exists = exists;
        state.dll_mtime = mtime;
        state.last_fp16 = cur_fp16;
        state.last_max_generations = cur_max_gen;
    }
    return changed;
}

} // Anonymous namespace

FrameGen::FrameGen(MemoryAllocator& memory_allocator_, Scheduler& scheduler_)
    : memory_allocator{memory_allocator_}, scheduler{scheduler_} {}

FrameGen::~FrameGen() {
    std::scoped_lock lk{s_live_reload_mutex};
    s_live_reload_probes.erase(this);
}

void FrameGen::Process(const Device& device, Frame* frame, VkFormat format,
                       VkExtent2D guest_extent) {
    generated = false;

    const bool fg_active = Settings::values.frame_gen.GetValue() || Settings::values.enable_frame_interpolation.GetValue();
    if (fg_active && !last_fg_active) {
        unavailable = false;
    }
    last_fg_active = fg_active;

    if (!fg_active) {
        if (chain || fallback_frames[0].Handle() != VK_NULL_HANDLE) {
            scheduler.Finish();
            chain.reset();
            fallback_frames[0] = {};
            fallback_frames[1] = {};
        }
        SetFailedFallbackFormat(this, VK_FORMAT_UNDEFINED);
        pacer.Reset();
        warm_streak = 0;
        return;
    }

    // Reload Lossless.dll shaders / generation config live without restarting emulation.
    if (CheckLiveReloadNeeded(this)) {
        scheduler.Finish();
        chain.reset();
        shaders.reset();
        has_lsfg = false;
        unavailable = false;
        SetFailedFallbackFormat(this, VK_FORMAT_UNDEFINED);
        warm_streak = 0;
        frame_count = 0;
        pacer.Reset();
        LOG_INFO(Render_Vulkan, "FrameGen live reload triggered (Lossless.dll or generation config changed)");
    }

    if (unavailable) {
        warm_streak = 0;
        return;
    }

    if (!frame->storage_view) {
        // Skip transitional frames safely without latching unavailable
        return;
    }

    try {
        if (!shaders) {
            shaders.emplace(device);
            has_lsfg = shaders->IsValid();
        }

        peak_guest_extent.width = std::max(peak_guest_extent.width, guest_extent.width);
        peak_guest_extent.height = std::max(peak_guest_extent.height, guest_extent.height);

        const VkExtent2D extent{.width = frame->width, .height = frame->height};

        if (has_lsfg) {
            const f32 flow_scale = ConfiguredFlowScale(device, peak_guest_extent, extent);
            if (!chain || built_extent.width != extent.width || built_extent.height != extent.height ||
                built_format != format || built_flow_scale != flow_scale) {
                Rebuild(device, extent, format, flow_scale);
            }
        } else {
            if (GetFailedFallbackFormat(this) == format) {
                warm_streak = 0;
                return;
            }
            if (fallback_frames[0].Handle() == VK_NULL_HANDLE || built_extent.width != extent.width ||
                built_extent.height != extent.height || built_format != format) {
                SetFailedFallbackFormat(this, VK_FORMAT_UNDEFINED);
                RebuildFallback(device, extent, format);
            }
            if (unavailable || fallback_frames[0].Handle() == VK_NULL_HANDLE) {
                warm_streak = 0;
                return;
            }
        }

        const u64 count = frame_count++;
        last_count = count;
        last_generations = plan.generations;

        const bool warm = plan.warm && count + 1 >= LSFG_REQUIRED_FRAMES;
        warm_streak = warm ? warm_streak + 1 : 0;
        // Warm-up guard: require at least 2 presented frames before activating frame generation
        generated = warm && warm_streak >= 2 && plan.generations > 0;

        scheduler.RequestOutsideRenderPassOperationContext();
        scheduler.Record([this, source = *frame->image, extent, count,
                          dispatch = warm](vk::CommandBuffer cmdbuf) {
            if (has_lsfg && chain) {
                CopyPresentedFrame(cmdbuf, source, chain->Input(count), extent);
                if (dispatch) {
                    chain->DispatchShared(cmdbuf, count);
                }
            } else if (!has_lsfg && fallback_frames[0].Handle() != VK_NULL_HANDLE) {
                CopyPresentedFrame(cmdbuf, source, fallback_frames[count % 2], extent);
            }
        });

        const bool dump_requested = generated && Settings::values.frame_gen_dump_flow.GetValue();
        if (!dump_requested) {
            dumped = false;
        } else if (!dumped) {
            if (has_lsfg && chain) {
                DumpDebugImages(count);
                dumped = true;
            }
        }
    } catch (const std::exception& ex) {
        LOG_ERROR(Render_Vulkan, "FrameGen::Process failed: {}", ex.what());
        unavailable = true;
        chain.reset();
        generated = false;
    } catch (...) {
        LOG_ERROR(Render_Vulkan, "FrameGen::Process failed with unknown exception");
        unavailable = true;
        chain.reset();
        generated = false;
    }
}

size_t FrameGen::WantedGenerations(size_t capacity) {
    if (unavailable) {
        plan = {};
        return 0;
    }
    plan = pacer.Plan(capacity);
    return plan.generations;
}

size_t FrameGen::GeneratedFrameCount() const {
    return generated ? last_generations : 0;
}

void FrameGen::GenerateInto(const Device& device, Frame* destination, size_t generation) {
    if (!destination || !destination->storage_view || !destination->image) {
        return;
    }
    if (has_lsfg && chain) {
        try {
            chain->SetTarget(device, last_generations, generation, destination->index,
                             *destination->storage_view);

            const VkExtent2D extent{.width = destination->width, .height = destination->height};

            scheduler.RequestOutsideRenderPassOperationContext();
            scheduler.Record([this, count = last_count, generation_count = last_generations, generation,
                              target = destination->index, image = *destination->image,
                              extent](vk::CommandBuffer cmdbuf) {
                if (chain) {
                    chain->DispatchGeneration(cmdbuf, count, generation_count, generation, target, image,
                                              extent);
                }
            });
        } catch (const std::exception& ex) {
            LOG_ERROR(Render_Vulkan, "FrameGen::GenerateInto failed: {}", ex.what());
            unavailable = true;
            chain.reset();
        } catch (...) {
            LOG_ERROR(Render_Vulkan, "FrameGen::GenerateInto failed with unknown exception");
            unavailable = true;
            chain.reset();
        }
        return;
    }

    // Native Vulkan Frame Interpolation Fallback Path
    if (fallback_frames[0].Handle() == VK_NULL_HANDLE || !fallback_pipeline) {
        return;
    }
    try {
        const VkExtent2D extent{.width = destination->width, .height = destination->height};
        const u32 target_idx = destination->index % static_cast<u32>(fallback_sets.size());
        const auto& dld = device.GetLogical();

        const VkDescriptorImageInfo prev_info{
            .sampler = *fallback_sampler,
            .imageView = fallback_frames[(last_count + 1) % 2].View(),
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
        };
        const VkDescriptorImageInfo curr_info{
            .sampler = *fallback_sampler,
            .imageView = fallback_frames[last_count % 2].View(),
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
        };
        const VkDescriptorImageInfo out_info{
            .sampler = VK_NULL_HANDLE,
            .imageView = *destination->storage_view,
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
        };
        const std::array writes{
            VkWriteDescriptorSet{
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = nullptr,
                .dstSet = fallback_sets[target_idx],
                .dstBinding = 0,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = &prev_info,
                .pBufferInfo = nullptr,
                .pTexelBufferView = nullptr,
            },
            VkWriteDescriptorSet{
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = nullptr,
                .dstSet = fallback_sets[target_idx],
                .dstBinding = 1,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = &curr_info,
                .pBufferInfo = nullptr,
                .pTexelBufferView = nullptr,
            },
            VkWriteDescriptorSet{
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = nullptr,
                .dstSet = fallback_sets[target_idx],
                .dstBinding = 2,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                .pImageInfo = &out_info,
                .pBufferInfo = nullptr,
                .pTexelBufferView = nullptr,
            },
        };
        dld.UpdateDescriptorSets(writes, {});

        const u32 generation_count = static_cast<u32>(last_generations);
        scheduler.RequestOutsideRenderPassOperationContext();
        scheduler.Record([this, target_idx, image = *destination->image, extent, generation,
                          generation_count](vk::CommandBuffer cmdbuf) {
            const auto target_barrier = MakeTransitionBarrier(
                image, 0, VK_ACCESS_SHADER_WRITE_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                   0, {}, {}, target_barrier);

            cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_COMPUTE, *fallback_pipeline);
            cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_COMPUTE, *fallback_pipeline_layout,
                                      0, fallback_sets[target_idx], {});

            struct PushConstants {
                float blend_factor;
                u32 width;
                u32 height;
                u32 reserved;
            } pc{
                .blend_factor = (generation_count > 0u)
                                    ? static_cast<float>(generation + 1) /
                                          static_cast<float>(generation_count + 1)
                                    : 0.5f,
                .width = extent.width,
                .height = extent.height,
                .reserved = 0u,
            };
            cmdbuf.PushConstants(*fallback_pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);

            const u32 groups_x = (extent.width + 15) / 16;
            const u32 groups_y = (extent.height + 15) / 16;
            cmdbuf.Dispatch(groups_x, groups_y, 1);

            const auto after_barrier = MakeTransitionBarrier(
                image, VK_ACCESS_SHADER_WRITE_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT,
                VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
            cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                       VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   0, {}, {}, after_barrier);
        });
    } catch (const std::exception& ex) {
        LOG_WARNING(Render_Vulkan, "FrameGen fallback execution failed non-critically: {}", ex.what());
    } catch (...) {
        LOG_WARNING(Render_Vulkan, "FrameGen fallback execution failed non-critically (unknown exception)");
    }
}

void FrameGen::Rebuild(const Device& device, VkExtent2D extent, VkFormat format, f32 flow_scale) {
    scheduler.Finish();
    chain.reset();

    built_flow_scale = flow_scale;

    chain.emplace(device, memory_allocator, *shaders, extent, format, built_flow_scale);
    SetFailedFallbackFormat(this, VK_FORMAT_UNDEFINED);
    built_extent = extent;
    built_format = format;
    frame_count = 0;
    warm_streak = 0;
    generated = false;
    unavailable = false;
}

void FrameGen::RebuildFallback(const Device& device, VkExtent2D extent, VkFormat format) {
    if (!device.IsFormatlessImageWriteSupported()) {
        LOG_WARNING(Render_Vulkan,
                    "FrameGen fallback disabled: device lacks shaderStorageImageWriteWithoutFormat");
        if (fallback_frames[0].Handle() != VK_NULL_HANDLE) {
            scheduler.Finish();
            fallback_frames[0] = {};
            fallback_frames[1] = {};
        }
        built_extent = extent;
        built_format = format;
        generated = false;
        unavailable = true;
        return;
    }

    const VkFormatProperties props = device.GetPhysical().GetFormatProperties(format);
    constexpr VkFormatFeatureFlags required_features =
        VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if ((props.optimalTilingFeatures & required_features) != required_features) {
        LOG_WARNING(Render_Vulkan,
                    "FrameGen fallback skipped: format {} lacks storage/sampled image support",
                    static_cast<u32>(format));
        if (fallback_frames[0].Handle() != VK_NULL_HANDLE) {
            scheduler.Finish();
            fallback_frames[0] = {};
            fallback_frames[1] = {};
        }
        SetFailedFallbackFormat(this, format);
        built_extent = extent;
        built_format = format;
        generated = false;
        return;
    }

    scheduler.Finish();

    fallback_frames[0] = LsfgImage(device, memory_allocator, extent, format);
    fallback_frames[1] = LsfgImage(device, memory_allocator, extent, format);

    if (!fallback_pipeline) {
        auto shader_module = CreateWrappedShaderModule(device, VULKAN_FRAME_GEN_FALLBACK_COMP_SPV);
        auto& dld = device.GetLogical();

        const std::array bindings{
            VkDescriptorSetLayoutBinding{
                .binding = 0,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
                .pImmutableSamplers = nullptr,
            },
            VkDescriptorSetLayoutBinding{
                .binding = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
                .pImmutableSamplers = nullptr,
            },
            VkDescriptorSetLayoutBinding{
                .binding = 2,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
                .pImmutableSamplers = nullptr,
            },
        };
        fallback_set_layout = dld.CreateDescriptorSetLayout({
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .bindingCount = static_cast<u32>(bindings.size()),
            .pBindings = bindings.data(),
        });

        const VkPushConstantRange push_range{
            .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
            .offset = 0,
            .size = 16,
        };
        fallback_pipeline_layout = dld.CreatePipelineLayout({
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .setLayoutCount = 1,
            .pSetLayouts = fallback_set_layout.address(),
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &push_range,
        });

        fallback_pipeline = dld.CreateComputePipeline({
            .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .stage = {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .module = *shader_module,
                .pName = "main",
                .pSpecializationInfo = nullptr,
            },
            .layout = *fallback_pipeline_layout,
            .basePipelineHandle = VK_NULL_HANDLE,
            .basePipelineIndex = 0,
        });

        fallback_sampler = CreateLsfgSampler(
            device, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_COMPARE_OP_NEVER, false);

        const std::array pool_sizes{
            VkDescriptorPoolSize{
                .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .descriptorCount = static_cast<u32>(LSFG_MAX_TARGETS * 2),
            },
            VkDescriptorPoolSize{
                .type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                .descriptorCount = static_cast<u32>(LSFG_MAX_TARGETS),
            },
        };
        fallback_descriptor_pool = dld.CreateDescriptorPool({
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .maxSets = static_cast<u32>(LSFG_MAX_TARGETS),
            .poolSizeCount = static_cast<u32>(pool_sizes.size()),
            .pPoolSizes = pool_sizes.data(),
        });

        const std::vector<VkDescriptorSetLayout> layouts(LSFG_MAX_TARGETS, *fallback_set_layout);
        fallback_sets = CreateWrappedDescriptorSets(fallback_descriptor_pool, layouts);
    }

    SetFailedFallbackFormat(this, VK_FORMAT_UNDEFINED);
    built_extent = extent;
    built_format = format;
    frame_count = 0;
    warm_streak = 0;
    generated = false;
    unavailable = false;
}

void FrameGen::DumpDebugImages(u64 count) {
    const std::filesystem::path directory =
        Common::FS::GetEdenPath(Common::FS::EdenPath::LosslessDir) / "debug";
    if (!Common::FS::CreateDirs(directory)) {
        return;
    }

    const auto dump = [&](const std::string& name, LsfgImage& image) {
        const VkExtent2D extent = image.Extent();
        const VkFormat format = image.Format();
        const VkDeviceSize texel_size = BytesPerTexel(format);
        const VkDeviceSize size =
            static_cast<VkDeviceSize>(extent.width) * extent.height * texel_size;

        vk::Buffer buffer = CreateWrappedBuffer(memory_allocator, size, MemoryUsage::Download);

        scheduler.RequestOutsideRenderPassOperationContext();
        scheduler.Record(
            [handle = image.Handle(), dst = *buffer, extent](vk::CommandBuffer cmdbuf) {
                DownloadColorImage(
                    cmdbuf, handle, dst,
                    VkExtent3D{.width = extent.width, .height = extent.height, .depth = 1});
            });
        scheduler.Finish();

        buffer.Invalidate();
        const std::span<u8> mapped = buffer.Mapped();

        if (format == LSFG_FLOW_FORMAT) {
            WriteGrayscalePgm(directory / (name + ".pgm"), extent, mapped);
        } else if (texel_size == COLOR_CHANNELS) {
            WriteColorPpm(directory / (name + ".ppm"), extent, mapped, IsBlueFirst(format));
        } else {
            WriteRaw(directory / (name + "_" + std::to_string(extent.width) + "x" +
                                  std::to_string(extent.height) + ".f16"),
                     mapped.subspan(0, std::min<size_t>(size, mapped.size())));
        }
    };

    dump("in0", chain->Input(0));
    dump("in1", chain->Input(1));

    for (size_t level = 0; level < LSFG_MIP_LEVELS; ++level) {
        dump("flow_mip" + std::to_string(level), chain->FlowLevel(level));
    }
    for (size_t index = 0; index < 2; ++index) {
        dump("alpha0_" + std::to_string(index), chain->AlphaOutput(0, count, index));
        dump("alpha6_" + std::to_string(index), chain->AlphaOutput(LSFG_MIP_LEVELS - 1, count,
                                                                  index));
    }
    for (size_t level = 0; level < LSFG_BETA_OUTPUTS; ++level) {
        dump("beta_" + std::to_string(level), chain->BetaOutput(level));
    }

    dump("gamma0", chain->GammaOutput(0));
    dump("gamma6", chain->GammaOutput(LSFG_MIP_LEVELS - 1));
    dump("delta2_out1", chain->DeltaOutput1(LSFG_DELTA_INSTANCES - 1));
    dump("delta2_out2", chain->DeltaOutput2(LSFG_DELTA_INSTANCES - 1));
}

} // namespace Vulkan
