// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/configure_ui.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_ecosystem_profile.h"
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <array>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDirIterator>
#include <QFileDialog>
#include <QFont>
#include <QFontDatabase>
#include <QSet>
#include <QSignalBlocker>
#include <QString>
#include <QToolButton>
#include <QVariant>

#include "common/common_types.h"
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include "core/core.h"
#include "core/frontend/framebuffer_layout.h"
#include "ui_configure_ui.h"

#include "qt_common/config/uisettings.h"
#include "qt_common/qt_compat.h"

namespace {

constexpr std::array default_folder_icon_sizes{
    std::make_pair(0, QT_TRANSLATE_NOOP("ConfigureUI", "None")),
    std::make_pair(24, QT_TRANSLATE_NOOP("ConfigureUI", "Small (24x24)")),
    std::make_pair(48, QT_TRANSLATE_NOOP("ConfigureUI", "Standard (48x48)")),
    std::make_pair(72, QT_TRANSLATE_NOOP("ConfigureUI", "Large (72x72)")),
};

// clang-format off
constexpr std::array row_text_names{
    QT_TRANSLATE_NOOP("ConfigureUI", "Filename"),
    QT_TRANSLATE_NOOP("ConfigureUI", "Filetype"),
    QT_TRANSLATE_NOOP("ConfigureUI", "Title ID"),
    QT_TRANSLATE_NOOP("ConfigureUI", "Title Name"),
    QT_TRANSLATE_NOOP("ConfigureUI", "None"),
};
// clang-format on

QString GetTranslatedFolderIconSize(size_t index) {
    return QCoreApplication::translate("ConfigureUI", default_folder_icon_sizes[index].second);
}

QString GetTranslatedRowTextName(size_t index) {
    return QCoreApplication::translate("ConfigureUI", row_text_names[index]);
}
} // Anonymous namespace

static float GetUpFactor(Settings::ResolutionSetup res_setup) {
    Settings::ResolutionScalingInfo info{};
    Settings::TranslateResolutionInfo(res_setup, info);
    return info.up_factor;
}

static void PopulateResolutionComboBox(QComboBox* screenshot_height, QWidget* parent) {
    screenshot_height->clear();

    const auto& enumeration =
        Settings::EnumMetadata<Settings::ResolutionSetup>::Canonicalizations();
    std::set<u32> resolutions{};
    for (const auto& [name, value] : enumeration) {
        const float up_factor = GetUpFactor(value);
        u32 height_undocked = Layout::ScreenUndocked::Height * up_factor;
        u32 height_docked = Layout::ScreenDocked::Height * up_factor;
        resolutions.emplace(height_undocked);
        resolutions.emplace(height_docked);
    }

    screenshot_height->addItem(parent->tr("Auto", "Screenshot height option"));
    for (const auto res : resolutions) {
        screenshot_height->addItem(QString::fromStdString(std::to_string(res)));
    }
}

static u32 ScreenshotDimensionToInt(const QString& height) {
    return std::strtoul(height.toUtf8(), nullptr, 0);
}

