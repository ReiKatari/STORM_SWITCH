// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <atomic>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <ankerl/unordered_dense.h>
#include <vector>

#include "common/common_types.h"
#include "common/logging.h"
#include "common/settings.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

VK_DEFINE_HANDLE(VmaAllocator)

// Define all features which may be used by the implementation here.
// Vulkan version in the macro describes the minimum version required for feature availability.
// If the Vulkan version is lower than the required version, the named extension is required.
#define FOR_EACH_VK_FEATURE_1_1(FEATURE)                                                           \
    FEATURE(KHR, 16BitStorage, 16BIT_STORAGE, bit16_storage)                                       \
    FEATURE(KHR, ShaderAtomicInt64, SHADER_ATOMIC_INT64, shader_atomic_int64)                      \
    FEATURE(KHR, ShaderDrawParameters, SHADER_DRAW_PARAMETERS, shader_draw_parameters)             \
    FEATURE(KHR, ShaderFloat16Int8, SHADER_FLOAT16_INT8, shader_float16_int8)                      \
    FEATURE(KHR, UniformBufferStandardLayout, UNIFORM_BUFFER_STANDARD_LAYOUT,                      \
            uniform_buffer_standard_layout)                                                        \
    FEATURE(KHR, VariablePointer, VARIABLE_POINTERS, variable_pointer)

#define FOR_EACH_VK_FEATURE_1_2(FEATURE)                                                           \
    FEATURE(EXT, DescriptorIndexing, DESCRIPTOR_INDEXING, descriptor_indexing)                     \
    FEATURE(EXT, HostQueryReset, HOST_QUERY_RESET, host_query_reset)                               \
    FEATURE(KHR, 8BitStorage, 8BIT_STORAGE, bit8_storage)                                          \
    FEATURE(KHR, BufferDeviceAddress, BUFFER_DEVICE_ADDRESS, buffer_device_address)                \
    FEATURE(KHR, TimelineSemaphore, TIMELINE_SEMAPHORE, timeline_semaphore)                        \
    FEATURE(KHR, VulkanMemoryModel, VULKAN_MEMORY_MODEL, vulkan_memory_model)

#define FOR_EACH_VK_FEATURE_1_3(FEATURE)                                                           \
    FEATURE(EXT, ImageRobustness, IMAGE_ROBUSTNESS, robust_image_access)                           \
    FEATURE(EXT, ShaderDemoteToHelperInvocation, SHADER_DEMOTE_TO_HELPER_INVOCATION,               \
            shader_demote_to_helper_invocation)                                                    \
    FEATURE(EXT, SubgroupSizeControl, SUBGROUP_SIZE_CONTROL, subgroup_size_control)                \
    FEATURE(KHR, Maintenance4, MAINTENANCE_4, maintenance4)                                        \
    FEATURE(KHR, Synchronization2, SYNCHRONIZATION_2, synchronization2)

#define FOR_EACH_VK_FEATURE_1_4(FEATURE)

// Define all features which may be used by the implementation and require an extension here.
#define FOR_EACH_VK_FEATURE_EXT(FEATURE)                                                           \
    FEATURE(EXT, AttachmentFeedbackLoopLayout, ATTACHMENT_FEEDBACK_LOOP_LAYOUT,                      \
            attachment_feedback_loop_layout)                                                       \
    FEATURE(EXT, BorderColorSwizzle, BORDER_COLOR_SWIZZLE, border_color_swizzle)                   \
    FEATURE(EXT, ColorWriteEnable, COLOR_WRITE_ENABLE, color_write_enable)                         \
    FEATURE(EXT, CustomBorderColor, CUSTOM_BORDER_COLOR, custom_border_color)                      \
    FEATURE(EXT, DepthBiasControl, DEPTH_BIAS_CONTROL, depth_bias_control)                         \
    FEATURE(EXT, DepthClipControl, DEPTH_CLIP_CONTROL, depth_clip_control)                         \
    FEATURE(EXT, DepthClipEnable, DEPTH_CLIP_ENABLE, depth_clip_enable)                         \
    FEATURE(EXT, DescriptorBuffer, DESCRIPTOR_BUFFER, descriptor_buffer)                           \
    FEATURE(EXT, ExtendedDynamicState, EXTENDED_DYNAMIC_STATE, extended_dynamic_state)             \
    FEATURE(EXT, ExtendedDynamicState2, EXTENDED_DYNAMIC_STATE_2, extended_dynamic_state2)         \
    FEATURE(EXT, ExtendedDynamicState3, EXTENDED_DYNAMIC_STATE_3, extended_dynamic_state3)         \
    FEATURE(EXT, 4444Formats, 4444_FORMATS, format_a4b4g4r4)                                       \
    FEATURE(EXT, ImageCompressionControl, IMAGE_COMPRESSION_CONTROL, image_compression_control)  \
    FEATURE(EXT, IndexTypeUint8, INDEX_TYPE_UINT8, index_type_uint8)                               \
    FEATURE(EXT, LineRasterization, LINE_RASTERIZATION, line_rasterization)                        \
    FEATURE(EXT, MeshShader, MESH_SHADER, mesh_shader)                                             \
    FEATURE(EXT, PrimitiveTopologyListRestart, PRIMITIVE_TOPOLOGY_LIST_RESTART,                    \
            primitive_topology_list_restart)                                                       \
    FEATURE(EXT, ProvokingVertex, PROVOKING_VERTEX, provoking_vertex)                              \
    FEATURE(EXT, RasterizationOrderAttachmentAccess, RASTERIZATION_ORDER_ATTACHMENT_ACCESS,        \
            rasterization_order_attachment_access)                                                 \
    FEATURE(EXT, Robustness2, ROBUSTNESS_2, robustness2)                                           \
    FEATURE(EXT, TexelBufferAlignment, TEXEL_BUFFER_ALIGNMENT, texel_buffer_alignment)             \
    FEATURE(EXT, TransformFeedback, TRANSFORM_FEEDBACK, transform_feedback)                        \
    FEATURE(EXT, VertexInputDynamicState, VERTEX_INPUT_DYNAMIC_STATE, vertex_input_dynamic_state)  \
    FEATURE(KHR, DynamicRenderingLocalRead, DYNAMIC_RENDERING_LOCAL_READ, dynamic_rendering_local_read) \
    FEATURE(KHR, Maintenance5, MAINTENANCE_5, maintenance5)                                        \
    FEATURE(KHR, Maintenance6, MAINTENANCE_6, maintenance6)                                        \
    FEATURE(KHR, PipelineExecutableProperties, PIPELINE_EXECUTABLE_PROPERTIES,                     \
            pipeline_executable_properties)                                                        \
    FEATURE(KHR, ShaderQuadControl, SHADER_QUAD_CONTROL, shader_quad_control)                      \
    FEATURE(KHR, WorkgroupMemoryExplicitLayout, WORKGROUP_MEMORY_EXPLICIT_LAYOUT,                  \
            workgroup_memory_explicit_layout)


