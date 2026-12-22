// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "qt_common/game_list/game_dir_diagnostics.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <string_view>
#include <utility>

#include <QFont>
#include <QLabel>
#include <QLocale>
#include <QStringList>
#include <QVBoxLayout>
#include <QWidget>

#include "common/string_util.h"
#include "core/crypto/key_manager.h"
#include "qt_common/game_list/game_list_p.h"

namespace {

constexpr std::size_t kMaxTrackedExtensions = 5;
constexpr int kMaxInspectFiles = 2000;

std::string ActiveLangCode() {
    std::string lang = UISettings::values.language.GetValue();
    if (lang.empty()) {
        lang = QLocale::system().name().toStdString();
    }
    return Common::ToLower(lang);
}

QString PickDiagLang(const std::string& lang, const QString& ru, const QString& en,
                     const QString& de, const QString& fr, const QString& es,
                     const QString& it, const QString& pt, const QString& zh,
                     const QString& ja, const QString& ko, const QString& ar,
                     const QString& hi) {
    if (lang.rfind("ru", 0) == 0 || lang.rfind("be", 0) == 0) return ru;
    if (lang.rfind("de", 0) == 0) return de;
    if (lang.rfind("fr", 0) == 0) return fr;
    if (lang.rfind("es", 0) == 0) return es;
    if (lang.rfind("it", 0) == 0) return it;
    if (lang.rfind("pt", 0) == 0) return pt;
    if (lang.rfind("zh", 0) == 0) return zh;
    if (lang.rfind("ja", 0) == 0) return ja;
    if (lang.rfind("ko", 0) == 0) return ko;
    if (lang.rfind("ar", 0) == 0) return ar;
    if (lang.rfind("hi", 0) == 0) return hi;
    return en;
}

std::string ExtractLowerFilename(const std::string& path) {
    const std::size_t pos = path.find_last_of("/\\");
    return Common::ToLower(pos == std::string::npos ? path : path.substr(pos + 1));
}

std::string ExtractLowerExtension(const std::string& lower_name) {
    const std::size_t dot = lower_name.rfind('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= lower_name.size()) {
        return {};
    }
    std::string ext = lower_name.substr(dot);
    if (ext.size() > 16) {
        return {};
    }
    return ext;
}

bool IsIgnoredJunkFile(std::string_view lower_name, std::string_view ext) {
    return lower_name == "desktop.ini" || lower_name == "thumbs.db" ||
           lower_name == ".ds_store" || ext == ".part" || ext == ".tmp" ||
           ext == ".crdownload" || ext == ".downloading" || ext == ".incomplete" ||
           ext == ".!ut";
}

bool IsSupportedSwitchExt(std::string_view ext, std::string_view lower_name) {
    if (lower_name == "main.npdm" || lower_name == "main") {
        return true;
    }
    static constexpr std::array<std::string_view, 11> kSupported = {
        ".nsp", ".nsz", ".xci", ".xcz", ".nup", ".nca", ".ncz", ".nro", ".nso", ".kip", ".nx",
    };
    return std::find(kSupported.begin(), kSupported.end(), ext) != kSupported.end();
}

bool IsSwitchContainerExt(std::string_view ext) {
    static constexpr std::array<std::string_view, 6> kContainers = {
        ".nsp", ".nsz", ".xci", ".xcz", ".nca", ".ncz",
    };
    return std::find(kContainers.begin(), kContainers.end(), ext) != kContainers.end();
}

bool IsArchiveExt(std::string_view ext) {
    static constexpr std::array<std::string_view, 11> kArchives = {
        ".zip", ".rar", ".7z", ".tar", ".gz", ".bz2", ".xz", ".zst", ".cab", ".001", ".r00",
    };
    return std::find(kArchives.begin(), kArchives.end(), ext) != kArchives.end();
}

std::vector<std::string> TopExtensions(const std::unordered_map<std::string, int>& counts,
                                       std::size_t limit) {
    std::vector<std::pair<std::string, int>> items(counts.begin(), counts.end());
    std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) {
        if (a.second != b.second) {
            return a.second > b.second;
        }
        return a.first < b.first;
    });
    std::vector<std::string> out;
    out.reserve((std::min<std::size_t>)(items.size(), limit));
    for (std::size_t i = 0; i < items.size() && i < limit; ++i) {
        out.push_back(items[i].first);
    }
    return out;
}

