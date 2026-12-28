// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <QString>

namespace StormEcosystemProfile {

/// Maps legacy or ecosystem theme keys to canonical STORM SWITCH theme IDs.
std::string CanonicalizeThemeId(const std::string& raw_theme);

/// Maps canonical STORM SWITCH theme IDs to ecosystem_profile.json keys (midnight..storm).
std::string ToEcosystemThemeKey(const std::string& switch_theme);

/// Maps ecosystem_profile.json language codes (auto, pt-BR, ru, ...) to Qt locale codes.
std::string EcosystemLangToQt(const std::string& eco_lang);

/// Maps Qt locale codes ("", pt_BR, ru_RU, ...) to ecosystem_profile.json codes.
std::string QtLangToEcosystem(const std::string& qt_lang);

/// Returns full path to %AppData%/STORM/ecosystem_profile.json (or XDG equivalent).
QString GetProfilePath();

/// Loads %AppData%/STORM/ecosystem_profile.json on startup when user has not overridden settings.
bool LoadAndApplyIfDefault();

/// Persists current theme, accent, font, and language into %AppData%/STORM/ecosystem_profile.json.
bool SaveCurrent();

} // namespace StormEcosystemProfile
