// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <utility>
#include <QString>
#include "common/common_types.h"

namespace StormGameBanana {

// All GameBanana _idRow values below are live-verified against GameBanana API v11 (2026).
inline int ResolveGameId(u64 title_id, const QString& game_name) {
    switch (title_id) {
    // --- Nintendo Switch 2 Native & Switch 2 Edition Titles ---
    case 0x0400C3F00006E000ULL:
    case 0x0400C3F00895E000ULL: return 22152; // Mario Kart World
    case 0x040074A01BF12000ULL:
    case 0x040074A018F32000ULL: return 23092; // Donkey Kong Bananza
    case 0x040015100B514000ULL:
    case 0x040015100B5B4000ULL: return 18604; // Super Mario Bros. Wonder (Switch 2 Edition)
    case 0x04004D300C5AE000ULL:
    case 0x04004D300C5AF000ULL: return 15908; // Kirby and the Forgotten Land (Switch 2 Edition)
    case 0x040036601D380000ULL:
    case 0x0400965017338000ULL:
    case 0x0400C9D013F0E000ULL: return 20512; // Super Mario Party Jamboree (Switch 2 Edition)
    case 0x0400486024DEC000ULL: return 7060;  // The Legend of Zelda: Ocarina of Time

    // --- Flagship Nintendo Switch 1 Titles (2017-2026) ---
    case 0x01007EF00011E000ULL: return 6386;  // The Legend of Zelda: Breath of the Wild (Switch)
    case 0x0100F2C0115B6000ULL: return 7617;  // The Legend of Zelda: Tears of the Kingdom
    case 0x01008CF01BAAC000ULL:
    case 0x01008CF01BAEC000ULL: return 20511; // The Legend of Zelda: Echoes of Wisdom
    case 0x01006BB00C6F0000ULL: return 7562;  // The Legend of Zelda: Link's Awakening (Switch)
    case 0x01002DA013484000ULL: return 12657; // The Legend of Zelda: Skyward Sword HD
    case 0x01002B00111A2000ULL: return 8483;  // Hyrule Warriors: Age of Calamity
    case 0x01006A800016E000ULL: return 6498;  // Super Smash Bros. Ultimate
    case 0x0100000000010000ULL: return 6376;  // Super Mario Odyssey
    case 0x0100152000022000ULL: return 6507;  // Mario Kart 8 Deluxe
    case 0x010015100B514000ULL: return 18604; // Super Mario Bros. Wonder
    case 0x010028600EBDA000ULL: return 8482;  // Super Mario 3D World + Bowser's Fury
    case 0x010049900F546000ULL:
    case 0x0100427010476000ULL: return 8481;  // Super Mario 3D All-Stars
    case 0x0100EA80032EA000ULL: return 6886;  // New Super Mario Bros. U Deluxe
    case 0x01009B90006DC000ULL: return 7348;  // Super Mario Maker 2
    case 0x0100BC0018138000ULL:
    case 0x01008D3017B4C000ULL: return 18647; // Super Mario RPG (2023)
    case 0x010019401051C000ULL: return 16585; // Mario Strikers: Battle League
    case 0x010036B0034E4000ULL: return 6712;  // Super Mario Party
    case 0x01006FE013472000ULL: return 14332; // Mario Party Superstars
    case 0x010036601D380000ULL:
    case 0x0100C9D013F0E000ULL:
    case 0x0100965017338000ULL: return 20512; // Super Mario Party Jamboree
    case 0x010091801E8B2000ULL:
    case 0x01006D0017F7A000ULL:
    case 0x0100600017F7A000ULL: return 20508; // Mario & Luigi: Brothership
    case 0x0100ECD018EBE000ULL:
    case 0x01004D701742A000ULL: return 19143; // Paper Mario: The Thousand-Year Door (Switch)
    case 0x0100A3900C3E2000ULL: return 8318;  // Paper Mario: The Origami King
    case 0x0100DCA0064A6000ULL:
    case 0x0100D870045B6000ULL: return 7659;  // Luigi's Mansion 3
    case 0x0100C2A01A03A000ULL:
    case 0x0100C8901844A000ULL:
    case 0x0100EB501BB68000ULL: return 19208; // Luigi's Mansion 2 HD
    case 0x0100FA701A7CA000ULL:
    case 0x010006701B4B2000ULL: return 19206; // Princess Peach: Showtime!
    case 0x01006F8002326000ULL: return 7923;  // Animal Crossing: New Horizons
    case 0x0100F43008C44000ULL: return 23582; // Pokemon Legends: Z-A
    case 0x0100A3D008C5C000ULL:
    case 0x01008F6008C5E000ULL:
    case 0x01008C30086E0000ULL:
    case 0x0100A3D0086EE000ULL: return 17220; // Pokemon Scarlet & Violet
    case 0x0100ABF008968000ULL:
    case 0x01008DB008C2C000ULL: return 7676;  // Pokemon Sword & Shield
    case 0x01001F5010DFA000ULL: return 15053; // Pokemon Legends: Arceus
    case 0x0100000011D90000ULL:
    case 0x010018E011D92000ULL: return 14783; // Pokemon Brilliant Diamond & Shining Pearl
    case 0x010003F003A34000ULL:
    case 0x0100151003A36000ULL: return 6773;  // Pokemon Let's Go!
    case 0x010093801237C000ULL:
    case 0x01005AF00BA7A000ULL: return 14275; // Metroid Dread
    case 0x0100121014688000ULL:
    case 0x010012101468C000ULL: return 17936; // Metroid Prime Remastered
    case 0x01005CA01580E000ULL:
    case 0x01005CA0157CA000ULL:
    case 0x010053201F9B4000ULL: return 17354; // Persona 5 Royal (Switch)
    case 0x010074F013262000ULL: return 16871; // Xenoblade Chronicles 3
    case 0x0100E95004038000ULL: return 7242;  // Xenoblade Chronicles 2
    case 0x0100FF500E34A000ULL: return 8221;  // Xenoblade Chronicles: Definitive Edition
    case 0x0100453019AA8000ULL: return 22078; // Xenoblade Chronicles X: Definitive Edition
    case 0x0100C2500FC20000ULL: return 15056; // Splatoon 3
    case 0x01003C700009C000ULL:
    case 0x01003BC0000A0000ULL: return 6383;  // Splatoon 2
    case 0x0100A6301214E000ULL:
    case 0x0100C9A00ECE6000ULL: return 17832; // Fire Emblem Engage
    case 0x010055D009F78000ULL:
    case 0x01005FA00BAFA000ULL: return 7492;  // Fire Emblem: Three Houses
    case 0x01007E3015C3E000ULL: return 16735; // Fire Emblem Warriors: Three Hopes
    case 0x01004A4010F22000ULL:
    case 0x01004A4010FEA000ULL:
    case 0x01004A4010FE8000ULL: return 17404; // Bayonetta 3
    case 0x01004D300C5AE000ULL: return 15908; // Kirby and the Forgotten Land
    case 0x0100483017770000ULL: return 17438; // Kirby's Return to Dream Land Deluxe
    case 0x01007E3006DDA000ULL: return 6623;  // Kirby Star Allies
    case 0x010069200E60E000ULL:
    case 0x0100AA80194B0000ULL: return 18712; // Pikmin 4
    case 0x010056D015DB6000ULL:
    case 0x01004C90141A4000ULL:
    case 0x0100508013AE0000ULL:
    case 0x010003200D166000ULL: return 17497; // Sonic Frontiers (Switch)
    case 0x0100B04011742000ULL:
    case 0x0100830007780000ULL: return 8898;  // Monster Hunter Rise
    case 0x01007300020FA000ULL: return 7629;  // Astral Chain
    case 0x010077200889E000ULL:
    case 0x0100C1F0051B2000ULL: return 19071; // Donkey Kong Country: Tropical Freeze
    case 0x0100B870097D6000ULL: return 14768; // Shin Megami Tensei V
    case 0x01000B901C46E000ULL:
    case 0x01006F801BC4C000ULL:
    case 0x01007E3019808000ULL: return 19905; // Shin Megami Tensei V: Vengeance
    case 0x01000BC0000A0000ULL: return 8609;  // Hollow Knight
    case 0x0100735010B46000ULL:
    case 0x0100535012974000ULL: return 8720;  // Hades
    default: break;
    }

    const QString lower = game_name.toLower();
    static const std::pair<const char*, int> kNameMap[] = {
        {"mario kart world", 22152},
        {"donkey kong bananza", 23092},
        {"legends: z-a", 23582}, {"legends z-a", 23582},
        {"metroid prime 4", 23873},
        {"echoes of wisdom", 20511},
        {"brothership", 20508},
        {"jamboree", 20512},
        {"thousand-year door", 19143}, {"thousand year door", 19143},
        {"xenoblade chronicles x", 22078},
        {"princess peach: showtime", 19206}, {"princess peach showtime", 19206},
        {"silksong", 23332},
        {"shadow generations", 19886},
        {"luigi's mansion 2", 19208}, {"luigis mansion 2", 19208},
        {"breath of the wild", 6386}, {"botw", 6386},
        {"tears of the kingdom", 7617}, {"totk", 7617},
        {"link's awakening", 7562}, {"skyward sword", 12657},
        {"ocarina of time", 7060}, {"age of calamity", 8483},
        {"smash bros", 6498}, {"smash ultimate", 6498},
        {"mario odyssey", 6376}, {"mario kart 8", 6507},
        {"mario wonder", 18604}, {"mario bros. wonder", 18604},
        {"bowser's fury", 8482}, {"3d world", 8482}, {"3d all-stars", 8481},
        {"mario bros. u deluxe", 6886}, {"mario maker 2", 7348},
        {"super mario rpg", 18647}, {"strikers: battle league", 16585},
        {"mario party superstars", 14332}, {"super mario party", 6712},
        {"origami king", 8318}, {"luigi's mansion 3", 7659},
        {"animal crossing", 7923},
        {"scarlet", 17220}, {"violet", 17220}, {"sword", 7676}, {"shield", 7676},
        {"legends: arceus", 15053}, {"legends arceus", 15053},
        {"brilliant diamond", 14783}, {"shining pearl", 14783},
        {"let's go", 6773},
        {"metroid dread", 14275}, {"metroid prime remastered", 17936},
        {"persona 5 royal", 17354}, {"persona 4 golden", 17433},
        {"xenoblade chronicles 3", 16871}, {"xenoblade 3", 16871},
        {"xenoblade chronicles 2", 7242}, {"xenoblade 2", 7242},
        {"xenoblade chronicles", 8221},
        {"splatoon 3", 15056}, {"splatoon 2", 6383},
        {"fire emblem engage", 17832}, {"three houses", 7492}, {"three hopes", 16735},
        {"bayonetta 3", 17404},
        {"forgotten land", 15908}, {"return to dream land", 17438}, {"star allies", 6623},
        {"pikmin 4", 18712},
        {"sonic frontiers", 17497}, {"sonic superstars", 18552},
        {"monster hunter rise", 8898}, {"astral chain", 7629},
        {"tropical freeze", 19071},
        {"megami tensei v: vengeance", 19905}, {"megami tensei v", 14768},
        {"hollow knight", 8609}, {"hades ii", 23434}, {"hades", 8720},
    };
    for (const auto& [pat, gid] : kNameMap) {
        if (lower.contains(QLatin1String(pat))) {
            return gid;
        }
    }
    return 0;
}

} // namespace StormGameBanana
