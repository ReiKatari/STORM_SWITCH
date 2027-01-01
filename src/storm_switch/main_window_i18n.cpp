// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

// A-09: MainWindow implementation split out of main_window.cpp (i18n).
// Shared includes and helpers live in main_window_internal.h.

#include "storm_switch/main_window_internal.h"

#include <atomic>
#include <shared_mutex>
#include <unordered_map>
#include "storm_switch/common/storm_i18n_dict.h"


// A-08: translation lookups are memoized. Every tr() call went through the fallback translator
// below (settings string copy, QLocale::system(), dictionary probes and up to 12 extra QTranslator
// probes), and StormLookupMultiLang probed 14 Qt contexts per string. Results depend only on the
// language and the loaded .qm file, so they are cached and the caches are dropped whenever
// LoadTranslation() reloads translations (generation counter) or the language setting changes.
static std::atomic<u64> g_storm_translation_generation{1};

// Effective UI language: the configured one, or the system locale when it is empty.
static std::string StormEffectiveLanguage(const std::string& configured) {
    if (!configured.empty()) {
        return configured;
    }
    static const std::string system_language = QLocale::system().name().toStdString();
    return system_language;
}

static QString StormLookupMultiLangUncached(const QString& en_key, const std::string& lang) {
    const QString direct = StormI18n::LookupMultiLang(en_key, lang);
    if (!direct.isEmpty()) {
        return direct;
    }
    if (lang.rfind("en", 0) == 0 || en_key.isEmpty()) {
        return {};
    }
    const QByteArray utf8 = en_key.toUtf8();
    static constexpr const char* kQtContexts[] = {
        "MainWindow", "ConfigurationShared", "QObject", "ConfigureDialog",
        "ConfigureGeneral", "ConfigureSystem", "ConfigureGraphics",
        "ConfigureGraphicsAdvanced", "ConfigureUi", "ConfigureAudio",
        "ConfigureInput", "ConfigureInputPlayer", "ConfigureWeb", "Gamelist",
    };
    for (const char* ctx : kQtContexts) {
        const QString tr_val = QCoreApplication::translate(ctx, utf8.constData());
        if (!tr_val.isEmpty() && tr_val != en_key) {
            return tr_val;
        }
    }
    return {};
}

QString StormLookupMultiLang(const QString& en_key, const std::string& lang) {
    struct Cache {
        std::shared_mutex mutex;
        u64 generation{0};
        std::unordered_map<std::string, QString> entries;
    };
    static Cache cache;
    constexpr size_t MaxEntries = 32768;

    const u64 generation = g_storm_translation_generation.load(std::memory_order_acquire);
    std::string key = lang;
    key.push_back('\x1f');
    key.append(en_key.toUtf8().constData());
    {
        std::shared_lock lock{cache.mutex};
        if (cache.generation == generation) {
            if (const auto it = cache.entries.find(key); it != cache.entries.end()) {
                return it->second;
            }
        }
    }
    QString result = StormLookupMultiLangUncached(en_key, lang);
    {
        std::unique_lock lock{cache.mutex};
        if (cache.generation != generation) {
            cache.entries.clear();
            cache.generation = generation;
        }
        if (cache.entries.size() < MaxEntries) {
            cache.entries.emplace(std::move(key), result);
        }
    }
    return result;
}

namespace {
class StormFallbackTranslator final : public QTranslator {
public:
    explicit StormFallbackTranslator(QTranslator* base_translator, QObject* parent = nullptr)
        : QTranslator(parent), base(base_translator) {}

    QString translate(const char* context, const char* sourceText,
                      const char* disambiguation = nullptr, int n = -1) const override {
        if (!sourceText || sourceText[0] == '\0') {
            return {};
        }
        // A-08: memoized. The cache is keyed by context, source, disambiguation and plural
        // number, and is dropped when the language setting or the loaded translations change.
        const std::string& configured_language = UISettings::values.language.GetValue();
        const u64 generation = g_storm_translation_generation.load(std::memory_order_acquire);

        std::string key;
        key.reserve(64);
        key.append(context ? context : "");
        key.push_back('\x1f');
        key.append(sourceText);
        key.push_back('\x1f');
        key.append(disambiguation ? disambiguation : "");
        key.push_back('\x1f');
        key.append(std::to_string(n));

        {
            std::shared_lock lock{cache_mutex};
            if (cache_generation == generation && cache_language == configured_language) {
                if (const auto it = cache.find(key); it != cache.end()) {
                    return it->second;
                }
            }
        }

        QString result = TranslateUncached(context, sourceText, disambiguation, n,
                                           StormEffectiveLanguage(configured_language));

        {
            std::unique_lock lock{cache_mutex};
            if (cache_generation != generation || cache_language != configured_language) {
                cache.clear();
                cache_generation = generation;
                cache_language = configured_language;
            }
            if (cache.size() < MaxCacheEntries) {
                cache.emplace(std::move(key), result);
            }
        }
        return result;

    }


