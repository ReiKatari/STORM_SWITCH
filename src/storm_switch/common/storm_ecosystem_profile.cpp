// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/common/storm_ecosystem_profile.h"

#include <algorithm>
#include <cctype>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include "common/logging.h"
#include "qt_common/config/uisettings.h"

namespace StormEcosystemProfile {

namespace {

std::string ToLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

} // namespace

std::string CanonicalizeThemeId(const std::string& raw_theme) {
    const std::string t = ToLowerAscii(raw_theme);
    if (t.empty() || t == "midnight" || t == "storm_midnight" || t == "matrix" || t == "storm_matrix" ||
        t == "storm" || t == "flagship" || t == "storm_flagship" || t == "storm_aurora") {
        return "storm_midnight";
    }
    if (t == "day" || t == "light" || t == "storm_day") {
        return "storm_day";
    }
    if (t == "night" || t == "storm_night") {
        return "storm_night";
    }
    if (t == "dream" || t == "storm_dream") {
        return "storm_dream";
    }
    if (t == "elements" || t == "storm_elements" || t == "elemental" || t == "storm_elemental") {
        return "storm_elements";
    }
    if (t == "gothic" || t == "storm_gothic") {
        return "storm_gothic";
    }
    if (t == "energy" || t == "storm_energy") {
        return "storm_energy";
    }
    if (t == "blade" || t == "storm_blade" || t == "dark" || t == "storm_dark") {
        return "storm_blade";
    }
    if (t == "electro" || t == "storm_electro") {
        return "storm_electro";
    }
    if (t == "fantasy" || t == "storm_fantasy") {
        return "storm_fantasy";
    }
    if (t == "cyberpunk_2077" || t == "storm_cyberpunk_2077" || t == "cyberpunk" ||
        t == "storm_cyberpunk") {
        return "storm_cyberpunk_2077";
    }
    if (t == "warhammer_40k" || t == "storm_warhammer_40k" || t == "warhammer" ||
        t == "warhammer40k" || t == "storm_warhammer40k") {
        return "storm_warhammer_40k";
    }
    if (t == "city" || t == "storm_city") {
        return "storm_city";
    }
    return "storm_midnight";
}

std::string ToEcosystemThemeKey(const std::string& switch_theme) {
    const std::string c = CanonicalizeThemeId(switch_theme);
    if (c == "storm_night") return "night";
    if (c == "storm_midnight") return "midnight";
    if (c == "storm_dream") return "dream";
    if (c == "storm_elements") return "elements";
    if (c == "storm_gothic") return "gothic";
    if (c == "storm_energy") return "energy";
    if (c == "storm_blade") return "blade";
    if (c == "storm_electro") return "electro";
    if (c == "storm_fantasy") return "fantasy";
    if (c == "storm_cyberpunk_2077") return "cyberpunk_2077";
    if (c == "storm_warhammer_40k") return "warhammer_40k";
    if (c == "storm_city") return "city";
    return "day";
}

std::string EcosystemLangToQt(const std::string& eco_lang) {
    const std::string l = ToLowerAscii(eco_lang);
    if (l.empty() || l == "auto" || l == "system") return {};
    if (l == "ru" || l == "ru_ru" || l == "ru-ru") return "ru_RU";
    if (l == "en" || l == "en_us" || l == "en-us") return "en";
    if (l == "de" || l == "de_de") return "de";
    if (l == "es" || l == "es_es") return "es";
    if (l == "fr" || l == "fr_fr") return "fr";
    if (l == "it" || l == "it_it") return "it";
    if (l == "pt-br" || l == "pt_br" || l == "pt") return "pt_BR";
    if (l == "pt-pt" || l == "pt_pt") return "pt_PT";
    if (l == "vi" || l == "vi_vn") return "vi";
    if (l == "be" || l == "be_by") return "be";
    if (l == "uk" || l == "uk_ua") return "uk";
    if (l == "ur" || l == "ur_pk") return "ur";
    if (l == "ar" || l == "ar_sa") return "ar";
    if (l == "hi" || l == "hi_in" || l == "hi-in") return "hi_IN";
    if (l == "bn" || l == "bn_bd" || l == "bn_in") return "bn";
    if (l == "ja" || l == "ja_jp" || l == "ja-jp") return "ja_JP";
    if (l == "zh" || l == "zh_cn" || l == "zh-cn") return "zh_CN";
    if (l == "ko" || l == "ko_kr" || l == "ko-kr") return "ko_KR";
    return eco_lang;
}

std::string QtLangToEcosystem(const std::string& qt_lang) {
    const std::string l = ToLowerAscii(qt_lang);
    if (l.empty() || l == "auto") return "auto";
    if (l.rfind("ru", 0) == 0) return "ru";
    if (l.rfind("en", 0) == 0) return "en";
    if (l.rfind("de", 0) == 0) return "de";
    if (l.rfind("es", 0) == 0) return "es";
    if (l.rfind("fr", 0) == 0) return "fr";
    if (l.rfind("it", 0) == 0) return "it";
    if (l == "pt_br" || l == "pt-br" || l == "pt") return "pt-BR";
    if (l == "pt_pt" || l == "pt-pt") return "pt-BR";
    if (l.rfind("vi", 0) == 0) return "vi";
    if (l.rfind("be", 0) == 0) return "be";
    if (l.rfind("uk", 0) == 0) return "uk";
    if (l.rfind("ur", 0) == 0) return "ur";
    if (l.rfind("ar", 0) == 0) return "ar";
    if (l.rfind("hi", 0) == 0) return "hi";
    if (l.rfind("bn", 0) == 0) return "bn";
    if (l.rfind("ja", 0) == 0) return "ja";
    if (l.rfind("zh", 0) == 0) return "zh";
    return qt_lang;
}

QString GetProfilePath() {
#ifdef _WIN32
    const QString appdata = qEnvironmentVariable("APPDATA");
    if (!appdata.isEmpty()) {
        return QDir(appdata).filePath(QStringLiteral("STORM/ecosystem_profile.json"));
    }
#endif
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    return QDir(base).filePath(QStringLiteral("STORM/ecosystem_profile.json"));
}

bool LoadAndApplyIfDefault() {
    UISettings::values.theme = CanonicalizeThemeId(UISettings::values.theme);
    const QString path = GetProfilePath();
    QFile f(path);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) {
        return false;
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }
    const QJsonObject obj = doc.object();
    const bool first_start = UISettings::values.first_start.GetValue();