ConfigureUi::ConfigureUi(Core::System& system_, QWidget* parent)
    : QWidget(parent), ui{std::make_unique<Ui::ConfigureUi>()},
      ratio{Settings::values.aspect_ratio.GetValue()},
      resolution_setting{Settings::values.resolution_setup.GetValue()}, system{system_} {
    ui->setupUi(this);

    InitializeLanguageComboBox();

    for (const auto& theme : UISettings::themes) {
        ui->theme_combobox->addItem(QString::fromUtf8(theme.first),
                                    QString::fromUtf8(theme.second));
    }
    connect(ui->theme_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &ConfigureUi::OnThemeChanged);
    connect(ui->theme_combobox, QOverload<int>::of(&QComboBox::highlighted), this,
            &ConfigureUi::OnThemeChanged);
    auto get_translated_accent = [](std::string_view name) -> QString {
        if (name == "Violet") return StormLangStorm11(QStringLiteral("Фиолетовый"), QStringLiteral("Violet"), QStringLiteral("Violett"), QStringLiteral("Violet"), QStringLiteral("紫罗兰"), QStringLiteral("바이올렛"), QStringLiteral("バイオレット"), QStringLiteral("Violeta"), QStringLiteral("Viola"), QStringLiteral("Violeta"), QStringLiteral("बैंगनी"));
        if (name == "Cyan") return StormLangStorm11(QStringLiteral("Голубой (Циан)"), QStringLiteral("Cyan"), QStringLiteral("Cyan"), QStringLiteral("Cyan"), QStringLiteral("青色 (青蓝)"), QStringLiteral("시안"), QStringLiteral("シアン"), QStringLiteral("Cian"), QStringLiteral("Ciano"), QStringLiteral("Ciano"), QStringLiteral("स्यान"));
        if (name == "Electric Blue") return StormLangStorm11(QStringLiteral("Синий (Электрик)"), QStringLiteral("Electric Blue"), QStringLiteral("Elektro-Blau"), QStringLiteral("Bleu électrique"), QStringLiteral("电光蓝"), QStringLiteral("일렉트릭 블루"), QStringLiteral("エレクトリックブルー"), QStringLiteral("Azul eléctrico"), QStringLiteral("Blu elettrico"), QStringLiteral("Azul elétrico"), QStringLiteral("इलेक्ट्रिक ब्लू"));
        if (name == "Royal Indigo") return StormLangStorm11(QStringLiteral("Королевский индиго"), QStringLiteral("Royal Indigo"), QStringLiteral("Königsindigo"), QStringLiteral("Indigo royal"), QStringLiteral("皇家靛蓝"), QStringLiteral("로열 인디고"), QStringLiteral("ロイヤルインディゴ"), QStringLiteral("Índigo real"), QStringLiteral("Indaco reale"), QStringLiteral("Índigo real"), QStringLiteral("रॉयल इंडिगो"));
        if (name == "Teal Mint") return StormLangStorm11(QStringLiteral("Мятный бирюзовый"), QStringLiteral("Teal Mint"), QStringLiteral("Mint-Blaugrün"), QStringLiteral("Menthe sarcelle"), QStringLiteral("薄荷青"), QStringLiteral("민트 틸"), QStringLiteral("ミントティール"), QStringLiteral("Menta azulada"), QStringLiteral("Verde acqua menta"), QStringLiteral("Menta cerceta"), QStringLiteral("टीला मिंट"));
        if (name == "Emerald Green") return StormLangStorm11(QStringLiteral("Изумрудный"), QStringLiteral("Emerald Green"), QStringLiteral("Smaragdgrün"), QStringLiteral("Vert émeraude"), QStringLiteral("翡翠绿"), QStringLiteral("에메랄드 그린"), QStringLiteral("エメラルドグリーン"), QStringLiteral("Verde esmeralda"), QStringLiteral("Verde smeraldo"), QStringLiteral("Verde esmeralda"), QStringLiteral("पन्ना हरा"));
        if (name == "Neon Lime") return StormLangStorm11(QStringLiteral("Неоновый лайм"), QStringLiteral("Neon Lime"), QStringLiteral("Neon-Limette"), QStringLiteral("Lime néon"), QStringLiteral("荧光酸橙"), QStringLiteral("네온 라임"), QStringLiteral("ネオンライム"), QStringLiteral("Lima neón"), QStringLiteral("Lime neon"), QStringLiteral("Limão neon"), QStringLiteral("नियॉन लाइम"));
        if (name == "Amber Gold") return StormLangStorm11(QStringLiteral("Янтарный"), QStringLiteral("Amber Gold"), QStringLiteral("Bernsteingold"), QStringLiteral("Or ambré"), QStringLiteral("琥珀金"), QStringLiteral("앰버 골드"), QStringLiteral("アンバーゴールド"), QStringLiteral("Ámbar dorado"), QStringLiteral("Oro ambra"), QStringLiteral("Âmbar dourado"), QStringLiteral("एम्बर गोल्ड"));
        if (name == "Solar Orange") return StormLangStorm11(QStringLiteral("Солнечный оранжевый"), QStringLiteral("Solar Orange"), QStringLiteral("Sonniges Orange"), QStringLiteral("Orange solaire"), QStringLiteral("炫阳橙"), QStringLiteral("솔라 오렌지"), QStringLiteral("ソーラーオレンジ"), QStringLiteral("Naranja solar"), QStringLiteral("Arancione solare"), QStringLiteral("Laranja solar"), QStringLiteral("सौर नारंगी"));
        if (name == "Crimson Red") return StormLangStorm11(QStringLiteral("Алый"), QStringLiteral("Crimson Red"), QStringLiteral("Karmesinrot"), QStringLiteral("Rouge cramoisi"), QStringLiteral("绯红"), QStringLiteral("크림슨 레드"), QStringLiteral("クリムゾンレッド"), QStringLiteral("Rojo carmesí"), QStringLiteral("Rosso cremisi"), QStringLiteral("Vermelho carmesim"), QStringLiteral("गहरा लाल (क्रिमसन)"));
        if (name == "Rose Pink") return StormLangStorm11(QStringLiteral("Розовый"), QStringLiteral("Rose Pink"), QStringLiteral("Rosenrosa"), QStringLiteral("Rose"), QStringLiteral("玫瑰粉"), QStringLiteral("로즈 핑크"), QStringLiteral("ローズピンク"), QStringLiteral("Rosa"), QStringLiteral("Rosa confetto"), QStringLiteral("Rosa"), QStringLiteral("गुलाबी"));
        if (name == "Magenta Fuchsia") return StormLangStorm11(QStringLiteral("Пурпурный (Фуксия)"), QStringLiteral("Magenta Fuchsia"), QStringLiteral("Magenta Fuchsie"), QStringLiteral("Magenta fuchsia"), QStringLiteral("洋红紫红"), QStringLiteral("마젠타 푹샤"), QStringLiteral("マゼンタフューシャ"), QStringLiteral("Magenta fucsia"), QStringLiteral("Magenta fucsia"), QStringLiteral("Magenta fúcsia"), QStringLiteral("मैजेंटा फुशिया"));
        if (name == "Platinum Silver") return StormLangStorm11(QStringLiteral("Платиновый серебряный"), QStringLiteral("Platinum Silver"), QStringLiteral("Platinsilber"), QStringLiteral("Argent platine"), QStringLiteral("铂金银"), QStringLiteral("플래티넘 실버"), QStringLiteral("プラチナシルバー"), QStringLiteral("Plata platino"), QStringLiteral("Argento platino"), QStringLiteral("Prata platina"), QStringLiteral("प्लैटिनम सिल्वर"));
        const QString qname = QString::fromUtf8(name.data(), static_cast<int>(name.size()));
        std::string lang = UISettings::values.language.GetValue();
        if (lang.empty()) lang = QLocale::system().name().toStdString();
        const QString tr_name = StormLookupMultiLang(qname, lang);
        return !tr_name.isEmpty() ? tr_name : qname;
    };

    for (const auto& acc : UISettings::canonical_accents) {
        ui->accent_combobox->addItem(get_translated_accent(acc.name), QString::fromUtf8(acc.hex));
    }
    connect(ui->accent_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &ConfigureUi::OnAccentChanged);
    connect(ui->accent_combobox, QOverload<int>::of(&QComboBox::highlighted), this,
            &ConfigureUi::OnAccentChanged);
    ui->font_combobox->setProperty("_stormFontCombo", true);
    {
        [[maybe_unused]] const QSignalBlocker blocker(ui->font_combobox);
        QSet<QString> seen_fonts;
        const auto add_quick_font = [&](const QString& fam) {
            const QString key = fam.toLower();
            if (fam.isEmpty() || seen_fonts.contains(key)) {
                return;
            }
            seen_fonts.insert(key);
            ui->font_combobox->addItem(fam, fam);
        };
        const QString active_fnt = StormDesign::ResolveActiveUiFontFamily();
        if (!active_fnt.isEmpty() && QFontDatabase::hasFamily(active_fnt)) {
            add_quick_font(active_fnt);
        }
        for (const auto* fnt : UISettings::canonical_fonts) {
            const QString fam = QString::fromUtf8(fnt);
            if (QFontDatabase::hasFamily(fam)) {
                add_quick_font(fam);
            }
        }
        for (const char* rec : {"Segoe UI", "Segoe UI Variable", "Cascadia Code", "Cascadia Mono",
                                "Bahnschrift", "Calibri", "Consolas", "Trebuchet MS", "Verdana",
                                "Tahoma", "Arial", "Georgia", "Cambria", "Candara", "Corbel",
                                "Roboto", "Noto Sans", "Ubuntu"}) {
            const QString fam = QString::fromUtf8(rec);
            if (QFontDatabase::hasFamily(fam)) {
                add_quick_font(fam);
            }
        }
    }
    ui->font_combobox->installEventFilter(this);
    connect(ui->font_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &ConfigureUi::OnFontChanged);
    connect(ui->font_combobox, QOverload<int>::of(&QComboBox::highlighted), this,
            &ConfigureUi::OnFontChanged);

    if (ui->verticalLayout_2) {
        auto* pack_row = new QHBoxLayout();
        m_icon_pack_label = new QLabel(
            StormLang(QStringLiteral("Набор иконок:"), QStringLiteral("Icon pack:")), this);
        m_icon_pack_combobox = new QComboBox(this);
        m_icon_pack_combobox->addItem(QStringLiteral("1. Точеная 3D-Миниатюра HD"), 0);
        m_icon_pack_combobox->addItem(QStringLiteral("2. Ультра-четкий Нео-3D Глянец"), 1);
        m_icon_pack_combobox->addItem(QStringLiteral("3. Ювелирная Эмаль и Хром"), 2);
        m_icon_pack_combobox->addItem(QStringLiteral("4. Кристальный Гипер-Вектор 2.5D"), 3);
        m_icon_pack_combobox->addItem(QStringLiteral("5. Нео-Поп Цел-Шейдинг 3D"), 4);
        m_icon_pack_combobox->addItem(QStringLiteral("6. Анодированный Титан и Неон"), 5);
        m_icon_pack_combobox->addItem(QStringLiteral("7. Оптический Кристалл"), 6);
        m_icon_pack_combobox->addItem(QStringLiteral("8. Глазурованная 3D-Керамика HD"), 7);
        m_icon_pack_combobox->addItem(QStringLiteral("9. Премиум Иллюстрация"), 8);
        m_icon_pack_combobox->addItem(QStringLiteral("10. Кибер-Золото и Электро"), 9);
        auto* prism_badge = new QLabel(QStringLiteral("STORM PRISM"), this);
        prism_badge->setObjectName(QStringLiteral("StormPrismBadge"));
        prism_badge->setProperty("stormBadge", QStringLiteral("accent"));
        prism_badge->setAlignment(Qt::AlignCenter);
        prism_badge->setMinimumHeight(24);
        prism_badge->setContentsMargins(8, 0, 8, 0);
        pack_row->addWidget(m_icon_pack_label);
        pack_row->addWidget(m_icon_pack_combobox, 1);
        pack_row->addWidget(prism_badge);
        ui->verticalLayout_2->addLayout(pack_row);
        connect(m_icon_pack_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                &ConfigureUi::OnIconPackChanged);
        connect(m_icon_pack_combobox, QOverload<int>::of(&QComboBox::highlighted), this,
                [this](int idx) {
                    if (!m_icon_pack_combobox || idx < 0 || idx >= m_icon_pack_combobox->count()) return;
                    const int pack = std::clamp(m_icon_pack_combobox->itemData(idx).toInt(), 0, 9);
                    UISettings::values.icon_pack.SetValue(pack);
                    StormIcons::ClearCache();
                    UpdateAppearancePreview();
                });
    }

    InitializeIconSizeComboBox();
    InitializeRowComboBoxes();

    PopulateResolutionComboBox(ui->screenshot_height, this);

    BuildAppearancePreview();
    SetConfiguration();
    UpdateAppearancePreview();

    // Force game list reload if any of the relevant settings are changed.
    connect(ui->show_add_ons, &QCheckBox::STATE_CHANGED, this, &ConfigureUi::RequestGameListUpdate);
    connect(ui->show_size, &QCheckBox::STATE_CHANGED, this, &ConfigureUi::RequestGameListUpdate);
    connect(ui->show_types, &QCheckBox::STATE_CHANGED, this, &ConfigureUi::RequestGameListUpdate);
    connect(ui->show_play_time, &QCheckBox::STATE_CHANGED, this,
            &ConfigureUi::RequestGameListUpdate);
    connect(ui->folder_icon_size_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &ConfigureUi::RequestGameListUpdate);
    connect(ui->row_1_text_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &ConfigureUi::RequestGameListUpdate);
    connect(ui->row_2_text_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &ConfigureUi::RequestGameListUpdate);

    // Update text ComboBoxes after user interaction.
    connect(ui->row_1_text_combobox, QOverload<int>::of(&QComboBox::activated),
            [this] { ConfigureUi::UpdateSecondRowComboBox(); });
    connect(ui->row_2_text_combobox, QOverload<int>::of(&QComboBox::activated),
            [this] { ConfigureUi::UpdateFirstRowComboBox(); });

    // Set screenshot path to user specification.
    connect(ui->screenshot_path_button, &QToolButton::pressed, this, [this] {
        auto dir =
            QFileDialog::getExistingDirectory(this, tr("Select Screenshots Path..."),
                                              QString::fromStdString(Common::FS::GetEdenPathString(
                                                  Common::FS::EdenPath::ScreenshotsDir)));
        if (!dir.isEmpty()) {
            if (dir.back() != QChar::fromLatin1('/')) {
                dir.append(QChar::fromLatin1('/'));
            }

            ui->screenshot_path_edit->setText(dir);
        }
    });

    connect(ui->video_path_button, &QToolButton::pressed, this, [this] {
        auto dir = QFileDialog::getExistingDirectory(
            this,
            StormLangStorm11(QStringLiteral("Выберите папку для видео и повторов..."),
                             QStringLiteral("Select Videos and Replays Path..."),
                             QStringLiteral("Ordner für Videos und Wiederholungen wählen..."),
                             QStringLiteral("Choisir le dossier des vidéos et rediffusions..."),
                             QStringLiteral("选择视频与回放保存目录..."),
                             QStringLiteral("비디오 및 리플레이 폴더 선택..."),
                             QStringLiteral("動画・リプレイ保存フォルダを選択..."),
                             QStringLiteral("Seleccionar carpeta de vídeos y repeticiones..."),
                             QStringLiteral("Seleziona cartella video e replay..."),
                             QStringLiteral("Selecionar pasta de vídeos e replays..."),
                             QStringLiteral("वीडियो और रीप्ले फ़ोल्डर चुनें...")),
            QString::fromStdString(Common::FS::GetStormPathString(Common::FS::StormPath::VideosDir)));
        if (!dir.isEmpty()) {
            if (dir.back() != QChar::fromLatin1('/')) {
                dir.append(QChar::fromLatin1('/'));
            }
            ui->video_path_edit->setText(dir);
        }
    });

    connect(ui->screenshot_height, &QComboBox::currentTextChanged, [this]() { UpdateWidthText(); });

    UpdateWidthText();
}