QString JoinExtensions(const std::vector<std::string>& exts) {
    QStringList list;
    list.reserve(static_cast<qsizetype>(exts.size()));
    for (const auto& ext : exts) {
        list.append(QString::fromStdString(ext));
    }
    return list.join(QStringLiteral(", "));
}

QString FormatArchiveExts(const GameDirDiagnostics& diag) {
    QStringList arch;
    for (const auto& ext : diag.unsupported_exts) {
        if (IsArchiveExt(ext)) {
            arch.append(QString::fromStdString(ext));
        }
    }
    return arch.isEmpty() ? QStringLiteral(".zip, .rar, .7z") : arch.join(QStringLiteral(", "));
}

QString EmptyTitleText(const std::string& lang) {
    return PickDiagLang(
        lang,
        QStringLiteral("Дважды щёлкните, чтобы добавить папку с играми"),
        QStringLiteral("Double-click to add a folder with games"),
        QStringLiteral("Doppelklicken, um einen Spieleordner hinzuzufügen"),
        QStringLiteral("Double-cliquez pour ajouter un dossier de jeux"),
        QStringLiteral("Haz doble clic para agregar una carpeta de juegos"),
        QStringLiteral("Fai doppio clic per aggiungere una cartella di giochi"),
        QStringLiteral("Clique duas vezes para adicionar uma pasta de jogos"),
        QStringLiteral("双击添加游戏文件夹"),
        QStringLiteral("ダブルクリックしてゲームフォルダを追加"),
        QStringLiteral("더블 클릭하여 게임 폴더 추가"),
        QStringLiteral("انقر مرتين لإضافة مجلد ألعاب"),
        QStringLiteral("गेम फोल्डर जोड़ने के लिए डबल-क्लिक करें"));
}

QString MissingKeysText(const std::string& lang, int count) {
    return PickDiagLang(
        lang,
        QStringLiteral("Не найдены ключи prod.keys. Не удалось прочитать файлы Nintendo Switch: %1. Установите ключи через меню «Инструменты -> Установить ключи дешифрования»."),
        QStringLiteral("Missing prod.keys. Could not read Nintendo Switch files: %1. Install keys via Tools -> Install Decryption Keys."),
        QStringLiteral("prod.keys fehlt. Nintendo Switch-Dateien konnten nicht gelesen werden: %1. Schlüssel über das Menü Werkzeuge installieren."),
        QStringLiteral("prod.keys manquant. Impossible de lire les fichiers Nintendo Switch : %1. Installez les clés depuis le menu Outils."),
        QStringLiteral("Falta prod.keys. No se pudieron leer archivos de Nintendo Switch: %1. Instala las claves desde el menú Herramientas."),
        QStringLiteral("prod.keys mancante. Impossibile leggere i file Nintendo Switch: %1. Installa le chiavi dal menu Strumenti."),
        QStringLiteral("prod.keys ausente. Não foi possível ler arquivos Nintendo Switch: %1. Instale as chaves pelo menu Ferramentas."),
        QStringLiteral("缺少 prod.keys。无法读取 Nintendo Switch 文件: %1。请通过工具菜单安装解密密钥。"),
        QStringLiteral("prod.keys が見つかりません。Nintendo Switch ファイルを読み取れませんでした: %1。ツールメニューからキーをインストールしてください。"),
        QStringLiteral("prod.keys가 없습니다. Nintendo Switch 파일을 읽지 못했습니다: %1. 도구 메뉴에서 키를 설치하세요."),
        QStringLiteral("ملف prod.keys مفقود. تعذر قراءة ملفات Nintendo Switch: %1. قم بتثبيت المفاتيح من قائمة الأدوات."),
        QStringLiteral("prod.keys नहीं मिली। Nintendo Switch फाइलें पढ़ी नहीं जा सकीं: %1। टूल्स मेनू से कुंजियां इंस्टॉल करें।"))
        .arg(count);
}