// Define miscellaneous extensions which may be used by the implementation here.
#define FOR_EACH_VK_EXTENSION(EXTENSION)                                                           \
    EXTENSION(EXT, ASTC_DECODE_MODE, astc_decode_mode)                                             \
    EXTENSION(EXT, CONDITIONAL_RENDERING, conditional_rendering)                                   \
    EXTENSION(EXT, CONSERVATIVE_RASTERIZATION, conservative_rasterization)                         \
    EXTENSION(EXT, DEPTH_RANGE_UNRESTRICTED, depth_range_unrestricted)                             \
    EXTENSION(EXT, MEMORY_BUDGET, memory_budget)                                                   \
    EXTENSION(EXT, ROBUSTNESS_2, robustness_2)                                                     \
    EXTENSION(EXT, SAMPLER_FILTER_MINMAX, sampler_filter_minmax)                                   \
    EXTENSION(EXT, SHADER_STENCIL_EXPORT, shader_stencil_export)                                   \
    EXTENSION(EXT, SHADER_VIEWPORT_INDEX_LAYER, shader_viewport_index_layer)                       \
    EXTENSION(EXT, TOOLING_INFO, tooling_info)                                                     \
    EXTENSION(EXT, VERTEX_ATTRIBUTE_DIVISOR, vertex_attribute_divisor)                             \
    EXTENSION(KHR, DRAW_INDIRECT_COUNT, draw_indirect_count)                                       \
    EXTENSION(KHR, DRIVER_PROPERTIES, driver_properties)                                           \
    EXTENSION(KHR, PUSH_DESCRIPTOR, push_descriptor)                                               \
    EXTENSION(KHR, SAMPLER_MIRROR_CLAMP_TO_EDGE, sampler_mirror_clamp_to_edge)                     \
    EXTENSION(KHR, SHADER_FLOAT_CONTROLS, shader_float_controls)                                   \
    EXTENSION(KHR, SPIRV_1_4, spirv_1_4)                                                           \
    EXTENSION(KHR, SWAPCHAIN, swapchain)                                                           \
    EXTENSION(KHR, SWAPCHAIN_MUTABLE_FORMAT, swapchain_mutable_format)                             \
    EXTENSION(KHR, IMAGE_FORMAT_LIST, image_format_list)                                           \
    EXTENSION(KHR, MAINTENANCE_1, maintenance1)                                                    \
    EXTENSION(KHR, MAINTENANCE_2, maintenance2)                                                    \
    EXTENSION(KHR, MAINTENANCE_3, maintenance3)                                                    \
    EXTENSION(KHR, MAINTENANCE_7, maintenance7)                                                    \
    EXTENSION(KHR, MAINTENANCE_8, maintenance8)                                                    \
    EXTENSION(NV, DEVICE_DIAGNOSTICS_CONFIG, device_diagnostics_config)                            \
    EXTENSION(NV, GEOMETRY_SHADER_PASSTHROUGH, geometry_shader_passthrough)                        \
    EXTENSION(NV, VIEWPORT_ARRAY2, viewport_array2)                                                \
    EXTENSION(NV, VIEWPORT_SWIZZLE, viewport_swizzle)                                              \
    EXTENSION(EXT, FILTER_CUBIC, filter_cubic)                                                     \
    EXTENSION(IMG, FILTER_CUBIC, filter_cubic_img)                                                 \
    EXTENSION(QCOM, FILTER_CUBIC_WEIGHTS, filter_cubic_weights)                                     \
    EXTENSION(EXT, SWAPCHAIN_MAINTENANCE_1, swapchain_maintenance_1) \
    EXTENSION(EXT, EXTERNAL_MEMORY_HOST, external_memory_host)

// Define extensions which must be supported.
#define FOR_EACH_VK_MANDATORY_EXTENSION(EXTENSION_NAME)                                            \
    EXTENSION_NAME(VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME)                                 \
    EXTENSION_NAME(VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME)                                        \
    EXTENSION_NAME(VK_KHR_SAMPLER_MIRROR_CLAMP_TO_EDGE_EXTENSION_NAME)                             \
    EXTENSION_NAME(VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME)

// Define extensions where the absence of the extension may result in a degraded experience.
#define FOR_EACH_VK_RECOMMENDED_EXTENSION(EXTENSION_NAME)                                          \
    EXTENSION_NAME(VK_EXT_CONDITIONAL_RENDERING_EXTENSION_NAME)                                    \
    EXTENSION_NAME(VK_EXT_CONSERVATIVE_RASTERIZATION_EXTENSION_NAME)                               \
    EXTENSION_NAME(VK_EXT_DEPTH_BIAS_CONTROL_EXTENSION_NAME)                                       \
    EXTENSION_NAME(VK_EXT_DEPTH_RANGE_UNRESTRICTED_EXTENSION_NAME)                                 \
    EXTENSION_NAME(VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME)                                   \
    EXTENSION_NAME(VK_EXT_EXTENDED_DYNAMIC_STATE_2_EXTENSION_NAME)                                 \
    EXTENSION_NAME(VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME)                                 \
    EXTENSION_NAME(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME)                                     \
    EXTENSION_NAME(VK_EXT_4444_FORMATS_EXTENSION_NAME)                                             \
    EXTENSION_NAME(VK_EXT_LINE_RASTERIZATION_EXTENSION_NAME)                                       \
    EXTENSION_NAME(VK_EXT_ROBUSTNESS_2_EXTENSION_NAME)                                             \
    EXTENSION_NAME(VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME)                               \
    EXTENSION_NAME(VK_NV_GEOMETRY_SHADER_PASSTHROUGH_EXTENSION_NAME)                               \
    EXTENSION_NAME(VK_NV_VIEWPORT_ARRAY2_EXTENSION_NAME)                                           \
    EXTENSION_NAME(VK_NV_VIEWPORT_SWIZZLE_EXTENSION_NAME)

// Define features which must be supported.
#define FOR_EACH_VK_MANDATORY_FEATURE(FEATURE_NAME)                                                \
    FEATURE_NAME(features, depthBiasClamp)                                                         \
    FEATURE_NAME(features, depthClamp)                                                             \
    FEATURE_NAME(features, drawIndirectFirstInstance)                                              \
    FEATURE_NAME(features, dualSrcBlend)                                                           \
    FEATURE_NAME(features, fillModeNonSolid)                                                       \
    FEATURE_NAME(features, fragmentStoresAndAtomics)                                               \
    FEATURE_NAME(features, geometryShader)                                                         \
    FEATURE_NAME(features, imageCubeArray)                                                         \
    FEATURE_NAME(features, independentBlend)                                                       \
    FEATURE_NAME(features, largePoints)                                                            \
    FEATURE_NAME(features, logicOp)                                                                \
    FEATURE_NAME(features, multiDrawIndirect)                                                      \
    FEATURE_NAME(features, occlusionQueryPrecise)                                                  \
    FEATURE_NAME(features, robustBufferAccess)                                                     \
    FEATURE_NAME(features, samplerAnisotropy)                                                      \
    FEATURE_NAME(features, sampleRateShading)                                                      \
    FEATURE_NAME(features, shaderClipDistance)                                                     \
    FEATURE_NAME(features, shaderCullDistance)                                                     \
    FEATURE_NAME(features, shaderImageGatherExtended)                                              \
    FEATURE_NAME(features, shaderStorageImageWriteWithoutFormat)                                   \
    FEATURE_NAME(features, tessellationShader)                                                     \
    FEATURE_NAME(features, vertexPipelineStoresAndAtomics)                                         \
    FEATURE_NAME(features, wideLines)                                                              \
    FEATURE_NAME(host_query_reset, hostQueryReset)                                                 \
    FEATURE_NAME(shader_demote_to_helper_invocation, shaderDemoteToHelperInvocation)               \
    FEATURE_NAME(shader_draw_parameters, shaderDrawParameters)                                     \
    FEATURE_NAME(variable_pointer, variablePointers)                                               \
    FEATURE_NAME(variable_pointer, variablePointersStorageBuffer)

// Define features where the absence of the feature may result in a degraded experience.
#define FOR_EACH_VK_RECOMMENDED_FEATURE(FEATURE_NAME)                                              \
    FEATURE_NAME(bit16_storage, storageBuffer16BitAccess)                                          \
    FEATURE_NAME(bit8_storage, storageBuffer8BitAccess)                                            \
    FEATURE_NAME(custom_border_color, customBorderColors)                                          \
    FEATURE_NAME(depth_bias_control, depthBiasControl)                                             \
    FEATURE_NAME(depth_bias_control, leastRepresentableValueForceUnormRepresentation)              \
    FEATURE_NAME(depth_bias_control, depthBiasExact)                                               \
    FEATURE_NAME(descriptor_indexing, descriptorBindingPartiallyBound)                             \
    FEATURE_NAME(descriptor_indexing, shaderSampledImageArrayNonUniformIndexing)                   \
    FEATURE_NAME(extended_dynamic_state, extendedDynamicState)                                     \
    FEATURE_NAME(features, multiViewport)                                                          \
    FEATURE_NAME(format_a4b4g4r4, formatA4B4G4R4)                                                  \
    FEATURE_NAME(robust_image_access, robustImageAccess)                                           \
    FEATURE_NAME(index_type_uint8, indexTypeUint8)                                                 \
    FEATURE_NAME(primitive_topology_list_restart, primitiveTopologyListRestart)                    \
    FEATURE_NAME(provoking_vertex, provokingVertexLast)                                            \
    FEATURE_NAME(robustness2, nullDescriptor)                                                      \
    FEATURE_NAME(shader_float16_int8, shaderFloat16)                                               \
    FEATURE_NAME(shader_float16_int8, shaderInt8)                                                  \
    FEATURE_NAME(synchronization2, synchronization2)                                               \
    FEATURE_NAME(timeline_semaphore, timelineSemaphore)                                            \
    FEATURE_NAME(transform_feedback, transformFeedback)                                            \
    FEATURE_NAME(uniform_buffer_standard_layout, uniformBufferStandardLayout)                      \
    FEATURE_NAME(vertex_input_dynamic_state, vertexInputDynamicState)

