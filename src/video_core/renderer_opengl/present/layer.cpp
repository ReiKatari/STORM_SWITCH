// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstddef>

#include "common/settings.h"
#include "video_core/framebuffer_config.h"
#include "video_core/present.h"
#include "video_core/renderer_opengl/gl_blit_screen.h"
#include "video_core/renderer_opengl/gl_rasterizer.h"
#include "video_core/renderer_opengl/present/fsr.h"
#include "video_core/renderer_opengl/present/fxaa.h"
#include "video_core/renderer_opengl/present/layer.h"
#include "video_core/renderer_opengl/present/present_uniforms.h"
#include "video_core/renderer_opengl/present/smaa.h"
#include "video_core/surface.h"
#include "video_core/textures/decoders.h"

namespace OpenGL {

Layer::Layer(RasterizerOpenGL& rasterizer_, Tegra::MaxwellDeviceMemoryManager& device_memory_,
             const PresentFilters& filters_)
    : rasterizer(rasterizer_), device_memory(device_memory_), filters(filters_) {
    // Allocate textures for the screen
    framebuffer_texture.resource.Create(GL_TEXTURE_2D);

    const GLuint texture = framebuffer_texture.resource.handle;
    glTextureStorage2D(texture, 1, GL_RGBA8, 1, 1);

    // Clear screen to black
    const u8 framebuffer_data[4] = {0, 0, 0, 0};
    glClearTexImage(framebuffer_texture.resource.handle, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                    framebuffer_data);
}

Layer::~Layer() = default;

GLuint Layer::ConfigureDraw(std::array<GLfloat, 3 * 2>& out_matrix,
                            std::array<ScreenRectVertex, 4>& out_vertices,
                            ProgramManager& program_manager,
                            const Tegra::FramebufferConfig& framebuffer,
                            const Layout::FramebufferLayout& layout, bool invert_y) {
    if (!invert_y && layout.width > 0 && layout.height > 0) {
        GLint draw_fb = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fb);
        if (draw_fb == 0) {
            Settings::values.active_window_aspect_ratio.store(
                static_cast<f32>(layout.width) / static_cast<f32>(layout.height),
                std::memory_order_relaxed);
        }
    }
    FramebufferTextureInfo info = PrepareRenderTarget(framebuffer);
    auto crop = Tegra::NormalizeCrop(framebuffer, info.width, info.height);
    GLuint texture = info.display_texture;

    auto anti_aliasing = filters.get_anti_aliasing();
    if (anti_aliasing != Settings::AntiAliasing::None) {
        glEnablei(GL_SCISSOR_TEST, 0);
        auto viewport_width = Settings::values.resolution_info.ScaleUp(framebuffer_texture.width);
        auto viewport_height = Settings::values.resolution_info.ScaleUp(framebuffer_texture.height);

        glScissorIndexed(0, 0, 0, viewport_width, viewport_height);
        glViewportIndexedf(0, 0.0f, 0.0f, static_cast<GLfloat>(viewport_width),
                           static_cast<GLfloat>(viewport_height));

        switch (anti_aliasing) {
        case Settings::AntiAliasing::Fxaa:
            CreateFXAA();
            texture = std::get<FXAA>(anti_alias).Draw(program_manager, info.display_texture);
            break;
        case Settings::AntiAliasing::Smaa:
        default:
            CreateSMAA();
            texture = std::get<SMAA>(anti_alias).Draw(program_manager, info.display_texture);
            break;
        }
    }

    glDisablei(GL_SCISSOR_TEST, 0);

    const auto gl_scaling = filters.get_scaling_filter();
    if (gl_scaling == Settings::ScalingFilter::Fsr || gl_scaling == Settings::ScalingFilter::Fsr3 || gl_scaling == Settings::ScalingFilter::Fsr31) {
        if (!fsr || fsr->NeedsRecreation(layout.screen)) {
            fsr.emplace(layout.screen.GetWidth(), layout.screen.GetHeight());
        }

        const u32 input_width = (anti_aliasing != Settings::AntiAliasing::None)
                                    ? Settings::values.resolution_info.ScaleUp(framebuffer_texture.width)
                                    : info.scaled_width;
        const u32 input_height = (anti_aliasing != Settings::AntiAliasing::None)
                                     ? Settings::values.resolution_info.ScaleUp(framebuffer_texture.height)
                                     : info.scaled_height;

        texture = fsr->Draw(program_manager, texture, input_width, input_height, crop);
        crop = {0, 0, 1, 1};
    }

