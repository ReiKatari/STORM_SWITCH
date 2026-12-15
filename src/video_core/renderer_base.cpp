// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2015 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/logging.h"
#include "core/frontend/emu_window.h"
#include "core/frontend/graphics_context.h"
#include "video_core/renderer_base.h"

namespace VideoCore {

RendererBase::RendererBase(Core::Frontend::EmuWindow& window_,
                           std::unique_ptr<Core::Frontend::GraphicsContext> context_)
    : render_window{window_}, context{std::move(context_)} {
    RefreshBaseSettings();
}

RendererBase::~RendererBase() {
    std::shared_ptr<Common::ThreadWorker> worker;
    {
        std::scoped_lock lk{screenshot_mutex};
        renderer_settings.screenshot_requested = false;
        renderer_settings.screenshot_bits = nullptr;
        renderer_settings.screenshot_complete_callback = {};
        worker = std::move(screenshot_worker);
    }
    if (worker) {
        worker->WaitForRequests();
    }
}

void RendererBase::RefreshBaseSettings() {
    UpdateCurrentFramebufferLayout();
}

void RendererBase::UpdateCurrentFramebufferLayout() {
    const Layout::FramebufferLayout& layout = render_window.GetFramebufferLayout();

    render_window.UpdateCurrentFramebufferLayout(layout.width, layout.height);
}

bool RendererBase::IsScreenshotPending() const {
    std::scoped_lock lk{screenshot_mutex};
    return renderer_settings.screenshot_requested;
}

void RendererBase::RequestScreenshot(void* data, std::function<void(bool)> callback,
                                     const Layout::FramebufferLayout& layout) {
    std::scoped_lock lk{screenshot_mutex};
    if (renderer_settings.screenshot_requested) {
        LOG_ERROR(Render, "A screenshot is already requested or in progress, ignoring the request");
        return;
    }
    // A-14: reuse an owned Common::ThreadWorker instead of spawning a detached std::thread per screenshot.
    if (!screenshot_worker) {
        screenshot_worker = std::shared_ptr<Common::ThreadWorker>(
            new Common::ThreadWorker(1, "ScreenshotCallback", {},
                                     Common::ThreadPlacement::Background));
    }
    std::weak_ptr<Common::ThreadWorker> weak_worker = screenshot_worker;
    auto async_callback{[callback_ = std::move(callback), weak_worker](bool invert_y) {
        if (auto worker = weak_worker.lock()) {
            worker->QueueWork([cb = callback_, invert_y]() { cb(invert_y); });
        }
    }};
    renderer_settings.screenshot_bits = data;
    renderer_settings.screenshot_complete_callback = std::move(async_callback);
    renderer_settings.screenshot_framebuffer_layout = layout;
    renderer_settings.screenshot_requested = true;
}

} // namespace VideoCore
