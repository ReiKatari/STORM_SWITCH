// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <thread>
#include <fmt/ranges.h>
#include <nlohmann/json.hpp>

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QThreadPool>

#include "common/assert.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/string_util.h"
#include "core/hle/service/nfc/common/device.h"
#include "core/hle/service/nfp/nfp_result.h"
#include "input_common/drivers/virtual_amiibo.h"
#include "input_common/main.h"
#include "ui_qt_amiibo_settings.h"
#include "web_service/web_result.h"
#ifdef ENABLE_WEB_SERVICE
#include "web_service/web_backend.h"
#endif
#include "storm_switch/applets/qt_amiibo_settings.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/main_window.h"

QtAmiiboSettingsDialog::QtAmiiboSettingsDialog(QWidget* parent,
                                               Core::Frontend::CabinetParameters parameters_,
                                               InputCommon::InputSubsystem* input_subsystem_,
                                               std::shared_ptr<Service::NFC::NfcDevice> nfp_device_)
    : QDialog(parent), ui(std::make_unique<Ui::QtAmiiboSettingsDialog>()),
      input_subsystem{input_subsystem_}, nfp_device{std::move(nfp_device_)},
      parameters(std::move(parameters_)) {
    ui->setupUi(this);

    LoadInfo();

    resize(0, 0);
}

QtAmiiboSettingsDialog::~QtAmiiboSettingsDialog() = default;

int QtAmiiboSettingsDialog::exec() {
    if (!is_initialized) {
        return QDialog::Rejected;
    }
    return QDialog::exec();
}

std::string QtAmiiboSettingsDialog::GetName() const {
    return ui->amiiboCustomNameValue->text().trimmed().toUtf8().toStdString();
}

void QtAmiiboSettingsDialog::accept() {
    if (parameters.mode == Service::NFP::CabinetMode::StartNicknameAndOwnerSettings && nfp_device) {
        Service::NFP::RegisterInfoPrivate register_info{};
        if (nfp_device->GetRegisterInfoPrivate(register_info).IsFailure()) {
            register_info.mii_store_data.BuildRandom(
                Service::Mii::Age::All, Service::Mii::Gender::All, Service::Mii::Race::All);
        }

        const QByteArray name_utf8 = ui->amiiboCustomNameValue->text().trimmed().toUtf8();
        register_info.amiibo_name.fill('\0');
        const std::size_t copy_len =
            std::min<std::size_t>(static_cast<std::size_t>(name_utf8.size()),
                                  register_info.amiibo_name.size() - 1);
        if (copy_len > 0) {
            std::memcpy(register_info.amiibo_name.data(), name_utf8.constData(), copy_len);
        }

        const QByteArray owner_utf8 = ui->amiiboOwnerValue->text().trimmed().toUtf8();
        const std::u16string owner_u16 = Common::UTF8ToUTF16(
            std::string_view(owner_utf8.constData(), static_cast<std::size_t>(owner_utf8.size())));
        if (!owner_u16.empty()) {
            Service::Mii::Nickname owner_nick{};
            const std::size_t nick_len =
                std::min<std::size_t>(owner_u16.size(), owner_nick.data.size());
            std::copy_n(owner_u16.begin(), nick_len, owner_nick.data.begin());
            register_info.mii_store_data.SetNickname(owner_nick);
        }

        nfp_device->SetRegisterInfoPrivate(register_info);
    }
    QDialog::accept();
}

void QtAmiiboSettingsDialog::LoadInfo() {
    if (input_subsystem->GetVirtualAmiibo()->ReloadAmiibo() !=
        InputCommon::VirtualAmiibo::Info::Success) {
        return;
    }

    if (nfp_device->GetCurrentState() != Service::NFC::DeviceState::TagFound &&
        nfp_device->GetCurrentState() != Service::NFC::DeviceState::TagMounted) {
        return;
    }
    nfp_device->Mount(Service::NFP::ModelType::Amiibo, Service::NFP::MountTarget::All);

    LoadAmiiboInfo();
    LoadAmiiboData();
    LoadAmiiboGameInfo();

    ui->amiiboDirectoryValue->setText(
        QString::fromStdString(input_subsystem->GetVirtualAmiibo()->GetLastFilePath()));

    SetSettingsDescription();
    is_initialized = true;
}

