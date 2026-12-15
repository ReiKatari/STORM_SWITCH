// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <filesystem>
#include <fstream>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "core/hle/service/stub_telemetry.h"

namespace Service {

TEST_CASE("StubTelemetry aggregates per-game stub frequency and merges JSON across sessions",
          "[core][hle][stub_telemetry]") {
    auto& telemetry = StubTelemetry::Get();

    const auto temp_dir =
        std::filesystem::temp_directory_path() /
        ("storm_stub_telemetry_test_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    // Session 1
    telemetry.BeginSession(0x0100123456780000ULL, "UnitTestGame");
    {
        ScopedDispatchContext ctx{"nifm:u", 15, "GetAppletInfo"};
        REQUIRE(RecordCurrentStub());
        REQUIRE_FALSE(RecordCurrentStub());
        REQUIRE_FALSE(RecordCurrentStub());
    }
    {
        ScopedDispatchContext ctx{"hid", 300, "GetPalmaConnectionHandle"};
        REQUIRE(RecordCurrentStub());
    }
    REQUIRE(telemetry.RecordUnimplemented("acc:u1", 150, "CreateAuthorizationRequest"));
    REQUIRE_FALSE(telemetry.RecordUnimplemented("acc:u1", 150, "CreateAuthorizationRequest"));

    const auto snap1 = telemetry.GetSnapshot();
    REQUIRE(snap1.size() == 3);
    REQUIRE(snap1[0].service == "nifm:u");
    REQUIRE(snap1[0].function == "GetAppletInfo");
    REQUIRE(snap1[0].cmd_id == 15);
    REQUIRE(snap1[0].hits == 3);
    REQUIRE(snap1[1].service == "acc:u1");
    REQUIRE(snap1[1].kind == StubKind::Unimplemented);
    REQUIRE(snap1[1].hits == 2);
    REQUIRE(snap1[2].service == "hid");
    REQUIRE(snap1[2].hits == 1);
    REQUIRE(telemetry.GetTotalHits() == 6);
    REQUIRE(telemetry.FlushToDirectory(temp_dir));

    // Session 2: verify cumulative merge & frequency re-ranking
    telemetry.BeginSession(0x0100123456780000ULL, "UnitTestGame");
    {
        ScopedDispatchContext ctx{"hid", 300, "GetPalmaConnectionHandle"};
        for (int i = 0; i < 5; ++i) {
            (void)RecordCurrentStub();
        }
    }
    REQUIRE(telemetry.FlushToDirectory(temp_dir));

    const auto json_path = temp_dir / "0100123456780000.json";
    REQUIRE(std::filesystem::exists(json_path));
    std::ifstream in{json_path};
    const auto parsed = nlohmann::json::parse(in);
    REQUIRE(parsed["sessions"] == 2);
    REQUIRE(parsed["last_session_calls"] == 5);
    REQUIRE(parsed["total_calls"] == 11);
    REQUIRE(parsed["entries"].size() == 3);
    // hid::GetPalmaConnectionHandle now ranks first with 1 + 5 = 6 cumulative hits
    REQUIRE(parsed["entries"][0]["service"] == "hid");
    REQUIRE(parsed["entries"][0]["total_hits"] == 6);
    REQUIRE(parsed["entries"][0]["last_session_hits"] == 5);
    REQUIRE(parsed["entries"][1]["service"] == "nifm:u");
    REQUIRE(parsed["entries"][1]["total_hits"] == 3);

    telemetry.EndSession();
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);
}

} // namespace Service