    out_matrix =
        MakeOrthographicMatrix(static_cast<float>(layout.width), static_cast<float>(layout.height));

    // Map the coordinates to the screen.
    const auto& screen = layout.screen;
    const auto x = screen.left;
    const auto y = screen.top;
    const auto w = screen.GetWidth();
    const auto h = screen.GetHeight();

    const auto left = crop.left;
    const auto right = crop.right;
    const auto top = invert_y ? crop.bottom : crop.top;
    const auto bottom = invert_y ? crop.top : crop.bottom;

    out_vertices[0] = ScreenRectVertex(x, y, left, top);
    out_vertices[1] = ScreenRectVertex(x + w, y, right, top);
    out_vertices[2] = ScreenRectVertex(x, y + h, left, bottom);
    out_vertices[3] = ScreenRectVertex(x + w, y + h, right, bottom);

    return texture;
}

FramebufferTextureInfo Layer::PrepareRenderTarget(const Tegra::FramebufferConfig& framebuffer) {
    const VAddr framebuffer_addr{framebuffer.address + framebuffer.offset};
    if (const auto accelerated_info =
            rasterizer.AccelerateDisplay(framebuffer, framebuffer_addr, framebuffer.stride)) {
        framebuffer_texture.width = static_cast<GLsizei>((std::max)(1U, accelerated_info->width));
        framebuffer_texture.height = static_cast<GLsizei>((std::max)(1U, accelerated_info->height));
        framebuffer_texture.pixel_format = framebuffer.pixel_format;
        return *accelerated_info;
    }

    GLint max_texture_size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture_size);
    const u32 safe_max_size = static_cast<u32>((std::max)(max_texture_size, 1));
    const u32 target_width = std::clamp(framebuffer.width, 1U, safe_max_size);
    const u32 target_height = std::clamp(framebuffer.height, 1U, safe_max_size);

    // Lazily allocate software fallback CPU/GL staging buffers only when AccelerateDisplay fails.
    if (framebuffer_texture.width != static_cast<GLsizei>(target_width) ||
        framebuffer_texture.height != static_cast<GLsizei>(target_height) ||
        framebuffer_texture.pixel_format != framebuffer.pixel_format ||
        gl_framebuffer_data.empty()) {
        ConfigureFramebufferTexture(framebuffer);
    }

    // Load the framebuffer from memory if needed
    return LoadFBToScreenInfo(framebuffer);
}

FramebufferTextureInfo Layer::LoadFBToScreenInfo(const Tegra::FramebufferConfig& framebuffer) {
    const VAddr framebuffer_addr{framebuffer.address + framebuffer.offset};
    const auto accelerated_info =
        rasterizer.AccelerateDisplay(framebuffer, framebuffer_addr, framebuffer.stride);
    if (accelerated_info) {
        return *accelerated_info;
    }

    // Reset the screen info's display texture to its own permanent texture
    FramebufferTextureInfo info{};
    info.display_texture = framebuffer_texture.resource.handle;
    info.width = static_cast<u32>(framebuffer_texture.width);
    info.height = static_cast<u32>(framebuffer_texture.height);
    info.scaled_width = info.width;
    info.scaled_height = info.height;

    if (framebuffer.width == 0 || framebuffer.height == 0 ||
        framebuffer.width > static_cast<u32>(framebuffer_texture.width) ||
        framebuffer.height > static_cast<u32>(framebuffer_texture.height)) {
        LOG_WARNING(Render_OpenGL,
                    "Ignoring out-of-bounds framebuffer dimensions {}x{} (texture limit {}x{})",
                    framebuffer.width, framebuffer.height, framebuffer_texture.width,
                    framebuffer_texture.height);
        return info;
    }

    // TODO(Rodrigo): Read this from HLE
    constexpr u32 block_height_log2 = 4;
    const auto pixel_format{
        VideoCore::Surface::PixelFormatFromGPUPixelFormat(framebuffer.pixel_format)};
    const u32 bytes_per_pixel{VideoCore::Surface::BytesPerBlock(pixel_format)};
    const u64 size_in_bytes{Tegra::Texture::CalculateSize(
        true, bytes_per_pixel, framebuffer.stride, framebuffer.height, 1, block_height_log2, 0)};
    const u8* const host_ptr{device_memory.GetPointer<u8>(framebuffer_addr)};
    if (host_ptr) {
        const std::span<const u8> input_data(host_ptr, size_in_bytes);
        Tegra::Texture::UnswizzleTexture(gl_framebuffer_data, input_data, bytes_per_pixel,
                                         framebuffer.width, framebuffer.height, 1,
                                         block_height_log2, 0);
    }

    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    // Update existing texture (dimensions differing from LCD resolution are scaled on present).
    glTextureSubImage2D(framebuffer_texture.resource.handle, 0, 0, 0, framebuffer.width,
                        framebuffer.height, framebuffer_texture.gl_format,
                        framebuffer_texture.gl_type, gl_framebuffer_data.data());

    return info;
}