namespace {

QString AmiiboSeriesDisplayName(Service::NFP::AmiiboSeries series) {
    switch (series) {
    case Service::NFP::AmiiboSeries::SuperSmashBros:
        return QStringLiteral("Super Smash Bros.");
    case Service::NFP::AmiiboSeries::SuperMario:
        return QStringLiteral("Super Mario");
    case Service::NFP::AmiiboSeries::ChibiRobo:
        return QStringLiteral("Chibi-Robo!");
    case Service::NFP::AmiiboSeries::YoshiWoollyWorld:
        return QStringLiteral("Yoshi's Woolly World");
    case Service::NFP::AmiiboSeries::Splatoon:
        return QStringLiteral("Splatoon");
    case Service::NFP::AmiiboSeries::AnimalCrossing:
        return QStringLiteral("Animal Crossing");
    case Service::NFP::AmiiboSeries::EightBitMario:
        return QStringLiteral("8-Bit Mario");
    case Service::NFP::AmiiboSeries::Skylanders:
        return QStringLiteral("Skylanders");
    case Service::NFP::AmiiboSeries::TheLegendOfZelda:
        return QStringLiteral("The Legend of Zelda");
    case Service::NFP::AmiiboSeries::ShovelKnight:
        return QStringLiteral("Shovel Knight");
    case Service::NFP::AmiiboSeries::Kiby:
        return QStringLiteral("Kirby");
    case Service::NFP::AmiiboSeries::Pokemon:
        return QStringLiteral("Pokemon");
    case Service::NFP::AmiiboSeries::MarioSportsSuperstars:
        return QStringLiteral("Mario Sports Superstars");
    case Service::NFP::AmiiboSeries::MonsterHunter:
        return QStringLiteral("Monster Hunter");
    case Service::NFP::AmiiboSeries::BoxBoy:
        return QStringLiteral("BoxBoy!");
    case Service::NFP::AmiiboSeries::Pikmin:
        return QStringLiteral("Pikmin");
    case Service::NFP::AmiiboSeries::FireEmblem:
        return QStringLiteral("Fire Emblem");
    case Service::NFP::AmiiboSeries::Metroid:
        return QStringLiteral("Metroid");
    case Service::NFP::AmiiboSeries::MegaMan:
        return QStringLiteral("Mega Man");
    case Service::NFP::AmiiboSeries::Diablo:
        return QStringLiteral("Diablo");
    default:
        return QStringLiteral("Amiibo (0x%1)")
            .arg(static_cast<u8>(series), 2, 16, QLatin1Char('0'))
            .toUpper();
    }
}

QString AmiiboTypeDisplayName(Service::NFP::AmiiboType type) {
    switch (type) {
    case Service::NFP::AmiiboType::Figure:
        return StormLang(QStringLiteral("Фигурка"), QStringLiteral("Figure"));
    case Service::NFP::AmiiboType::Card:
        return StormLang(QStringLiteral("Карточка"), QStringLiteral("Card"));
    case Service::NFP::AmiiboType::Yarn:
        return StormLang(QStringLiteral("Вязаный"), QStringLiteral("Yarn"));
    default:
        return QStringLiteral("Amiibo");
    }
}

QPixmap MakeAmiiboPreviewPlaceholder(const QString& title, const QString& subtitle) {
    const auto pal = StormTheme::GetThemePalette();
    constexpr int w = 236;
    constexpr int h = 320;
    QPixmap pix(w, h);
    pix.fill(Qt::transparent);

    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QColor accent(pal.accent);
    p.setPen(QPen(QColor(pal.border), 1.5));
    p.setBrush(QColor(pal.surface));
    p.drawRoundedRect(QRectF(4, 4, w - 8, h - 8), 12.0, 12.0);

    // Pedestal base and NFC rings
    const qreal cx = w / 2.0;
    const qreal base_y = h - 78.0;
    p.setPen(QPen(accent, 1.5));
    p.setBrush(QColor(pal.cardAlt));
    p.drawEllipse(QPointF(cx, base_y), 52.0, 13.0);
    p.setPen(QPen(accent, 1.0, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(cx, base_y), 36.0, 9.0);
    p.drawEllipse(QPointF(cx, base_y), 20.0, 5.0);

    // Figure silhouette
    QPainterPath fig;
    fig.addEllipse(QPointF(cx, 78.0), 22.0, 22.0);
    fig.moveTo(cx - 28.0, 108.0);
    fig.cubicTo(cx - 34.0, 145.0, cx - 24.0, 195.0, cx - 14.0, base_y - 4.0);
    fig.lineTo(cx + 14.0, base_y - 4.0);
    fig.cubicTo(cx + 24.0, 195.0, cx + 34.0, 145.0, cx + 28.0, 108.0);
    fig.closeSubpath();

    QLinearGradient grad(0, 56, 0, base_y);
    grad.setColorAt(0.0, QColor(accent.red(), accent.green(), accent.blue(), 190));
    grad.setColorAt(1.0, QColor(accent.red(), accent.green(), accent.blue(), 45));
    p.setPen(QPen(accent, 1.4));
    p.setBrush(grad);
    p.drawPath(fig);

    p.setPen(QColor(pal.textPrimary));
    QFont f = p.font();
    f.setBold(true);
    f.setPointSize(10);
    p.setFont(f);
    p.drawText(QRectF(14, h - 56, w - 28, 22), Qt::AlignCenter, title);

    p.setPen(QColor(pal.textSecondary));
    f.setBold(false);
    f.setPointSize(8);
    p.setFont(f);
    p.drawText(QRectF(14, h - 34, w - 28, 20), Qt::AlignCenter, subtitle);

    return pix;
}

} // namespace

void QtAmiiboSettingsDialog::LoadAmiiboInfo() {
    Service::NFP::ModelInfo model_info{};
    const auto model_result = nfp_device->GetModelInfo(model_info);

    if (model_result.IsFailure()) {
        ui->amiiboImageLabel->setVisible(false);
        ui->amiiboInfoGroup->setVisible(false);
        return;
    }

    const auto amiibo_id =
        fmt::format("{:04x}{:02x}{:02x}{:04x}{:02x}02", Common::swap16(model_info.character_id),
                    model_info.character_variant, model_info.amiibo_type, model_info.model_number,
                    model_info.series);

    LOG_DEBUG(Frontend, "Loading amiibo id {}", amiibo_id);

    const QString series_str = AmiiboSeriesDisplayName(model_info.series);
    const QString type_str = AmiiboTypeDisplayName(model_info.amiibo_type);
    const QString id_upper = QString::fromStdString(amiibo_id).toUpper();

    ui->amiiboSeriesValue->setText(series_str);
    ui->amiiboTypeValue->setText(type_str);
    ui->amiiboNameValue->setText(QStringLiteral("ID %1").arg(id_upper));
    ui->amiiboInfoGroup->setVisible(true);
    ui->amiiboImageLabel->setVisible(true);

    bool loaded_cached_image = false;
    if (amiibo_id.size() == 16) {
        const auto cache_file =
            Common::FS::GetStormPath(Common::FS::StormPath::CacheDir) / "amiibo_images" /
            fmt::format("icon_{}-{}.png", amiibo_id.substr(0, 8), amiibo_id.substr(8, 8));
        if (std::filesystem::exists(cache_file)) {
            QPixmap pix(QString::fromStdU16String(cache_file.u16string()));
            if (!pix.isNull()) {
                ui->amiiboImageLabel->setPixmap(pix.scaled(
                    236, 350, Qt::AspectRatioMode::KeepAspectRatio,
                    Qt::TransformationMode::SmoothTransformation));
                loaded_cached_image = true;
            }
        }
    }
    if (!loaded_cached_image) {
        ui->amiiboImageLabel->setPixmap(
            MakeAmiiboPreviewPlaceholder(series_str, QStringLiteral("ID %1").arg(id_upper)));
    }

    LoadAmiiboApiInfo(amiibo_id);
}

void QtAmiiboSettingsDialog::LoadAmiiboApiInfo(std::string_view amiibo_id) {
#ifdef ENABLE_WEB_SERVICE
    QPointer<QtAmiiboSettingsDialog> self(this);
    const std::string id_copy(amiibo_id);

    QThreadPool::globalInstance()->start([self, id_copy]() {
        const auto normalize_image_url = [](std::string url) -> std::string {
            const std::string old_8bit = "raw.githubusercontent.com/8bitDream/AmiiboAPI/master";
            const std::string old_org = "www.amiiboapi.org";
            const std::string replacement = "cdn.jsdelivr.net/gh/N3evin/AmiiboAPI@master";
            if (const auto pos = url.find(old_8bit); pos != std::string::npos) {
                url.replace(pos, old_8bit.size(), replacement);
            }
            if (const auto pos = url.find(old_org); pos != std::string::npos) {
                url.replace(pos, old_org.size(), replacement);
            }
            return url;
        };

        std::string amiibo_series{};
        std::string amiibo_name{};
        std::string amiibo_image_url{};
        std::string amiibo_type{};
        bool found_local = false;

        // Instant Cache-First lookup: CacheDir/amiibo_cache.json -> amiibo_database.json -> bundled Qt resource.
        const auto cache_dir = Common::FS::GetStormPath(Common::FS::StormPath::CacheDir);
        const QStringList local_sources = {
            QString::fromStdString((cache_dir / "amiibo_cache.json").string()),
            QString::fromStdString((cache_dir / "amiibo_database.json").string()),
            QStringLiteral(":/amiibo/amiibo_database.json"),
        };
        const QString target_id = QString::fromStdString(id_copy).toLower();
        for (const auto& src : local_sources) {
            QFile file(src);
            if (!file.open(QIODevice::ReadOnly)) {
                continue;
            }
            const QByteArray bytes = file.readAll();
            file.close();
            if (bytes.isEmpty()) {
                continue;
            }
            QJsonParseError err{};
            const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
            if (err.error != QJsonParseError::NoError || !doc.isObject()) {
                continue;
            }
            const QJsonObject root = doc.object();
            if (root.contains(QStringLiteral("amiibos")) && root.value(QStringLiteral("amiibos")).isObject()) {
                const QJsonObject dict = root.value(QStringLiteral("amiibos")).toObject();
                const QJsonObject amiibo_series_map = root.value(QStringLiteral("amiibo_series")).toObject();
                const QJsonObject types_map = root.value(QStringLiteral("types")).toObject();
                const QString key_prefixed = QStringLiteral("0x") + target_id;
                QJsonValue match_val = dict.value(key_prefixed);
                if (!match_val.isObject()) {
                    for (auto it = dict.begin(); it != dict.end(); ++it) {
                        QString k = it.key().toLower();
                        if (k.startsWith(QStringLiteral("0x"))) {
                            k = k.mid(2);
                        }
                        if (k == target_id && it.value().isObject()) {
                            match_val = it.value();
                            break;
                        }
                    }
                }
                if (match_val.isObject()) {
                    const QJsonObject obj = match_val.toObject();
                    amiibo_name = obj.value(QStringLiteral("name")).toString().toStdString();
                    amiibo_series = obj.value(QStringLiteral("amiiboSeries")).toString().toStdString();
                    if (amiibo_series.empty() && target_id.size() >= 12) {
                        const QString sid = QStringLiteral("0x") + target_id.mid(10, 2);
                        amiibo_series = amiibo_series_map.value(sid).toString().toStdString();
                    }
                    amiibo_type = obj.value(QStringLiteral("type")).toString().toStdString();
                    if (amiibo_type.empty() && target_id.size() >= 16) {
                        const QString tid = QStringLiteral("0x") + target_id.mid(14, 2);
                        amiibo_type = types_map.value(tid).toString().toStdString();
                    }
                    amiibo_image_url = normalize_image_url(obj.value(QStringLiteral("image")).toString().toStdString());
                    if (amiibo_image_url.empty() && target_id.size() == 16) {
                        amiibo_image_url = fmt::format(
                            "https://cdn.jsdelivr.net/gh/N3evin/AmiiboAPI@master/images/icon_{}-{}.png",
                            target_id.left(8).toStdString(), target_id.mid(8, 8).toStdString());
                    }
                    found_local = !amiibo_name.empty();
                    break;
                }
            } else if (root.contains(QStringLiteral("amiibo")) && root.value(QStringLiteral("amiibo")).isArray()) {
                const QJsonArray arr = root.value(QStringLiteral("amiibo")).toArray();
                for (const auto& val : arr) {
                    if (!val.isObject()) continue;
                    const QJsonObject obj = val.toObject();
                    const QString cur_id =
                        (obj.value(QStringLiteral("head")).toString() + obj.value(QStringLiteral("tail")).toString()).toLower();
                    if (cur_id == target_id) {
                        amiibo_name = obj.value(QStringLiteral("name")).toString().toStdString();
                        amiibo_series = obj.value(QStringLiteral("amiiboSeries")).toString().toStdString();
                        amiibo_type = obj.value(QStringLiteral("type")).toString().toStdString();
                        amiibo_image_url = normalize_image_url(obj.value(QStringLiteral("image")).toString().toStdString());
                        found_local = !amiibo_name.empty();
                        break;
                    }
                }
                if (found_local) break;
            }
        }

        if (!found_local) {
            WebService::Client client{"https://www.amiiboapi.org", {}, {}};
            const auto url_path = fmt::format("/api/amiibo/?id={}", id_copy);
            const auto amiibo_json = client.GetJson(url_path, true).returned_data;
            if (amiibo_json.empty()) {
                return;
            }
            try {
                const auto parsed_amiibo_json = nlohmann::json::parse(amiibo_json).at("amiibo");
                parsed_amiibo_json.at("amiiboSeries").get_to(amiibo_series);
                parsed_amiibo_json.at("name").get_to(amiibo_name);
                parsed_amiibo_json.at("image").get_to(amiibo_image_url);
                parsed_amiibo_json.at("type").get_to(amiibo_type);
                amiibo_image_url = normalize_image_url(std::move(amiibo_image_url));
            } catch (const std::exception& e) {
                LOG_DEBUG(Frontend, "Failed to parse AmiiboAPI metadata for {}: {}", id_copy, e.what());
                return;
            }
        }

        QImage fetched_img;
        if (id_copy.size() == 16) {
            const auto cache_img_dir = cache_dir / "amiibo_images";
            const auto cache_file = cache_img_dir /
                fmt::format("icon_{}-{}.png", id_copy.substr(0, 8), id_copy.substr(8, 8));
            if (std::filesystem::exists(cache_file)) {
                fetched_img.load(QString::fromStdU16String(cache_file.u16string()));
            }
            if (fetched_img.isNull()) {
                WebService::Client image_client{"https://cdn.jsdelivr.net", {}, {}};
                const auto cdn_path = fmt::format("/gh/N3evin/AmiiboAPI@master/images/icon_{}-{}.png",
                                                  target_id.left(8).toStdString(),
                                                  target_id.mid(8, 8).toStdString());
                auto image_data = image_client.GetImage(cdn_path, true).returned_data;
                if (image_data.empty()) {
                    WebService::Client gh_client{"https://raw.githubusercontent.com", {}, {}};
                    const auto gh_path = fmt::format("/N3evin/AmiiboAPI/master/images/icon_{}-{}.png",
                                                     target_id.left(8).toStdString(),
                                                     target_id.mid(8, 8).toStdString());
                    image_data = gh_client.GetImage(gh_path, true).returned_data;
                }
                if (!image_data.empty()) {
                    fetched_img.loadFromData(reinterpret_cast<const u8*>(image_data.data()),
                                             static_cast<int>(image_data.size()));
                    if (!fetched_img.isNull()) {
                        std::ignore = Common::FS::CreateDirs(cache_img_dir);
                        fetched_img.save(QString::fromStdU16String(cache_file.u16string()), "PNG");
                    }
                }
            }
        }

        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, amiibo_series = std::move(amiibo_series),
             amiibo_name = std::move(amiibo_name), amiibo_type = std::move(amiibo_type),
             fetched_img]() {
                if (!self) {
                    return;
                }
                if (!amiibo_series.empty()) {
                    self->ui->amiiboSeriesValue->setText(QString::fromStdString(amiibo_series));
                }
                if (!amiibo_name.empty()) {
                    self->ui->amiiboNameValue->setText(QString::fromStdString(amiibo_name));
                }
                if (!amiibo_type.empty()) {
                    self->ui->amiiboTypeValue->setText(QString::fromStdString(amiibo_type));
                }
                self->ui->amiiboInfoGroup->setVisible(true);
                if (!fetched_img.isNull()) {
                    QPixmap pix = QPixmap::fromImage(fetched_img)
                                      .scaled(236, 350, Qt::AspectRatioMode::KeepAspectRatio,
                                              Qt::TransformationMode::SmoothTransformation);
                    self->ui->amiiboImageLabel->setPixmap(pix);
                    self->ui->amiiboImageLabel->setVisible(true);
                }
            },
            Qt::QueuedConnection);
    });