// These features are not required but can be helpful for drivers that can use it.
#define FOR_EACH_VK_OPTIONAL_FEATURE(FEATURE_NAME)                                                 \
    FEATURE_NAME(bit16_storage, uniformAndStorageBuffer16BitAccess)                                \
    FEATURE_NAME(bit8_storage, uniformAndStorageBuffer8BitAccess)

namespace Vulkan {

#ifdef _WIN32
std::string GetGpuMarketingName(u32 vendor_id, u32 device_id);
#endif

class NsightAftermathTracker;

/// Format usage descriptor.
enum class FormatType { Linear, Optimal, Buffer };

/// Subgroup size of the guest emulated hardware (Nvidia has 32 threads per subgroup).
const u32 GuestWarpSize = 32;

enum class NvidiaArchitecture {
    Arch_KeplerOrOlder,
    Arch_Maxwell,
    Arch_Pascal,
    Arch_Volta,
    Arch_Turing,
    Arch_AmpereOrNewer,
};

/// Handles data specific to a physical device.
class Device {
public:
    explicit Device(VkInstance instance, vk::PhysicalDevice physical, VkSurfaceKHR surface,
                    const vk::InstanceDispatch& dld);
    ~Device();

    /**
     * Returns a format supported by the device for the passed requirements.
     * @param wanted_format The ideal format to be returned. It may not be the returned format.
     * @param wanted_usage The usage that must be fulfilled even if the format is not supported.
     * @param format_type Format type usage.
     * @returns A format supported by the device.
     */
    VkFormat GetSupportedFormat(VkFormat wanted_format, VkFormatFeatureFlags wanted_usage,
                                FormatType format_type) const;

    /// Returns true if a format is supported.
    bool IsFormatSupported(VkFormat wanted_format, VkFormatFeatureFlags wanted_usage,
                           FormatType format_type) const;

    /// Reports a device loss.
    void ReportLoss(std::string_view source = "") const;

    /// Returns true if a device loss occurred on the device.
    bool IsLost() const {
        return is_lost.load(std::memory_order_relaxed);
    }

    /// Reports a shader to Nsight Aftermath.
    void SaveShader(std::span<const u32> spirv) const;

    /// Returns the name of the VkDriverId reported from Vulkan.
    std::string GetDriverName() const;

    /// Returns the dispatch loader with direct function pointers of the device.
    const vk::DeviceDispatch& GetDispatchLoader() const {
        return dld;
    }

    /// Returns the VMA allocator.
    VmaAllocator GetAllocator() const {
        return allocator;
    }

    /// Returns the logical device.
    const vk::Device& GetLogical() const {
        return logical;
    }

    /// Returns the physical device.
    vk::PhysicalDevice GetPhysical() const {
        return physical;
    }

    VkPipelineCache StaticPipelineCache() const noexcept {
        return *static_pipeline_cache;
    }

    /// Returns the main graphics queue.
    vk::Queue GetGraphicsQueue() const {
        return graphics_queue;
    }

    /// Returns the main present queue.
    vk::Queue GetPresentQueue() const {
        return present_queue;
    }

    /// Returns main graphics queue family index.
    u32 GetGraphicsFamily() const {
        return graphics_family;
    }

    /// Returns main present queue family index.
    u32 GetPresentFamily() const {
        return present_family;
    }

    /// Returns the current Vulkan API version provided in Vulkan-formatted version numbers.
    u32 ApiVersion() const {
        return properties.properties.apiVersion;
    }

    /// Returns the current driver version provided in Vulkan-formatted version numbers.
    u32 GetDriverVersion() const {
        return properties.properties.driverVersion;
    }

    /// Returns the vendor ID.
    u32 GetVendorId() const {
        return properties.properties.vendorID;
    }

    /// Returns the device ID.
    u32 GetDeviceId() const {
        return properties.properties.deviceID;
    }

    /// Returns the pipeline cache UUID.
    std::span<const u8, VK_UUID_SIZE> GetPipelineCacheUUID() const {
        return properties.properties.pipelineCacheUUID;
    }

    /// Returns the device name.
    std::string_view GetModelName() const {
        return properties.properties.deviceName;
    }

    /// Returns the driver ID.
    VkDriverIdKHR GetDriverID() const {
        return properties.driver.driverID;
    }

    /// Returns true for tile-based deferred renderers.
    bool IsTiler() const {
        switch (GetDriverID()) {
        case VK_DRIVER_ID_QUALCOMM_PROPRIETARY:
        case VK_DRIVER_ID_ARM_PROPRIETARY:
        case VK_DRIVER_ID_MESA_PANVK:
        case VK_DRIVER_ID_SAMSUNG_PROPRIETARY:
        case VK_DRIVER_ID_MESA_TURNIP:
            return true;
        default:
            return false;
        }
    }

    bool ShouldBoostClocks() const;

    /// Returns uniform buffer alignment requirement.
    VkDeviceSize GetUniformBufferAlignment() const {
        return properties.properties.limits.minUniformBufferOffsetAlignment;
    }

    /// Returns storage alignment requirement.
    VkDeviceSize GetStorageBufferAlignment() const {
        return properties.properties.limits.minStorageBufferOffsetAlignment;
    }

    /// Returns texel buffer alignment requirement.
    VkDeviceSize GetTexelBufferAlignment() const {
        return properties.properties.limits.minTexelBufferOffsetAlignment;
    }

    /// Returns the maximum range for storage buffers.
    VkDeviceSize GetMaxStorageBufferRange() const {
        return properties.properties.limits.maxStorageBufferRange;
    }

    std::array<u32, 3> GetMaxComputeWorkGroupCount() const {
        const auto& count = properties.properties.limits.maxComputeWorkGroupCount;
        return {count[0], count[1], count[2]};
    }

    /// Returns the maximum size for push constants.
    VkDeviceSize GetMaxPushConstantsSize() const {
        return properties.properties.limits.maxPushConstantsSize;
    }

#define FN_MAX_LIMIT_LIST \
    FN_MAX_LIMIT_ELEM(ImageDimension2D) \
    FN_MAX_LIMIT_ELEM(FramebufferWidth) \
    FN_MAX_LIMIT_ELEM(FramebufferHeight) \
    FN_MAX_LIMIT_ELEM(ComputeSharedMemorySize) \
    FN_MAX_LIMIT_ELEM(PerStageDescriptorSampledImages) \
    FN_MAX_LIMIT_ELEM(PerStageResources) \
    FN_MAX_LIMIT_ELEM(PerStageDescriptorStorageBuffers) \
    FN_MAX_LIMIT_ELEM(PerStageDescriptorSamplers) \
    FN_MAX_LIMIT_ELEM(DescriptorSetSamplers) \
    FN_MAX_LIMIT_ELEM(DescriptorSetUniformBuffers) \
    FN_MAX_LIMIT_ELEM(DescriptorSetUniformBuffersDynamic) \
    FN_MAX_LIMIT_ELEM(DescriptorSetStorageBuffers) \
    FN_MAX_LIMIT_ELEM(DescriptorSetStorageBuffersDynamic) \
    FN_MAX_LIMIT_ELEM(DescriptorSetSampledImages) \
    FN_MAX_LIMIT_ELEM(DescriptorSetStorageImages) \
    FN_MAX_LIMIT_ELEM(DescriptorSetInputAttachments)
#define FN_MAX_LIMIT_ELEM(name) \
    u32 GetMax##name() const { return properties.properties.limits.max##name; }
FN_MAX_LIMIT_LIST
#undef FN_MAX_LIMIT_ELEM
#undef FN_MAX_LIMIT_LIST

    /// Returns float control properties of the device.
    const VkPhysicalDeviceFloatControlsPropertiesKHR& FloatControlProperties() const {
        return properties.float_controls;
    }

    bool IsOptimalAstcSupported() const {
        return is_optimal_astc_supported;
    }

    /// Returns true if BCn is natively supported.
    bool IsOptimalBcnSupported() const {
        return features.features.textureCompressionBC;
    }