    void SetBase(QTranslator* next_base) {
        std::unique_lock lock{base_mutex};
        base = next_base;
    }

    // Original lookup chain for plain text (no HTML markup).
    QString TranslatePlainUncached(const char* context, const char* sourceText,
                                   const char* disambiguation, int n,
                                   const std::string& lang) const {
        if (!sourceText || sourceText[0] == '\0') {
            return {};
        }
        const bool is_ru = lang.rfind("ru", 0) == 0;
        const bool is_en = lang.rfind("en", 0) == 0;
        const std::string_view src_sv(sourceText);

        if (is_ru) {
            const QString ru_trans = StormI18n::LookupEnToRu(src_sv);
            if (!ru_trans.isEmpty()) {
                return ru_trans;
            }
            std::shared_lock base_lock{base_mutex};
            return base ? base->translate(context, sourceText, disambiguation, n) : QString();
        }

        if (const char* en_src = StormI18n::LookupRuToEn(src_sv)) {
            if (is_en) {
                return QString::fromUtf8(en_src);
            }
            const QString ml = StormI18n::LookupMultiLangSv(en_src, lang);
            if (!ml.isEmpty()) {
                return ml;
            }
            std::shared_lock base_lock{base_mutex};
            if (base && !base->isEmpty()) {
                static constexpr const char* kFallbackContexts[] = {
                    nullptr, "MainWindow", "ConfigurationShared", "ConfigureGeneral",
                    "ConfigureSystem", "ConfigureGraphics", "ConfigureGraphicsAdvanced",
                    "ConfigureAudio", "ConfigureCpu", "ConfigureUi", "ConfigureInputPlayer",
                    "QObject"
                };
                for (const char* ctx : kFallbackContexts) {
                    const char* use_ctx = ctx ? ctx : context;
                    if (!use_ctx) continue;
                    QString translated = base->translate(use_ctx, en_src, disambiguation, n);
                    if (!translated.isEmpty()) {
                        return translated;
                    }
                }
            }
            return QString::fromUtf8(en_src);
        }

        if (!is_en) {
            {
                std::shared_lock base_lock{base_mutex};
                if (base && !base->isEmpty() && context) {
                    QString direct = base->translate(context, sourceText, disambiguation, n);
                    if (!direct.isEmpty()) {
                        return direct;
                    }
                }
            }
            const QString ml = StormI18n::LookupMultiLangSv(src_sv, lang);
            if (!ml.isEmpty()) {
                return ml;
            }
        }
        return {};
    }

    // L-08: Plain-text lookup first, with automatic tag-preserving HTML segment translation
    // so dictionary keys never depend on rich-text markup or inline CSS attributes.
    QString TranslateUncached(const char* context, const char* sourceText,
                              const char* disambiguation, int n, const std::string& lang) const {
        if (!sourceText || sourceText[0] == '\0') {
            return {};
        }
        const QString direct = TranslatePlainUncached(context, sourceText, disambiguation, n, lang);
        if (!direct.isEmpty()) {
            return direct;
        }
        const std::string_view src_sv(sourceText);
        if (src_sv.find('<') != std::string_view::npos &&
            src_sv.find('>') != std::string_view::npos) {
            auto translated_html = StormI18n::TranslateRichTextUtf8(
                src_sv, [&](std::string_view segment) -> std::optional<std::string> {
                    const std::string seg_buf(segment);
                    const QString seg_tr =
                        TranslatePlainUncached(context, seg_buf.c_str(), disambiguation, n, lang);
                    if (seg_tr.isEmpty()) {
                        return std::nullopt;
                    }
                    const QByteArray utf8 = seg_tr.toUtf8();
                    return std::string(utf8.constData(), static_cast<std::size_t>(utf8.size()));
                });
            if (translated_html) {
                return QString::fromUtf8(translated_html->data(),
                                         static_cast<qsizetype>(translated_html->size()));
            }
        }
        return {};
    }

private:
    static constexpr size_t MaxCacheEntries = 65536;
    mutable std::shared_mutex cache_mutex;
    mutable u64 cache_generation{0};
    mutable std::string cache_language;
    mutable std::unordered_map<std::string, QString> cache;
    mutable std::shared_mutex base_mutex;
    QTranslator* base{};
};

StormFallbackTranslator* g_fallback_translator = nullptr;
} // namespace

void StormDetachFallbackTranslator(QTranslator* base_translator) {
    if (qApp) {
        if (g_fallback_translator) {
            qApp->removeTranslator(g_fallback_translator);
        }
        if (base_translator) {
            qApp->removeTranslator(base_translator);
        }
    }
    if (g_fallback_translator) {
        g_fallback_translator->SetBase(nullptr);
    }
    g_storm_translation_generation.fetch_add(1, std::memory_order_acq_rel);
}