#else
    Q_UNUSED(amiibo_id);
#endif
}

void QtAmiiboSettingsDialog::LoadAmiiboData() {
    Service::NFP::RegisterInfo register_info{};
    Service::NFP::CommonInfo common_info{};
    const auto register_result = nfp_device->GetRegisterInfo(register_info);
    const auto common_result = nfp_device->GetCommonInfo(common_info);
    const bool allow_edit =
        parameters.mode == Service::NFP::CabinetMode::StartNicknameAndOwnerSettings;

    if (register_result.IsFailure()) {
        ui->creationDateValue->setDisabled(true);
        ui->modificationDateValue->setDisabled(true);
        ui->amiiboCustomNameValue->setReadOnly(!allow_edit);
        ui->amiiboOwnerValue->setReadOnly(!allow_edit);
        return;
    }

    if (allow_edit) {
        ui->creationDateValue->setDisabled(true);
        ui->modificationDateValue->setDisabled(true);
    }

    const auto amiibo_name = std::string(register_info.amiibo_name.data());
    const auto nick = register_info.mii_char_info.GetNickname();
    const auto nick_end = std::find(nick.data.begin(), nick.data.end(), u'\0');
    const auto owner_name = Common::UTF16ToUTF8(
        std::u16string_view(nick.data.data(), static_cast<std::size_t>(nick_end - nick.data.begin())));
    const auto creation_date =
        QDate(register_info.creation_date.year, register_info.creation_date.month,
              register_info.creation_date.day);

    ui->amiiboCustomNameValue->setText(QString::fromStdString(amiibo_name));
    ui->amiiboOwnerValue->setText(QString::fromStdString(owner_name));
    ui->amiiboCustomNameValue->setReadOnly(!allow_edit);
    ui->amiiboOwnerValue->setReadOnly(!allow_edit);
    ui->creationDateValue->setDate(creation_date);

    if (common_result.IsFailure()) {
        ui->modificationDateValue->setDisabled(true);
        return;
    }

    const auto modification_date =
        QDate(common_info.last_write_date.year, common_info.last_write_date.month,
              common_info.last_write_date.day);
    ui->modificationDateValue->setDate(modification_date);
}

