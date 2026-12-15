// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/storm_games_world_internal.h"
#include <cmath>
#include <QApplication>
#include "storm_switch/common/storm_icons.h"

namespace StormGamesWorldInternal {

QIcon MakeDialogVectorIcon(DialogIcon kind, const QColor& color, int size) {
    // Delegate non-white icons to crisp HiDPI StormIcons; keep white-on-colored-button glyphs in HiDPI QPainter
    if (color != Qt::white) {
        switch (kind) {
        case DialogIcon::Refresh:
        case DialogIcon::Sync:       return StormIcons::Get(StormIcons::IconId::Refresh, size);
        case DialogIcon::Search:     return StormIcons::Get(StormIcons::IconId::Search, size);
        case DialogIcon::Folder:
        case DialogIcon::FolderOpen: return StormIcons::Get(StormIcons::IconId::Folder, size);
        case DialogIcon::Pause:      return StormIcons::Get(StormIcons::IconId::Pause, size);
        case DialogIcon::Cloud:      return StormIcons::Get(StormIcons::IconId::CloudSync, size);
        case DialogIcon::Warning:    return StormIcons::Get(StormIcons::IconId::WarningTriangle, size);
        case DialogIcon::Package:    return StormIcons::Get(StormIcons::IconId::PackageBox, size);
        default: break;
        }
    }

    const qreal dpr = QApplication::primaryScreen() ? QApplication::primaryScreen()->devicePixelRatio() : 1.0;
    const int px_size = static_cast<int>(std::ceil(size * dpr));
    QPixmap pix(px_size, px_size);
    pix.setDevicePixelRatio(dpr);
    pix.fill(Qt::transparent);

    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    QPen pen(color);
    pen.setWidthF(qMax(1.6, 1.8 * (size / 16.0)));
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    const qreal s = static_cast<qreal>(size);

    switch (kind) {
    case DialogIcon::Refresh:
    case DialogIcon::Sync: {
        QRectF arc_rect(s * 0.16, s * 0.16, s * 0.68, s * 0.68);
        p.drawArc(arc_rect, 40 * 16, 270 * 16);
        QPointF head_pt(s * 0.76, s * 0.32);
        p.drawLine(head_pt, QPointF(s * 0.88, s * 0.18));
        p.drawLine(head_pt, QPointF(s * 0.62, s * 0.18));
        break;
    }
    case DialogIcon::Search: {
        p.drawEllipse(QRectF(s * 0.16, s * 0.16, s * 0.44, s * 0.44));
        p.drawLine(QPointF(s * 0.50, s * 0.50), QPointF(s * 0.84, s * 0.84));
        break;
    }
    case DialogIcon::Folder:
    case DialogIcon::FolderOpen: {
        QPainterPath path;
        path.moveTo(s * 0.14, s * 0.28);
        path.lineTo(s * 0.40, s * 0.28);
        path.lineTo(s * 0.48, s * 0.38);
        path.lineTo(s * 0.86, s * 0.38);
        path.lineTo(s * 0.86, s * 0.76);
        path.lineTo(s * 0.14, s * 0.76);
        path.closeSubpath();
        p.drawPath(path);
        break;
    }
    case DialogIcon::Download: {
        p.drawLine(QPointF(s * 0.50, s * 0.16), QPointF(s * 0.50, s * 0.62));
        p.drawLine(QPointF(s * 0.30, s * 0.44), QPointF(s * 0.50, s * 0.62));
        p.drawLine(QPointF(s * 0.70, s * 0.44), QPointF(s * 0.50, s * 0.62));
        p.drawLine(QPointF(s * 0.20, s * 0.68), QPointF(s * 0.20, s * 0.82));
        p.drawLine(QPointF(s * 0.20, s * 0.82), QPointF(s * 0.80, s * 0.82));
        p.drawLine(QPointF(s * 0.80, s * 0.82), QPointF(s * 0.80, s * 0.68));
        break;
    }
    case DialogIcon::Upload: {
        p.drawLine(QPointF(s * 0.50, s * 0.62), QPointF(s * 0.50, s * 0.18));
        p.drawLine(QPointF(s * 0.30, s * 0.36), QPointF(s * 0.50, s * 0.18));
        p.drawLine(QPointF(s * 0.70, s * 0.36), QPointF(s * 0.50, s * 0.18));
        p.drawLine(QPointF(s * 0.20, s * 0.68), QPointF(s * 0.20, s * 0.82));
        p.drawLine(QPointF(s * 0.20, s * 0.82), QPointF(s * 0.80, s * 0.82));
        p.drawLine(QPointF(s * 0.80, s * 0.82), QPointF(s * 0.80, s * 0.68));
        break;
    }
    case DialogIcon::Pause: {
        p.drawLine(QPointF(s * 0.34, s * 0.20), QPointF(s * 0.34, s * 0.80));
        p.drawLine(QPointF(s * 0.66, s * 0.20), QPointF(s * 0.66, s * 0.80));
        break;
    }
    case DialogIcon::Play: {
        QPainterPath path;
        path.moveTo(s * 0.28, s * 0.20);
        path.lineTo(s * 0.80, s * 0.50);
        path.lineTo(s * 0.28, s * 0.80);
        path.closeSubpath();
        p.fillPath(path, color);
        break;
    }
    case DialogIcon::Cancel: {
        p.drawLine(QPointF(s * 0.24, s * 0.24), QPointF(s * 0.76, s * 0.76));
        p.drawLine(QPointF(s * 0.76, s * 0.24), QPointF(s * 0.24, s * 0.76));
        break;
    }
    case DialogIcon::Check: {
        p.drawLine(QPointF(s * 0.18, s * 0.50), QPointF(s * 0.40, s * 0.76));
        p.drawLine(QPointF(s * 0.40, s * 0.76), QPointF(s * 0.82, s * 0.24));
        break;
    }
    case DialogIcon::Copy: {
        p.drawRoundedRect(QRectF(s * 0.32, s * 0.16, s * 0.52, s * 0.52), s * 0.08, s * 0.08);
        p.drawRoundedRect(QRectF(s * 0.16, s * 0.32, s * 0.52, s * 0.52), s * 0.08, s * 0.08);
        break;
    }
    case DialogIcon::Network: {
        p.drawEllipse(QRectF(s * 0.16, s * 0.16, s * 0.68, s * 0.68));
        p.drawLine(QPointF(s * 0.16, s * 0.50), QPointF(s * 0.84, s * 0.50));
        p.drawEllipse(QRectF(s * 0.32, s * 0.16, s * 0.36, s * 0.68));
        break;
    }
    case DialogIcon::Link: {
        p.drawRoundedRect(QRectF(s * 0.16, s * 0.30, s * 0.38, s * 0.40), s * 0.14, s * 0.14);
        p.drawRoundedRect(QRectF(s * 0.46, s * 0.30, s * 0.38, s * 0.40), s * 0.14, s * 0.14);
        break;
    }
    case DialogIcon::Cloud: {
        QPainterPath path;
        path.moveTo(s * 0.24, s * 0.68);
        path.lineTo(s * 0.76, s * 0.68);
        path.arcTo(QRectF(s * 0.62, s * 0.42, s * 0.26, s * 0.26), -90, 180);
        path.arcTo(QRectF(s * 0.36, s * 0.24, s * 0.36, s * 0.36), 0, 180);
        path.arcTo(QRectF(s * 0.14, s * 0.44, s * 0.24, s * 0.24), 90, 180);
        path.closeSubpath();
        p.drawPath(path);
        break;
    }
    case DialogIcon::TimeMachine: {
        p.drawEllipse(QRectF(s * 0.16, s * 0.16, s * 0.68, s * 0.68));
        p.drawLine(QPointF(s * 0.50, s * 0.30), QPointF(s * 0.50, s * 0.50));
        p.drawLine(QPointF(s * 0.50, s * 0.50), QPointF(s * 0.68, s * 0.50));
        break;
    }
    case DialogIcon::Plus: {
        p.drawLine(QPointF(s * 0.20, s * 0.50), QPointF(s * 0.80, s * 0.50));
        p.drawLine(QPointF(s * 0.50, s * 0.20), QPointF(s * 0.50, s * 0.80));
        break;
    }
    case DialogIcon::Restore: {
        p.drawLine(QPointF(s * 0.50, s * 0.24), QPointF(s * 0.24, s * 0.50));
        p.drawLine(QPointF(s * 0.24, s * 0.50), QPointF(s * 0.50, s * 0.76));
        p.drawLine(QPointF(s * 0.76, s * 0.24), QPointF(s * 0.50, s * 0.50));
        p.drawLine(QPointF(s * 0.50, s * 0.50), QPointF(s * 0.76, s * 0.76));
        break;
    }
    case DialogIcon::Warning: {
        QPainterPath path;
        path.moveTo(s * 0.50, s * 0.16);
        path.lineTo(s * 0.86, s * 0.80);
        path.lineTo(s * 0.14, s * 0.80);
        path.closeSubpath();
        p.drawPath(path);
        p.drawLine(QPointF(s * 0.50, s * 0.38), QPointF(s * 0.50, s * 0.58));
        p.drawPoint(QPointF(s * 0.50, s * 0.70));
        break;
    }
    case DialogIcon::Package: {
        QPainterPath path;
        path.moveTo(s * 0.50, s * 0.16);
        path.lineTo(s * 0.84, s * 0.34);
        path.lineTo(s * 0.84, s * 0.68);
        path.lineTo(s * 0.50, s * 0.86);
        path.lineTo(s * 0.16, s * 0.68);
        path.lineTo(s * 0.16, s * 0.34);
        path.closeSubpath();
        p.drawPath(path);
        p.drawLine(QPointF(s * 0.50, s * 0.86), QPointF(s * 0.50, s * 0.50));
        p.drawLine(QPointF(s * 0.16, s * 0.34), QPointF(s * 0.50, s * 0.50));
        p.drawLine(QPointF(s * 0.84, s * 0.34), QPointF(s * 0.50, s * 0.50));
        break;
    }
    }

    p.end();
    return QIcon(pix);
}

QString SanitizeFileName(QString name) {
    static const QString forbidden = QStringLiteral("<>:\"/\\|?*");
    for (const auto& ch : forbidden) {
        name.replace(ch, QLatin1Char('_'));
    }
    return name.trimmed();
}

QString SanitizeLibretroName(QString name) {
    static const QString forbidden = QStringLiteral("&*/:`<>?\\|\"");
    for (const auto& ch : forbidden) {
        name.replace(ch, QLatin1Char('_'));
    }
    return name.trimmed();
}

QString GetVerifiedCoverUrlForTid(const QString& tid) {
    static const QHash<QString, QString> s_verified_covers = {
        {QStringLiteral("01007F600B134000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_AssassinsCreedIIIDefinitiveEdition_image500w.jpg")},
        {QStringLiteral("01009B90006DC000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_SuperMarioMaker2_image500w.jpg")},
        {QStringLiteral("0100F3E024DFC000"), QStringLiteral("https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/pnikpcs0uhydw9lw8672")},
        {QStringLiteral("0100FD8022DAA000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/supermariogalaxy2/1x1_NSwitch_SuperMarioGalaxy2_image500w.jpg")},
        {QStringLiteral("058E630A38C70000"), QStringLiteral("https://upload.wikimedia.org/wikipedia/en/d/d9/HellfireCoverSmall.jpg")},
        {QStringLiteral("0100C69018E4A000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_TheLastFaith_image500w.jpg")},
        {QStringLiteral("0100CEA007D08000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_CryptOfTheNecroDancerNintendoSwitchEdition_image500w.jpg")},
        {QStringLiteral("0100B36008F90000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/inazumaelevenvictoryroad/1x1_InazumaElevenVictoryRoad_EN_image500w.jpg")},
        {QStringLiteral("0100CA400E300000"), QStringLiteral("https://img-eshop.cdn.nintendo.net/i/77cf808ec79894dca98a64d9c0b281f3b513992f84897967f8e115891d4cd91f.jpg")},
        {QStringLiteral("0100000000010000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_SuperMarioOdyssey_Alt01_image500w.jpg")},
        {QStringLiteral("01008CF01BAAC000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_TheLegendofZeldaEchoesOfWisdom_image500w.jpg")},
        {QStringLiteral("01005EC01E6A4000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_DaveTheDiver_image500w.jpg")},
        {QStringLiteral("01001BB01E8E2000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/fantasianneodimension/1x1_FantasianNeoDimension_image500w.jpg")},
        {QStringLiteral("010042D00D900000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_LegoStarWarsTheSkywalkerSaga_image500w.jpg")},
        {QStringLiteral("01007EF00011E000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/wii_u_20/SQ_WiiU_TheLegendOfZeldaBreathOfTheWild_image500w.jpg")},
        {QStringLiteral("0100E65002BB8000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_StardewValley_image500w.jpg")},
        {QStringLiteral("0100EAE010560000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_CaptainTsubasaRiseOfNewChampions_image500w.jpg")},
        {QStringLiteral("0100152000022000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioKart8Deluxe_image500w.jpg")},
        {QStringLiteral("010013F009B88000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_XenoCrisis_image500w.jpg")},
        {QStringLiteral("010075D026910000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/poppyplaytimechapter5/1x1_PoppyPlaytimeChapter5_image500w.jpg")},
        {QStringLiteral("0100BC0018138000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_SuperMarioRPG_image500w.jpg")},
        {QStringLiteral("0100F7901971C000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/dungeons4nintendoswitchedition/1x1_Dungeons4NintendoSwitchEdition_image500w.jpg")},
        {QStringLiteral("01009D6022DC2000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/reus2/1x1_Reus2_image500w.jpg")},
        {QStringLiteral("019232F2781D0000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/virtual_console_nintendo_3ds_8/SQ_3DSVC_DrMario_image500w.jpg")},
        {QStringLiteral("01008E20257E0000"), QStringLiteral("https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/zcxmw0qbm6ytnvgf69ey")},
        {QStringLiteral("010015100B514000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_SuperMarioBrosWonder_image500w.jpg")},
        {QStringLiteral("0100F8F00C4F2000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_DCSuperHeroGirlsTeenPower_image500w.jpg")},
        {QStringLiteral("010093801237C000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MetroidDread_image500w.jpg")},
        {QStringLiteral("0100F2200C984000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MortalKombat11_image500w.jpg")},
        {QStringLiteral("0100C2801F22C000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/talesofberseriaremastered/1x1_TalesOfBerseriaRemastered_image500w.jpg")},
        {QStringLiteral("01006560184E6000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_MortalKombat1_image500w.jpg")},
        {QStringLiteral("010034B00E14C000"), QStringLiteral("https://upload.wikimedia.org/wikipedia/en/8/80/Tokyo_2020_game_cover.png")},
        {QStringLiteral("010092A0172E4000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_ItTakesTwo_image500w.jpg")},
        {QStringLiteral("010022201229A000"), QStringLiteral("https://img-eshop.cdn.nintendo.net/i/2035f3f0fc956dc61d691a2d3234974d6416f8175a9fc0989bfb8e6cf9477c92.jpg")},
        {QStringLiteral("01002FC00412C000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_LittleNightmaresCompleteEdition_image500w.jpg")},
        {QStringLiteral("0100BDA01AABC000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/riftofthenecrodancer/1x1_RiftOfTheNecroDancer_image500w.jpg")},
        {QStringLiteral("0100ECD018EBE000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_PaperMarioTheThousandYearDoor_GB_en_image500w.jpg")},
        {QStringLiteral("0100FA501AF90000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_CastlevaniaDominusCollection_image500w.jpg")},
        {QStringLiteral("010033100691A000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_TheComaRecut_image500w.jpg")},
        {QStringLiteral("01849C8CA8080000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_9/SQ_N64_MarioKart64_image500w.jpg")},
        {QStringLiteral("0100FF100FB68000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_FindingTeddyTwoDefinitiveEdition_image500w.jpg")},
        {QStringLiteral("01001AA022B66000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/tentacletango/1x1_TentacleTango_image500w.jpg")},
        {QStringLiteral("0100A31020078000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/thecoma2bcatacomb/1x1_TheComa2BCatacomb_image500w.jpg")},
        {QStringLiteral("0100F43008C44000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/pokemonlegendsza/1x1_NSwitch2_PokemonLegendsZA_KV_GB_en_image500w.jpg")},
        {QStringLiteral("010003000E146000"), QStringLiteral("https://upload.wikimedia.org/wikipedia/en/1/1a/Mario_%26_Sonic_at_the_Olympic_Games_Tokyo_2020_box_art.jpg")},
        {QStringLiteral("0100C3801C786000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_PoppyPlaytimeChapter1_image500w.jpg")},
        {QStringLiteral("010019401051C000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_MarioStrikersBattleLeagueFootball_image500w.jpg")},
        {QStringLiteral("010033001F050000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/ysvstrailsintheskyalternativesaga/1x1_YsVsTrailsInTheSkyAlternativeSaga_image500w.jpg")},
        {QStringLiteral("0100BDE00862A000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioTennisAces_image500w.jpg")},
        {QStringLiteral("01006C900CC60000"), QStringLiteral("https://img-eshop.cdn.nintendo.net/i/fc9a60cfb3a86cc0fbb45cc5377cd3d4ae1fa5dd05ebd8be991480992c809d46.jpg")},
        {QStringLiteral("010028600EBDA000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_SuperMario3DWorldAndBowsersFury_image500w.jpg")},
        {QStringLiteral("01000B900D8B0000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_CadenceOfHyruleCryptOfTheNecroDancerFeaturingTheLegendOfZelda_v2_image500w.jpg")},
        {QStringLiteral("01006DD02868A000"), QStringLiteral("https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/mv8kxcjjajbjx536qx0q")},
        {QStringLiteral("0100FC001ACE0000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/anvilsaga/1x1_AnvilSaga_image500w.jpg")},
        {QStringLiteral("01008F1008DA6000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_DarkestDungeon_image500w.jpg")},
        {QStringLiteral("010020D01AD24000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_AnimalWell_V3_image500w.jpg")},
        {QStringLiteral("010059D020C26000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/marvelcosmicinvasion_1/1x1_MarvelCosmicInvasion_image500w.jpg")},
        {QStringLiteral("01007A2027548000"), QStringLiteral("https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/fg0htmfgjrnu87m4m9oo")},
        {QStringLiteral("0100E1C0252F8000"), QStringLiteral("https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/fj3inknfvf8hvgfjerci")},
        {QStringLiteral("0100EC9010258000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_StreetsOfRage4_image500w.jpg")},
        {QStringLiteral("010040502453E000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/vampirecrawlerstheturbowildcardfromvampiresurvivors/1x1_VampireCrawlersTheTurboWildcardFromVampireSurvivors_image500w.jpg")},
        {QStringLiteral("0100BB901FA12000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/littlebigadventuretwinsensquest/1x1_LittleBigAdventureTwinsensQuest_image500w.jpg")},
        {QStringLiteral("01007DE013A48000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_GoldenForce_image500w.jpg")},
        {QStringLiteral("01052BA7AC450000"), QStringLiteral("https://www.nintendo.com/eu/media/images/03_teaser_module_1_square/games_3/wiiu_download_software_1/TM_WiiUDS_DuckTalesRemastered_image500w.png")},
        {QStringLiteral("01542031DCEC0000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/virtual_console_nintendo_3ds_8/SQ_3DSVC_SuperMarioBros_image500w.jpg")},
        {QStringLiteral("01006BB00C6F0000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_TheLegendOfZeldaLinksAwakening_image500w.jpg")},
        {QStringLiteral("0100217023F6C000"), QStringLiteral("https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/wk30tmoq2t6mvfhlo4ee")},
        {QStringLiteral("0100317013770000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioAndRabbidsSparksOfHope_enGB_image500w.jpg")},
        {QStringLiteral("010036B0034E4000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_SuperMarioParty_image500w.jpg")},
        {QStringLiteral("0100D3801E6CE000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/poppyplaytimechapter2/1x1_PoppyPlaytimeChapter2_image500w.jpg")},
        {QStringLiteral("01001B300B9BE000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_DiabloIIIEternalCollection_image500w.jpg")},
        {QStringLiteral("010026800E304000"), QStringLiteral("https://img-eshop.cdn.nintendo.net/i/7a48b73ce4dbcacbf25a4103ffad0f4414bcefc0a39d94ebcdc28f66e2e09f7d.jpg")},
        {QStringLiteral("010099C022B96000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/supermariogalaxy/1x1_NSwitch_SuperMarioGalaxy_image500w.jpg")},
        {QStringLiteral("0100BAC01E57E000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_YsXNordics_image500w.jpg")},
        {QStringLiteral("010094D023A28000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/drillcore/1x1_DrillCore_image500w.jpg")},
        {QStringLiteral("0100B7C01169C000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_TheComa2ViciousSisters_image500w.jpg")},
        {QStringLiteral("0100307018934000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_Signalis_image500w.jpg")},
        {QStringLiteral("01009720213B0000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/captaintsubasa2worldfighters/1x1_CaptainTsubasa2WorldFighters_image500w.jpg")},
        {QStringLiteral("01005CF01E784000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_TeenageMutantNinjaTurtlesSplinteredFate_new_image500w.jpg")},
        {QStringLiteral("01006D0017F7A000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_MarioLuigiBrothership_Base_GB_en_image500w.jpg")},
        {QStringLiteral("010063301BD50000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/superrobotwarsy/1x1_SuperRobotWarsY_image500w.jpg")},
        {QStringLiteral("0132B3143DF50000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/virtual_console_nintendo_3ds_8/SQ_3DSVC_SuperMarioBros_image500w.jpg")},
        {QStringLiteral("01002C0008E52000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_TalesOfVesperiaDefinitiveEdition_image500w.jpg")},
        {QStringLiteral("0100A3900C3E2000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_PaperMarioTheOrigamiKing_image500w.jpg")},
        {QStringLiteral("0100FBE015910000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_TheLegendOfHeroesTrailsToAzure_image500w.jpg")},
        {QStringLiteral("0100C6A0235D4000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/deviljam/1x1_DevilJam_image500w.jpg")},
        {QStringLiteral("0100EA80032EA000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_NewSuperMarioBrosUDeluxe_image500w.jpg")},
        {QStringLiteral("0100A4601ECA8000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_CryptCustodian_image500w.jpg")},
        {QStringLiteral("01005E701D168000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/talesofgracesfremastered/1x1_TalesOfGracesFRemastered_image500w.jpg")},
        {QStringLiteral("010044700DEB0000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_AssassinsCreedTheRebelCollection_image500w.jpg")},
        {QStringLiteral("010066101A55A000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/littlenightmaresiii_1/1x1_LittleNightmaresIII_image500w.jpg")},
        {QStringLiteral("01008BA02525A000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_2_games/dispatchns2e/1x1_DispatchNS2E_image500w.jpg")},
        {QStringLiteral("9B485EB8"), QStringLiteral("https://upload.wikimedia.org/wikipedia/en/a/a5/Grand_Theft_Auto_V.png")},
        {QStringLiteral("0100852026502000"), QStringLiteral("https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/pgsmphppjax0yb5aydgk")},
        {QStringLiteral("010097100EDD6000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_LittleNightmaresII_image500w.jpg")},
        {QStringLiteral("0100622020F5A000"), QStringLiteral("https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/ufxlo3aficvsyiamjzg7")},
        {QStringLiteral("0100E5E01C098000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_DarkestDungeonII_image500w.jpg")},
        {QStringLiteral("01006FE013472000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioPartySuperStars_image500w.jpg")},
        {QStringLiteral("010057901E9E6000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/underlinguprising/1x1_UnderlingUprising_image500w.jpg")},
        {QStringLiteral("0100304027592000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/urbanjungle/1x1_UrbanJungle_image500w.jpg")},
        {QStringLiteral("0100B11027658000"), QStringLiteral("https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/xnznx3wpdmxfyrjxwfq6")},
        {QStringLiteral("0100965017338000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_SuperMarioPartyJamboree_BASE_image500w.jpg")},
        {QStringLiteral("0100646009FBE000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_DeadCells_image500w.jpg")},
        {QStringLiteral("01009A5009A9E000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_ShiningResonanceRefrain_image500w.jpg")},
        {QStringLiteral("010040F01EC60000"), QStringLiteral("https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/uuov0vj1qffnjd27os5d")},
        {QStringLiteral("0100726014352000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_DiabloIIResurrected_image500w.jpg")},
        {QStringLiteral("010067300059A000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioAndRabbidsKingdomBattle_EU_image500w.jpg")},
        {QStringLiteral("0100D59022590000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/scottpilgrimex/1x1_ScottPilgrimEx_image500w.jpg")},
        {QStringLiteral("010004D00A9C0000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_Aggelos_image500w.jpg")},
        {QStringLiteral("01002DA013484000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_TheLegendOfZeldaSkywardSwordHD_image500w.jpg")},
        {QStringLiteral("0100BD601EC3E000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/poppyplaytimechapter3/1x1_PoppyPlaytimeChapter3_image500w.jpg")},
        {QStringLiteral("010089A0197E4000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_VampireSurvivors_image500w.jpg")},
        {QStringLiteral("01002EF01A316000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_Brotato_image500w.jpg")},
        {QStringLiteral("010058C017024000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_Dungeon3NintendoSwitchEdition_image500w.jpg")},
        {QStringLiteral("0100A2902051A000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/poppyplaytimechapter4/1x1_PoppyPlaytimeChapter4_image500w.jpg")},
        {QStringLiteral("0100670014482000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_AssassinsCreedTheEzioCollection_image500w.jpg")},
        {QStringLiteral("0100AC300919A000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_Firewatch_image500w.jpg")},
        {QStringLiteral("0100F1101BB9E000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/talesofxilliaremastered/1x1_TalesOfXilliaRemastered_image500w.jpg")},
        {QStringLiteral("0100919027DBE000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/thecoma3bloodlines/1x1_TheComa3Bloodlines_image500w.jpg")},
        {QStringLiteral("0100B51020B68000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/terminator2dnofate/1x1_Terminator2DNoFate_image500w.jpg")},
        {QStringLiteral("010097F018538000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_DaveTheDiver_image500w.jpg")},
        {QStringLiteral("01001B90277BE000"), QStringLiteral("https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/sm89rnvoxaacheso2a9b")},
        {QStringLiteral("0100EB60202C8000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/kalanoro/1x1_Kalanoro_image500w.jpg")},
        {QStringLiteral("01008970149B0000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_RabbidsPartyOfLegends_EN_image500w.jpg")},
        {QStringLiteral("0100A410169A4000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_TalesOfSymphoniaRemastered_image500w.jpg")},
        {QStringLiteral("0100F2C0115B6000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_TloZTearsOfTheKingdom_BASE_image500w.jpg")},
        {QStringLiteral("010027901C89C000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/hellokittyislandadventure/1x1_HelloKittyIslandAdventure_image500w.jpg")},
        {QStringLiteral("01000EB0276F2000"), QStringLiteral("https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/garfieldescapefrommonday/1x1_GarfieldEscapeFromMonday_image500w.jpg")},
        {QStringLiteral("0100B99019412000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_MarioVsDonkeyKong_image500w.jpg")},
        {QStringLiteral("0100C9C00E25C000"), QStringLiteral("https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioGolfSuperRush_image500w.jpg")}
    };
    return s_verified_covers.value(tid.toUpper());
}

QString LocalizeSizeString(QString size_str) {
    if (size_str.isEmpty()) return size_str;
    std::string lang = UISettings::values.language.GetValue();
    if (lang.empty()) {
        lang = QLocale::system().name().toStdString();
    }
    const QString gb_str = StormLang11(
        QStringLiteral("ГБ"), QStringLiteral("GB"), QStringLiteral("GB"), QStringLiteral("Go"),
        QStringLiteral("GB"), QStringLiteral("GB"), QStringLiteral("GB"), QStringLiteral("GB"),
        QStringLiteral("GB"), QStringLiteral("GB"), QStringLiteral("GB"), QStringLiteral("जीबी"));
    const QString mb_str = StormLang11(
        QStringLiteral("МБ"), QStringLiteral("MB"), QStringLiteral("MB"), QStringLiteral("Mo"),
        QStringLiteral("MB"), QStringLiteral("MB"), QStringLiteral("MB"), QStringLiteral("MB"),
        QStringLiteral("MB"), QStringLiteral("MB"), QStringLiteral("MB"), QStringLiteral("एमबी"));
    const QString kb_str = StormLang11(
        QStringLiteral("КБ"), QStringLiteral("KB"), QStringLiteral("KB"), QStringLiteral("ko"),
        QStringLiteral("KB"), QStringLiteral("KB"), QStringLiteral("KB"), QStringLiteral("KB"),
        QStringLiteral("KB"), QStringLiteral("KB"), QStringLiteral("KB"), QStringLiteral("केबी"));
    const QString b_str = StormLang11(
        QStringLiteral("Б"), QStringLiteral("B"), QStringLiteral("B"), QStringLiteral("o"),
        QStringLiteral("B"), QStringLiteral("B"), QStringLiteral("B"), QStringLiteral("B"),
        QStringLiteral("B"), QStringLiteral("B"), QStringLiteral("B"), QStringLiteral("बी"));

    static const QRegularExpression gb_rx(QStringLiteral(R"(\b(ГБ|GB|Go|जीबी)\b)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression mb_rx(QStringLiteral(R"(\b(МБ|MB|Mo|एमबी)\b)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression kb_rx(QStringLiteral(R"(\b(КБ|KB|ko|केबी)\b)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression b_rx(QStringLiteral(R"((?<=\s|^)(Б|B|o|बी)(?=\s|$))"), QRegularExpression::CaseInsensitiveOption);

    size_str.replace(gb_rx, gb_str);
    size_str.replace(mb_rx, mb_str);
    size_str.replace(kb_rx, kb_str);
    size_str.replace(b_rx, b_str);

    if (lang.rfind("ru", 0) == 0 || lang.rfind("fr", 0) == 0) {
        size_str.replace(QLatin1Char('.'), QLatin1Char(','));
    } else {
        size_str.replace(QLatin1Char(','), QLatin1Char('.'));
    }
    return size_str;
}

const QMap<QString, QVector<KnownCloudVariant>>& GetKnownCloudVariants() {
    static const QMap<QString, QVector<KnownCloudVariant>> s_map;
    return s_map;
}

int ExtractModCount(const QString& title, const QString& final_title, const QStringList& text_langs) {
    static const QRegularExpression mod_regex(
        QStringLiteral(R"((?:\+|[\(\[])(\d+)\s*(?:M\b|MOD\b))"),
        QRegularExpression::CaseInsensitiveOption);

    auto match = mod_regex.match(final_title);
    if (match.hasMatch()) {
        bool ok = false;
        const int count = match.captured(1).toInt(&ok);
        if (ok && count > 0) return count;
    }

    match = mod_regex.match(title);
    if (match.hasMatch()) {
        bool ok = false;
        const int count = match.captured(1).toInt(&ok);
        if (ok && count > 0) return count;
    }

    const QString combined = (title + QLatin1Char(' ') + final_title).toLower();
    if (combined.contains(QStringLiteral("mod")) ||
        combined.contains(QStringLiteral("русификатор")) ||
        combined.contains(QStringLiteral("озвучка"))) {
        return 1;
    }

    for (const auto& l : text_langs) {
        const QString lower_l = l.toLower();
        if (lower_l.contains(QStringLiteral("mod")) ||
            lower_l.contains(QStringLiteral("русификатор")) ||
            lower_l.contains(QStringLiteral("озвучка"))) {
            return 1;
        }
    }

    return 0;
}

class StormWorldDlcListDialog : public QDialog {
public:
    StormWorldDlcListDialog(QWidget* parent, const StormWorldGame& game)
        : QDialog(parent) {
        const QString disp_title = game.final_title.isEmpty() ? game.title : game.final_title;
        setWindowTitle(tr("STORM SWITCH - Дополнения: %1").arg(disp_title));
        resize(740, 500);
        setMinimumSize(620, 380);

        const StormTheme::Palette pal = StormTheme::GetThemePalette();
        const QString ui_font = StormDesign::ResolveActiveUiFontFamily();
        QFont dlg_font = font();
        dlg_font.setFamily(ui_font);
        setFont(dlg_font);
        setStyleSheet(QStringLiteral(
            "QDialog {"
            "    background-color: %1;"
            "    color: %2;"
            "    font-family: \"%11\", \"Segoe UI\", sans-serif;"
            "}"
            "QFrame#HeaderBox {"
            "    background: %3;"
            "    border: none;"
            "    border-radius: 10px;"
            "    padding: 10px;"
            "}"
            "QTreeWidget {"
            "    background-color: %5;"
            "    border: none;"
            "    border-radius: 8px;"
            "    color: %2;"
            "    alternate-background-color: %1;"
            "    outline: none;"
            "}"
            "QTreeWidget::item {"
            "    height: 32px;"
            "    padding: 4px;"
            "}"
            "QTreeWidget::item:hover {"
            "    background: %6;"
            "}"
            "QTreeWidget::item:selected {"
            "    background: %7;"
            "    color: %8;"
            "}"
            "QHeaderView::section {"
            "    background-color: %3;"
            "    color: %8;"
            "    font-weight: bold;"
            "    padding: 6px;"
            "    border: none;"
            "    border-bottom: 1px solid %4;"
            "}"
            "QPushButton {"
            "    background-color: %8;"
            "    border: none;"
            "    border-radius: 6px;"
            "    color: %9;"
            "    font-weight: bold;"
            "    font-size: 12px;"
            "    padding: 8px 26px;"
            "    min-height: 24px;"
            "}"
            "QPushButton:hover {"
            "    background-color: %10;"
            "    border: none;"
            "    color: %9;"
            "}"
            "QPushButton:pressed {"
            "    background-color: %8;"
            "    border: none;"
            "    padding: 8px 26px;"
            "    color: %9;"
            "}"
        ).arg(
            pal.bg,
            pal.textPrimary,
            pal.surface,
            pal.border,
            pal.inputBg,
            pal.itemHover,
            pal.itemSelected,
            pal.accent,
            StormTheme::ContrastTextForHex(pal.accent),
            pal.accentHover,
            ui_font
        ));

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 16);
        layout->setSpacing(12);

        // Header Box
        auto* header_box = new QFrame(this);
        header_box->setObjectName(QStringLiteral("HeaderBox"));
        auto* header_layout = new QHBoxLayout(header_box);
        header_layout->setContentsMargins(14, 10, 14, 10);
        header_layout->setSpacing(14);

        auto* icon_label = new QLabel(header_box);
        icon_label->setPixmap(MakeDialogVectorIcon(DialogIcon::Package, QColor(pal.accent), 24).pixmap(24, 24));
        icon_label->setStyleSheet(QStringLiteral("font-size: 28px; background: transparent;"));
        header_layout->addWidget(icon_label);

        auto* header_text_layout = new QVBoxLayout();
        header_text_layout->setSpacing(3);

        auto* title_lbl = new QLabel(disp_title, header_box);
        title_lbl->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: bold; color: %1;").arg(pal.textPrimary));
        title_lbl->setWordWrap(true);
        header_text_layout->addWidget(title_lbl);

        auto* meta_lbl = new QLabel(
            tr("Title ID: %1  •  Всего дополнений (DLC): %2")
                .arg(game.serial_id.isEmpty() ? tr("-") : game.serial_id)
                .arg(game.dlc_count),
            header_box);
        meta_lbl->setStyleSheet(QStringLiteral("font-size: 12px; color: %1; font-family: monospace; font-weight: bold;").arg(StormTheme::GetThemePalette().accent));
        header_text_layout->addWidget(meta_lbl);

        header_layout->addLayout(header_text_layout, 1);
        layout->addWidget(header_box);

        // Tree
        auto* tree = new QTreeWidget(this);
        tree->setHeaderLabels({
            tr("№"),
            tr("Title ID"),
            tr("Название дополнения"),
            tr("Версия"),
            tr("Статус")
        });
        tree->setRootIsDecorated(false);
        tree->setAlternatingRowColors(true);

        tree->headerItem()->setTextAlignment(0, Qt::AlignCenter);
        tree->headerItem()->setTextAlignment(1, Qt::AlignCenter);
        tree->headerItem()->setTextAlignment(2, Qt::AlignLeft | Qt::AlignVCenter);
        tree->headerItem()->setTextAlignment(3, Qt::AlignCenter);
        tree->headerItem()->setTextAlignment(4, Qt::AlignCenter);

        tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        tree->header()->setSectionResizeMode(2, QHeaderView::Stretch);
        tree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        tree->header()->setSectionResizeMode(4, QHeaderView::ResizeToContents);

        bool ok = false;
        const u64 tid = game.serial_id.toULongLong(&ok, 16);
        const QString ok_fg = pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#00FF66");
        std::vector<TitleDB::Entry> dlcs;

        if (!game.dlcs.isEmpty()) {
            for (int i = 0; i < game.dlcs.size(); ++i) {
                const auto& d = game.dlcs[i];
                auto* item = new QTreeWidgetItem(tree);
                item->setText(0, QString::number(i + 1));
                item->setTextAlignment(0, Qt::AlignCenter);
                item->setText(1, d.id.isEmpty() ? (ok ? QStringLiteral("%1").arg(tid + 0x1000ULL + static_cast<u64>(i + 1), 16, 16, QLatin1Char('0')).toUpper() : QStringLiteral("-")) : d.id.toUpper());
                item->setText(2, d.name.isEmpty() ? tr("Официальное дополнение (DLC #%1)").arg(i + 1) : d.name);
                item->setText(3, d.version.isEmpty() ? (game.version.isEmpty() ? QStringLiteral("1.0.0") : game.version) : d.version);
                item->setText(4, tr("Доступно в пакете"));

                item->setTextAlignment(1, Qt::AlignCenter);
                item->setTextAlignment(3, Qt::AlignCenter);
                item->setTextAlignment(4, Qt::AlignCenter);
                item->setForeground(1, QBrush(QColor(pal.accent)));
                item->setForeground(2, QBrush(QColor(pal.textPrimary)));
                item->setForeground(4, QBrush(QColor(ok_fg)));
            }
        } else {
            if (ok && tid != 0) {
                TitleDB::TitleDatabase::Instance().WaitLoaded(std::chrono::milliseconds(1500));
                dlcs = TitleDB::TitleDatabase::Instance().GetDlcs(tid);
            }

            const int total_items = std::max(static_cast<int>(dlcs.size()), game.dlc_count);
            if (total_items > 0) {
                for (int i = 0; i < total_items; ++i) {
                    auto* item = new QTreeWidgetItem(tree);
                    item->setText(0, QString::number(i + 1));
                    item->setTextAlignment(0, Qt::AlignCenter);

                    if (i < static_cast<int>(dlcs.size())) {
                        const auto& d = dlcs[i];
                        item->setText(1, QString::fromStdString(d.id).toUpper());
                        item->setText(2, QString::fromStdString(d.name.empty() ? ("DLC Pack " + std::to_string(i + 1)) : d.name));
                        item->setText(3, QString::fromStdString(d.version.empty() ? "1.0.0" : d.version));
                        item->setText(4, tr("Доступно в пакете"));
                    } else {
                        const u64 dlc_tid = ok ? (tid + 0x1000ULL + static_cast<u64>(i)) : 0ULL;
                        item->setText(1, dlc_tid != 0 ? QStringLiteral("%1").arg(dlc_tid, 16, 16, QLatin1Char('0')).toUpper() : QStringLiteral("-"));
                        item->setText(2, tr("Официальный контент (DLC #%1)").arg(i + 1));
                        item->setText(3, game.version.isEmpty() ? QStringLiteral("1.0.0") : game.version);
                        item->setText(4, tr("Включено в релиз"));
                    }

                    item->setTextAlignment(1, Qt::AlignCenter);
                    item->setTextAlignment(3, Qt::AlignCenter);
                    item->setTextAlignment(4, Qt::AlignCenter);
                    item->setForeground(1, QBrush(QColor(pal.accent)));
                    item->setForeground(2, QBrush(QColor(pal.textPrimary)));
                    item->setForeground(4, QBrush(QColor(ok_fg)));
                }
            } else {
                auto* item = new QTreeWidgetItem(tree);
                item->setText(0, QStringLiteral("-"));
                item->setText(1, QStringLiteral("-"));
                item->setText(2, tr("Для данной игры официальные дополнения не обнаружены"));
                item->setText(3, QStringLiteral("-"));
                item->setText(4, tr("Нет данных"));
                item->setForeground(2, QBrush(QColor(pal.textSecondary)));
            }
        }

        layout->addWidget(tree, 1);

        // Close Button
        auto* btn_layout = new QHBoxLayout();
        btn_layout->addStretch(1);
        auto* close_btn = new QPushButton(tr("Закрыть"), this);
        close_btn->setCursor(Qt::PointingHandCursor);
        connect(close_btn, &QPushButton::clicked, this, &QDialog::accept);
        btn_layout->addWidget(close_btn);
        layout->addLayout(btn_layout);
    }
};

int ExtractModCountFast(const QString bitand str) {
    static const QRegularExpression m_regex(QStringLiteral(R"((?:[+([{\s]|^)(\d+)m(?:[+)\]}\s]|$))"), QRegularExpression::CaseInsensitiveOption);
    const auto match = m_regex.match(str);
    if (match.hasMatch()) {
        return match.captured(1).toInt();
    }
    static const QRegularExpression word_regex(QStringLiteral(R"((?:\bmod\b)|(?:\bмод\b)|русификатор|озвучка)"), QRegularExpression::CaseInsensitiveOption);
    if (str.contains(word_regex)) {
        return 1;
    }
    return 0;
}

int ExtractDlcCountFast(const QString bitand str) {
    static const QRegularExpression d_regex(QStringLiteral(R"((?:[+([{\s]|^)(\d+)d(?:[+)\]}\s]|$))"), QRegularExpression::CaseInsensitiveOption);
    const auto match = d_regex.match(str);
    if (match.hasMatch()) {
        return match.captured(1).toInt();
    }
    if (str.contains(QStringLiteral("dlc"), Qt::CaseInsensitive)) {
        return 1;
    }
    return 0;
}

void ExecStormWorldDlcListDialog(QWidget* parent, const StormWorldGame& game) {
    StormWorldDlcListDialog dlg(parent, game);
    dlg.exec();
}

bool IsAuxiliarySubfolder(const QString& path_str) {
    QString norm = QDir::fromNativeSeparators(path_str).trimmed();
    while (norm.endsWith(QLatin1Char('/'))) {
        norm.chop(1);
    }
    const QString lower = norm.toLower();
    if (lower.isEmpty() || lower == QStringLiteral("sdmc") ||
        lower == QStringLiteral("usernand") || lower == QStringLiteral("sysnand")) {
        return true;
    }
    if (lower.endsWith(QStringLiteral("/rutracker_downloads")) || lower.contains(QStringLiteral("/rutracker_downloads/")) ||
        lower.endsWith(QStringLiteral("/cheats")) || lower.contains(QStringLiteral("/cheats/")) ||
        lower.endsWith(QStringLiteral("/mods")) || lower.contains(QStringLiteral("/mods/")) ||
        lower.endsWith(QStringLiteral("/patch")) || lower.contains(QStringLiteral("/patch/")) ||
        lower.endsWith(QStringLiteral("/60fps")) || lower.contains(QStringLiteral("/60fps/")) ||
        lower.endsWith(QStringLiteral("/savestates")) || lower.contains(QStringLiteral("/load/"))) {
        return true;
    }
    return false;
}


QString NormalizeSha256Hex(QString value) {
    value = value.trimmed();
    if (value.startsWith(QStringLiteral("sha256:"), Qt::CaseInsensitive)) {
        value = value.mid(7).trimmed();
    } else if (value.startsWith(QStringLiteral("sha-256="), Qt::CaseInsensitive)) {
        value = value.mid(8).trimmed();
    }
    value.remove(QLatin1Char('"'));
    value = value.toLower();
    static const QRegularExpression hex64_rx(QStringLiteral("^[0-9a-f]{64}$"));
    return hex64_rx.match(value).hasMatch() ? value : QString();
}

QString ExtractSha256FromJson(const QJsonObject& obj) {
    for (const auto& key : {QStringLiteral("sha256"), QStringLiteral("sha256sum"),
                            QStringLiteral("fileSha256"), QStringLiteral("checksum"),
                            QStringLiteral("digest")}) {
        if (obj.contains(key)) {
            const QString normalized = NormalizeSha256Hex(obj[key].toString());
            if (!normalized.isEmpty()) {
                return normalized;
            }
        }
    }
    return {};
}

QString ExtractSha256FromReplyHeaders(const QNetworkReply* reply) {
    if (!reply) {
        return {};
    }
    for (const char* hdr : {"X-Checksum-SHA256", "X-Content-SHA256", "X-SHA256", "X-File-SHA256"}) {
        const QByteArray raw = reply->rawHeader(hdr);
        if (!raw.isEmpty()) {
            const QString normalized = NormalizeSha256Hex(QString::fromUtf8(raw));
            if (!normalized.isEmpty()) {
                return normalized;
            }
        }
    }
    return {};
}

QString ComputeFileSha256Hex(const QString& file_path) {
    QFile file(file_path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    QByteArray chunk;
    chunk.resize(1024 * 1024);
    while (!file.atEnd()) {
        const qint64 n = file.read(chunk.data(), chunk.size());
        if (n < 0) {
            return {};
        }
        if (n > 0) {
            hasher.addData(QByteArrayView(chunk.constData(), n));
        }
    }
    return QString::fromLatin1(hasher.result().toHex());
}


} // namespace StormGamesWorldInternal