void MainWindow::LoadTranslation() {
    if (!g_fallback_translator) {
        g_fallback_translator = new StormFallbackTranslator(&translator, qApp);
    } else {
        g_fallback_translator->SetBase(&translator);
    }
    qApp->removeTranslator(g_fallback_translator);
    qApp->removeTranslator(&translator);
    // A-08: translations are about to be reloaded, drop every memoized lookup.
    g_storm_translation_generation.fetch_add(1, std::memory_order_acq_rel);

    bool loaded = false;
    const std::string lang_val = UISettings::values.language.GetValue();

    if (lang_val.empty()) {
        // If the selected language is empty, use system locale
        loaded = translator.load(QLocale(), {}, {}, QStringLiteral(":/languages/"));
    } else if (lang_val != "en") {
        const QString lang_qstr = QString::fromStdString(lang_val);
        loaded = translator.load(lang_qstr, QStringLiteral(":/languages/"));
        if (!loaded) {
            if (lang_val == "ru") {
                loaded = translator.load(QStringLiteral("ru_RU"), QStringLiteral(":/languages/"));
            } else if (lang_val == "ja") {
                loaded = translator.load(QStringLiteral("ja_JP"), QStringLiteral(":/languages/"));
            } else if (lang_val == "ko") {
                loaded = translator.load(QStringLiteral("ko_KR"), QStringLiteral(":/languages/"));
            } else if (lang_val == "zh") {
                loaded = translator.load(QStringLiteral("zh_CN"), QStringLiteral(":/languages/"));
            } else if (lang_val == "pt") {
                loaded = translator.load(QStringLiteral("pt_BR"), QStringLiteral(":/languages/"));
            } else if (lang_val == "hi") {
                loaded = translator.load(QStringLiteral("hi_IN"), QStringLiteral(":/languages/"));
            } else if (lang_val == "tr") {
                loaded = translator.load(QStringLiteral("tr_TR"), QStringLiteral(":/languages/"));
            } else if (lang_val.rfind("ar", 0) == 0) {
                loaded = translator.load(QStringLiteral("ar"), QStringLiteral(":/languages/"));
            } else if (lang_val.rfind("be", 0) == 0) {
                loaded = translator.load(QStringLiteral("be"), QStringLiteral(":/languages/"));
            } else if (lang_val.rfind("bn", 0) == 0) {
                loaded = translator.load(QStringLiteral("bn"), QStringLiteral(":/languages/"));
            } else if (lang_val.rfind("uk", 0) == 0) {
                loaded = translator.load(QStringLiteral("uk"), QStringLiteral(":/languages/"));
            } else if (lang_val.rfind("ur", 0) == 0) {
                loaded = translator.load(QStringLiteral("ur"), QStringLiteral(":/languages/"));
            } else if (lang_val.rfind("vi", 0) == 0) {
                loaded = translator.load(QStringLiteral("vi"), QStringLiteral(":/languages/"));
            }
        }
        if (!loaded) {
            loaded = translator.load(QLocale(lang_qstr), {}, {}, QStringLiteral(":/languages/"));
        }
    }

    if (loaded) {
        qApp->installTranslator(&translator);
    }
    // Install fallback translator first/topmost so Russian source strings are translated in non-RU locales
    qApp->installTranslator(g_fallback_translator);

    // Apply RTL layout direction automatically for Arabic (ar) and Urdu (ur)
    const std::string eff_lang = StormEffectiveLanguage(lang_val);
    const bool is_rtl = (eff_lang.rfind("ar", 0) == 0 || eff_lang.rfind("ur", 0) == 0);
    qApp->setLayoutDirection(is_rtl ? Qt::RightToLeft : Qt::LeftToRight);
}