    /// Returns true if ETC2 is natively supported.
    bool IsOptimalEtc2Supported() const {
        return features.features.textureCompressionETC2;
    }

    bool IsSamplerAnisotropySupported() const noexcept {
        return features.features.samplerAnisotropy != VK_FALSE;
    }

    f32 GetMaxSamplerAnisotropy() const noexcept {
        return (std::max)(1.0f, properties.properties.limits.maxSamplerAnisotropy);
    }

    /// Returns true if descriptor aliasing is natively supported.
    bool IsDescriptorAliasingSupported() const {
        return !has_broken_descriptor_aliasing;
    }

    bool IsSampledImageArrayNonUniformIndexingSupported() const {
        return features.descriptor_indexing.shaderSampledImageArrayNonUniformIndexing;
    }

    bool IsStorageImageArrayNonUniformIndexingSupported() const {
        return features.descriptor_indexing.shaderStorageImageArrayNonUniformIndexing;
    }

    bool IsUniformTexelBufferArrayNonUniformIndexingSupported() const {
        return features.descriptor_indexing.shaderUniformTexelBufferArrayNonUniformIndexing;
    }

    bool IsStorageTexelBufferArrayNonUniformIndexingSupported() const {
        return features.descriptor_indexing.shaderStorageTexelBufferArrayNonUniformIndexing;
    }

    /// Returns true if the device supports float64 natively.
    bool IsFloat64Supported() const {
        return features.features.shaderFloat64;
    }

    /// Returns true if the device supports float16 natively.
    bool IsFloat16Supported() const {
        return features.shader_float16_int8.shaderFloat16;
    }

    /// Returns true if the device can run shaders built against the Vulkan memory model.
    bool IsVulkanMemoryModelSupported() const {
        return features.vulkan_memory_model.vulkanMemoryModel;
    }

    /// Returns true if the device supports int8 natively.
    bool IsInt8Supported() const {
        return features.shader_float16_int8.shaderInt8;
    }

    /// Returns true if the device allows 8-bit integer members in uniform/storage buffers.
    bool IsUniformAndStorageBuffer8BitAccessSupported() const {
        return features.bit8_storage.uniformAndStorageBuffer8BitAccess;
    }

    /// Returns true if the device allows 16-bit integer members in uniform/storage buffers.
    bool IsUniformAndStorageBuffer16BitAccessSupported() const {
        return features.bit16_storage.uniformAndStorageBuffer16BitAccess;
    }

    /// Returns true if the device supports reading 8-bit values from a storage buffer.
    bool IsStorageBuffer8BitAccessSupported() const {
        return features.bit8_storage.storageBuffer8BitAccess;
    }

    /// Returns true if the device supports reading 16-bit values from a storage buffer.
    bool IsStorageBuffer16BitAccessSupported() const {
        return features.bit16_storage.storageBuffer16BitAccess;
    }

    /// Returns true if the device supports binding multisample images as storage images.
    bool IsStorageImageMultisampleSupported() const {
        return features.features.shaderStorageImageMultisample;
    }

    /// Returns true if the device warp size can potentially be bigger than guest's warp size.
    bool IsWarpSizePotentiallyBiggerThanGuest() const {
        return is_warp_potentially_bigger;
    }

    /// Returns true if the device can be forced to use the guest warp size.
    bool IsGuestWarpSizeSupported(VkShaderStageFlagBits stage) const {
        return properties.subgroup_size_control.requiredSubgroupSizeStages & stage;
    }

    /// Returns true if the device supports the provided subgroup feature.
    bool IsSubgroupFeatureSupported(VkSubgroupFeatureFlagBits feature) const {
        return properties.subgroup_properties.supportedOperations & feature;
    }

    VkShaderStageFlags GetSubgroupSupportedStages() const {
        return properties.subgroup_properties.supportedStages;
    }

    /// Returns the device's native subgroup size.
    u32 GetSubgroupSize() const {
        return properties.subgroup_properties.subgroupSize;
    }

    /// Returns the maximum subgroup size supported by the device.
    u32 GetMaxSubgroupSize() const {
        if (properties.subgroup_size_control.maxSubgroupSize > 0) {
            return (std::max)(properties.subgroup_properties.subgroupSize,
                              properties.subgroup_size_control.maxSubgroupSize);
        }
        return properties.subgroup_properties.subgroupSize;
    }

    /// Returns the maximum number of push descriptors.
    u32 MaxPushDescriptors() const {
        return properties.push_descriptor.maxPushDescriptors;
    }

    /// Returns true if robust buffer access is enabled on the device.
    bool IsRobustBufferAccessEnabled() const {
        return features.features.robustBufferAccess == VK_TRUE;
    }

    /// Returns true if the device supports descriptor buffers.
    bool IsExtDescriptorBufferSupported() const {
        return extensions.descriptor_buffer;
    }

    /// Returns the descriptor buffer properties of the device.
    const VkPhysicalDeviceDescriptorBufferPropertiesEXT& DescriptorBufferProperties() const {
        return properties.descriptor_buffer;
    }

    /// Returns true if the device supports buffer device address.
    bool IsBufferDeviceAddressSupported() const {
        return extensions.buffer_device_address;
    }

    /// Returns true if formatless image load is supported.
    bool IsFormatlessImageLoadSupported() const {
        return features.features.shaderStorageImageReadWithoutFormat;
    }

    /// Returns true if shader int64 is supported.
    bool IsShaderInt64Supported() const {
        return features.features.shaderInt64;
    }

    /// Returns true if shader int16 is supported.
    bool IsShaderInt16Supported() const {
        return features.features.shaderInt16;
    }

    // Returns true if depth bounds is supported.
    bool IsDepthBoundsSupported() const {
        return features.features.depthBounds;
    }

    /// Returns true when blitting from and to D24S8 images is supported.
    bool IsBlitDepth24Stencil8Supported() const {
        return is_blit_depth24_stencil8_supported;
    }

    /// Returns true when blitting from and to D32S8 images is supported.
    bool IsBlitDepth32Stencil8Supported() const {
        return is_blit_depth32_stencil8_supported;
    }

    /// Returns true if the device supports VK_NV_viewport_swizzle.
    bool IsNvViewportSwizzleSupported() const {
        return extensions.viewport_swizzle;
    }

    /// Returns true if the device supports VK_NV_viewport_array2.
    bool IsNvViewportArray2Supported() const {
        return extensions.viewport_array2;
    }

    /// Returns true if the device supports VK_NV_geometry_shader_passthrough.
    bool IsNvGeometryShaderPassthroughSupported() const {
        return extensions.geometry_shader_passthrough;
    }

    /// Returns true if the device supports task and mesh shaders (VK_EXT_mesh_shader).
    bool IsExtMeshShaderSupported() const {
        return extensions.mesh_shader && features.mesh_shader.taskShader &&
               features.mesh_shader.meshShader;
    }

    /// Returns true if the device supports VK_KHR_uniform_buffer_standard_layout.
    bool IsKhrUniformBufferStandardLayoutSupported() const {
        return extensions.uniform_buffer_standard_layout;
    }

    /// Returns true if the device supports VK_KHR_push_descriptor.
    bool IsKhrPushDescriptorSupported() const {
        return extensions.push_descriptor;
    }

    /// Returns true if VK_KHR_pipeline_executable_properties is enabled.
    bool IsKhrPipelineExecutablePropertiesEnabled() const {
        return extensions.pipeline_executable_properties;
    }

    /// Returns true if VK_KHR_swapchain_mutable_format is enabled.
    bool IsKhrSwapchainMutableFormatEnabled() const {
        return extensions.swapchain_mutable_format;
    }

    /// Returns true if VK_EXT_swapchain_maintenance1 is enabled.
    bool IsExtSwapchainMaintenance1Supported() const {
        return false;
    }

    /// Returns true if VK_KHR_shader_float_controls is enabled.
    bool IsKhrShaderFloatControlsSupported() const {
        return extensions.shader_float_controls;
    }

    /// Returns true if the device supports VK_KHR_workgroup_memory_explicit_layout.
    bool IsKhrWorkgroupMemoryExplicitLayoutSupported() const {
        return extensions.workgroup_memory_explicit_layout;
    }

