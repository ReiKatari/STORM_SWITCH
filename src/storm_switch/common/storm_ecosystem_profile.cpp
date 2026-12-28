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
    if (t.empty() || t == "midnight" || t == "storm_midnight" || t == "matrix" ||
        t == "storm_matrix") {
        return "storm_midnight";
    }
    if (t == "night" || t == "storm_night") {
        return "storm_night";
    }
    if (t == "dark" || t == "storm_dark") {
        return "storm_dark";
    }
    if (t == "day" || t == "light" || t == "storm_day") {
        return "storm_day";
    }
    if (t == "fantasy" || t == "storm_fantasy") {
        return "storm_fantasy";
    }
    if (t == "cyberpunk" || t == "storm_cyberpunk") {
        return "storm_cyberpunk";
    }
    if (t == "warhammer" || t == "warhammer40k" || t == "storm_warhammer40k" ||
        t == "storm_warhammer_40k" || t == "gothic" || t == "storm_gothic") {
        return "storm_warhammer40k";
    }
    if (t == "elemental" || t == "storm_elemental") {
        return "storm_elemental";
    }
    if (t == "storm" || t == "flagship" || t == "storm_flagship" || t == "storm_aurora") {
        return "storm_flagship";
    }
    return "storm_midnight";
}

std::string ToEcosystemThemeKey(const std::string& switch_theme) {
    const std::string c = CanonicalizeThemeId(switch_theme);
    if (c == "storm_night") return "night";
    if (c == "storm_dark") return "dark";
    if (c == "storm_day") return "day";
    if (c == "storm_fantasy") return "fantasy";
    if (c == "storm_cyberpunk") return "cyberpunk";
    if (c == "storm_warhammer40k") return "warhammer";
    if (c == "storm_elemental") return "elemental";
    if (c == "storm_flagship") return "storm";
    return "midnight";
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

    obj.insert(QStringLiteral("design_system"), QStringLiteral("STORM HYPER VELVET"));
    obj.insert(QStringLiteral("design_system_version"), QStringLiteral("2.0.0"));
    obj.insert(QStringLiteral("theme"),
               QString::fromStdString(ToEcosystemThemeKey(UISettings::values.theme)));
    obj.insert(QStringLiteral("accent"),
               QString::fromStdString(UISettings::values.accent_color.GetValue()).toLower());
    obj.insert(QStringLiteral("font"),
               QString::fromStdString(UISettings::values.ui_font.GetValue()));
    obj.insert(QStringLiteral("language"),
               QString::fromStdString(QtLangToEcosystem(UISettings::values.language.GetValue())));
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
