// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/gamepad_preset_engine.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

#include <fmt/format.h>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/settings.h"

namespace Core {
namespace {

std::mutex g_layout_mutex;

std::filesystem::path PerGameLayoutPath() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "input" /
           "per_game_layouts.ini";
}

struct LayoutStore {
    bool auto_switch{true};
    std::map<u64, QuickInputLayout> per_title;
};

LayoutStore LoadStoreUnlocked() {
    LayoutStore store{};
    std::ifstream ifs(PerGameLayoutPath(), std::ios::in);
    if (!ifs.is_open()) {
        return store;
    }
    std::string line;
    while (std::getline(ifs, line)) {
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') {
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(0, eq);
        const std::string val = line.substr(eq + 1);
        if (key == "auto_switch_gamepad_on_connect") {
            store.auto_switch = (val == "1" || val == "true" || val == "True");
            continue;
        }
        if (key.size() == 16) {
            try {
                const u64 tid = std::stoull(key, nullptr, 16);
                const int lv = std::stoi(val);
                if (lv >= 0 && lv <= 2) {
                    store.per_title[tid] = static_cast<QuickInputLayout>(lv);
                }
            } catch (const std::exception&) {
                continue;
            }
        }
    }
    return store;
}

void SaveStoreUnlocked(const LayoutStore& store) {
    const auto dst = PerGameLayoutPath();
    void(Common::FS::CreateParentDirs(dst));
    auto tmp = dst;
    tmp += ".tmp";
    std::ofstream ofs(tmp, std::ios::out | std::ios::trunc);
    if (!ofs.is_open()) {
        return;
    }
    ofs << "[General]\n";
    ofs << "auto_switch_gamepad_on_connect=" << (store.auto_switch ? "1" : "0") << "\n\n";
    ofs << "[PerGame]\n";
    for (const auto& [tid, layout] : store.per_title) {
        ofs << fmt::format("{:016x}={}\n", tid, static_cast<u32>(layout));
    }
    ofs.flush();
    ofs.close();
    std::error_code ec;
    std::filesystem::rename(tmp, dst, ec);
    if (ec) {
        std::filesystem::remove(dst, ec);
        ec.clear();
        std::filesystem::rename(tmp, dst, ec);
    }
}

} // namespace

GamepadFamily GamepadPresetEngine::DetectGamepadFamily(u16 vid, u16 pid,
                                                       std::string_view name) noexcept {
    // Check vendor IDs first for accurate hardware identification.
    if (vid == 0x057EU) {
        return GamepadFamily::SwitchPro;
    }
    if (vid == 0x045EU) {
        return GamepadFamily::Xbox;
    }
    if (vid == 0x054CU) {
        if (pid == 0x0CE6U || pid == 0x0DF2U) {
            return GamepadFamily::DualSense;
        }
        if (pid == 0x05C4U || pid == 0x09CCU) {
            return GamepadFamily::DualShock4;
        }
    }
    if (vid == 0x2DC8U) {
        return GamepadFamily::EightBitDo;
    }
    if (vid == 0x04B4U || vid == 0x2F24U || vid == 0x37D7U) {
        return GamepadFamily::Flydigi;
    }

    // Fallback to case-insensitive controller name signatures.
    char buf[128]{};
    const size_t n = (std::min)(name.size(), sizeof(buf) - 1U);
    for (size_t i = 0; i < n; ++i) {
        buf[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(name[i])));
    }
    const std::string_view lower(buf, n);
    if (lower.find("bebocool") != std::string_view::npos ||
        lower.find("mc500") != std::string_view::npos ||
        lower.find("bsp-") != std::string_view::npos ||
        lower.find("shanwan") != std::string_view::npos) {
        return GamepadFamily::Bebocool;
    }
    if (lower.find("flydigi") != std::string_view::npos ||
        lower.find("vader") != std::string_view::npos ||
        lower.find("apex") != std::string_view::npos) {
        return GamepadFamily::Flydigi;
    }
    if (lower.find("8bitdo") != std::string_view::npos) {
        return GamepadFamily::EightBitDo;
    }
    if (lower.find("dualsense") != std::string_view::npos) {
        return GamepadFamily::DualSense;
    }
    if (lower.find("dualshock") != std::string_view::npos ||
        lower.find("wireless controller") != std::string_view::npos) {
        return GamepadFamily::DualShock4;
    }
    if (lower.find("xbox") != std::string_view::npos ||
        lower.find("xinput") != std::string_view::npos) {
        return GamepadFamily::Xbox;
    }
    if (lower.find("pro controller") != std::string_view::npos ||
        lower.find("nintendo") != std::string_view::npos ||
        lower.find("joy-con") != std::string_view::npos) {
        return GamepadFamily::SwitchPro;
    }
    return name.empty() ? GamepadFamily::Unknown : GamepadFamily::GenericHid;
}