    bool IsWorkgroupMemoryExplicitLayout8BitAccessSupported() const {
        return extensions.workgroup_memory_explicit_layout &&
               features.workgroup_memory_explicit_layout.workgroupMemoryExplicitLayout8BitAccess &&
               features.shader_float16_int8.shaderInt8;
    }

    bool IsWorkgroupMemoryExplicitLayout16BitAccessSupported() const {
        return extensions.workgroup_memory_explicit_layout &&
               features.workgroup_memory_explicit_layout.workgroupMemoryExplicitLayout16BitAccess &&
               features.features.shaderInt16;
    }

    /// Returns true if the device supports VK_KHR_shader_quad_control.
    bool IsKhrShaderQuadControlSupported() const {
        return extensions.shader_quad_control && features.shader_quad_control.shaderQuadControl;
    }

    /// Returns true if the device supports VK_KHR_image_format_list.
    bool IsKhrImageFormatListSupported() const {
        return extensions.image_format_list || instance_version >= VK_API_VERSION_1_2;
    }

    /// Returns true if the device supports VK_EXT_primitive_topology_list_restart.
    bool IsTopologyListPrimitiveRestartSupported() const {
        return features.primitive_topology_list_restart.primitiveTopologyListRestart;
    }

    /// Returns true if the device supports VK_EXT_primitive_topology_list_restart.
    bool IsPatchListPrimitiveRestartSupported() const {
        return features.primitive_topology_list_restart.primitiveTopologyPatchListRestart;
    }

    /// Returns true if the device supports VK_EXT_index_type_uint8.
    bool IsExtIndexTypeUint8Supported() const {
        return extensions.index_type_uint8;
    }

    /// Returns true if the device supports VK_EXT_sampler_filter_minmax.
    bool IsExtSamplerFilterMinmaxSupported() const {
        return extensions.sampler_filter_minmax;
    }

    /// Returns true if the device supports VK_EXT_shader_stencil_export.
    bool IsExtShaderStencilExportSupported() const {
        return extensions.shader_stencil_export;
    }

    /// Returns true if depth/stencil operations can be performed efficiently.
    /// Either through shader export or hardware blits.
    bool CanPerformDepthStencilOperations() const {
        return extensions.shader_stencil_export || is_blit_depth24_stencil8_supported ||
               is_blit_depth32_stencil8_supported;
    }

    /// Returns true if the device supports VK_EXT_depth_range_unrestricted.
    bool IsExtDepthRangeUnrestrictedSupported() const {
        return extensions.depth_range_unrestricted;
    }

    /// Returns true if the device supports VK_EXT_depth_clip_control.
    bool IsExtDepthClipControlSupported() const {
        return extensions.depth_clip_control;
    }

    /// Returns true if the device supports VK_EXT_depth_clip_enable.
    bool IsExtDepthClipEnableSupported() const {
        return extensions.depth_clip_enable;
    }

    /// Returns true if the device supports VK_EXT_depth_bias_control.
    bool IsExtDepthBiasControlSupported() const {
        return extensions.depth_bias_control;
    }

    /// Returns true if the device supports VK_EXT_shader_viewport_index_layer.
    bool IsExtShaderViewportIndexLayerSupported() const {
        return extensions.shader_viewport_index_layer;
    }

    /// Returns true if the device supports VK_EXT_subgroup_size_control.
    bool IsExtSubgroupSizeControlSupported() const {
        return extensions.subgroup_size_control;
    }

    /// Returns true if vkResetQueryPool (host-side query reset) is supported.
    bool IsHostQueryResetSupported() const {
        return features.host_query_reset.hostQueryReset != VK_FALSE;
    }

    /// Returns true if the device supports VK_EXT_transform_feedback.
    bool IsExtTransformFeedbackSupported() const {
        return extensions.transform_feedback;
    }

    /// Returns true if transform feedback draw commands are supported.
    bool IsTransformFeedbackDrawSupported() const {
        return extensions.transform_feedback && properties.transform_feedback.transformFeedbackDraw;
    }

    /// Returns true if transform feedback query types are supported.
    bool IsTransformFeedbackQueriesSupported() const {
        return extensions.transform_feedback &&
               properties.transform_feedback.transformFeedbackQueries;
    }

    /// Returns true if the device supports VK_EXT_transform_feedback properly.
    bool AreTransformFeedbackGeometryStreamsSupported() const {
        return features.transform_feedback.geometryStreams;
    }

    /// Returns true if custom border colors can be created without a format.
    bool IsCustomBorderColorUsable() const {
        return extensions.custom_border_color &&
               features.custom_border_color.customBorderColors &&
               features.custom_border_color.customBorderColorWithoutFormat;
    }

    /// Takes budget for samplers carrying a custom border color, false when exhausted.
    bool TryReserveCustomBorderColorSamplers(size_t count) const;

    /// Gives back budget taken by TryReserveCustomBorderColorSamplers.
    void ReleaseCustomBorderColorSamplers(size_t count) const;

    /// Returns true if the device supports VK_EXT_color_write_enable.
    bool IsExtColorWriteEnableSupported() const {
        return extensions.color_write_enable;
    }

    /// Returns true if the device supports VK_EXT_border_color_swizzle.
    bool IsExtBorderColorSwizzleSupported() const {
        return extensions.border_color_swizzle;
    }

    /// Returns true if samplers must be carried with border color swizzle mapping.
    bool NeedsBorderColorSwizzleMapping() const {
        return extensions.border_color_swizzle &&
               !features.border_color_swizzle.borderColorSwizzleFromImage;
    }

    /// Returns true if borderColorSwizzleFromImage is available.
    bool IsBorderColorSwizzleFromImageSupported() const {
        return features.border_color_swizzle.borderColorSwizzleFromImage;
    }

    /// Returns true if the device supports VK_EXT_extended_dynamic_state.
    bool IsExtExtendedDynamicStateSupported() const {
        return extensions.extended_dynamic_state;
    }

    /// Returns true if the device supports VK_EXT_extended_dynamic_state2.
    bool IsExtExtendedDynamicState2Supported() const {
        return extensions.extended_dynamic_state2;
    }

    bool IsExtExtendedDynamicState2ExtrasSupported() const {
        return features.extended_dynamic_state2.extendedDynamicState2LogicOp;
    }

    /// Returns true if the device supports VK_EXT_extended_dynamic_state3.
    bool IsExtExtendedDynamicState3Supported() const {
        return extensions.extended_dynamic_state3;
    }

    /// Returns true if the device supports VK_EXT_4444_formats.
    bool IsExt4444FormatsSupported() const {
        return features.format_a4b4g4r4.formatA4B4G4R4;
    }

    /// Returns true if the device supports VK_EXT_extended_dynamic_state3.
    bool IsExtExtendedDynamicState3BlendingSupported() const {
        return dynamic_state3_blending;
    }

    /// Returns true if the device supports VK_EXT_extended_dynamic_state3.
    bool IsExtExtendedDynamicState3EnablesSupported() const {
        return dynamic_state3_enables;
    }

    /// Returns true if the device supports VK_EXT_filter_cubic
    bool IsExtFilterCubicSupported() const {
        return extensions.filter_cubic;
    }

    /// Returns true if the device supports VK_QCOM_filter_cubic_weights
    bool IsQcomFilterCubicWeightsSupported() const {
        return extensions.filter_cubic_weights;
    }

    /// Returns true if the device supports VK_EXT_line_rasterization.
    bool IsExtLineRasterizationSupported() const {
        return extensions.line_rasterization;
    }

    bool SupportsRectangularLines() const {
        return features.line_rasterization.rectangularLines != VK_FALSE;
    }

    bool SupportsSmoothLines() const {
        return features.line_rasterization.smoothLines != VK_FALSE;
    }

    bool SupportsStippledRectangularLines() const {
        return features.line_rasterization.stippledRectangularLines != VK_FALSE;
    }

    bool SupportsAlphaToOne() const {
        return features.features.alphaToOne != VK_FALSE;
    }

    bool SupportsDynamicState3DepthClampEnable() const {
        return dynamic_state3_depth_clamp_enable;
    }

    bool SupportsDynamicState3LogicOpEnable() const {
        return dynamic_state3_logic_op_enable;
    }

    bool SupportsDynamicState3LineRasterizationMode() const {
        return dynamic_state3_line_raster_mode;
    }

    bool SupportsDynamicState3ConservativeRasterizationMode() const {
        return dynamic_state3_conservative_raster_mode;
    }