void Layer::ConfigureFramebufferTexture(const Tegra::FramebufferConfig& framebuffer) {
    GLint max_texture_size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture_size);
    const u32 safe_max_size = static_cast<u32>((std::max)(max_texture_size, 1));
    const u32 clamped_width = std::clamp(framebuffer.width, 1U, safe_max_size);
    const u32 clamped_height = std::clamp(framebuffer.height, 1U, safe_max_size);

    framebuffer_texture.width = static_cast<GLsizei>(clamped_width);
    framebuffer_texture.height = static_cast<GLsizei>(clamped_height);
    framebuffer_texture.pixel_format = framebuffer.pixel_format;

    const auto pixel_format{
        VideoCore::Surface::PixelFormatFromGPUPixelFormat(framebuffer.pixel_format)};
    const u32 bytes_per_pixel{VideoCore::Surface::BytesPerBlock(pixel_format)};
    gl_framebuffer_data.resize(static_cast<std::size_t>(clamped_width) *
                               static_cast<std::size_t>(clamped_height) * bytes_per_pixel);

    GLint internal_format;
    switch (framebuffer.pixel_format) {
    case Service::android::PixelFormat::Rgba8888:
        internal_format = GL_RGBA8;
        framebuffer_texture.gl_format = GL_RGBA;
        framebuffer_texture.gl_type = GL_UNSIGNED_INT_8_8_8_8_REV;
        break;
    case Service::android::PixelFormat::Rgba1010102:
        internal_format = GL_RGB10_A2;
        framebuffer_texture.gl_format = GL_RGBA;
        framebuffer_texture.gl_type = GL_UNSIGNED_INT_2_10_10_10_REV;
        break;
    case Service::android::PixelFormat::Rgb565:
        internal_format = GL_RGB565;
        framebuffer_texture.gl_format = GL_RGB;
        framebuffer_texture.gl_type = GL_UNSIGNED_SHORT_5_6_5;
        break;
    default:
        internal_format = GL_RGBA8;
        framebuffer_texture.gl_format = GL_RGBA;
        framebuffer_texture.gl_type = GL_UNSIGNED_INT_8_8_8_8_REV;
        // UNIMPLEMENTED_MSG("Unknown framebuffer pixel format: {}",
        //                   static_cast<u32>(framebuffer.pixel_format));
        break;
    }

    framebuffer_texture.resource.Release();
    framebuffer_texture.resource.Create(GL_TEXTURE_2D);
    glTextureStorage2D(framebuffer_texture.resource.handle, 1, internal_format,
                       framebuffer_texture.width, framebuffer_texture.height);

    anti_alias.emplace<std::monostate>();
}

void Layer::CreateFXAA() {
    if (!std::holds_alternative<FXAA>(anti_alias)) {
        anti_alias.emplace<FXAA>(
            Settings::values.resolution_info.ScaleUp(framebuffer_texture.width),
            Settings::values.resolution_info.ScaleUp(framebuffer_texture.height));
    }
}

void Layer::CreateSMAA() {
    if (!std::holds_alternative<SMAA>(anti_alias)) {
        anti_alias.emplace<SMAA>(
            Settings::values.resolution_info.ScaleUp(framebuffer_texture.width),
            Settings::values.resolution_info.ScaleUp(framebuffer_texture.height));
    }
}

} // namespace OpenGL