    if (obj.contains(QStringLiteral("theme")) && first_start) {
        const std::string th = obj.value(QStringLiteral("theme")).toString().toStdString();
        if (!th.empty()) {
            UISettings::values.theme = CanonicalizeThemeId(th);
        }
    }
    if (obj.contains(QStringLiteral("accent")) &&
        UISettings::values.accent_color.GetValue() == UISettings::values.accent_color.GetDefault()) {
        const QString acc = obj.value(QStringLiteral("accent")).toString().trimmed();
        if (acc.size() == 7 && acc.startsWith(QLatin1Char('#'))) {
            UISettings::values.accent_color = acc.toUpper().toStdString();
        }
    }
    if (obj.contains(QStringLiteral("font")) &&
        UISettings::values.ui_font.GetValue() == UISettings::values.ui_font.GetDefault()) {
        const QString fnt = obj.value(QStringLiteral("font")).toString().trimmed();
        if (!fnt.isEmpty()) {
            UISettings::values.ui_font = fnt.toStdString();
        }
    }
    if (obj.contains(QStringLiteral("icon_pack"))) {
        const std::string ip = ToLowerAscii(obj.value(QStringLiteral("icon_pack")).toString().toStdString());
        if (ip == "sculpted_toy_hd" || ip == "minimal") UISettings::values.icon_pack.SetValue(0);
        else if (ip == "ultra_gloss_3d" || ip == "studio_3d") UISettings::values.icon_pack.SetValue(1);
        else if (ip == "jewel_enamel_chrome" || ip == "neo_enamel") UISettings::values.icon_pack.SetValue(2);
        else if (ip == "hyper_vector_25d" || ip == "vector_ink") UISettings::values.icon_pack.SetValue(3);
        else if (ip == "studio_cel_vivid" || ip == "duotone_pro") UISettings::values.icon_pack.SetValue(4);
        else if (ip == "anodized_neon_precision") UISettings::values.icon_pack.SetValue(5);
        else if (ip == "crisp_optical_glass") UISettings::values.icon_pack.SetValue(6);
        else if (ip == "vivid_porcelain_3d") UISettings::values.icon_pack.SetValue(7);
        else if (ip == "premium_ink_vivid") UISettings::values.icon_pack.SetValue(8);
        else if (ip == "luxe_electro_3d") UISettings::values.icon_pack.SetValue(9);
        else UISettings::values.icon_pack.SetValue(0); // default to sculpted_toy_hd
    }
    if (obj.contains(QStringLiteral("language")) && UISettings::values.language.GetValue().empty()) {
        const std::string lang = obj.value(QStringLiteral("language")).toString().toStdString();
        const std::string qt_lang = EcosystemLangToQt(lang);
        if (!qt_lang.empty()) {
            UISettings::values.language = qt_lang;
        }
    }
    return true;
}

bool SaveCurrent() {
    const QString path = GetProfilePath();
    QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());

    QJsonObject obj;
    QFile existing(path);
    if (existing.exists() && existing.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(existing.readAll());
        if (doc.isObject()) {
            obj = doc.object();
        }
        existing.close();
    }

    obj.insert(QStringLiteral("design_system"), QStringLiteral("STORM PRISM"));
    obj.insert(QStringLiteral("design_system_version"), QStringLiteral("5.0.0"));
    obj.insert(QStringLiteral("theme"),
               QString::fromStdString(ToEcosystemThemeKey(UISettings::values.theme)));
    obj.insert(QStringLiteral("accent"),
               QString::fromStdString(UISettings::values.accent_color.GetValue()).toLower());
    obj.insert(QStringLiteral("font"),
               QString::fromStdString(UISettings::values.ui_font.GetValue()));
    obj.insert(QStringLiteral("language"),
               QString::fromStdString(QtLangToEcosystem(UISettings::values.language.GetValue())));
    static constexpr const char* kPackIds[] = {
        "sculpted_toy_hd",
        "ultra_gloss_3d",
        "jewel_enamel_chrome",
        "hyper_vector_25d",
        "studio_cel_vivid",
        "anodized_neon_precision",
        "crisp_optical_glass",
        "vivid_porcelain_3d",
        "premium_ink_vivid",
        "luxe_electro_3d",
    };
    const int raw_pack = UISettings::values.icon_pack.GetValue();
    const int safe_pack = (raw_pack >= 0 && raw_pack <= 9) ? raw_pack : 0;
    obj.insert(QStringLiteral("icon_pack"), QString::fromLatin1(kPackIds[safe_pack]));
    obj.insert(QStringLiteral("last_app"), QStringLiteral("STORM SWITCH"));

    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        LOG_WARNING(Frontend, "Unable to write ecosystem profile: {}", path.toStdString());
        return false;
    }
    out.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    return out.commit();
}

} // namespace StormEcosystemProfile