    bool SupportsDynamicState3LineStippleEnable() const {
        return dynamic_state3_line_stipple_enable;
    }

    bool SupportsDynamicState3AlphaToCoverageEnable() const {
        return dynamic_state3_alpha_to_coverage;
    }

    bool SupportsDynamicState3AlphaToOneEnable() const {
        return dynamic_state3_alpha_to_one;
    }

    /// Returns true if the device supports VK_EXT_vertex_input_dynamic_state.
    bool IsExtVertexInputDynamicStateSupported() const {
        return extensions.vertex_input_dynamic_state;
    }

    /// Returns true on tile-based mobile GPUs (Mali, Adreno/Turnip, Xclipse) where keeping
    /// a VkRenderPass open across self-reading feedback-loop decals saves tile load/store bandwidth.
    [[nodiscard]] bool IsTileBasedGpu() const noexcept {
        return IsMali() || IsQualcomm() || IsTurnip() || IsXclipse();
    }

    /// Returns true if VK_EXT_attachment_feedback_loop_layout is supported and enabled.
    bool IsExtAttachmentFeedbackLoopLayoutSupported() const {
        return features.attachment_feedback_loop_layout.attachmentFeedbackLoopLayout != VK_FALSE;
    }

    /// Returns true when in-pass feedback-loop barriers should be used (disabled globally to preserve
    /// mobile UBWC/AFBC tile compression and ensure full cross-pixel barriers for self-reading passes).
    bool UseInPassFeedbackLoopBarrier() const noexcept {
        return false;
    }

    /// Returns true if VK_EXT_rasterization_order_attachment_access is supported for color attachments.
    bool IsExtRasterizationOrderColorAttachmentAccessSupported() const {
        return features.rasterization_order_attachment_access.rasterizationOrderColorAttachmentAccess !=
               VK_FALSE;
    }

    /// Returns true if VK_KHR_dynamic_rendering_local_read is supported and enabled.
    bool IsKhrDynamicRenderingLocalReadSupported() const {
        return features.dynamic_rendering_local_read.dynamicRenderingLocalRead;
    }

    /// Returns VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR if supported, otherwise VK_IMAGE_LAYOUT_GENERAL.
    VkImageLayout GetDynamicRenderingLocalReadLayout() const {
        return IsKhrDynamicRenderingLocalReadSupported() ? VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR
                                                         : VK_IMAGE_LAYOUT_GENERAL;
    }

    /// Returns true if the device supports VK_EXT_shader_demote_to_helper_invocation
    bool IsExtShaderDemoteToHelperInvocationSupported() const {
        return extensions.shader_demote_to_helper_invocation;
    }

    /// Returns true if the device supports VK_EXT_conservative_rasterization.
    bool IsExtConservativeRasterizationSupported() const {
        return extensions.conservative_rasterization;
    }

    /// Returns true if the device supports VK_EXT_provoking_vertex.
    bool IsExtProvokingVertexSupported() const {
        return extensions.provoking_vertex;
    }

    /// Returns true if first vertex provoking mode can be used.
    bool SupportsProvokingVertexFirstMode() const {
        return extensions.provoking_vertex;
    }

    /// Returns true if last vertex provoking mode can be used.
    bool SupportsProvokingVertexLastMode() const {
        return extensions.provoking_vertex && features.provoking_vertex.provokingVertexLast;
    }

    /// Returns true if transform feedback preserves provoking vertex mode semantics.
    bool SupportsTransformFeedbackProvokingVertexPreservation() const {
        return extensions.provoking_vertex &&
               features.provoking_vertex.transformFeedbackPreservesProvokingVertex;
    }

    /// Returns true if the device supports VK_KHR_shader_atomic_int64.
    bool IsExtShaderAtomicInt64Supported() const {
        return extensions.shader_atomic_int64;
    }

    bool IsSharedInt64AtomicsSupported() const {
        return extensions.shader_atomic_int64 &&
               features.shader_atomic_int64.shaderSharedInt64Atomics;
    }

    bool IsExtConditionalRendering() const {
        return extensions.conditional_rendering;
    }

    bool IsExtAstcDecodeModeSupported() const {
        return extensions.astc_decode_mode;
    }

    bool IsExtImageCompressionControlSupported() const {
        return extensions.image_compression_control;
    }

    /// Returns true if descriptor bindings is partially bound.
    bool IsDescriptorBindingPartiallyBoundSupported() const {
        return features.descriptor_indexing.descriptorBindingPartiallyBound;
    }

    bool HasTimelineSemaphore() const;

    /// Returns true if the device supports VK_KHR_synchronization2.
    bool HasSynchronization2() const {
        return extensions.synchronization2;
    }

    /// Returns the minimum supported version of SPIR-V.
    u32 SupportedSpirvVersion() const {
        if (instance_version >= VK_API_VERSION_1_3) {
            return 0x00010600U;
        }
        if (extensions.spirv_1_4) {
            return 0x00010400U;
        }
        return 0x00010300U;
    }

    /// Returns true when a known debugging tool is attached.
    bool HasDebuggingToolAttached() const {
        return has_renderdoc || has_nsight_graphics || has_radeon_gpu_profiler;
    }

    /// @returns True if compute pipelines can cause crashing.
    bool HasBrokenCompute() const {
        return has_broken_compute;
    }

    /// Returns true when the device does not properly support cube compatibility.
    bool HasBrokenCubeImageCompatibility() const {
        return has_broken_cube_compatibility;
    }

    /// Returns true if parallel shader compiling has issues with the current driver.
    bool HasBrokenParallelShaderCompiling() const {
        return has_broken_parallel_compiling;
    }

    /// Returns the vendor name reported from Vulkan.
    std::string_view GetVendorName() const {
        return properties.driver.driverName;
    }

    /// Returns the list of available extensions.
    const std::set<std::string, std::less<>>& GetAvailableExtensions() const {
        return supported_extensions;
    }

    u64 GetDeviceLocalMemory() const {
        return device_access_memory;
    }

    u64 GetDevicePhysicalMemory() const {
        return device_physical_memory;
    }

    u64 GetDeviceLocalHeapSize() const {
        return device_physical_memory;
    }

    u64 GetMaxMemoryAllocationSize() const {
        return properties.maintenance3.maxMemoryAllocationSize;
    }

    bool IsIntegrated() const noexcept {
        return is_integrated;
    }

    bool IsSparseResidencyImage2DSupported() const noexcept {
        return features.features.sparseBinding != VK_FALSE &&
               features.features.sparseResidencyImage2D != VK_FALSE;
    }

    bool IsSparseResidencyImage3DSupported() const noexcept {
        return features.features.sparseBinding != VK_FALSE &&
               features.features.sparseResidencyImage3D != VK_FALSE;
    }

    bool IsSparseResidencyNonResidentStrict() const noexcept {
        return properties.properties.sparseProperties.residencyNonResidentStrict != VK_FALSE;
    }

    bool IsGeometryShaderSupported() const noexcept {
        return features.features.geometryShader != VK_FALSE;
    }

    bool CanReportMemoryUsage() const {
        return extensions.memory_budget;
    }

    u64 GetDeviceMemoryUsage() const;
    u64 GetDeviceMemoryBudget() const;

    u32 GetSetsPerPool() const {
        return sets_per_pool;
    }

    bool SupportsD24DepthBuffer() const {
        return supports_d24_depth;
    }

    bool CantBlitMSAA() const {
        return cant_blit_msaa;
    }

    bool MustEmulateScaledFormats() const {
        return must_emulate_scaled_formats;
    }

    bool HasNullDescriptor() const {
        return features.robustness2.nullDescriptor;
    }

    bool MustEmulateBGR565() const;

    bool HasExactDepthBiasControl() const {
        return features.depth_bias_control.depthBiasExact;
    }

    bool HasExternalMemoryHost() const {
        return extensions.external_memory_host;
    }

    u64 GetMinImportedHostPointerAlignment() const {
        return min_imported_host_pointer_alignment;
    }

    u32 GetMaxVertexInputAttributes() const {
        return properties.properties.limits.maxVertexInputAttributes;
    }

    u32 GetMaxVertexInputBindings() const {
        return properties.properties.limits.maxVertexInputBindings;
    }

    u32 GetMaxViewports() const {
        return (std::max)(1U, properties.properties.limits.maxViewports);
    }

    u32 GetMaxUserClipDistances() const {
        return properties.properties.limits.maxClipDistances;
    }