QString UpdateDlcOnlyText(const std::string& lang, int count) {
    return PickDiagLang(
        lang,
        QStringLiteral("Найдены только файлы обновлений или дополнений без базовой игры: %1. Добавьте основной файл игры."),
        QStringLiteral("Found only update or add-on files without a base game: %1. Add the base game file."),
        QStringLiteral("Nur Update- oder Erweiterungsdateien ohne Basisspiel gefunden: %1. Fügen Sie das Basisspiel hinzu."),
        QStringLiteral("Seuls des fichiers de mise à jour ou d'extension sans jeu de base ont été trouvés : %1. Ajoutez le jeu de base."),
        QStringLiteral("Solo se encontraron archivos de actualización o contenido adicional sin juego base: %1. Agrega el juego base."),
        QStringLiteral("Trovati solo file di aggiornamento o contenuti aggiuntivi senza gioco base: %1. Aggiungi il gioco base."),
        QStringLiteral("Encontrados apenas arquivos de atualização ou conteúdo adicional sem jogo base: %1. Adicione o jogo base."),
        QStringLiteral("仅找到更新或扩展内容文件，缺少本体游戏: %1。请添加游戏本体文件。"),
        QStringLiteral("ゲーム本編のない更新または追加コンテンツのみが見つかりました: %1。本編ファイルを追加してください。"),
        QStringLiteral("기본 게임 없이 업데이트 또는 추가 콘텐츠 파일만 발견되었습니다: %1. 기본 게임 파일을 추가하세요."),
        QStringLiteral("تم العثور على ملفات تحديثات أو إضافات فقط دون اللعبة الأساسية: %1. أضف ملف اللعبة الأساسية."),
        QStringLiteral("मूल गेम के बिना केवल अपडेट या ऐड-ऑन फाइलें मिलीं: %1। मूल गेम फाइल जोड़ें।"))
        .arg(count);
}

QString ArchivesText(const std::string& lang, int count, const QString& exts) {
    return PickDiagLang(
        lang,
        QStringLiteral("Найдены архивы: %1 (%2). Распакуйте их перед сканированием."),
        QStringLiteral("Found archives: %1 (%2). Unpack them before scanning."),
        QStringLiteral("Archive gefunden: %1 (%2). Entpacken Sie diese vor dem Scannen."),
        QStringLiteral("Archives trouvées : %1 (%2). Extrayez-les avant l'analyse."),
        QStringLiteral("Se encontraron archivos comprimidos: %1 (%2). Descomprímelos antes de escanear."),
        QStringLiteral("Archivi trovati: %1 (%2). Estraili prima della scansione."),
        QStringLiteral("Arquivos compactados encontrados: %1 (%2). Extraia-os antes de verificar."),
        QStringLiteral("发现压缩包: %1 (%2)。请在扫描前解压。"),
        QStringLiteral("アーカイブが見つかりました: %1 (%2)。スキャン前に展開してください。"),
        QStringLiteral("압축 파일이 발견되었습니다: %1 (%2). 스캔 전에 압축을 해제하세요."),
        QStringLiteral("تم العثور على أرشيفات: %1 (%2). فك ضغطها قبل الفحص."),
        QStringLiteral("आर्काइव फाइलें मिलीं: %1 (%2)। स्कैन करने से पहले उन्हें निकालें।"))
        .arg(count)
        .arg(exts);
}

QString UnsupportedText(const std::string& lang, int count, const QString& exts) {
    return PickDiagLang(
        lang,
        QStringLiteral("В выбранных папках найдены неподдерживаемые файлы: %1 (%2)."),
        QStringLiteral("Found unsupported files in the selected folders: %1 (%2)."),
        QStringLiteral("Nicht unterstützte Dateien in den ausgewählten Ordnern gefunden: %1 (%2)."),
        QStringLiteral("Fichiers non pris en charge trouvés dans les dossiers sélectionnés : %1 (%2)."),
        QStringLiteral("Se encontraron archivos no compatibles en las carpetas seleccionadas: %1 (%2)."),
        QStringLiteral("Trovati file non supportati nelle cartelle selezionate: %1 (%2)."),
        QStringLiteral("Arquivos não suportados encontrados nas pastas selecionadas: %1 (%2)."),
        QStringLiteral("所选文件夹中发现不支持的文件: %1 (%2)。"),
        QStringLiteral("選択したフォルダに非対応ファイルが見つかりました: %1 (%2)。"),
        QStringLiteral("선택한 폴더에서 지원되지 않는 파일이 발견되었습니다: %1 (%2)."),
        QStringLiteral("تم العثور على ملفات غير مدعومة في المجلدات المحددة: %1 (%2)."),
        QStringLiteral("चयनित फोल्डरों में असमर्थित फाइलें मिलीं: %1 (%2)।"))
        .arg(count)
        .arg(exts);
}