GamepadPresetSpec GamepadPresetEngine::GetPresetSpec(GamepadFamily family) noexcept {
    switch (family) {
    case GamepadFamily::Xbox:
        return GamepadPresetSpec{family, "Xbox Series / One", "Xbox", true, false, true, 12, 95};
    case GamepadFamily::DualSense:
        return GamepadPresetSpec{family, "DualSense (PS5)", "PlayStation", true, true, true, 8, 97};
    case GamepadFamily::DualShock4:
        return GamepadPresetSpec{family, "DualShock 4 (PS4)", "PlayStation", true, true, true, 10, 96};
    case GamepadFamily::SwitchPro:
        return GamepadPresetSpec{family, "Nintendo Switch Pro", "Switch", false, true, true, 10, 95};
    case GamepadFamily::EightBitDo:
        return GamepadPresetSpec{family, "8BitDo Pro / Ultimate", "Switch", false, true, true, 8, 96};
    case GamepadFamily::Flydigi:
        return GamepadPresetSpec{family, "Flydigi Vader / Apex", "Xbox", true, true, true, 6, 98};
    case GamepadFamily::Bebocool:
        return GamepadPresetSpec{family, "Bebocool MC500 / BSP", "Xbox", true, false, false, 15, 95};
    case GamepadFamily::GenericHid:
    case GamepadFamily::Unknown:
    default:
        return GamepadPresetSpec{family, "Generic HID Gamepad", "Switch", false, false, true, 12, 95};
    }
}

bool GamepadPresetEngine::ApplyPresetToPlayer(size_t player_index, const GamepadPresetSpec& spec) {
    auto& players = Settings::values.players.GetValue();
    if (player_index >= players.size()) {
        return false;
    }
    auto& p = players[player_index];
    p.connected = true;
    p.controller_type = Settings::ControllerType::ProController;
    p.vibration_enabled = spec.enable_adaptive_rumble;
    if (!spec.enable_gyro) {
        p.motions = {};
    }

    std::scoped_lock lock{g_layout_mutex};
    static std::array<bool, 10> s_abxy_swapped{};
    const size_t slot = player_index < s_abxy_swapped.size() ? player_index : 0U;
    if (player_index < s_abxy_swapped.size() && spec.swap_ab_xy != s_abxy_swapped[slot]) {
        std::swap(p.buttons[Settings::NativeButton::A], p.buttons[Settings::NativeButton::B]);
        std::swap(p.buttons[Settings::NativeButton::X], p.buttons[Settings::NativeButton::Y]);
        s_abxy_swapped[slot] = spec.swap_ab_xy;
    }
    return true;
}

const char* GamepadPresetEngine::LayoutDisplayName(QuickInputLayout layout) noexcept {
    switch (layout) {
    case QuickInputLayout::KeyboardMouseFps:
        return "Keyboard + Mouse FPS";
    case QuickInputLayout::Touch:
        return "Touch Overlay";
    case QuickInputLayout::Gamepad:
    default:
        return "Gamepad";
    }
}

QuickInputLayout GamepadPresetEngine::GetPerGameLayout(u64 title_id) {
    std::scoped_lock lock{g_layout_mutex};
    const auto store = LoadStoreUnlocked();
    const auto it = store.per_title.find(title_id);
    return it != store.per_title.end() ? it->second : QuickInputLayout::Gamepad;
}

void GamepadPresetEngine::SetPerGameLayout(u64 title_id, QuickInputLayout layout) {
    if (title_id == 0) {
        return;
    }
    std::scoped_lock lock{g_layout_mutex};
    auto store = LoadStoreUnlocked();
    store.per_title[title_id] = layout;
    SaveStoreUnlocked(store);
}

bool GamepadPresetEngine::GetAutoSwitchOnConnect() {
    std::scoped_lock lock{g_layout_mutex};
    return LoadStoreUnlocked().auto_switch;
}

void GamepadPresetEngine::SetAutoSwitchOnConnect(bool enabled) {
    std::scoped_lock lock{g_layout_mutex};
    auto store = LoadStoreUnlocked();
    store.auto_switch = enabled;
    SaveStoreUnlocked(store);
}

void GamepadPresetEngine::ApplyQuickInputLayout(QuickInputLayout layout, size_t player_index) {
    auto& players = Settings::values.players.GetValue();
    switch (layout) {
    case QuickInputLayout::KeyboardMouseFps:
        Settings::values.keyboard_enabled.SetValue(true);
        Settings::values.mouse_enabled.SetValue(true);
        Settings::values.mouse_panning.SetValue(true);
        Settings::values.touchscreen.enabled = false;
        if (player_index < players.size()) {
            players[player_index].connected = true;
        }
        break;
    case QuickInputLayout::Touch:
        Settings::values.mouse_panning.SetValue(false);
        Settings::values.touchscreen.enabled = true;
        break;
    case QuickInputLayout::Gamepad:
    default:
        Settings::values.mouse_panning.SetValue(false);
        Settings::values.mouse_enabled.SetValue(false);
        Settings::values.touchscreen.enabled = false;
        if (player_index < players.size()) {
            players[player_index].connected = true;
        }
        break;
    }
}

bool GamepadPresetEngine::OnPhysicalGamepadConnected(u16 vid, u16 pid, std::string_view name,
                                                     size_t player_index) {
    if (!GetAutoSwitchOnConnect()) {
        return false;
    }
    const auto family = DetectGamepadFamily(vid, pid, name);
    if (family == GamepadFamily::Unknown) {
        return false;
    }
    ApplyQuickInputLayout(QuickInputLayout::Gamepad, player_index);
    return ApplyPresetToPlayer(player_index, GetPresetSpec(family));
}

} // namespace Core