void QtAmiiboSettingsDialog::LoadAmiiboGameInfo() {
    u32 application_area_id{};
    const auto application_result = nfp_device->GetApplicationAreaId(application_area_id);

    if (application_result.IsFailure()) {
        ui->gameIdValue->setVisible(false);
        ui->gameIdLabel->setText(tr("No game data present"));
        return;
    }

    SetGameDataName(application_area_id);
}

void QtAmiiboSettingsDialog::SetGameDataName(u32 application_area_id) {
    static constexpr std::array<std::pair<u32, const char*>, 12> game_name_list = {
        // 3ds, wii u
        std::pair<u32, const char*>{0x10110E00, "Super Smash Bros (3DS/WiiU)"},
        {0x00132600, "Mario & Luigi: Paper Jam"},
        {0x0014F000, "Animal Crossing: Happy Home Designer"},
        {0x00152600, "Chibi-Robo!: Zip Lash"},
        {0x10161f00, "Mario Party 10"},
        {0x1019C800, "The Legend of Zelda: Twilight Princess HD"},
        // switch
        {0x10162B00, "Splatoon 2"},
        {0x1016e100, "Shovel Knight: Treasure Trove"},
        {0x1019C800, "The Legend of Zelda: Breath of the Wild"},
        {0x34F80200, "Super Smash Bros. Ultimate"},
        {0x38600500, "Splatoon 3"},
        {0x3B440400, "The Legend of Zelda: Link's Awakening"},
    };

    for (const auto& [game_id, game_name] : game_name_list) {
        if (application_area_id == game_id) {
            ui->gameIdValue->setText(QString::fromStdString(game_name));
            return;
        }
    }

    const auto application_area_string = fmt::format("{:016x}", application_area_id);
    ui->gameIdValue->setText(QString::fromStdString(application_area_string));
}