    bool SupportsConditionalBarriers() const {
        return supports_conditional_barriers;
    }

    bool SupportsMultiViewport() const {
        return features2.features.multiViewport;
    }

    /// Returns true if the device supports VK_KHR_maintenance1.
    bool IsKhrMaintenance1Supported() const {
        return extensions.maintenance1;
    }

    /// Returns true if the device supports VK_KHR_maintenance2.
    bool IsKhrMaintenance2Supported() const {
        return extensions.maintenance2;
    }

    /// Returns true if the device supports VK_KHR_maintenance3.
    bool IsKhrMaintenance3Supported() const {
        return extensions.maintenance3;
    }

    /// Returns true if the device supports VK_KHR_maintenance4.
    bool IsKhrMaintenance4Supported() const {
        return extensions.maintenance4;
    }

    /// Returns true if the device supports VK_KHR_maintenance5.
    bool IsKhrMaintenance5Supported() const {
        return extensions.maintenance5;
    }

    /// Returns true if polygon mode POINT supports gl_PointSize.
    bool SupportsPolygonModePointSize() const {
        return extensions.maintenance5 && properties.maintenance5.polygonModePointSize;
    }

    /// Returns true if depth/stencil swizzle ONE is supported.
    bool SupportsDepthStencilSwizzleOne() const {
        return extensions.maintenance5 && properties.maintenance5.depthStencilSwizzleOneSupport;
    }

    /// Returns true if early fragment tests optimizations are available.
    bool SupportsEarlyFragmentTests() const {
        return extensions.maintenance5 &&
               properties.maintenance5.earlyFragmentMultisampleCoverageAfterSampleCounting &&
               properties.maintenance5.earlyFragmentSampleMaskTestBeforeSampleCounting;
    }

    /// Returns true if the device supports VK_KHR_maintenance6.
    bool IsKhrMaintenance6Supported() const {
        return extensions.maintenance6;
    }

    /// Returns true if the device supports VK_KHR_maintenance7.
    bool IsKhrMaintenance7Supported() const {
        return extensions.maintenance7;
    }

    /// Returns true if the device supports VK_KHR_maintenance8.
    bool IsKhrMaintenance8Supported() const {
        return extensions.maintenance8;
    }

    /// Returns true if the device supports UINT8 index buffer conversion via compute shader.
    bool SupportsUint8Indices() const {
        return features.bit8_storage.storageBuffer8BitAccess &&
               features.bit16_storage.storageBuffer16BitAccess;
    }

    [[nodiscard]] static constexpr bool CheckBrokenCompute(VkDriverId driver_id,
                                                           u32 driver_version) {
        if (driver_id == VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS) {
            const u32 major = VK_API_VERSION_MAJOR(driver_version);
            const u32 minor = VK_API_VERSION_MINOR(driver_version);
            const u32 patch = VK_API_VERSION_PATCH(driver_version);
            if (major == 0 && minor == 405 && patch < 286) {
                LOG_WARNING(
                    Render_Vulkan,
                    "Intel proprietary drivers 0.405.0 until 0.405.286 have broken compute");
                return true;
            }
        }
        return false;
    }

    bool IsNvidia() const noexcept {
        return properties.driver.driverID == VK_DRIVER_ID_NVIDIA_PROPRIETARY;
    }

    bool IsMoltenVK() const noexcept {
        return properties.driver.driverID == VK_DRIVER_ID_MOLTENVK;
    }

    [[nodiscard]] bool IsMali() const noexcept {
        return properties.driver.driverID == VK_DRIVER_ID_ARM_PROPRIETARY ||
               properties.driver.driverID == VK_DRIVER_ID_MESA_PANVK ||
               properties.properties.vendorID == 0x13B5 ||
               std::string_view(properties.properties.deviceName).find("Mali") != std::string_view::npos ||
               std::string_view(properties.properties.deviceName).find("Immortalis") != std::string_view::npos;
    }

    /// Returns true when running on the open-source malisx2 (Mesa kraid/Bifrost) Vulkan driver
    /// for Arm Mali kbase, which reports VK_DRIVER_ID_ARM_PROPRIETARY with "malisx2" in driverInfo.
    [[nodiscard]] bool IsMalisx2() const noexcept {
        const auto contains_ci = [](std::string_view haystack, std::string_view needle) {
            if (needle.size() > haystack.size()) {
                return false;
            }
            for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
                bool match = true;
                for (size_t j = 0; j < needle.size(); ++j) {
                    const char a = haystack[i + j];
                    const char b = needle[j];
                    const char la = (a >= 'A' && a <= 'Z') ? static_cast<char>(a - 'A' + 'a') : a;
                    const char lb = (b >= 'A' && b <= 'Z') ? static_cast<char>(b - 'A' + 'a') : b;
                    if (la != lb) {
                        match = false;
                        break;
                    }
                }
                if (match) {
                    return true;
                }
            }
            return false;
        };
        return contains_ci(std::string_view(properties.driver.driverInfo), "malisx2") ||
               contains_ci(std::string_view(properties.driver.driverName), "malisx2");
    }

    /// Returns the bitmask of sample counts supported for both color and depth framebuffers.
    [[nodiscard]] VkSampleCountFlags GetSupportedSampleCounts() const noexcept {
        const VkSampleCountFlags mask = properties.properties.limits.framebufferColorSampleCounts &
                                        properties.properties.limits.framebufferDepthSampleCounts;
        return mask != 0 ? mask : VK_SAMPLE_COUNT_1_BIT;
    }

    /// Returns true if the Vulkan device supports multisampling (> 1x MSAA).
    [[nodiscard]] bool IsMsaaSupported() const noexcept {
        return (GetSupportedSampleCounts() & ~static_cast<VkSampleCountFlags>(VK_SAMPLE_COUNT_1_BIT)) != 0;
    }

    /// Clamps a requested VkSampleCountFlagBits to the highest sample count supported by the device.
    [[nodiscard]] VkSampleCountFlagBits ClampSampleCount(
        VkSampleCountFlagBits requested) const noexcept {
        const VkSampleCountFlags supported = GetSupportedSampleCounts();
        if ((supported & static_cast<VkSampleCountFlags>(requested)) != 0) {
            return requested;
        }
        static constexpr VkSampleCountFlagBits kOrdered[] = {
            VK_SAMPLE_COUNT_16_BIT, VK_SAMPLE_COUNT_8_BIT, VK_SAMPLE_COUNT_4_BIT,
            VK_SAMPLE_COUNT_2_BIT,  VK_SAMPLE_COUNT_1_BIT,
        };
        for (const VkSampleCountFlagBits candidate : kOrdered) {
            if (candidate <= requested &&
                (supported & static_cast<VkSampleCountFlags>(candidate)) != 0) {
                return candidate;
            }
        }
        return VK_SAMPLE_COUNT_1_BIT;
    }

    [[nodiscard]] bool IsQualcomm() const noexcept {
        return properties.driver.driverID == VK_DRIVER_ID_QUALCOMM_PROPRIETARY ||
               properties.properties.vendorID == 0x5143;
    }

    [[nodiscard]] bool IsTurnip() const noexcept {
        return properties.driver.driverID == VK_DRIVER_ID_MESA_TURNIP;
    }

    [[nodiscard]] bool IsXclipse() const noexcept {
        return properties.driver.driverID == VK_DRIVER_ID_SAMSUNG_PROPRIETARY ||
               properties.properties.vendorID == 0x144D ||
               std::string_view(properties.properties.deviceName).find("Xclipse") != std::string_view::npos;
    }

    [[nodiscard]] bool IsPowerVR() const noexcept {
        return properties.driver.driverID == VK_DRIVER_ID_IMAGINATION_PROPRIETARY ||
               properties.properties.vendorID == 0x1010 ||
               std::string_view(properties.properties.deviceName).find("PowerVR") != std::string_view::npos ||
               std::string_view(properties.properties.deviceName).find("IMG ") != std::string_view::npos;
    }

    bool UseGeometryShaders() const noexcept {
        return features.features.geometryShader != VK_FALSE &&
               properties.driver.driverID != VK_DRIVER_ID_QUALCOMM_PROPRIETARY;
    }

    NvidiaArchitecture GetNvidiaArch() const noexcept {
        return nvidia_arch;
    }