QString EmptyFolderText(const std::string& lang) {
    return PickDiagLang(
        lang,
        QStringLiteral("Выбранная папка пуста или не содержит игровых файлов."),
        QStringLiteral("The selected folder is empty or contains no game files."),
        QStringLiteral("Der ausgewählte Ordner ist leer oder enthält keine Spieldateien."),
        QStringLiteral("Le dossier sélectionné est vide ou ne contient aucun fichier de jeu."),
        QStringLiteral("La carpeta seleccionada está vacía o no contiene archivos de juego."),
        QStringLiteral("La cartella selezionata è vuota o non contiene file di gioco."),
        QStringLiteral("A pasta selecionada está vazia ou não contém arquivos de jogo."),
        QStringLiteral("所选文件夹为空或不包含游戏文件。"),
        QStringLiteral("選択したフォルダは空か、ゲームファイルが含まれていません。"),
        QStringLiteral("선택한 폴더가 비어 있거나 게임 파일이 없습니다."),
        QStringLiteral("المجلد المحدد فارغ أو لا يحتوي على ملفات ألعاب."),
        QStringLiteral("चयनित फोल्डर खाली है या इसमें कोई गेम फाइल नहीं है।"));
}

QString MissingKeysHintText(const std::string& lang) {
    return PickDiagLang(
        lang,
        QStringLiteral("Ключи prod.keys не установлены. Установите их через меню «Инструменты» для запуска игр Nintendo Switch."),
        QStringLiteral("prod.keys is not installed. Install decryption keys via the Tools menu to run Nintendo Switch games."),
        QStringLiteral("prod.keys ist nicht installiert. Installieren Sie Entschlüsselungsschlüssel über das Menü Werkzeuge."),
        QStringLiteral("prod.keys n'est pas installé. Installez les clés de déchiffrement via le menu Outils."),
        QStringLiteral("prod.keys no está instalado. Instala las claves de descifrado desde el menú Herramientas."),
        QStringLiteral("prod.keys non è installato. Installa le chiavi di decifratura dal menu Strumenti."),
        QStringLiteral("prod.keys não está instalado. Instale as chaves de descriptografia pelo menu Ferramentas."),
        QStringLiteral("未安装 prod.keys。请通过工具菜单安装解密密钥以运行 Nintendo Switch 游戏。"),
        QStringLiteral("prod.keys が未インストールです。ツールメニューから復号キーをインストールしてください。"),
        QStringLiteral("prod.keys가 설치되지 않았습니다. 도구 메뉴에서 복호화 키를 설치하세요."),
        QStringLiteral("ملف prod.keys غير مثبت. قم بتثبيت مفاتيح فك التشفير من قائمة الأدوات."),
        QStringLiteral("prod.keys इंस्टॉल नहीं है। गेम चलाने के लिए टूल्स मेनू से डिक्रिप्शन कुंजियां इंस्टॉल करें।"));
}

QString SupportedFormatsLine(const std::string& lang) {
    return PickDiagLang(
        lang,
        QStringLiteral("Поддерживаемые форматы: %1"),
        QStringLiteral("Supported formats: %1"),
        QStringLiteral("Unterstützte Formate: %1"),
        QStringLiteral("Formats pris en charge : %1"),
        QStringLiteral("Formatos compatibles: %1"),
        QStringLiteral("Formati supportati: %1"),
        QStringLiteral("Formatos suportados: %1"),
        QStringLiteral("支持的格式: %1"),
        QStringLiteral("対応形式: %1"),
        QStringLiteral("지원 형식: %1"),
        QStringLiteral("التنسيقات المدعومة: %1"),
        QStringLiteral("समर्थित प्रारूप: %1"))
        .arg(FormatSupportedFormatsHint());
}

} // namespace

void GameDirDiagnosticsCollector::Reset(int configured_dirs, bool has_prod_keys) {
    std::scoped_lock lk(mutex_);
    state_ = GameDirDiagnostics{};
    state_.configured_dirs = (std::max<int>)(0, configured_dirs);
    state_.has_prod_keys = has_prod_keys;
    ext_counts_.clear();
    archive_ext_counts_.clear();
}