void MainWindow::OnLanguageChanged(const QString& locale) {
    qApp->removeTranslator(&translator);

    UISettings::values.language = locale.toStdString();
    LoadTranslation();

    if (game_size_actions) {
        QList<QAction*> actions = game_size_actions->actions();
        for (size_t i = 0; i < default_game_icon_sizes.size() && i < static_cast<size_t>(actions.size()); i++) {
            if (actions.at(static_cast<int>(i))) {
                actions.at(static_cast<int>(i))->setText(GetTranslatedGameIconSize(i));
            }
        }
    }

    ui->retranslateUi(this);

    // Explicitly retranslate menus and actions across all 6 core languages with StormLang
    if (ui->menuOpen_Eden_Folders) {
        ui->menuOpen_Eden_Folders->setTitle(StormLang(
            QStringLiteral("Открыть папки STORM SWITCH"),
            QStringLiteral("Open STORM SWITCH Folders"),
            QStringLiteral("STORM SWITCH-Ordner öffnen"),
            QStringLiteral("Ouvrir les dossiers STORM SWITCH"),
            QStringLiteral("打开 STORM SWITCH 文件夹"),
            QStringLiteral("STORM SWITCH フォルダーを開く")
        ));
    }
    if (ui->action_Root_Data_Folder) {
        ui->action_Root_Data_Folder->setText(StormLang(
            QStringLiteral("Корневая папка"),
            QStringLiteral("Root Folder"),
            QStringLiteral("Stammordner"),
            QStringLiteral("Dossier racine"),
            QStringLiteral("根文件夹"),
            QStringLiteral("ルートフォルダー")
        ));
    }
    if (ui->action_NAND_Folder) {
        ui->action_NAND_Folder->setText(StormLang(
            QStringLiteral("Каталог NAND"),
            QStringLiteral("NAND Directory"),
            QStringLiteral("NAND-Verzeichnis"),
            QStringLiteral("Répertoire NAND"),
            QStringLiteral("NAND 目录"),
            QStringLiteral("NAND ディレクトリ")
        ));
    }
    if (ui->action_SDMC_Folder) {
        ui->action_SDMC_Folder->setText(StormLang(
            QStringLiteral("Каталог SDMC"),
            QStringLiteral("SDMC Directory"),
            QStringLiteral("SDMC-Verzeichnis"),
            QStringLiteral("Répertoire SDMC"),
            QStringLiteral("SDMC 目录"),
            QStringLiteral("SDMC ディレクトリ")
        ));
    }
    if (ui->action_Mod_Folder) {
        ui->action_Mod_Folder->setText(StormLang(
            QStringLiteral("Папка модов"),
            QStringLiteral("Load (Mods) Directory"),
            QStringLiteral("Mod-Verzeichnis laden"),
            QStringLiteral("Répertoire des mods"),
            QStringLiteral("模组 (Mods) 目录"),
            QStringLiteral("Mod ディレクトリ")
        ));
    }
    if (ui->action_Log_Folder) {
        ui->action_Log_Folder->setText(StormLang(
            QStringLiteral("Папка журнала"),
            QStringLiteral("Log Directory"),
            QStringLiteral("Protokollverzeichnis"),
            QStringLiteral("Répertoire des journaux"),
            QStringLiteral("日志目录"),
            QStringLiteral("ログディレクトリ")
        ));
    }
    if (ui->action_Install_File_NAND) {
        ui->action_Install_File_NAND->setText(StormLang(
            QStringLiteral("Установить файлы в NAND..."),
            QStringLiteral("Install Files to NAND..."),
            QStringLiteral("Dateien in NAND installieren..."),
            QStringLiteral("Installer les fichiers dans la NAND..."),
            QStringLiteral("安装文件到 NAND..."),
            QStringLiteral("NAND にファイルをインストール...")
        ));
    }
    if (quick_save_action) {
        quick_save_action->setText(StormLang(
            QStringLiteral("Быстрое сохранение (Слот 1)"),
            QStringLiteral("Quick Save (Slot 1)"),
            QStringLiteral("Schnellspeichern (Slot 1)"),
            QStringLiteral("Sauvegarde rapide (Emplacement 1)"),
            QStringLiteral("快速保存 (槽位 1)"),
            QStringLiteral("クイックセーブ (スロット 1)")
        ));
    }
    if (quick_load_action) {
        quick_load_action->setText(StormLang(
            QStringLiteral("Быстрая загрузка (Слот 1)"),
            QStringLiteral("Quick Load (Slot 1)"),
            QStringLiteral("Schnellladen (Slot 1)"),
            QStringLiteral("Chargement rapide (Emplacement 1)"),
            QStringLiteral("快速读取 (槽位 1)"),
            QStringLiteral("クイックロード (スロット 1)")
        ));
    }
    if (save_state_slots_menu) {
        save_state_slots_menu->setTitle(StormLang(
            QStringLiteral("Сохранить состояние в слот"),
            QStringLiteral("Save State to Slot"),
            QStringLiteral("Status in Slot speichern"),
            QStringLiteral("Sauvegarder l'état dans l'emplacement"),
            QStringLiteral("保存状态到槽位"),
            QStringLiteral("スロットにステートを保存")
        ));
    }
    if (load_state_slots_menu) {
        load_state_slots_menu->setTitle(StormLang(
            QStringLiteral("Загрузить состояние из слота"),
            QStringLiteral("Load State from Slot"),
            QStringLiteral("Status aus Slot laden"),
            QStringLiteral("Charger l'état depuis l'emplacement"),
            QStringLiteral("从槽位读取状态"),
            QStringLiteral("スロットからステートをロード")
        ));
    }
    if (save_state_manager_action) {
        save_state_manager_action->setText(StormLang(
            QStringLiteral("Менеджер быстрых сохранений..."),
            QStringLiteral("Save State Manager..."),
            QStringLiteral("Schnellspeicher-Manager..."),
            QStringLiteral("Gestionnaire de sauvegardes rapides..."),
            QStringLiteral("快速保存管理器..."),
            QStringLiteral("クイックセーブマネージャー...")
        ));
    }
    RefreshSaveStateMenus();
    if (ui->action_Amiibo_Online_Database) {
        ui->action_Amiibo_Online_Database->setText(StormLang(
            QStringLiteral("Онлайн-база Amiibo..."),
            QStringLiteral("Online Amiibo Database..."),
            QStringLiteral("Online-Amiibo-Datenbank..."),
            QStringLiteral("Base de données Amiibo en ligne..."),
            QStringLiteral("在线 Amiibo 数据库..."),
            QStringLiteral("オンライン Amiibo データベース...")
        ));
    }
    if (ui->action_Nand_Manager) {
        ui->action_Nand_Manager->setText(StormLang(
            QStringLiteral("Менеджер профилей NAND..."),
            QStringLiteral("NAND Profiles Manager..."),
            QStringLiteral("NAND-Profilmanager..."),
            QStringLiteral("Gestionnaire de profils NAND..."),
            QStringLiteral("NAND 配置文件管理器..."),
            QStringLiteral("NANDプロファイルマネージャー...")
        ));
    }
    if (ui->action_Show_Performance_Overlay) {
        ui->action_Show_Performance_Overlay->setText(StormLang(
            QStringLiteral("Отображать оверлей производительности"),
            QStringLiteral("Show Performance Overlay"),
            QStringLiteral("Leistungs-Overlay anzeigen"),
            QStringLiteral("Afficher l'overlay de performances"),
            QStringLiteral("显示性能悬浮窗"),
            QStringLiteral("パフォーマンスオーバーレイを表示")
        ));
    }
    if (ui->action_Show_Game_Name) {
        ui->action_Show_Game_Name->setText(StormLang(
            QStringLiteral("Отображать название игры"),
            QStringLiteral("Show Game Title"),
            QStringLiteral("Spieltitel anzeigen"),
            QStringLiteral("Afficher le titre du jeu"),
            QStringLiteral("显示游戏名称"),
            QStringLiteral("ゲームタイトルを表示")
        ));
    }
    RetranslateViewFeatureActions();
    if (ui->menu_Game_List_Mode) {
        ui->menu_Game_List_Mode->setTitle(StormLang(
            QStringLiteral("Режим списка игр"),
            QStringLiteral("Game List Mode"),
            QStringLiteral("Spielelisten-Modus"),
            QStringLiteral("Mode liste de jeux"),
            QStringLiteral("游戏列表模式"),
            QStringLiteral("ゲームリスト表示モード")
        ));
    }
    if (ui->action_Tree_View) {
        ui->action_Tree_View->setText(StormLang(
            QStringLiteral("Дерево"),
            QStringLiteral("Tree"),
            QStringLiteral("Baumansicht"),
            QStringLiteral("Arborescence"),
            QStringLiteral("树状视图"),
            QStringLiteral("ツリー表示")
        ));
    }
    if (ui->action_Grid_View) {
        ui->action_Grid_View->setText(StormLang(
            QStringLiteral("Сетка"),
            QStringLiteral("Grid"),
            QStringLiteral("Rasteransicht"),
            QStringLiteral("Grille"),
            QStringLiteral("网格视图"),
            QStringLiteral("グリッド表示")
        ));
    }
    if (ui->action_Carousel_View) {
        ui->action_Carousel_View->setText(StormLang(
            QStringLiteral("Карусель"),
            QStringLiteral("Carousel"),
            QStringLiteral("Karussell"),
            QStringLiteral("Carrousel"),
            QStringLiteral("轮播视图"),
            QStringLiteral("カルーセル表示")
        ));
    }
    if (ui->menuGame_Icon_Size) {
        ui->menuGame_Icon_Size->setTitle(StormLang(
            QStringLiteral("Размер иконок игр"),
            QStringLiteral("Game Icon Size"),
            QStringLiteral("Symbolgröße der Spiele"),
            QStringLiteral("Taille des icônes de jeux"),
            QStringLiteral("游戏图标大小"),
            QStringLiteral("ゲームアイコンサイズ")
        ));
    }
    if (ui->menuInstall_Keys) {
        ui->menuInstall_Keys->setTitle(StormLang(
            QStringLiteral("Установить ключи дешифрования"),
            QStringLiteral("Install Decryption Keys"),
            QStringLiteral("Entschlüsselungsschlüssel installieren"),
            QStringLiteral("Installer les clés de déchiffrement"),
            QStringLiteral("安装解密密钥"),
            QStringLiteral("復号キーをインストール")
        ));
    }
    if (ui->action_Install_Keys_Online) {
        ui->action_Install_Keys_Online->setText(StormLang(
            QStringLiteral("Онлайн-установка ключей из сети..."),
            QStringLiteral("Install Keys Online from Network..."),
            QStringLiteral("Schlüssel online aus dem Netzwerk installieren..."),
            QStringLiteral("Installer les clés en ligne depuis le réseau..."),
            QStringLiteral("从网络在线安装密钥..."),
            QStringLiteral("ネットワークからキーをオンラインインストール...")
        ));
    }
    if (ui->action_Install_Keys_From_ZIP) {
        ui->action_Install_Keys_From_ZIP->setText(StormLang(
            QStringLiteral("Из архива (ZIP)..."),
            QStringLiteral("From Archive (ZIP)..."),
            QStringLiteral("Aus Archiv (ZIP)..."),
            QStringLiteral("Depuis une archive (ZIP)..."),
            QStringLiteral("从压缩包 (ZIP)..."),
            QStringLiteral("アーカイブから (ZIP)...")
        ));
    }
    if (ui->action_Install_Keys) {
        ui->action_Install_Keys->setText(StormLang(
            QStringLiteral("Из файла (prod.keys)..."),
            QStringLiteral("From File (prod.keys)..."),
            QStringLiteral("Aus Datei (prod.keys)..."),
            QStringLiteral("Depuis un fichier (prod.keys)..."),
            QStringLiteral("从文件 (prod.keys)..."),
            QStringLiteral("ファイルから (prod.keys)...")
        ));
    }
    if (ui->menuInstall_Firmware) {
        ui->menuInstall_Firmware->setTitle(StormLang(
            QStringLiteral("Установить прошивку"),
            QStringLiteral("Install Firmware"),
            QStringLiteral("Firmware installieren"),
            QStringLiteral("Installer le firmware"),
            QStringLiteral("安装固件"),
            QStringLiteral("ファームウェアをインストール")
        ));
    }
    if (ui->action_Firmware_Online) {
        ui->action_Firmware_Online->setText(StormLang(
            QStringLiteral("Онлайн-установка прошивки из сети..."),
            QStringLiteral("Install Firmware Online from Network..."),
            QStringLiteral("Firmware online aus dem Netzwerk installieren..."),
            QStringLiteral("Installer le firmware en ligne depuis le réseau..."),
            QStringLiteral("从网络在线安装固件..."),
            QStringLiteral("ネットワークからファームウェアをオンラインインストール...")
        ));
    }
    if (ui->action_Firmware_From_Folder) {
        ui->action_Firmware_From_Folder->setText(StormLang(
            QStringLiteral("Из папки..."),
            QStringLiteral("From Folder..."),
            QStringLiteral("Aus Ordner..."),
            QStringLiteral("Depuis un dossier..."),
            QStringLiteral("从文件夹..."),
            QStringLiteral("フォルダーから...")
        ));
    }
    if (ui->action_Firmware_From_ZIP) {
        ui->action_Firmware_From_ZIP->setText(StormLang(
            QStringLiteral("Из архива (ZIP)..."),
            QStringLiteral("From Archive (ZIP)..."),
            QStringLiteral("Aus Archiv (ZIP)..."),
            QStringLiteral("Depuis une archive (ZIP)..."),
            QStringLiteral("从压缩包 (ZIP)..."),
            QStringLiteral("アーカイブから (ZIP)...")
        ));
    }
    if (ui->action_Verify_installed_contents) {
        ui->action_Verify_installed_contents->setText(StormLang(
            QStringLiteral("Проверить установленный контент"),
            QStringLiteral("Verify Installed Contents"),
            QStringLiteral("Installierte Inhalte überprüfen"),
            QStringLiteral("Vérifier le contenu installé"),
            QStringLiteral("验证已安装内容"),
            QStringLiteral("インストール済みコンテンツを検証")
        ));
    }
    if (ui->action_Data_Manager) {
        ui->action_Data_Manager->setText(StormLang(
            QStringLiteral("Менеджер данных..."),
            QStringLiteral("Data Manager..."),
            QStringLiteral("Datenmanager..."),
            QStringLiteral("Gestionnaire de données..."),
            QStringLiteral("数据管理器..."),
            QStringLiteral("データマネージャー...")
        ));
    }
    if (ui->action_Translate_Screen) {
        ui->action_Translate_Screen->setText(StormLang(
            QStringLiteral("Авто-переводчик (OCR и озвучка)..."),
            QStringLiteral("Auto Translator (OCR and Voice)..."),
            QStringLiteral("Automatischer Übersetzer (OCR und Sprachausgabe)..."),
            QStringLiteral("Traducteur automatique (OCR et Voix)..."),
            QStringLiteral("自动翻译器 (OCR 和 语音)..."),
            QStringLiteral("自動翻訳（OCRと音声読み上げ）...")
        ));
    }
    if (ui->menuTAS) {
        ui->menuTAS->setTitle(StormLang(
            QStringLiteral("TAS"),
            QStringLiteral("TAS"),
            QStringLiteral("TAS"),
            QStringLiteral("TAS"),
            QStringLiteral("TAS"),
            QStringLiteral("TAS")
        ));
    }
    if (ui->action_TAS_Start) {
        ui->action_TAS_Start->setText(StormLang(
            QStringLiteral("Запуск / Пауза TAS"),
            QStringLiteral("Start / Pause TAS"),
            QStringLiteral("TAS starten / pausieren"),
            QStringLiteral("Démarrer / Mettre en pause TAS"),
            QStringLiteral("启动 / 暂停 TAS"),
            QStringLiteral("TAS を開始 / 一時停止")
        ));
    }
    if (ui->action_TAS_Record) {
        ui->action_TAS_Record->setText(StormLang(
            QStringLiteral("Запись скрипта TAS"),
            QStringLiteral("Record TAS"),
            QStringLiteral("TAS aufzeichnen"),
            QStringLiteral("Enregistrer TAS"),
            QStringLiteral("录制 TAS"),
            QStringLiteral("TAS を録画")
        ));
    }
    if (ui->action_TAS_Reset) {
        ui->action_TAS_Reset->setText(StormLang(
            QStringLiteral("Сброс TAS"),
            QStringLiteral("Reset TAS"),
            QStringLiteral("TAS zurücksetzen"),
            QStringLiteral("Réinitialiser TAS"),
            QStringLiteral("重置 TAS"),
            QStringLiteral("TAS をリセット")
        ));
    }
    if (ui->action_Configure_Tas) {
        ui->action_Configure_Tas->setText(StormLang(
            QStringLiteral("Настройка TAS..."),
            QStringLiteral("Configure TAS..."),
            QStringLiteral("TAS konfigurieren..."),
            QStringLiteral("Configurer TAS..."),
            QStringLiteral("配置 TAS..."),
            QStringLiteral("TAS を設定...")
        ));
    }
    if (ui->action_Mod_Manager) {
        ui->action_Mod_Manager->setText(StormLang(
            QStringLiteral("Менеджер модов..."),
            QStringLiteral("Mod Manager..."),
            QStringLiteral("Mod-Manager..."),
            QStringLiteral("Gestionnaire de mods..."),
            QStringLiteral("模组管理器..."),
            QStringLiteral("Mod マネージャー...")
        ));
    }
    if (ui->action_Cheats) {
        ui->action_Cheats->setText(StormLang(
            QStringLiteral("Чит-коды..."),
            QStringLiteral("Cheats..."),
            QStringLiteral("Cheats..."),
            QStringLiteral("Codes de triche..."),
            QStringLiteral("金手指 / 作弊码..."),
            QStringLiteral("チートコード...")
        ));
    }
    if (ui->action_Check_Updates) {
        ui->action_Check_Updates->setText(StormLang(
            QStringLiteral("Проверка обновлений..."),
            QStringLiteral("Check for Updates..."),
            QStringLiteral("Nach Updates suchen..."),
            QStringLiteral("Rechercher des mises à jour..."),
            QStringLiteral("检查更新..."),
            QStringLiteral("アップデートを確認...")
        ));
    }
    if (ui->action_About) {
        ui->action_About->setText(StormLang(
            QStringLiteral("О программе STORM SWITCH"),
            QStringLiteral("About STORM SWITCH"),
            QStringLiteral("Über STORM SWITCH"),
            QStringLiteral("À propos de STORM SWITCH"),
            QStringLiteral("关于 STORM SWITCH"),
            QStringLiteral("STORM SWITCH について")
        ));
    }
    if (ui->action_Eden_Dependencies) {
        ui->action_Eden_Dependencies->setText(StormLang(
            QStringLiteral("Зависимости STORM SWITCH"),
            QStringLiteral("STORM SWITCH Dependencies"),
            QStringLiteral("STORM SWITCH-Abhängigkeiten"),
            QStringLiteral("Dépendances de STORM SWITCH"),
            QStringLiteral("STORM SWITCH 依赖项"),
            QStringLiteral("STORM SWITCH 依存関係")
        ));
    }

    if (storm_games_world_action) {
        storm_games_world_action->setText(StormLang(
            QStringLiteral("Каталог и менеджер игр STORM GAMES WORLD..."),
            QStringLiteral("STORM GAMES WORLD Game Catalog and Manager..."),
            QStringLiteral("STORM GAMES WORLD Spielekatalog und Manager..."),
            QStringLiteral("Catalogue et gestionnaire de jeux STORM GAMES WORLD..."),
            QStringLiteral("STORM GAMES WORLD 游戏目录与管理器..."),
            QStringLiteral("STORM GAMES WORLD ゲームカタログとマネージャー...")
        ));
    }
    if (storm_save_sync_action) {
        storm_save_sync_action->setText(StormLang(
            QStringLiteral("Синхронизация сохранений (STORM SAVE SYNC)..."),
            QStringLiteral("Save Synchronization (STORM SAVE SYNC)..."),
            QStringLiteral("Spielstand-Synchronisierung (STORM SAVE SYNC)..."),
            QStringLiteral("Synchronisation des sauvegardes (STORM SAVE SYNC)..."),
            QStringLiteral("存档同步 (STORM SAVE SYNC)..."),
            QStringLiteral("セーブデータ同期 (STORM SAVE SYNC)...")
        ));
    }
    if (log_viewer_action) {
        log_viewer_action->setText(StormLang(
            QStringLiteral("Журнал работы..."),
            QStringLiteral("Log Viewer..."),
            QStringLiteral("Ereignisprotokoll..."),
            QStringLiteral("Journal des opérations..."),
            QStringLiteral("运行日志..."),
            QStringLiteral("動作ログ...")
        ));
    }
    if (post_processing_action) {
        post_processing_action->setText(tr("Post-Processing Effects..."));
        post_processing_action->setToolTip(
            tr("Open the real-time single-pass post-processing manager with 5 presets and 12 stackable effects."));
    }
    if (flush_memory_action) {
        flush_memory_action->setText(tr("Flush Memory Caches"));
        flush_memory_action->setToolTip(
            tr("Requests immediate VRAM, texture cache, and buffer cache cleanup at the end of the current frame."));
    }
    if (reset_gamefix_action) {
        reset_gamefix_action->setText(StormLang(
            QStringLiteral("Сбросить скрытые диалоги авто-исправлений..."),
            QStringLiteral("Reset Hidden Auto-Fix Dialogs..."),
            QStringLiteral("Ausgeblendete Auto-Fix-Dialoge zurücksetzen..."),
            QStringLiteral("Réinitialiser les dialogues d'auto-correction masqués..."),
            QStringLiteral("重置隐藏的自动修复对话框..."),
            QStringLiteral("非表示の自動修正ダイアログをリセット...")
        ));
    }

    // Retranslate footer status bar group headers
    if (m_status_group_headers.size() >= 8) {
        m_status_group_headers[0]->setText(StormLang(QStringLiteral("УПРАВЛЕНИЕ"), QStringLiteral("CONTROLS"), QStringLiteral("STEUERUNG"), QStringLiteral("COMMANDES"), QStringLiteral("控制"), QStringLiteral("操作")));
        m_status_group_headers[1]->setText(StormLang(QStringLiteral("ДОПОЛНЕНИЯ"), QStringLiteral("ADD-ONS"), QStringLiteral("ADD-ONS"), QStringLiteral("EXTENSIONS"), QStringLiteral("附加组件"), QStringLiteral("アドオン")));
        m_status_group_headers[2]->setText(StormLang(QStringLiteral("РЕНДЕР"), QStringLiteral("RENDER"), QStringLiteral("RENDER"), QStringLiteral("RENDU"), QStringLiteral("渲染"), QStringLiteral("レンダー")));
        m_status_group_headers[3]->setText(StormLang(QStringLiteral("ГРАФИКА"), QStringLiteral("GRAPHICS"), QStringLiteral("GRAFIK"), QStringLiteral("GRAPHISMES"), QStringLiteral("图形"), QStringLiteral("グラフィックス")));
        m_status_group_headers[4]->setText(QStringLiteral("ASTC"));
        m_status_group_headers[5]->setText(StormLang(QStringLiteral("РЕЖИМ"), QStringLiteral("MODE"), QStringLiteral("MODUS"), QStringLiteral("MODE"), QStringLiteral("模式"), QStringLiteral("モード")));
        m_status_group_headers[6]->setText(StormLang(QStringLiteral("СИСТЕМА"), QStringLiteral("SYSTEM"), QStringLiteral("SYSTEM"), QStringLiteral("SYSTÈME"), QStringLiteral("系统"), QStringLiteral("システム")));
        m_status_group_headers[7]->setText(StormLang(QStringLiteral("СЕТЬ"), QStringLiteral("NETWORK"), QStringLiteral("NETZWERK"), QStringLiteral("RÉSEAU"), QStringLiteral("网络"), QStringLiteral("ネットワーク")));

        for (size_t i = 0; i < m_status_group_headers.size() && i < 8; ++i) {
            const QString title = m_status_group_headers[i]->text();
            m_status_group_headers[i]->setToolTip(StormLang(
                QStringLiteral("Нажмите для быстрого меню раздела «%1»").arg(title),
                QStringLiteral("Click for quick menu of \"%1\" section").arg(title),
                QStringLiteral("Klicken für Schnellmenü des Abschnitts \"%1\"").arg(title),
                QStringLiteral("Cliquer pour le menu rapide de la section \"%1\"").arg(title),
                QStringLiteral("点击打开“%1”分区的快捷菜单").arg(title),
                QStringLiteral("クリックして「%1」セクションのクイックメニューを開く").arg(title)
            ));
        }
    }

    if (footer_customize_button) {
        footer_customize_button->setToolTip(StormLang(
            QStringLiteral("Настройка отображения разделов и кнопок подвала"),
            QStringLiteral("Customize footer sections and buttons display"),
            QStringLiteral("Fußzeilenabschnitte und Schaltflächen anpassen"),
            QStringLiteral("Personnaliser l'affichage des sections et boutons du pied de page"),
            QStringLiteral("自定义底部栏分区与按钮显示"),
            QStringLiteral("フッターのセクションとボタンの表示をカスタマイズ")
        ));
    }

    UpdateStatusButtons();
    SetFirmwareVersion();

    if (multiplayer_state) {
        multiplayer_state->retranslateUi();
    }
    if (game_list) {
        game_list->RetranslateUI();
    }
    UpdateSystemTrayStrings();
    UpdateWindowTitle();
}