    /// GPU logging integration
    void InitializeGPULogging();
    void ShutdownGPULogging();

private:
    /// Checks if the physical device is suitable and configures the object state
    /// with all necessary info about its properties.
    bool GetSuitability(bool requires_swapchain);

    // Remove extensions which have incomplete feature support.
    void RemoveUnsuitableExtensions();

    void RemoveExtension(bool& extension, const std::string& extension_name);
    void RemoveExtensionIfUnsuitable(bool is_suitable, const std::string& extension_name);

    template <typename Feature>
    void RemoveExtensionFeature(bool& extension, Feature& feature,
                                const std::string& extension_name);
    template <typename Feature>
    void RemoveExtensionFeatureIfUnsuitable(bool is_suitable, Feature& feature,
                                            const std::string& extension_name);

    /// Sets up queue families.
    void SetupFamilies(VkSurfaceKHR surface);

    /// Collects information about attached tools.
    void CollectToolingInfo();

    /// Collects information about the device's local memory.
    void CollectPhysicalMemoryInfo();

    /// Returns a list of queue initialization descriptors.
    std::vector<VkDeviceQueueCreateInfo> GetDeviceQueueCreateInfos() const;

    /// Returns true if ASTC textures are natively supported.
    bool ComputeIsOptimalAstcSupported() const;

    /// Returns true if the device natively supports blitting depth stencil images.
    bool TestDepthStencilBlits(VkFormat format) const;

    void LoadStaticPipelineCache();
    void SaveStaticPipelineCache() const;

private:
    VkInstance instance;         ///< Vulkan instance.
    VmaAllocator allocator;      ///< VMA allocator.
    vk::DeviceDispatch dld;      ///< Device function pointers.
    vk::PhysicalDevice physical; ///< Physical device.
    vk::Device logical;          ///< Logical device.
    vk::Queue graphics_queue;    ///< Main graphics queue.
    vk::Queue present_queue;     ///< Main present queue.
    vk::PipelineCache static_pipeline_cache;
    bool owns_static_pipeline_cache{};
    u32 instance_version{};      ///< Vulkan instance version.
    u32 graphics_family{};       ///< Main graphics queue family index.
    u32 present_family{};        ///< Main present queue family index.

    struct Extensions {
#define EXTENSION(prefix, macro_name, var_name) bool var_name{};
#define FEATURE(prefix, struct_name, macro_name, var_name) bool var_name{};

        FOR_EACH_VK_FEATURE_1_1(FEATURE);
        FOR_EACH_VK_FEATURE_1_2(FEATURE);
        FOR_EACH_VK_FEATURE_1_3(FEATURE);
        FOR_EACH_VK_FEATURE_1_4(FEATURE);
        FOR_EACH_VK_FEATURE_EXT(FEATURE);
        FOR_EACH_VK_EXTENSION(EXTENSION);

#undef EXTENSION
#undef FEATURE
    };

    struct Features {
#define FEATURE_CORE(prefix, struct_name, macro_name, var_name)                                    \
    VkPhysicalDevice##struct_name##Features var_name{};
#define FEATURE_EXT(prefix, struct_name, macro_name, var_name)                                     \
    VkPhysicalDevice##struct_name##Features##prefix var_name{};

        FOR_EACH_VK_FEATURE_1_1(FEATURE_CORE);
        FOR_EACH_VK_FEATURE_1_2(FEATURE_CORE);
        FOR_EACH_VK_FEATURE_1_3(FEATURE_CORE);
        FOR_EACH_VK_FEATURE_1_4(FEATURE_CORE);
        FOR_EACH_VK_FEATURE_EXT(FEATURE_EXT);

#undef FEATURE_CORE
#undef FEATURE_EXT

        VkPhysicalDeviceFeatures features{};
    };

    struct Properties {
        VkPhysicalDeviceDriverProperties driver{};
        VkPhysicalDeviceSubgroupProperties subgroup_properties{};
        VkPhysicalDeviceFloatControlsProperties float_controls{};
        VkPhysicalDevicePushDescriptorPropertiesKHR push_descriptor{};
        VkPhysicalDeviceDescriptorBufferPropertiesEXT descriptor_buffer{};
        VkPhysicalDeviceSubgroupSizeControlProperties subgroup_size_control{};
        VkPhysicalDeviceTransformFeedbackPropertiesEXT transform_feedback{};
        VkPhysicalDeviceMaintenance5PropertiesKHR maintenance5{};
        VkPhysicalDeviceMaintenance3Properties maintenance3{};
        VkPhysicalDeviceDepthStencilResolveProperties depth_stencil_resolve{};
        VkPhysicalDeviceCustomBorderColorPropertiesEXT custom_border_color{};
        VkPhysicalDeviceTexelBufferAlignmentProperties texel_buffer_alignment{};

        VkPhysicalDeviceProperties properties{};
    };

    Extensions extensions{};
    Features features{};
    Properties properties{};

    VkPhysicalDeviceFeatures2 features2{};
    VkPhysicalDeviceProperties2 properties2{};

    // Misc features
    bool is_optimal_astc_supported{};          ///< Support for all guest ASTC formats.
    bool is_blit_depth24_stencil8_supported{}; ///< Support for blitting from and to D24S8.
    bool is_blit_depth32_stencil8_supported{}; ///< Support for blitting from and to D32S8.
    bool is_warp_potentially_bigger{};         ///< Host warp size can be bigger than guest.
    bool is_integrated{};                      ///< Is GPU an iGPU.
    bool is_virtual{};                         ///< Is GPU a virtual GPU.
    bool is_non_gpu{};                         ///< Is SoftwareRasterizer, FPGA, non-GPU device.
    u64 min_imported_host_pointer_alignment{65536};
    bool has_broken_compute{};                 ///< Compute shaders can cause crashes
    bool has_broken_cube_compatibility{};      ///< Has broken cube compatibility bit
    bool has_broken_descriptor_aliasing{};     ///< Miscompiles descriptors aliased on one binding
    bool has_broken_parallel_compiling{};      ///< Has broken parallel shader compiling.
    bool has_renderdoc{};                      ///< Has RenderDoc attached
    bool has_nsight_graphics{};                ///< Has Nsight Graphics attached
    bool has_radeon_gpu_profiler{};            ///< Has Radeon GPU Profiler attached.
    bool supports_d24_depth{};                 ///< Supports D24 depth buffers.
    bool cant_blit_msaa{};                     ///< Does not support MSAA<->MSAA blitting.
    bool must_emulate_scaled_formats{};        ///< Requires scaled vertex format emulation
    bool dynamic_state3_blending{};            ///< Has blending features of dynamic_state3.
    bool dynamic_state3_enables{};             ///< Has at least one enable feature of dynamic_state3.
    bool dynamic_state3_depth_clamp_enable{};
    bool dynamic_state3_logic_op_enable{};
    bool dynamic_state3_line_raster_mode{};
    bool dynamic_state3_conservative_raster_mode{};
    bool dynamic_state3_line_stipple_enable{};
    bool dynamic_state3_alpha_to_coverage{};
    bool dynamic_state3_alpha_to_one{};
    bool supports_conditional_barriers{};      ///< Allows barriers in conditional control flow.
    mutable std::atomic<size_t> custom_border_color_samplers_used{};
    mutable std::atomic<bool> is_lost{false};
    u64 device_access_memory{};                ///< Total size of device local memory in bytes.
    u64 device_physical_memory{};              ///< Total physical size of GPU local VRAM in bytes.
    u32 sets_per_pool{};                       ///< Sets per Description Pool
    NvidiaArchitecture nvidia_arch{NvidiaArchitecture::Arch_AmpereOrNewer};

    // Telemetry parameters
    std::set<std::string, std::less<>> supported_extensions; ///< Reported Vulkan extensions.
    std::set<std::string, std::less<>> loaded_extensions;    ///< Loaded Vulkan extensions.
    std::vector<size_t> valid_heap_memory;                   ///< Heaps used.

    /// Format properties dictionary.
    ankerl::unordered_dense::map<VkFormat, VkFormatProperties> format_properties;

    /// Nsight Aftermath GPU crash tracker
    std::unique_ptr<NsightAftermathTracker> nsight_aftermath_tracker;
};

std::string GetActiveVulkanDriverSummary();
void SetActiveVulkanDriverSummary(std::string summary);

std::string GetCustomDriverDisplayName();
void SetCustomDriverDisplayName(std::string name);

} // namespace Vulkan