void GameDirDiagnosticsCollector::ObservePath(const std::string& path) {
    const std::string lower_name = ExtractLowerFilename(path);
    const std::string ext = ExtractLowerExtension(lower_name);
    if (IsIgnoredJunkFile(lower_name, ext)) {
        return;
    }

    std::scoped_lock lk(mutex_);
    ++state_.total_files;
    if (IsSupportedSwitchExt(ext, lower_name)) {
        return;
    }
    ++state_.unsupported_files;
    if (IsArchiveExt(ext)) {
        ++state_.archive_files;
        ++archive_ext_counts_[ext];
    }
    if (!ext.empty()) {
        ++ext_counts_[ext];
    }
}

void GameDirDiagnosticsCollector::RecordMissingKeys() {
    std::scoped_lock lk(mutex_);
    ++state_.missing_keys_files;
}

void GameDirDiagnosticsCollector::RecordUpdateDlcOnly() {
    std::scoped_lock lk(mutex_);
    ++state_.update_dlc_only_files;
}

void GameDirDiagnosticsCollector::RecordNonBootablePath(const std::string& path) {
    const std::string ext = ExtractLowerExtension(ExtractLowerFilename(path));
    std::scoped_lock lk(mutex_);
    if (!state_.has_prod_keys && IsSwitchContainerExt(ext)) {
        ++state_.missing_keys_files;
    } else if (IsSwitchContainerExt(ext)) {
        ++state_.update_dlc_only_files;
    }
}

void GameDirDiagnosticsCollector::RecordScanFailurePath(const std::string& path) {
    const std::string ext = ExtractLowerExtension(ExtractLowerFilename(path));
    std::scoped_lock lk(mutex_);
    if (!state_.has_prod_keys && IsSwitchContainerExt(ext)) {
        ++state_.missing_keys_files;
    }
}

GameDirDiagnostics GameDirDiagnosticsCollector::Snapshot() const {
    std::scoped_lock lk(mutex_);
    GameDirDiagnostics copy = state_;
    copy.unsupported_exts = TopExtensions(ext_counts_, kMaxTrackedExtensions);
    if (copy.unsupported_exts.empty() && !archive_ext_counts_.empty()) {
        copy.unsupported_exts = TopExtensions(archive_ext_counts_, kMaxTrackedExtensions);
    }
    return copy;
}

bool GameDirDiagnosticsCollector::DetectProdKeys() {
    return Core::Crypto::KeyManager::KeyFileExists(false);
}

int GameDirDiagnosticsCollector::CountConfiguredDirs(const QVector<UISettings::GameDir>& game_dirs) {
    int count = 0;
    for (const auto& gd : game_dirs) {
        if (!gd.path.empty()) {
            ++count;
        }
    }
    return count;
}

GameDirDiagnostics InspectDirectoryForGames(const QString& path, bool has_prod_keys) {
    GameDirDiagnosticsCollector collector;
    collector.Reset(1, has_prod_keys);
    const std::string utf8_path = path.toStdString();
    const std::filesystem::path root_fs_path = GameListDirUtil::ToLongFsPath(utf8_path);
    std::error_code ec;
    int seen = 0;
    std::filesystem::recursive_directory_iterator it(
        root_fs_path, std::filesystem::directory_options::skip_permission_denied, ec);
    for (const std::filesystem::recursive_directory_iterator end; !ec && it != end && seen < kMaxInspectFiles;) {
        std::error_code type_ec;
        if (it->is_directory(type_ec) && !type_ec) {
            if (GameListDirUtil::ShouldPruneDirectory(it->path())) {
                it.disable_recursion_pending();
            }
        } else if (it->is_regular_file(type_ec) && !type_ec) {
            collector.ObservePath(GameListDirUtil::CleanUtf8Path(it->path()));
            ++seen;
        }
        it.increment(ec);
        if (ec) {
            ec.clear();
            std::error_code pop_ec;
            if (it.depth() > 0) {
                it.pop(pop_ec);
                if (pop_ec) break;
            } else {
                break;
            }
        }
    }
    return collector.Snapshot();
}

QString FormatSupportedFormatsHint() {
    return QStringLiteral(".nsp, .nsz, .xci, .xcz, .nup, .nca, .nro, .nso");
}

