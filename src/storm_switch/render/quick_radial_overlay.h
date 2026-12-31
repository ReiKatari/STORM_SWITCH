// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>

#include <QWidget>

class QPushButton;

/// Translucent STORM HYPER VELVET floating in-game quick radial/drawer overlay
/// toggled without minimizing the running game.
class QuickRadialOverlay final : public QWidget {
    Q_OBJECT
public:
    struct Callbacks {
        std::function<void()> on_quick_save;
        std::function<void()> on_quick_load;
        std::function<void()> on_open_cheats;
        std::function<void()> on_open_bottleneck;
        std::function<void()> on_dismiss;
    };

    explicit QuickRadialOverlay(QWidget* parent, Callbacks callbacks);
    void ToggleOverlay();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    void RefreshLabels();

    Callbacks m_cb;
    QPushButton* m_btn_scale{nullptr};
    QPushButton* m_btn_upscaler{nullptr};
    QPushButton* m_btn_fps{nullptr};
    QPushButton* m_btn_layout{nullptr};
    int m_layout_idx{0};
};