void QtAmiiboSettingsDialog::SetSettingsDescription() {
    switch (parameters.mode) {
    case Service::NFP::CabinetMode::StartFormatter:
        ui->cabinetActionDescriptionLabel->setText(
            tr("The following amiibo data will be formatted:"));
        break;
    case Service::NFP::CabinetMode::StartGameDataEraser:
        ui->cabinetActionDescriptionLabel->setText(tr("The following game data will removed:"));
        break;
    case Service::NFP::CabinetMode::StartNicknameAndOwnerSettings:
        ui->cabinetActionDescriptionLabel->setText(tr("Set nickname and owner:"));
        break;
    case Service::NFP::CabinetMode::StartRestorer:
        ui->cabinetActionDescriptionLabel->setText(tr("Do you wish to restore this amiibo?"));
        break;
    }
}

QtAmiiboSettings::QtAmiiboSettings(MainWindow& parent) {
    connect(this, &QtAmiiboSettings::MainWindowShowAmiiboSettings, &parent,
            &MainWindow::AmiiboSettingsShowDialog, Qt::QueuedConnection);
    connect(this, &QtAmiiboSettings::MainWindowRequestExit, &parent,
            &MainWindow::AmiiboSettingsRequestExit, Qt::QueuedConnection);
    connect(&parent, &MainWindow::AmiiboSettingsFinished, this,
            &QtAmiiboSettings::MainWindowFinished, Qt::QueuedConnection);
}

QtAmiiboSettings::~QtAmiiboSettings() = default;

void QtAmiiboSettings::Close() const {
    callback = {};
    emit MainWindowRequestExit();
}

void QtAmiiboSettings::ShowCabinetApplet(
    const Core::Frontend::CabinetCallback& callback_,
    const Core::Frontend::CabinetParameters& parameters,
    std::shared_ptr<Service::NFC::NfcDevice> nfp_device) const {
    callback = std::move(callback_);
    emit MainWindowShowAmiiboSettings(parameters, nfp_device);
}

void QtAmiiboSettings::MainWindowFinished(bool is_success, const std::string& name) {
    if (callback) {
        callback(is_success, name);
    }
}