QString FormatDirDiagnosticMessage(const GameDirDiagnostics& diag) {
    const std::string lang = ActiveLangCode();
    if (diag.configured_dirs <= 0) {
        return SupportedFormatsLine(lang);
    }
    if (diag.missing_keys_files > 0) {
        return MissingKeysText(lang, diag.missing_keys_files);
    }
    if (diag.update_dlc_only_files > 0) {
        return UpdateDlcOnlyText(lang, diag.update_dlc_only_files);
    }
    if (diag.archive_files > 0) {
        return ArchivesText(lang, diag.archive_files, FormatArchiveExts(diag));
    }
    if (diag.unsupported_files > 0) {
        const QString exts = JoinExtensions(diag.unsupported_exts);
        return UnsupportedText(lang, diag.unsupported_files,
                               exts.isEmpty() ? FormatSupportedFormatsHint() : exts);
    }
    if (diag.total_files == 0) {
        return EmptyFolderText(lang);
    }
    if (!diag.has_prod_keys) {
        return MissingKeysHintText(lang);
    }
    return SupportedFormatsLine(lang);
}

QString FormatGameListEmptyHtml(const GameDirDiagnostics& diag) {
    const std::string lang = ActiveLangCode();
    const QString title_html = EmptyTitleText(lang).toHtmlEscaped();
    const QString formats_html = SupportedFormatsLine(lang).toHtmlEscaped();

    QString html = QStringLiteral(
        "<div style='text-align:center; line-height:145%;'>"
        "<div style='font-size:18pt; font-weight:bold; margin-bottom:8px;'>%1</div>"
        "<div style='font-size:11pt; opacity:0.82;'>%2</div>")
        .arg(title_html, formats_html);

    if (diag.configured_dirs > 0) {
        QStringList notes;
        if (diag.missing_keys_files > 0) {
            notes.append(MissingKeysText(lang, diag.missing_keys_files));
        }
        if (diag.update_dlc_only_files > 0) {
            notes.append(UpdateDlcOnlyText(lang, diag.update_dlc_only_files));
        }
        if (diag.archive_files > 0) {
            notes.append(ArchivesText(lang, diag.archive_files, FormatArchiveExts(diag)));
        } else if (diag.unsupported_files > 0) {
            const QString exts = JoinExtensions(diag.unsupported_exts);
            notes.append(UnsupportedText(lang, diag.unsupported_files,
                                         exts.isEmpty() ? QStringLiteral("?") : exts));
        }
        if (diag.total_files == 0) {
            notes.append(EmptyFolderText(lang));
        } else if (!diag.has_prod_keys && diag.missing_keys_files == 0) {
            notes.append(MissingKeysHintText(lang));
        }

        if (!notes.isEmpty()) {
            QString body;
            for (const auto& note : notes) {
                if (!body.isEmpty()) {
                    body += QStringLiteral("<br>");
                }
                body += note.toHtmlEscaped();
            }
            html += QStringLiteral(
                "<div style='font-size:10.5pt; color:#f59e0b; margin-top:10px;'>%1</div>")
                .arg(body);
        }
    }

    html += QStringLiteral("</div>");
    return html;
}

void UpdateGameListDiagBanner(QWidget* owner, QVBoxLayout* layout, QLabel*& banner,
                              const GameDirDiagnostics& diag, int game_count) {
    if (!owner || !layout) {
        return;
    }
    if (game_count > 0) {
        if (banner) {
            banner->setVisible(false);
        }
        return;
    }
    if (!banner) {
        banner = new QLabel(owner);
        banner->setObjectName(QStringLiteral("gameListDiagnosticsBanner"));
        banner->setTextFormat(Qt::RichText);
        banner->setWordWrap(true);
        banner->setAlignment(Qt::AlignCenter);
        banner->setContentsMargins(16, 12, 16, 12);
        QFont f = banner->font();
        f.setPointSize(10);
        banner->setFont(f);
        banner->setStyleSheet(QStringLiteral(
            "QLabel#gameListDiagnosticsBanner {"
            "  background: rgba(245, 158, 11, 0.10);"
            "  border: 1px solid rgba(245, 158, 11, 0.35);"
            "  border-radius: 8px;"
            "  margin: 8px 12px;"
            "  padding: 10px 14px;"
            "}"));
        layout->addWidget(banner);
    }
    banner->setText(FormatGameListEmptyHtml(diag));
    banner->setVisible(true);
}