ConfigureUi::~ConfigureUi() = default;

void ConfigureUi::ApplyConfiguration() {
    UISettings::values.theme =
        ui->theme_combobox->itemData(ui->theme_combobox->currentIndex()).toString().toStdString();
    UISettings::values.accent_color =
        ui->accent_combobox->itemData(ui->accent_combobox->currentIndex()).toString().toStdString();
    if (ui->font_combobox && ui->font_combobox->currentIndex() >= 0) {
        UISettings::values.ui_font =
            ui->font_combobox->itemData(ui->font_combobox->currentIndex()).toString().toStdString();
    }
    if (m_icon_pack_combobox && m_icon_pack_combobox->currentIndex() >= 0) {
        UISettings::values.icon_pack.SetValue(
            m_icon_pack_combobox->itemData(m_icon_pack_combobox->currentIndex()).toInt());
        StormIcons::ClearCache();
    }
    UISettings::values.show_add_ons = ui->show_add_ons->isChecked();
    UISettings::values.show_size = ui->show_size->isChecked();
    UISettings::values.show_types = ui->show_types->isChecked();
    UISettings::values.show_play_time = ui->show_play_time->isChecked();
    UISettings::values.folder_icon_size = ui->folder_icon_size_combobox->currentData().toUInt();
    UISettings::values.row_1_text_id = ui->row_1_text_combobox->currentData().toUInt();
    UISettings::values.row_2_text_id = ui->row_2_text_combobox->currentData().toUInt();

    UISettings::values.enable_screenshot_save_as = ui->enable_screenshot_save_as->isChecked();
    Common::FS::SetEdenPath(Common::FS::EdenPath::ScreenshotsDir,
                            ui->screenshot_path_edit->text().toStdString());
    Common::FS::SetStormPath(Common::FS::StormPath::VideosDir,
                             ui->video_path_edit->text().toStdString());

    const u32 height = ScreenshotDimensionToInt(ui->screenshot_height->currentText());
    UISettings::values.screenshot_height.SetValue(height);

    StormEcosystemProfile::SaveCurrent();
    RequestGameListUpdate();
    system.ApplySettings();
}

void ConfigureUi::RequestGameListUpdate() {
    UISettings::values.is_game_list_reload_pending.exchange(true);
}

