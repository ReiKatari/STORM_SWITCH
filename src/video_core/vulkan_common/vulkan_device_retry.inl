        LOG_WARNING(Render_Vulkan,
                    "vkCreateDevice failed ({}); retrying without optional 20.17 extensions",
                    err.what());
        const auto strip_ext = [&](const char* name) { loaded_extensions.erase(name); };
#ifdef VK_KHR_VIDEO_QUEUE_EXTENSION_NAME
        extensions.video_queue = false;
        strip_ext(VK_KHR_VIDEO_QUEUE_EXTENSION_NAME);
#endif
#ifdef VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME
        extensions.video_decode_queue = false;
        strip_ext(VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME);
#endif
#ifdef VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME
        extensions.video_decode_h264 = false;
        strip_ext(VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME);
#endif
#ifdef VK_KHR_VIDEO_DECODE_H265_EXTENSION_NAME
        extensions.video_decode_h265 = false;
        strip_ext(VK_KHR_VIDEO_DECODE_H265_EXTENSION_NAME);
#endif
#ifdef VK_KHR_VIDEO_DECODE_VP9_EXTENSION_NAME
        extensions.video_decode_vp9 = false;
        strip_ext(VK_KHR_VIDEO_DECODE_VP9_EXTENSION_NAME);
#endif
#ifdef VK_KHR_PRESENT_WAIT_EXTENSION_NAME
        RemoveExtensionFeature(extensions.present_wait, features.present_wait,
                               VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
#endif
#ifdef VK_KHR_PRESENT_ID_EXTENSION_NAME
        RemoveExtensionFeature(extensions.present_id, features.present_id,
                               VK_KHR_PRESENT_ID_EXTENSION_NAME);
#endif
#ifdef VK_EXT_MESH_SHADER_EXTENSION_NAME
        RemoveExtensionFeature(extensions.mesh_shader, features.mesh_shader,
                               VK_EXT_MESH_SHADER_EXTENSION_NAME);
#endif
#ifdef VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME
        RemoveExtensionFeature(extensions.fragment_shading_rate, features.fragment_shading_rate,
                               VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME);
#endif
#ifdef VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME
        RemoveExtensionFeature(extensions.graphics_pipeline_library,
                               features.graphics_pipeline_library,
                               VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME);
#endif
        const auto fallback_queue_cis = GetDeviceQueueCreateInfos();
        logical = vk::Device::Create(physical, fallback_queue_cis,
                                     ExtensionListForVulkan(loaded_extensions), first_next, dld);