void ConfigureUi::SetConfiguration() {
    {
        const QSignalBlocker blocker(ui->theme_combobox);
        const std::string canon_theme = StormEcosystemProfile::CanonicalizeThemeId(UISettings::values.theme);
        UISettings::values.theme = canon_theme;
        const int tidx = ui->theme_combobox->findData(QString::fromStdString(canon_theme));
        ui->theme_combobox->setCurrentIndex(tidx >= 0 ? tidx : 0);
    }
    {
        const QSignalBlocker blocker(ui->accent_combobox);
        const auto cur_acc = QString::fromStdString(UISettings::values.accent_color.GetValue());
        const int idx = ui->accent_combobox->findData(cur_acc);
        ui->accent_combobox->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    {
        const QSignalBlocker blocker(ui->font_combobox);
        const QString resolved_fnt = StormDesign::ResolveActiveUiFontFamily();
        int idx = ui->font_combobox->findData(resolved_fnt, Qt::UserRole, Qt::MatchFixedString);
        if (idx < 0) {
            idx = ui->font_combobox->findText(resolved_fnt, Qt::MatchFixedString);
        }
        ui->font_combobox->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    if (m_icon_pack_combobox) {
        const QSignalBlocker blocker(m_icon_pack_combobox);
        const int raw_pack = UISettings::values.icon_pack.GetValue();
        const int cur_pack = (raw_pack >= 0 && raw_pack <= 9) ? raw_pack : 0;
        const int pidx = m_icon_pack_combobox->findData(cur_pack);
        m_icon_pack_combobox->setCurrentIndex(pidx >= 0 ? pidx : 0);
    }
    {
        const QSignalBlocker blocker(ui->language_combobox);
        const QString saved_lang = QString::fromStdString(UISettings::values.language.GetValue());
        int lang_idx = ui->language_combobox->findData(saved_lang);
        if (lang_idx < 0 && !saved_lang.isEmpty()) {
            const QString prefix = saved_lang + QStringLiteral("_");
            for (int i = 0; i < ui->language_combobox->count(); ++i) {
                if (ui->language_combobox->itemData(i).toString().startsWith(prefix)) {
                    lang_idx = i;
                    break;
                }
            }
        }
        ui->language_combobox->setCurrentIndex(lang_idx >= 0 ? lang_idx : 0);
    }
    ui->show_add_ons->setChecked(UISettings::values.show_add_ons.GetValue());
    ui->show_size->setChecked(UISettings::values.show_size.GetValue());
    ui->show_types->setChecked(UISettings::values.show_types.GetValue());
    ui->show_play_time->setChecked(UISettings::values.show_play_time.GetValue());
    ui->folder_icon_size_combobox->setCurrentIndex(
        ui->folder_icon_size_combobox->findData(UISettings::values.folder_icon_size.GetValue()));

    ui->enable_screenshot_save_as->setChecked(
        UISettings::values.enable_screenshot_save_as.GetValue());
    ui->screenshot_path_edit->setText(QString::fromStdString(
        Common::FS::GetEdenPathString(Common::FS::EdenPath::ScreenshotsDir)));
    ui->video_path_edit->setText(QString::fromStdString(
        Common::FS::GetStormPathString(Common::FS::StormPath::VideosDir)));

    const auto height = UISettings::values.screenshot_height.GetValue();
    if (height == 0) {
        ui->screenshot_height->setCurrentIndex(0);
    } else {
        ui->screenshot_height->setCurrentText(QStringLiteral("%1").arg(height));
    }
}

void ConfigureUi::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

bool ConfigureUi::eventFilter(QObject* watched, QEvent* event) {
    if (watched == ui->font_combobox && !m_fonts_fully_populated) {
        const auto type = event->type();
        if (type == QEvent::MouseButtonPress || type == QEvent::KeyPress ||
            type == QEvent::Wheel || type == QEvent::FocusIn) {
            PopulateAllFontsIfNeeded();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ConfigureUi::PopulateAllFontsIfNeeded() {
    if (m_fonts_fully_populated || !ui || !ui->font_combobox) {
        return;
    }
    m_fonts_fully_populated = true;

    static const QStringList cached_fonts = []() {
        QStringList ordered;
        const QStringList all_families = QFontDatabase::families();
        QSet<QString> seen;
        const auto add_fam = [&](const QString& fam) {
            const QString key = fam.toLower();
            if (!fam.isEmpty() && !seen.contains(key)) {
                seen.insert(key);
                ordered.append(fam);
            }
        };
        for (const auto* fnt : UISettings::canonical_fonts) {
            const QString fam = QString::fromUtf8(fnt);
            for (const QString& real_fam : all_families) {
                if (real_fam.compare(fam, Qt::CaseInsensitive) == 0) {
                    add_fam(real_fam);
                    break;
                }
            }
        }
        for (const char* rec : {"Segoe UI", "Segoe UI Variable", "Cascadia Code", "Cascadia Mono",
                                "Bahnschrift", "Calibri", "Consolas", "Trebuchet MS", "Verdana",
                                "Tahoma", "Arial", "Georgia", "Cambria", "Candara", "Corbel",
                                "Roboto", "Noto Sans", "Ubuntu"}) {
            const QString fam = QString::fromUtf8(rec);
            for (const QString& real_fam : all_families) {
                if (real_fam.compare(fam, Qt::CaseInsensitive) == 0) {
                    add_fam(real_fam);
                    break;
                }
            }
        }
        QStringList remaining;
        for (const QString& fam : all_families) {
            if (seen.contains(fam.toLower()) || fam.startsWith(QLatin1Char('@'))) {
                continue;
            }
            const auto ws = QFontDatabase::writingSystems(fam);
            if (!ws.contains(QFontDatabase::Cyrillic) && !ws.contains(QFontDatabase::Latin)) {
                continue;
            }
            if (QFontDatabase::isBitmapScalable(fam) && !QFontDatabase::isSmoothlyScalable(fam)) {
                continue;
            }
            remaining.append(fam);
        }
        remaining.sort(Qt::CaseInsensitive);
        for (const QString& fam : remaining) {
            add_fam(fam);
        }
        return ordered;
    }();

    const QString current_sel = ui->font_combobox->currentData().toString();
    [[maybe_unused]] const QSignalBlocker blocker(ui->font_combobox);
    ui->font_combobox->setUpdatesEnabled(false);
    ui->font_combobox->clear();
    for (const QString& fam : cached_fonts) {
        const int row = ui->font_combobox->count();
        ui->font_combobox->addItem(fam, fam);
        ui->font_combobox->setItemData(row, QFont(fam, 10), Qt::FontRole);
    }
    int idx = ui->font_combobox->findData(current_sel, Qt::UserRole, Qt::MatchFixedString);
    if (idx < 0) {
        idx = ui->font_combobox->findText(current_sel, Qt::MatchFixedString);
    }
    ui->font_combobox->setCurrentIndex(idx >= 0 ? idx : 0);
    ui->font_combobox->setUpdatesEnabled(true);
}

void ConfigureUi::RetranslateUI() {
    ui->retranslateUi(this);

    if (ui->language_label) {
        ui->language_label->setText(tr("Interface language:"));
    }
    if (ui->video_path_label) {
        ui->video_path_label->setText(StormLangStorm11(
            QStringLiteral("Папка для видео и повторов:"),
            QStringLiteral("Videos and Replays Path:"),
            QStringLiteral("Ordner für Videos und Wiederholungen:"),
            QStringLiteral("Dossier des vidéos et rediffusions :"),
            QStringLiteral("视频与回放保存目录:"),
            QStringLiteral("비디오 및 리플레이 폴더:"),
            QStringLiteral("動画・リプレイ保存フォルダ:"),
            QStringLiteral("Carpeta de vídeos y repeticiones:"),
            QStringLiteral("Cartella video e replay:"),
            QStringLiteral("Pasta de vídeos e replays:"),
            QStringLiteral("वीडियो और रीप्ले फ़ोल्डर:")));
    }
    if (ui->theme_label) {
        ui->theme_label->setText(StormLangStorm11(
            QStringLiteral("Тема оформления:"),
            QStringLiteral("Theme:"),
            QStringLiteral("Design:"),
            QStringLiteral("Thème :"),
            QStringLiteral("主题:"),
            QStringLiteral("테마:"),
            QStringLiteral("テーマ:"),
            QStringLiteral("Tema:"),
            QStringLiteral("Tema:"),
            QStringLiteral("Tema:"),
            QStringLiteral("थीम:")));
    }

    if (ui->accent_label) {
        ui->accent_label->setText(StormLangStorm11(
            QStringLiteral("Цвет акцента:"),
            QStringLiteral("Accent Color:"),
            QStringLiteral("Akzentfarbe:"),
            QStringLiteral("Couleur d'accentuation:"),
            QStringLiteral("主题强调色:"),
            QStringLiteral("강조 색상:"),
            QStringLiteral("アクセントカラー:"),
            QStringLiteral("Color de énfasis:"),
            QStringLiteral("Colore di accento:"),
            QStringLiteral("Cor de destaque:"),
            QStringLiteral("एक्सेंट रंग:")));
    }

    if (ui->font_label) {
        ui->font_label->setText(StormLangStorm11(
            QStringLiteral("Шрифт интерфейса:"),
            QStringLiteral("Interface Font:"),
            QStringLiteral("Oberflächenschriftart:"),
            QStringLiteral("Police d'interface:"),
            QStringLiteral("界面字体:"),
            QStringLiteral("인터페이스 글꼴:"),
            QStringLiteral("インターフェースフォント:"),
            QStringLiteral("Fuente de la interfaz:"),
            QStringLiteral("Carattere dell'interfaccia:"),
            QStringLiteral("Fonte da interface:"),
            QStringLiteral("इंटरफ़ेस फ़ॉन्ट:")));
    }
    if (m_icon_pack_label) {
        m_icon_pack_label->setText(StormLangStorm11(
            QStringLiteral("Набор иконок:"),
            QStringLiteral("Icon pack:"),
            QStringLiteral("Symbolpaket:"),
            QStringLiteral("Pack d'icônes :"),
            QStringLiteral("图标包:"),
            QStringLiteral("아이콘 팩:"),
            QStringLiteral("アイコンパック:"),
            QStringLiteral("Paquete de iconos:"),
            QStringLiteral("Pacchetto icone:"),
            QStringLiteral("Pacote de ícones:"),
            QStringLiteral("आइकन पैक:")));
    }
    if (m_icon_pack_combobox && m_icon_pack_combobox->count() >= 10) {
        m_icon_pack_combobox->setItemText(0, StormLangStorm11(
            QStringLiteral("1. Точеная 3D-Миниатюра HD"), QStringLiteral("1. Sculpted Toy HD"),
            QStringLiteral("1. Geformte 3D-Miniatur HD"), QStringLiteral("1. Miniature 3D sculptée HD"),
            QStringLiteral("1. 精雕 3D 迷你手办 HD"), QStringLiteral("1. 스컬프티드 3D 미니어처 HD"),
            QStringLiteral("1. スカルプテッド3Dミニチュア HD"), QStringLiteral("1. Miniatura 3D esculpida HD"),
            QStringLiteral("1. Miniatura 3D scolpita HD"), QStringLiteral("1. Miniatura 3D esculpida HD"),
            QStringLiteral("1. तराशा हुआ 3D मिनिएचर HD")));
        m_icon_pack_combobox->setItemText(1, StormLangStorm11(
            QStringLiteral("2. Ультра-четкий Нео-3D Глянец"), QStringLiteral("2. Ultra Gloss 3D"),
            QStringLiteral("2. Ultra-Glanz Neo-3D"), QStringLiteral("2. Néo-3D ultra brillant"),
            QStringLiteral("2. 超清霓虹 3D 高光"), QStringLiteral("2. 울트라 글로스 네오 3D"),
            QStringLiteral("2. ウルトラグロス ネオ3D"), QStringLiteral("2. Ultra brillo Neo-3D"),
            QStringLiteral("2. Ultra lucido Neo-3D"), QStringLiteral("2. Ultra brilho Neo-3D"),
            QStringLiteral("2. अल्ट्रा ग्लॉस नियो-3D")));
        m_icon_pack_combobox->setItemText(2, StormLangStorm11(
            QStringLiteral("3. Ювелирная Эмаль и Хром"), QStringLiteral("3. Jewel Enamel and Chrome"),
            QStringLiteral("3. Juwelen-Emaille und Chrom"), QStringLiteral("3. Émail bijou et chrome"),
            QStringLiteral("3. 珠宝珐琅与铬合金"), QStringLiteral("3. 주얼 에나멜 및 크롬"),
            QStringLiteral("3. ジュエルエナメル＆クローム"), QStringLiteral("3. Esmalte joya y cromo"),
            QStringLiteral("3. Smalto gioiello e cromo"), QStringLiteral("3. Esmalte joia e cromo"),
            QStringLiteral("3. ज्वेल इनेमल और क्रोम")));
        m_icon_pack_combobox->setItemText(3, StormLangStorm11(
            QStringLiteral("4. Кристальный Гипер-Вектор 2.5D"), QStringLiteral("4. Hyper Vector 2.5D"),
            QStringLiteral("4. Kristall Hyper-Vektor 2.5D"), QStringLiteral("4. Hyper-vecteur cristal 2.5D"),
            QStringLiteral("4. 晶体超矢量 2.5D"), QStringLiteral("4. 하이퍼 벡터 2.5D"),
            QStringLiteral("4. ハイパーベクター 2.5D"), QStringLiteral("4. Hipervector cristal 2.5D"),
            QStringLiteral("4. Iper-vettore cristallo 2.5D"), QStringLiteral("4. Hipervetor cristal 2.5D"),
            QStringLiteral("4. क्रिस्टल हाइपर-वेक्टर 2.5D")));
        m_icon_pack_combobox->setItemText(4, StormLangStorm11(
            QStringLiteral("5. Нео-Поп Цел-Шейдинг 3D"), QStringLiteral("5. Studio Cel Vivid 3D"),
            QStringLiteral("5. Neo-Pop Cel-Shading 3D"), QStringLiteral("5. Cel-Shading Néo-Pop 3D"),
            QStringLiteral("5. 波普卡通渲染 3D"), QStringLiteral("5. 스튜디오 셀 비비드 3D"),
            QStringLiteral("5. スタジオセル 3D"), QStringLiteral("5. Studio Cel Vivid 3D"),
            QStringLiteral("5. Studio Cel Vivid 3D"), QStringLiteral("5. Studio Cel Vivid 3D"),
            QStringLiteral("5. स्टूडियो सेल विविड 3D")));
        m_icon_pack_combobox->setItemText(5, StormLangStorm11(
            QStringLiteral("6. Анодированный Титан и Неон"), QStringLiteral("6. Anodized Neon Precision"),
            QStringLiteral("6. Eloxiertes Titan und Neon"), QStringLiteral("6. Titane anodisé et néon"),
            QStringLiteral("6. 阳极氧化钛与霓虹"), QStringLiteral("6. 아노다이즈드 티타늄 네온"),
            QStringLiteral("6. アルマイトチタン＆ネオン"), QStringLiteral("6. Titanio anodizado y neón"),
            QStringLiteral("6. Titanio anodizzato e neon"), QStringLiteral("6. Titânio anodizado e néon"),
            QStringLiteral("6. एनोडाइज्ड टाइटेनियम और नियॉन")));
        m_icon_pack_combobox->setItemText(6, StormLangStorm11(
            QStringLiteral("7. Оптический Кристалл"), QStringLiteral("7. Crisp Optical Glass"),
            QStringLiteral("7. Optischer Kristall"), QStringLiteral("7. Cristal optique"),
            QStringLiteral("7. 光学水晶玻璃"), QStringLiteral("7. 옵티컬 크리스탈 글라스"),
            QStringLiteral("7. オプティカルグラス"), QStringLiteral("7. Cristal óptico"),
            QStringLiteral("7. Cristallo ottico"), QStringLiteral("7. Cristal óptico"),
            QStringLiteral("7. ऑप्टिकल क्रिस्टल ग्लास")));
        m_icon_pack_combobox->setItemText(7, StormLangStorm11(
            QStringLiteral("8. Глазурованная 3D-Керамика HD"), QStringLiteral("8. Vivid Porcelain 3D HD"),
            QStringLiteral("8. Glasierte 3D-Keramik HD"), QStringLiteral("8. Céramique 3D vernissée HD"),
            QStringLiteral("8. 釉面 3D 陶瓷 HD"), QStringLiteral("8. 비비드 포슬린 3D HD"),
            QStringLiteral("8. 磁器3Dセラミック HD"), QStringLiteral("8. Porcelana 3D vívida HD"),
            QStringLiteral("8. Porcellana 3D vivida HD"), QStringLiteral("8. Porcelana 3D vívida HD"),
            QStringLiteral("8. विविड पोर्सिलेन 3D HD")));
        m_icon_pack_combobox->setItemText(8, StormLangStorm11(
            QStringLiteral("9. Премиум Иллюстрация"), QStringLiteral("9. Premium Ink Vivid"),
            QStringLiteral("9. Premium-Illustration"), QStringLiteral("9. Illustration Premium"),
            QStringLiteral("9. 高级墨线插画"), QStringLiteral("9. 프리미엄 잉크 일러스트"),
            QStringLiteral("9. プレミアムインクイラスト"), QStringLiteral("9. Ilustración Premium"),
            QStringLiteral("9. Illustrazione Premium"), QStringLiteral("9. Ilustração Premium"),
            QStringLiteral("9. प्रीमियम इंक चित्रण")));
        m_icon_pack_combobox->setItemText(9, StormLangStorm11(
            QStringLiteral("10. Кибер-Золото и Электро"), QStringLiteral("10. Luxe Electro 3D"),
            QStringLiteral("10. Cyber-Gold und Elektro"), QStringLiteral("10. Cyber-Or et Électro"),
            QStringLiteral("10. 赛博金与电光"), QStringLiteral("10. 럭스 일렉트로 3D"),
            QStringLiteral("10. サイバーゴールド＆エレクトロ"), QStringLiteral("10. Ciber-Oro y Electro"),
            QStringLiteral("10. Cyber-Oro ed Electro"), QStringLiteral("10. Ciber-Ouro e Eletro"),
            QStringLiteral("10. साइबर-गोल्ड और इलेक्ट्रो")));
    }

    auto get_translated_accent = [](std::string_view name) -> QString {
        if (name == "Violet") return StormLangStorm11(QStringLiteral("Фиолетовый"), QStringLiteral("Violet"), QStringLiteral("Violett"), QStringLiteral("Violet"), QStringLiteral("紫罗兰"), QStringLiteral("바이올렛"), QStringLiteral("バイオレット"), QStringLiteral("Violeta"), QStringLiteral("Viola"), QStringLiteral("Violeta"), QStringLiteral("बैंगनी"));
        if (name == "Cyan") return StormLangStorm11(QStringLiteral("Голубой (Циан)"), QStringLiteral("Cyan"), QStringLiteral("Cyan"), QStringLiteral("Cyan"), QStringLiteral("青色 (青蓝)"), QStringLiteral("시안"), QStringLiteral("シアン"), QStringLiteral("Cian"), QStringLiteral("Ciano"), QStringLiteral("Ciano"), QStringLiteral("स्यान"));
        if (name == "Electric Blue") return StormLangStorm11(QStringLiteral("Синий (Электрик)"), QStringLiteral("Electric Blue"), QStringLiteral("Elektro-Blau"), QStringLiteral("Bleu électrique"), QStringLiteral("电光蓝"), QStringLiteral("일렉트릭 블루"), QStringLiteral("エレクトリックブルー"), QStringLiteral("Azul eléctrico"), QStringLiteral("Blu elettrico"), QStringLiteral("Azul elétrico"), QStringLiteral("इलेक्ट्रिक ब्लू"));
        if (name == "Royal Indigo") return StormLangStorm11(QStringLiteral("Королевский индиго"), QStringLiteral("Royal Indigo"), QStringLiteral("Königsindigo"), QStringLiteral("Indigo royal"), QStringLiteral("皇家靛蓝"), QStringLiteral("로열 인디고"), QStringLiteral("ロイヤルインディゴ"), QStringLiteral("Índigo real"), QStringLiteral("Indaco reale"), QStringLiteral("Índigo real"), QStringLiteral("रॉयल इंडिगो"));
        if (name == "Teal Mint") return StormLangStorm11(QStringLiteral("Мятный бирюзовый"), QStringLiteral("Teal Mint"), QStringLiteral("Mint-Blaugrün"), QStringLiteral("Menthe sarcelle"), QStringLiteral("薄荷青"), QStringLiteral("민트 틸"), QStringLiteral("ミントティール"), QStringLiteral("Menta azulada"), QStringLiteral("Verde acqua menta"), QStringLiteral("Menta cerceta"), QStringLiteral("टीला मिंट"));
        if (name == "Emerald Green") return StormLangStorm11(QStringLiteral("Изумрудный"), QStringLiteral("Emerald Green"), QStringLiteral("Smaragdgrün"), QStringLiteral("Vert émeraude"), QStringLiteral("翡翠绿"), QStringLiteral("에메랄드 그린"), QStringLiteral("エメラルドグリーン"), QStringLiteral("Verde esmeralda"), QStringLiteral("Verde smeraldo"), QStringLiteral("Verde esmeralda"), QStringLiteral("पन्ना हरा"));
        if (name == "Neon Lime") return StormLangStorm11(QStringLiteral("Неоновый лайм"), QStringLiteral("Neon Lime"), QStringLiteral("Neon-Limette"), QStringLiteral("Lime néon"), QStringLiteral("荧光酸橙"), QStringLiteral("네온 라임"), QStringLiteral("ネオンライム"), QStringLiteral("Lima neón"), QStringLiteral("Lime neon"), QStringLiteral("Limão neon"), QStringLiteral("नियॉन लाइम"));
        if (name == "Amber Gold") return StormLangStorm11(QStringLiteral("Янтарный"), QStringLiteral("Amber Gold"), QStringLiteral("Bernsteingold"), QStringLiteral("Or ambré"), QStringLiteral("琥珀金"), QStringLiteral("앰버 골드"), QStringLiteral("アンバーゴールド"), QStringLiteral("Ámbar dorado"), QStringLiteral("Oro ambra"), QStringLiteral("Âmbar dourado"), QStringLiteral("एम्बर गोल्ड"));
        if (name == "Solar Orange") return StormLangStorm11(QStringLiteral("Солнечный оранжевый"), QStringLiteral("Solar Orange"), QStringLiteral("Sonniges Orange"), QStringLiteral("Orange solaire"), QStringLiteral("炫阳橙"), QStringLiteral("솔라 오렌지"), QStringLiteral("ソーラーオレンジ"), QStringLiteral("Naranja solar"), QStringLiteral("Arancione solare"), QStringLiteral("Laranja solar"), QStringLiteral("सौर नारंगी"));
        if (name == "Crimson Red") return StormLangStorm11(QStringLiteral("Алый"), QStringLiteral("Crimson Red"), QStringLiteral("Karmesinrot"), QStringLiteral("Rouge cramoisi"), QStringLiteral("绯红"), QStringLiteral("크림슨 레드"), QStringLiteral("クリムゾンレッド"), QStringLiteral("Rojo carmesí"), QStringLiteral("Rosso cremisi"), QStringLiteral("Vermelho carmesim"), QStringLiteral("गहरा लाल (क्रिमसन)"));
        if (name == "Rose Pink") return StormLangStorm11(QStringLiteral("Розовый"), QStringLiteral("Rose Pink"), QStringLiteral("Rosenrosa"), QStringLiteral("Rose"), QStringLiteral("玫瑰粉"), QStringLiteral("로즈 핑크"), QStringLiteral("ローズピンク"), QStringLiteral("Rosa"), QStringLiteral("Rosa confetto"), QStringLiteral("Rosa"), QStringLiteral("गुलाबी"));
        if (name == "Magenta Fuchsia") return StormLangStorm11(QStringLiteral("Пурпурный (Фуксия)"), QStringLiteral("Magenta Fuchsia"), QStringLiteral("Magenta Fuchsie"), QStringLiteral("Magenta fuchsia"), QStringLiteral("洋红紫红"), QStringLiteral("마젠타 푹샤"), QStringLiteral("マゼンタフューシャ"), QStringLiteral("Magenta fucsia"), QStringLiteral("Magenta fucsia"), QStringLiteral("Magenta fúcsia"), QStringLiteral("मैजेंटा फुशिया"));
        if (name == "Platinum Silver") return StormLangStorm11(QStringLiteral("Платиновый серебряный"), QStringLiteral("Platinum Silver"), QStringLiteral("Platinsilber"), QStringLiteral("Argent platine"), QStringLiteral("铂金银"), QStringLiteral("플래티넘 실버"), QStringLiteral("プラチナシルバー"), QStringLiteral("Plata platino"), QStringLiteral("Argento platino"), QStringLiteral("Prata platina"), QStringLiteral("प्लैटिनम सिल्वर"));
        const QString qname = QString::fromUtf8(name.data(), static_cast<int>(name.size()));
        std::string lang = UISettings::values.language.GetValue();
        if (lang.empty()) lang = QLocale::system().name().toStdString();
        const QString tr_name = StormLookupMultiLang(qname, lang);
        return !tr_name.isEmpty() ? tr_name : qname;
    };

    for (int i = 0; i < ui->accent_combobox->count(); ++i) {
        const QString hex = ui->accent_combobox->itemData(i).toString();
        for (const auto& acc : UISettings::canonical_accents) {
            if (QString::fromUtf8(acc.hex) == hex) {
                ui->accent_combobox->setItemText(i, get_translated_accent(acc.name));
                break;
            }
        }
    }

    for (int i = 0; i < ui->folder_icon_size_combobox->count(); i++) {
        if (static_cast<size_t>(i) < default_folder_icon_sizes.size()) {
            ui->folder_icon_size_combobox->setItemText(
                i, GetTranslatedFolderIconSize(static_cast<size_t>(i)));
        }
    }

    InitializeRowComboBoxes();
    UpdateAppearancePreview();
}
void ConfigureUi::InitializeLanguageComboBox() {
    ui->language_combobox->addItem(tr("<System>"), QString{});
    ui->language_combobox->addItem(tr("English"), QStringLiteral("en"));

    // J-04: Expose only 100%-complete bundled Qt locales (and skip en.qm plural resource
    // so "English" is never duplicated and incomplete legacy translations stay hidden).
    static const QSet<QString> kSupportedCompleteLocales = {
        QStringLiteral("ar"),    QStringLiteral("be"),    QStringLiteral("bn"),
        QStringLiteral("de"),    QStringLiteral("es"),    QStringLiteral("fr"),
        QStringLiteral("hi_IN"), QStringLiteral("it"),    QStringLiteral("ja_JP"),
        QStringLiteral("ko_KR"), QStringLiteral("pt_BR"), QStringLiteral("pt_PT"),
        QStringLiteral("ru_RU"), QStringLiteral("uk"),    QStringLiteral("ur"),
        QStringLiteral("vi"),    QStringLiteral("zh_CN"),
    };

    QStringList locales;
    QDirIterator it(QStringLiteral(":/languages"), QDirIterator::NoIteratorFlags);
    while (it.hasNext()) {
        QString locale = it.next();
        locale.truncate(locale.lastIndexOf(QLatin1Char{'.'}));
        locale.remove(0, locale.lastIndexOf(QLatin1Char{'/'}) + 1);
        if (!kSupportedCompleteLocales.contains(locale)) {
            continue;
        }
        locales.push_back(locale);
    }
    locales.sort(Qt::CaseInsensitive);

    for (const QString& locale : locales) {
        const QLocale loc(locale);
        QString native = loc.nativeLanguageName();
        if (!native.isEmpty()) {
            native[0] = native[0].toUpper();
        }
        const QString eng = QLocale::languageToString(loc.language());
        QString label;
        if (!native.isEmpty() && native != eng) {
            label = QStringLiteral("%1 (%2)").arg(native, eng);
        } else if (!native.isEmpty()) {
            label = native;
        } else {
            const QString lang = QLocale::languageToString(loc.language());
            const QString country = QLocale::territoryToString(loc.territory());
            label = QStringLiteral("%1 (%2)").arg(lang, country);
        }
        if (locale == QStringLiteral("pt_BR")) {
            label = QStringLiteral("Português (Brasil)");
        } else if (locale == QStringLiteral("pt_PT")) {
            label = QStringLiteral("Português (Portugal)");
        } else if (locale == QStringLiteral("be")) {
            label = QStringLiteral("Беларуская");
        } else if (locale == QStringLiteral("uk")) {
            label = QStringLiteral("Українська");
        } else if (locale == QStringLiteral("vi")) {
            label = QStringLiteral("Tiếng Việt");
        } else if (locale == QStringLiteral("ur")) {
            label = QStringLiteral("اردو");
        } else if (locale == QStringLiteral("ar")) {
            label = QStringLiteral("العربية");
        } else if (locale == QStringLiteral("bn")) {
            label = QStringLiteral("বাংলা");
        }
        ui->language_combobox->addItem(label, locale);
    }

    // Unlike other configuration changes, interface language changes need to be reflected on the
    // interface immediately. This is done by passing a signal to the main window, and then
    // retranslating when passing back.
    connect(ui->language_combobox, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &ConfigureUi::OnLanguageChanged);
}

void ConfigureUi::InitializeIconSizeComboBox() {
    for (size_t i = 0; i < default_folder_icon_sizes.size(); i++) {
        const auto size = default_folder_icon_sizes[i].first;
        ui->folder_icon_size_combobox->addItem(GetTranslatedFolderIconSize(i), size);
    }
}

void ConfigureUi::InitializeRowComboBoxes() {
    UpdateFirstRowComboBox(true);
    UpdateSecondRowComboBox(true);
}

void ConfigureUi::UpdateFirstRowComboBox(bool init) {
    const int currentIndex =
        init ? UISettings::values.row_1_text_id.GetValue()
             : ui->row_1_text_combobox->findData(ui->row_1_text_combobox->currentData());

    ui->row_1_text_combobox->clear();

    for (std::size_t i = 0; i < row_text_names.size(); i++) {
        const QString row_text_name = GetTranslatedRowTextName(i);
        ui->row_1_text_combobox->addItem(row_text_name, QVariant::fromValue(i));
    }

    ui->row_1_text_combobox->setCurrentIndex(ui->row_1_text_combobox->findData(currentIndex));

    ui->row_1_text_combobox->removeItem(4); // None
    ui->row_1_text_combobox->removeItem(
        ui->row_1_text_combobox->findData(ui->row_2_text_combobox->currentData()));
}

void ConfigureUi::UpdateSecondRowComboBox(bool init) {
    const int currentIndex =
        init ? UISettings::values.row_2_text_id.GetValue()
             : ui->row_2_text_combobox->findData(ui->row_2_text_combobox->currentData());

    ui->row_2_text_combobox->clear();

    for (std::size_t i = 0; i < row_text_names.size(); ++i) {
        const QString row_text_name = GetTranslatedRowTextName(i);
        ui->row_2_text_combobox->addItem(row_text_name, QVariant::fromValue(i));
    }

    ui->row_2_text_combobox->setCurrentIndex(ui->row_2_text_combobox->findData(currentIndex));

    ui->row_2_text_combobox->removeItem(
        ui->row_2_text_combobox->findData(ui->row_1_text_combobox->currentData()));
}

void ConfigureUi::OnLanguageChanged(int index) {
    if (index == -1)
        return;

    const QString locale = ui->language_combobox->itemData(index).toString();
    UISettings::values.language = locale.toStdString();
    StormEcosystemProfile::SaveCurrent();
    emit LanguageChanged(locale);
    UpdateAppearancePreview();
}
void ConfigureUi::OnDesignChanged(int index) {
    Q_UNUSED(index);
}
void ConfigureUi::OnThemeChanged(int index) {
    if (index < 0 || index >= ui->theme_combobox->count())
        return;

    const auto theme_name = ui->theme_combobox->itemData(index).toString();
    if (!theme_name.isEmpty() && theme_name.toStdString() != UISettings::values.theme) {
        UISettings::values.theme = theme_name.toStdString();
        StormEcosystemProfile::SaveCurrent();
        emit ThemeChanged(theme_name);
        UpdateAppearancePreview();
    }
}

void ConfigureUi::OnAccentChanged(int index) {
    if (index < 0 || index >= ui->accent_combobox->count())
        return;

    const auto acc_hex = ui->accent_combobox->itemData(index).toString();
    if (!acc_hex.isEmpty()) {
        UISettings::values.accent_color = acc_hex.toStdString();
        StormEcosystemProfile::SaveCurrent();
        emit AccentChanged(acc_hex);
        emit ThemeChanged(ui->theme_combobox->currentData().toString());
        UpdateAppearancePreview();
    }
}
void ConfigureUi::OnFontChanged(int index) {
    if (index < 0 || index >= ui->font_combobox->count()) {
        return;
    }
    const auto fnt_name = ui->font_combobox->itemData(index).toString();
    if (!fnt_name.isEmpty()) {
        UISettings::values.ui_font = fnt_name.toStdString();
        StormEcosystemProfile::SaveCurrent();
        emit FontChanged(fnt_name);
        UpdateAppearancePreview();
    }
}

void ConfigureUi::OnIconPackChanged(int index) {
    if (!m_icon_pack_combobox || index < 0 || index >= m_icon_pack_combobox->count()) {
        return;
    }
    const int raw_pack = m_icon_pack_combobox->itemData(index).toInt();
    const int pack = (raw_pack >= 0 && raw_pack <= 4) ? raw_pack : 1;
    if (UISettings::values.icon_pack.GetValue() != pack) {
        UISettings::values.icon_pack.SetValue(pack);
        StormIcons::ClearCache();
        StormEcosystemProfile::SaveCurrent();
        emit ThemeChanged(ui->theme_combobox->currentData().toString());
        UpdateAppearancePreview();
    }
}

void ConfigureUi::BuildAppearancePreview() {
    if (!ui || !ui->verticalLayout_2 || m_appearance_preview) {
        return;
    }
    m_appearance_preview = new QFrame(this);
    m_appearance_preview->setObjectName(QStringLiteral("appearancePreview"));
    auto* lay = new QVBoxLayout(m_appearance_preview);
    lay->setContentsMargins(12, 10, 12, 10);
    lay->setSpacing(6);

    m_preview_title = new QLabel(m_appearance_preview);
    m_preview_title->setProperty("hvFieldLabel", true);
    lay->addWidget(m_preview_title);

    m_preview_meta = new QLabel(m_appearance_preview);
    m_preview_meta->setWordWrap(true);
    lay->addWidget(m_preview_meta);

    auto* btn_row = new QHBoxLayout();
    btn_row->setContentsMargins(0, 2, 0, 0);
    btn_row->setSpacing(8);
    m_preview_primary_btn = new QPushButton(m_appearance_preview);
    m_preview_primary_btn->setEnabled(false);
    m_preview_emerald_btn = new QPushButton(m_appearance_preview);
    m_preview_emerald_btn->setEnabled(false);
    btn_row->addWidget(m_preview_primary_btn);
    btn_row->addWidget(m_preview_emerald_btn);
    btn_row->addStretch(1);
    lay->addLayout(btn_row);

    ui->verticalLayout_2->addWidget(m_appearance_preview);
}

void ConfigureUi::UpdateAppearancePreview() {
    if (!m_appearance_preview) {
        return;
    }
    const auto pal = StormTheme::GetThemePalette();
    const auto jewel = StormTheme::JewelButtonGradient(pal.accent);
    const QString theme_label = ui->theme_combobox ? ui->theme_combobox->currentText() : QStringLiteral("MIDNIGHT");
    const QString font_fam = StormDesign::ResolveActiveUiFontFamily();

    m_appearance_preview->setStyleSheet(QStringLiteral(
        "QFrame#appearancePreview {"
        "  background-color: %1; border-top: 1px solid %2; border-left: 1px solid %3;"
        "  border-right: 1px solid %4; border-bottom: 1px solid %5; border-radius: 8px;"
        "}")
        .arg(pal.card, pal.fTop, pal.fLeft, pal.fRight, pal.fBot));

    if (m_preview_title) {
        m_preview_title->setText(StormLang(
            QStringLiteral("Предпросмотр оформления - STORM PRISM"),
            QStringLiteral("Appearance preview - STORM PRISM")));
        m_preview_title->setStyleSheet(QStringLiteral(
            "color: %1; font-family: '%2', sans-serif; font-weight: 700; font-size: 9.5pt; border: none; background: transparent;")
            .arg(pal.textPrimary, font_fam));
    }
    if (m_preview_meta) {
        m_preview_meta->setText(StormLang(
            QStringLiteral("Тема: %1 | Акцент: %2 | Шрифт: %3").arg(theme_label, pal.accent, font_fam),
            QStringLiteral("Theme: %1 | Accent: %2 | Font: %3").arg(theme_label, pal.accent, font_fam)));
        m_preview_meta->setStyleSheet(QStringLiteral(
            "color: %1; font-family: '%2', sans-serif; font-size: 8.5pt; border: none; background: transparent;")
            .arg(pal.textSecondary, font_fam));
    }
    if (m_preview_primary_btn) {
        m_preview_primary_btn->setText(StormLang(QStringLiteral("Основное действие"), QStringLiteral("Primary Action")));
        m_preview_primary_btn->setStyleSheet(QStringLiteral(
            "QPushButton { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2);"
            " color: #FFFFFF; border: 1px solid rgba(255,255,255,0.22); border-radius: 6px;"
            " padding: 4px 12px; min-height: 28px; font-weight: 700; font-family: '%3', sans-serif; }")
            .arg(jewel.top, jewel.bot, font_fam));
    }
    if (m_preview_emerald_btn) {
        m_preview_emerald_btn->setText(StormLang(QStringLiteral("Готово к запуску"), QStringLiteral("Ready to Launch")));
        m_preview_emerald_btn->setStyleSheet(QStringLiteral(
            "QPushButton { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #047857, stop:1 #065f46);"
            " color: #FFFFFF; border: 1px solid rgba(255,255,255,0.22); border-radius: 6px;"
            " padding: 4px 12px; min-height: 28px; font-weight: 700; font-family: '%1', sans-serif; }")
            .arg(font_fam));
    }
}

void ConfigureUi::UpdateWidthText() {
    const u32 height = ScreenshotDimensionToInt(ui->screenshot_height->currentText());
    const u32 width = UISettings::CalculateWidth(height, ratio);
    if (height == 0) {
        const auto up_factor = GetUpFactor(resolution_setting);
        const u32 height_docked = Layout::ScreenDocked::Height * up_factor;
        const u32 width_docked = UISettings::CalculateWidth(height_docked, ratio);
        const u32 height_undocked = Layout::ScreenUndocked::Height * up_factor;
        const u32 width_undocked = UISettings::CalculateWidth(height_undocked, ratio);
        ui->screenshot_width->setText(tr("Auto (%1 x %2, %3 x %4)", "Screenshot width value")
                                          .arg(width_undocked)
                                          .arg(height_undocked)
                                          .arg(width_docked)
                                          .arg(height_docked));
    } else {
        ui->screenshot_width->setText(QStringLiteral("%1 x").arg(width));
    }
}

void ConfigureUi::UpdateScreenshotInfo(Settings::AspectRatio ratio_,
                                       Settings::ResolutionSetup resolution_setting_) {
    ratio = ratio_;
    resolution_setting = resolution_setting_;
    UpdateWidthText();
}
