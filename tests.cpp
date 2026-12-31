// Pure-helper tests: no game, no overlay, no process needed.
#include "sdk.hpp"
#include "app.hpp"
#include "humanize.hpp"
#include "selfupdate.hpp"
#include "update_schedule.hpp"
#include "espmodel.hpp"
#include "offsetsfeed.hpp"
#include "undostack.hpp"
#include "profile_codec.hpp"
#include "session_clock.hpp"
#include "hudlayout.hpp" // 1.50: narrow HUD layout
#include "menulayout.hpp" // 1.51: sidebar preset block layout
#include "tests_fixture.hpp" // 1.70: process fixture integration test
#include "agent.hpp" // 1.91: repo agent

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>
#include <limits>

using namespace nf;

static int gFailures = 0;
static int gChecks = 0;
static std::vector<std::string> gFailureLines; // 1.91: first failure lines saved for the repo agent

#define CHECK(cond) do { ++gChecks; if (!(cond)) { ++gFailures; \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    if (gFailureLines.size() < 10) gFailureLines.push_back(std::string(__FILE__) + ":" + std::to_string(__LINE__) + " " + #cond); } } while (0)

#define CHECK_NEAR(a, b, eps) do { ++gChecks; if (std::fabs((a) - (b)) > (eps)) { ++gFailures; \
    std::printf("FAIL %s:%d  %s=%.4f  %s=%.4f\n", __FILE__, __LINE__, #a, double(a), #b, double(b)); } } while (0)

static void testRotation()
{
    const Mat4 ident = rotationMatrix({ 0.0, 0.0, 0.0 });
    CHECK_NEAR(ident.m[0][0], 1.f, 1e-5f); // forward = +X
    CHECK_NEAR(ident.m[0][1], 0.f, 1e-5f);
    CHECK_NEAR(ident.m[0][2], 0.f, 1e-5f);
    CHECK_NEAR(ident.m[1][1], 1.f, 1e-5f); // right = +Y
    CHECK_NEAR(ident.m[2][2], 1.f, 1e-5f); // up = +Z

    // yaw +90 deg looks towards +Y.
    const Mat4 yaw90 = rotationMatrix({ 0.0, 90.0, 0.0 });
    CHECK_NEAR(yaw90.m[0][0], 0.f, 1e-5f);
    CHECK_NEAR(yaw90.m[0][1], 1.f, 1e-5f);
    CHECK_NEAR(yaw90.m[0][2], 0.f, 1e-5f);
    CHECK_NEAR(yaw90.m[1][0], -1.f, 1e-5f);

    // Rows stay orthonormal for arbitrary angles.
    const Mat4 m = rotationMatrix({ 12.0, -47.0, 23.0 });
    for (int r = 0; r < 3; ++r) {
        const Vec3 row{ m.m[r][0], m.m[r][1], m.m[r][2] };
        CHECK_NEAR(dot(row, row), 1.0, 1e-4);
    }
    const Vec3 r0{ m.m[0][0], m.m[0][1], m.m[0][2] };
    const Vec3 r1{ m.m[1][0], m.m[1][1], m.m[1][2] };
    CHECK_NEAR(dot(r0, r1), 0.0, 1e-4);
}

static void testProjection()
{
    Camera cam;
    cam.location = { 0.0, 0.0, 0.0 };
    cam.angles = { 0.0, 0.0, 0.0 };
    cam.fov = 90.f;
    cam.valid = true;

    float sx = -1.f, sy = -1.f;
    // Straight ahead: centre of the screen.
    CHECK(worldToScreen(cam, { 1000.0, 0.0, 0.0 }, 1920, 1080, sx, sy));
    CHECK_NEAR(sx, 960.f, 0.01f);
    CHECK_NEAR(sy, 540.f, 0.01f);

    // 1000 cm right and 1000 cm up at 1000 cm depth: 45 deg off-axis, fov 90.
    CHECK(worldToScreen(cam, { 1000.0, 1000.0, 1000.0 }, 1920, 1080, sx, sy));
    CHECK_NEAR(sx, 960.f + 960.f, 0.5f);  // right edge
    CHECK_NEAR(sy, 540.f - 960.f, 0.5f);  // up

    // Behind the camera and at the camera are rejected.
    CHECK(!worldToScreen(cam, { -100.0, 0.0, 0.0 }, 1920, 1080, sx, sy));
    CHECK(!worldToScreen(cam, { 0.0, 0.0, 0.0 }, 1920, 1080, sx, sy));

    // Half fov: 45 deg off-axis lands on the edge, 22.5 deg lands at ~68% of half width.
    cam.fov = 45.f;
    const double half = 960.0 / std::tan(22.5 * kPi / 180.0);
    CHECK(worldToScreen(cam, { 1000.0, 1000.0, 0.0 }, 1920, 1080, sx, sy));
    CHECK_NEAR(sx, 960.f + static_cast<float>(half * 1000.0 / 1000.0), 1.0f);

    // Invalid camera never projects.
    cam.valid = false;
    CHECK(!worldToScreen(cam, { 1000.0, 0.0, 0.0 }, 1920, 1080, sx, sy));
}

static void testNameDecrypt()
{
    // Encode "Player123" (9 chars + terminator) the way the game stores it.
    const std::string plain = "Player123";
    const int length = static_cast<int>(plain.size()) + 1;
    const int limit = length - 1;
    const int base = limit & 3;
    std::vector<uint16_t> stored(static_cast<size_t>(length), 0);
    for (int k = 0; k < limit; ++k) {
        const int i = base + 3 * (k + 1);
        stored[static_cast<size_t>(k)] = static_cast<uint16_t>(plain[static_cast<size_t>(k)] - (i & 7));
    }
    stored[static_cast<size_t>(limit)] = 0;
    CHECK(decryptName(stored, length) == plain);

    // Raw text with no shift is not a valid encoding; output stays printable.
    std::vector<uint16_t> raw = { 'H', 'i', 0 };
    const std::string decoded = decryptName(raw, 3);
    CHECK(!decoded.empty());

    // Invalid lengths become the bot placeholder.
    CHECK(decryptName(stored, 0) == "AI");
    CHECK(decryptName(stored, 300) == "AI");

    // Non-printable code units are replaced, never passed through.
    std::vector<uint16_t> bad = { 0x263A, 0xFFFF, 0 };
    const std::string replaced = decryptName(bad, 3);
    CHECK(replaced.find('?') != std::string::npos);

    // Long names are clipped to 24 characters for the overlay.
    std::string longName(40, 'A');
    const int longLength = static_cast<int>(longName.size()) + 1;
    const int longBase = (longLength - 1) & 3;
    std::vector<uint16_t> longStored(static_cast<size_t>(longLength), 0);
    for (int k = 0; k < longLength - 1; ++k) {
        const int i = longBase + 3 * (k + 1);
        longStored[static_cast<size_t>(k)] = static_cast<uint16_t>(longName[static_cast<size_t>(k)] - (i & 7));
    }
    CHECK(decryptName(longStored, longLength).size() == 24);
}

static void testJsonHex()
{
    const nlohmann::json section = {
        { "string", "0x1BDD1CC8" },
        { "number", 1234 },
        { "negative", -5 },
        { "bad", "not hex" }
    };
    CHECK(jsonHex(section, "string", 0) == 0x1BDD1CC8ull);
    CHECK(jsonHex(section, "number", 0) == 1234u);
    CHECK(jsonHex(section, "negative", 7) == static_cast<uintptr_t>(-5));
    CHECK(jsonHex(section, "bad", 7) == 7u);
    CHECK(jsonHex(section, "missing", 9) == 9u);
    CHECK(jsonHex(nlohmann::json::object(), "missing", 9) == 9u);
}

static void testOffsets(const std::string& path)
{
    Offsets off;
    std::string error;
    CHECK(off.load(path, error));
    if (error.empty()) {
        // 1.7: build Fortnite+Release-44.10-CL-61568780 (itsunderscores dump).
        CHECK(off.build == "Fortnite+Release-44.10-CL-61568780");
        CHECK(off.gEngine == 0x1C755308ull);
        CHECK(off.uworldStatic == 0x1C753820ull);
        CHECK(off.gameViewport == 0xB70u);
        CHECK(off.viewportWorld == 0x78u);
        CHECK(off.gameInstance == 0x250u);
        CHECK(off.gameState == 0x1D8u);
        CHECK(off.persistentLevel == 0x38u);
        CHECK(off.levels == 0x1F0u);
        CHECK(off.actors == 0x40u);
        CHECK(off.seconds == 0x198u);
        CHECK(off.lastRenderTime == 0x328u);
        CHECK(off.lastRenderTimeAlt == 0x32Cu);
        CHECK(off.boneArrayCache == 0x670u);
        CHECK(off.botMask == 0x08u);
        CHECK(off.rotationLayout == "spread");
        CHECK(off.rotationB == 0x20u);
        CHECK(off.rotationC == 0x1D0u);
        CHECK(off.localPlayers == 0x38u);
        CHECK(off.localPawn == 0x320u);
        CHECK(off.pawnPrivate == 0x2F0u);
        CHECK(off.boneArray == 0x660u);
        CHECK(off.boneHead == 68);
        CHECK(off.boneStride == 96);
        CHECK(off.boneTranslation == 32);
        CHECK(off.playerArray == 0x290u);
        CHECK(off.targetedFortPawn == 0x17C8u);
        CHECK(off.locationUnderReticle == 0x21A0u);
        // 1.71: optional vitals on the PlayerState (AFortPlayerStateZone).
        CHECK(off.health == 0xD9Cu);
        CHECK(off.maxHealth == 0xDA0u);
        CHECK(off.shield == 0xDA4u);
        CHECK(off.maxShield == 0xDA8u);
        CHECK(off.overshield == 0xDACu);
        CHECK(off.maxOvershield == 0xDB0u);
        // 1.73: platform, kill score and held weapon offsets.
        CHECK(off.platform == 0x408u);
        CHECK(off.killScore == 0x1018u);
        CHECK(off.weaponCurrent == 0x9F8u);
        CHECK(off.weaponData == 0x6C0u);
        CHECK(off.weaponItemName == 0x38u);
        // 1.74: ammo, reload and safe zone offsets.
        CHECK(off.weaponAmmo == 0x1388u);
        CHECK(off.weaponReloading == 0x3B9u);
        CHECK(off.zoneComponents == 0x258u);
        CHECK(off.zoneComponentsAlt == 0x268u);
        CHECK(off.zoneIndicator == 0x358u);
        CHECK(off.zoneRadius == 0x558u);
        CHECK(off.zoneNextRadius == 0x284u);
        CHECK(off.zoneNextNextRadius == 0x288u);
        CHECK(off.zoneNextCenter == 0x2A8u);
        CHECK(off.zoneNextNextCenter == 0x2C0u);
        CHECK(off.zoneCurrentPhase == 0x540u);
        CHECK(off.zonePhaseCount == 0x54Cu);
        CHECK(off.zoneStartShrinkTime == 0x550u);
        CHECK(off.zoneFinishShrinkTime == 0x554u);
        CHECK(off.zonePaused == 0x2F6u);
        CHECK(off.zoneTimeRemainingPaused == 0x63Cu);
        // 1.75: player state flag offsets and bit masks.
        CHECK(off.bIsCrouched == 0x440u);
        CHECK(off.crouchedMask == 0x02u);
        CHECK(off.bIsSliding == 0x768u);
        CHECK(off.slidingMask == 0x40u);
        CHECK(off.bIsSkydiving == 0x243Bu);
        CHECK(off.bIsParachuteOpen == 0x243Cu);
        CHECK(off.bIsTargeting == 0x1298u);
        CHECK(off.targetingMask == 0x40u);
        // 1.76: season level, vehicle and storm flag offsets.
        CHECK(off.seasonLevel == 0x101Cu);
        CHECK(off.currentVehicle == 0x2DD0u);
        CHECK(off.bIsInAnyStorm == 0x2860u);
        CHECK(off.inStormMask == 0x01u);
        // 1.77: FName, container, spectator and redeploy/jetpack offsets.
        CHECK(off.gnames == 0x1C603B00ull);
        CHECK(off.uobjectClass == 0x20u);
        CHECK(off.uobjectName == 0x18u);
        CHECK(off.fname.chunkOff == 0x10u);
        CHECK(off.fname.entryStride == 2u);
        CHECK(off.fname.hdrMask == 0x3FFu);
        CHECK(off.fname.hdrXor == 0x5Fu);
        CHECK(off.fname.wideBit == 15u);
        CHECK(off.fname.indexFallback == 0xC67C4A66u);
        CHECK(off.lootSearchedFlags == 0xD32u);
        CHECK(off.lootSearchedMask == 0x10u);
        CHECK(off.lootSearchText == 0xD90u);
        CHECK(off.lootHighestRarity == 0xD30u);
        CHECK(off.spectatorItemSize == 0x18u);
        CHECK(off.spectatorItemState == 0x10u);
        CHECK(off.bInGliderRedeploy == 0x243Eu);
        CHECK(off.redeployMask == 0x04u);
        CHECK(off.bIsUsingJetpack == 0x243Fu);
        CHECK(off.jetpackMask == 0x40u);
    }

    // A file without the world chain keys is rejected with a clear message.
    {
        const std::string badPath = "test-bad-offsets.json";
        std::ofstream out(badPath);
        out << "{ \"core\": { \"gEngine\": \"0x1\" } }";
        out.close();
        Offsets bad;
        std::string badError;
        CHECK(!bad.load(badPath, badError));
        CHECK(badError.find("missing") != std::string::npos);
        std::remove(badPath.c_str());
    }

    // Missing file is rejected, not crashed on.
    Offsets missing;
    std::string missingError;
    CHECK(!missing.load("does-not-exist.json", missingError));
}

static void testHumanize()
{
    // RNG: deterministic for a seed, in range, never stuck at a fixed value.
    HumanRng a(12345), b(12345), c(98765);
    bool differs = false;
    for (int i = 0; i < 64; ++i) {
        const uint32_t va = a.next();
        const uint32_t vb = b.next();
        CHECK(va == vb);
        if (va != c.next()) differs = true;
    }
    CHECK(differs);

    HumanRng r(42);
    for (int i = 0; i < 500; ++i) {
        const double u = r.uniform();
        CHECK(u >= 0.0 && u < 1.0);
        const double v = r.range(-3.0, 5.0);
        CHECK(v >= -3.0 && v <= 5.0);
    }

    // Curve factors: linear is 1/smooth; smooth clamps at 1.
    CHECK_NEAR(aimCurveFactor(100.f, 10.f, 0), 0.1f, 1e-6f);
    CHECK_NEAR(aimCurveFactor(100.f, 0.f, 0), 1.f, 1e-6f);
    CHECK_NEAR(aimCurveFactor(100.f, -5.f, 0), 1.f, 1e-6f);
    CHECK(aimCurveFactor(10.f, 10.f, 1) < aimCurveFactor(10.f, 10.f, 0));  // close: slower
    CHECK(aimCurveFactor(400.f, 10.f, 1) > aimCurveFactor(400.f, 10.f, 0)); // far: faster
    CHECK(aimCurveFactor(10.f, 10.f, 2) < aimCurveFactor(10.f, 10.f, 0));
    CHECK(aimCurveFactor(400.f, 10.f, 2) > aimCurveFactor(400.f, 10.f, 0));
    CHECK(std::isfinite(aimCurveFactor(std::nanf(""), 10.f, 1)));

    // Step: linear + no jitter scales the error by 1/smooth.
    HumanRng s1(7), s2(7);
    float x = 0.f, y = 0.f;
    humanAimStep(100.f, 0.f, 10.f, 0, 0.f, s1, x, y);
    CHECK_NEAR(x, 10.f, 1e-4f);
    CHECK_NEAR(y, 0.f, 1e-6f);

    // Same seed + same inputs -> same step.
    float x2 = 0.f, y2 = 0.f;
    humanAimStep(100.f, 0.f, 10.f, 0, 0.f, s2, x2, y2);
    CHECK(x == x2 && y == y2);

    // Jitter stays inside the bound and the step stays in the target direction.
    HumanRng j(99);
    for (int i = 0; i < 300; ++i) {
        float jx = 0.f, jy = 0.f;
        humanAimStep(100.f, 0.f, 10.f, 0, 0.5f, j, jx, jy);
        CHECK(std::fabs(jx - 10.f) <= 0.5001f);
        CHECK(std::fabs(jy) <= 0.5001f);
        CHECK(jx > 0.f);
    }

    // NaN inputs never produce non-finite output.
    HumanRng n(3);
    float nx = 0.f, ny = 0.f;
    humanAimStep(std::nanf(""), std::nanf(""), std::nanf(""), 1, std::nanf(""), n, nx, ny);
    CHECK(std::isfinite(nx) && std::isfinite(ny));
    humanAimStep(0.f, 0.f, 1.f, 2, 0.f, n, nx, ny);
    CHECK(std::isfinite(nx) && std::isfinite(ny));

    // Timing helpers: zero base stays zero, positive base respects bounds.
    HumanRng t(2024);
    CHECK(humanReactionMs(0, t) == 0);
    CHECK(humanReactionMs(-50, t) == 0);
    CHECK(humanClickDelay(0, t) == 0);
    CHECK(humanClickDelay(-1, t) == 0);
    CHECK(humanHoldMs(0, t) == 40);
    CHECK(humanHoldMs(-10, t) == 40);
    for (int i = 0; i < 300; ++i) {
        const int react = humanReactionMs(100, t);
        CHECK(react >= 65 && react <= 135);
        const int click = humanClickDelay(100, t);
        CHECK(click >= 60 && click <= 140);
        const int hold = humanHoldMs(50, t);
        CHECK(hold >= 40 && hold <= 65);
        CHECK(humanHoldMs(1, t) >= 15);
    }
}

static void testPresets()
{
    // --preset name lookup: names are case-insensitive and ignore - _ and space.
    CHECK(app::presetByName("legit") == 0);
    CHECK(app::presetByName("Legit") == 0);
    CHECK(app::presetByName("LEGIT+") == 1);
    CHECK(app::presetByName("legitplus") == -1);
    CHECK(app::presetByName("legit+") == 1);
    CHECK(app::presetByName("semi-rage") == 2);
    CHECK(app::presetByName("semi_rage") == 2);
    CHECK(app::presetByName("Semi Rage") == 2);
    CHECK(app::presetByName("semirage") == 2);
    CHECK(app::presetByName("rage") == 3);
    CHECK(app::presetByName("nope") == -1);
    CHECK(app::presetByName("") == -1);
    CHECK(std::string(app::presetName(0)) == "Legit");
    CHECK(std::string(app::presetName(1)) == "Legit+");
    CHECK(std::string(app::presetName(2)) == "Semi-rage");
    CHECK(std::string(app::presetName(3)) == "Rage");
    CHECK(std::string(app::presetName(9)) == "Custom");
}


static void testOffsetsAgeAndToggles()
{
    using namespace app;
    CHECK(offsetsAgeText(0, 1000, "Build 1") == "offsets Build 1 \u00b7 age unknown");
    CHECK(offsetsAgeText(1000, 1000, "") == "offsets unknown build \u00b7 updated today");
    CHECK(offsetsAgeText(1000, 1000 + 3 * 86400, "B") == "offsets B \u00b7 updated 3 days ago");
    CHECK(offsetsAgeText(1000, 1000 + 86400, "B") == "offsets B \u00b7 updated 1 day ago");
    CHECK(offsetsAgeText(5000, 1000, "B") == "offsets B \u00b7 updated today");
    CHECK(nextToggleState(0) == 1 && nextToggleState(1) == 0);

    // 1.7: offsets freshness status labels for the menu chips.
    setOffsetsStatus("offsets up to date (B)");
    CHECK(offsetsStatusShort() == "offsets current");
    setOffsetsStatus("offsets update available: B");
    CHECK(offsetsStatusShort() == "offsets stale");
    setOffsetsStatus("offsets updated to B - restart to apply");
    CHECK(offsetsStatusShort() == "offsets refreshed");
    setOffsetsStatus("offsets download failed (x)");
    CHECK(offsetsStatusShort() == "offsets check failed");
    setOffsetsStatus("remote dump rejected: x");
    CHECK(offsetsStatusShort() == "offsets check failed");
    setOffsetsStatus("offsets check pending");
    CHECK(offsetsStatusShort() == "checking offsets");
    setOffsetsStatus("whatever");
    CHECK(offsetsStatusShort() == "offsets ready");
    CHECK(offsetsStatusText() == "whatever");
}

static void testOffsetsFeed()
{
    using namespace nf;
    // 1.7: build line parsing from the public README table.
    const std::string readme =
        "# Fortnite Offsets\n"
        "| **Last updated** | December 17, 2026 |\n"
        "| **Status** | Fortnite+Release-44.10-CL-61568780 |\n";
    CHECK(parseBuildFromText(readme) == "Fortnite+Release-44.10-CL-61568780");
    CHECK(parseLastUpdatedFromText(readme) == "December 17, 2026");
    CHECK(parseBuildFromText("no build here").empty());
    CHECK(parseBuildFromText("Fortnite+").empty());
    CHECK(parseLastUpdatedFromText("nothing").empty());

    CHECK(parseHexValue("0x1C755308") == 0x1C755308ull);
    CHECK(parseHexValue("1c755308") == 0x1C755308ull);
    CHECK(parseHexValue("0x") == 0x0u);
    CHECK(parseHexValue("0xZZ") == 0x0u);
    CHECK(parseHexValue("0x12345678901234567") == 0x0u); // > 16 hex digits

    CHECK(!buildNeedsUpdate("Fortnite+Release-44.10-CL-61568780", "Fortnite+Release-44.10-CL-61568780"));
    CHECK(!buildNeedsUpdate("fortnite+release-44.10-cl-61568780", "Fortnite+Release-44.10-CL-61568780"));
    CHECK(buildNeedsUpdate("", "Fortnite+Release-44.10-CL-61568780"));
    CHECK(buildNeedsUpdate("Fortnite+Release-44.00-CL-61384392", "Fortnite+Release-44.10-CL-61568780"));
    CHECK(!buildNeedsUpdate("Fortnite+Release-44.10", ""));

    // 1.7: merge keeps local bones/settings, copies mapped keys, writes meta.
    nlohmann::json local = {
        { "meta", { { "module", "FortniteClient-Win64-Shipping.exe" }, { "build", "old" } } },
        { "core", { { "gEngine", "0x1" }, { "GameViewport", "0x2" }, { "GameInstance", "0x3" },
                    { "GameState", "0x4" }, { "PersistentLevel", "0x5" }, { "Levels", "0x6" }, { "Actors", "0x7" } } },
        { "player", nlohmann::json::object() },
        { "aim", nlohmann::json::object() },
        { "bones", { { "head", 68 }, { "stride", 96 } } },
        { "settings", { { "aimbot", false }, { "aim_fov", 140.0 } } }
    };
    const nlohmann::json remote = {
        { "core", { { "gEngine", "0x1C755308" }, { "UWORLD", "0x1C753820" }, { "GameViewport", "0xB70" },
                    { "GameInstance", "0x250" }, { "GameState", "0x1D8" }, { "PlayerArray", "0x290" },
                    { "PersistentLevel", "0x38" }, { "Levels", "0x1F0" }, { "Actors", "0x40" },
                    { "Seconds", "0x198" }, { "LastRenderTime", "0x32C" } } },
        { "player", { { "Mesh", "0x2F8" }, { "LocalPawn", "0x320" } } },
        { "aim", { { "TargetedFortPawn", "0x17C8" } } },
        { "loot", { { "SearchText", "0xD90" } } },
        { "pickup", { { "WeaponDisplayTier", "0x296" } } }
    };
    nlohmann::json merged = local;
    const OffsetsMergeReport ok = mergeRemoteOffsets(merged, remote, "Fortnite+Release-44.10-CL-61568780", 1797000000, "2026-12-19 01:00");
    CHECK(ok.ok());
    CHECK(ok.applied == 14);
    CHECK(merged["core"]["gEngine"] == "0x1C755308");
    CHECK(merged["core"]["LastRenderTime"] == "0x32C");
    CHECK(merged["player"]["Mesh"] == "0x2F8");
    CHECK(merged["aim"]["TargetedFortPawn"] == "0x17C8");
    CHECK(merged["loot"]["SearchText"] == "0xD90");
    CHECK(merged["pickup"]["WeaponDisplayTier"] == "0x296");
    CHECK(merged["meta"]["build"] == "Fortnite+Release-44.10-CL-61568780");
    CHECK(merged["meta"]["updated_epoch"] == 1797000000);
    CHECK(merged["meta"]["updated"] == "2026-12-19 01:00");
    CHECK(merged["meta"]["module"] == "FortniteClient-Win64-Shipping.exe");
    CHECK(merged["bones"]["stride"] == 96);
    CHECK(merged["settings"]["aim_fov"] == 140.0);
    // Optional keys absent from the remote dump are reported, not fatal.
    CHECK(!ok.missing.empty());

    // A remote dump missing the world chain is rejected and leaves local untouched.
    nlohmann::json broken = local;
    nlohmann::json badRemote = remote;
    badRemote["core"].erase("gEngine");
    const OffsetsMergeReport bad = mergeRemoteOffsets(broken, badRemote, "B", 1, "s");
    CHECK(!bad.ok());
    CHECK(!bad.errors.empty());
    CHECK(broken["core"]["gEngine"] == "0x1");
    CHECK(mergeRemoteOffsets(local, nlohmann::json::object(), "B", 1, "s").errors.size() > 0);

    // 1.7: 44.x visibility helper (world Seconds - mesh LastRenderTime).
    CHECK(renderVisibleAt(100.0, 99.95f));
    CHECK(renderVisibleAt(100.0, 99.94f));  // exactly 0.06 counts as visible
    CHECK(!renderVisibleAt(100.0, 99.90f));
    CHECK(renderVisibleAt(0.0, 99.9f));     // no data
    CHECK(renderVisibleAt(100.0, 0.f));
    CHECK(renderVisibleAt(std::nan(""), 1.f));
    CHECK(renderVisibleAt(100.0, std::numeric_limits<float>::infinity()));

    // 1.7: candidate LastRenderTime selection (0x328 vs 0x32C disagreement).
    CHECK_NEAR(pickRenderTime(100.0, 99.95f, 0.f), 99.95f, 1e-6f);
    CHECK_NEAR(pickRenderTime(100.0, 0.f, 99.90f), 99.90f, 1e-6f);
    CHECK_NEAR(pickRenderTime(100.0, 99.80f, 99.95f), 99.95f, 1e-6f); // most recent wins
    CHECK_NEAR(pickRenderTime(100.0, 1e30f, 99.95f), 99.95f, 1e-6f); // absurd value rejected
    CHECK_NEAR(pickRenderTime(100.0, 200.f, -5.f), 0.f, 1e-6f);      // future/negative rejected
    CHECK_NEAR(pickRenderTime(0.0, 5.f, 0.f), 5.f, 1e-6f);           // no world clock: first usable
    CHECK_NEAR(pickRenderTime(100.0, 0.f, 0.f), 0.f, 1e-6f);

    // 1.7: component-to-world composition used for bones.
    RawTransform ident{};
    ident.q[3] = 1.0;
    ident.tx = 10.0; ident.ty = 20.0; ident.tz = 30.0;
    CHECK(transformValid(ident));
    const Vec3 moved = transformPoint(ident, 1.0, 2.0, 3.0);
    CHECK_NEAR(moved.x, 11.0, 1e-9);
    CHECK_NEAR(moved.y, 22.0, 1e-9);
    CHECK_NEAR(moved.z, 33.0, 1e-9);
    // 90 degrees about Z maps local +X to +Y.
    RawTransform rot{};
    const double half = 3.14159265358979323846 / 4.0;
    rot.q[2] = std::sin(half);
    rot.q[3] = std::cos(half);
    CHECK(transformValid(rot));
    const Vec3 turned = transformPoint(rot, 1.0, 0.0, 0.0);
    CHECK_NEAR(turned.x, 0.0, 1e-9);
    CHECK_NEAR(turned.y, 1.0, 1e-9);
    CHECK_NEAR(turned.z, 0.0, 1e-9);
    // Non-unit quaternion and NaN are rejected.
    RawTransform badT{};
    badT.q[3] = 0.0;
    CHECK(!transformValid(badT));
    badT.q[3] = 1.0;
    badT.tx = std::numeric_limits<double>::quiet_NaN();
    CHECK(!transformValid(badT));
    // Zero scale is treated as 1 (same guard as ToMatrixWithScale).
    RawTransform unitScale{};
    unitScale.q[3] = 1.0;
    unitScale.sx = unitScale.sy = unitScale.sz = 0.0;
    const Vec3 scaled = transformPoint(unitScale, 2.0, 3.0, 4.0);
    CHECK_NEAR(scaled.x, 2.0, 1e-9);
    CHECK_NEAR(scaled.y, 3.0, 1e-9);
    CHECK_NEAR(scaled.z, 4.0, 1e-9);

    // 1.7: merge keeps the verified primary LastRenderTime when the remote
    // dump only lists the known alternate (0x32C), and demotes on a real move.
    {
        nlohmann::json doc = local;
        doc["core"]["LastRenderTime"] = "0x328";
        doc["core"]["LastRenderTimeAlt"] = "0x32C";
        const OffsetsMergeReport rep = mergeRemoteOffsets(doc, remote, "B", 1, "s");
        CHECK(rep.ok());
        CHECK(doc["core"]["LastRenderTime"] == "0x328");
        CHECK(doc["core"]["LastRenderTimeAlt"] == "0x32C");
    }
    {
        nlohmann::json doc = local;
        doc["core"]["LastRenderTime"] = "0x328";
        doc["core"]["LastRenderTimeAlt"] = "0x32C";
        nlohmann::json movedRemote = remote;
        movedRemote["core"]["LastRenderTime"] = "0x340";
        const OffsetsMergeReport rep = mergeRemoteOffsets(doc, movedRemote, "B", 1, "s");
        CHECK(rep.ok());
        CHECK(doc["core"]["LastRenderTime"] == "0x340");
        CHECK(doc["core"]["LastRenderTimeAlt"] == "0x328");
    }
}

static void testSelfUpdate()
{
    using namespace app;
            CHECK(std::string(versionString()) == "1.94");
    // 1.10: Simple / Advanced view defaults to Simple and round-trips through config.
    CHECK(app::gSet.advancedView.load() == false);
    // 1.16: null bullet fallback helper + null_aim_fallback persistence.
    {
        CHECK(app::gSet.nullAimFallback.load() == true);
        const nf::NullFallbackDecision locked = nf::nullFallback(true, true, 0.1f);
        CHECK(!locked.useFallback && locked.weight == 0.f);
        const nf::NullFallbackDecision fresh = nf::nullFallback(false, true, 0.1f);
        CHECK(fresh.useFallback && fresh.weight == 0.35f);
        const nf::NullFallbackDecision edge = nf::nullFallback(false, true, 0.5f);
        CHECK(!edge.useFallback && edge.weight == 0.f);
        const nf::NullFallbackDecision old = nf::nullFallback(false, true, 0.9f);
        CHECK(!old.useFallback && old.weight == 0.f);
        const nf::NullFallbackDecision disallowed = nf::nullFallback(false, false, 0.1f);
        CHECK(!disallowed.useFallback && disallowed.weight == 0.f);
        app::gSet.nullAimFallback = false;
        const std::string bundle = app::exportProfileJson();
        app::gSet.nullAimFallback = true;
        std::string error;
        CHECK(app::importProfileJsonText(bundle, error));
        CHECK(app::gSet.nullAimFallback.load() == false);
        app::gSet.nullAimFallback = true;
    }
    // 1.20: first-run setup wizard helpers, onboarding_done persistence and undo capture.
    {
        CHECK(app::gSet.onboardingDone.load() == false);
        CHECK(nf::wizardNextStep(0, 1, 3) == 1);
        CHECK(nf::wizardNextStep(1, 1, 3) == 2);
        CHECK(nf::wizardNextStep(2, 1, 3) == 2); // upper clamp
        CHECK(nf::wizardNextStep(0, -1, 3) == 0); // lower clamp
        CHECK(nf::wizardNextStep(2, -1, 3) == 1);
        CHECK(nf::wizardNextStep(1, 5, 3) == 2);
        CHECK(nf::wizardNextStep(1, -5, 3) == 0);
        CHECK(nf::wizardNextStep(2, 1, 0) == 0); // empty range
        CHECK(std::string(nf::wizardStepTitle(0)) == "Pick a playstyle");
        CHECK(std::string(nf::wizardStepTitle(1)) == "Choose what to see");
        CHECK(std::string(nf::wizardStepTitle(2)) == "Offsets & safety");
        CHECK(nf::wizardStepTitle(-1).empty());
        CHECK(nf::wizardStepTitle(3).empty());
        app::gSet.onboardingDone = true;
        const std::string bundle = app::exportProfileJson();
        app::gSet.onboardingDone = false;
        std::string error;
        CHECK(app::importProfileJsonText(bundle, error));
        CHECK(app::gSet.onboardingDone.load() == true);
        const nlohmann::json prof = nlohmann::json::parse(bundle);
        CHECK(prof["settings"].contains("onboarding_done"));
        CHECK(prof["settings"]["onboarding_done"] == true);
        // Undo capture: flipping the flag changes the settings snapshot, so the
        // undo stack records the change and steps back to the previous state.
        app::gSet.onboardingDone = false;
        const std::string before = app::exportProfileJson();
        app::gSet.onboardingDone = true;
        const std::string after = app::exportProfileJson();
        CHECK(before != after);
        undo::Stack onboardUndo;
        onboardUndo.reset(before);
        onboardUndo.commit(after);
        CHECK(onboardUndo.undoStates.size() == 1);
        std::string cur = after;
        CHECK(onboardUndo.step(cur, false) && cur == before);
        app::gSet.onboardingDone = false;
    }
    // 1.21: key bind presets, menu scale step, reset defaults + menu_scale persistence.
    {
        nf::KeyBindPreset p{};
        CHECK(nf::keyBindPreset(0, p));
        CHECK(p.menuKey == 0x2D && p.aimKey == 0x02 && p.triggerKey == 0x05 && p.panicKey == 0x23);
        CHECK(nf::keyBindPreset(1, p));
        CHECK(p.menuKey == 0x77 && p.aimKey == 0x73 && p.triggerKey == 0x78 && p.panicKey == 0x7A);
        CHECK(!nf::keyBindPreset(2, p));
        CHECK(!nf::keyBindPreset(-1, p));
        CHECK(nf::keyBindPresetCount() == 2);
        CHECK(nf::menuScaleStep(100, 10) == 110);
        CHECK(nf::menuScaleStep(100, -10) == 90);
        CHECK(nf::menuScaleStep(140, 10) == 140);
        CHECK(nf::menuScaleStep(80, -10) == 80);
        app::gSet.aimFov = 999.f; app::gSet.esp = false; app::gSet.themeId = 3;
        app::gSet.radarPulse = false; app::gSet.menuKey = 0x41; app::gSet.maxDistance = 5.f;
        app::resetSettingsDefaults();
        CHECK(app::gSet.aimFov.load() == 140.f);
        CHECK(app::gSet.esp.load() == true);
        CHECK(app::gSet.themeId.load() == 0);
        CHECK(app::gSet.radarPulse.load() == true);
        CHECK(app::gSet.menuKey.load() == 0x2D);
        CHECK(app::gSet.maxDistance.load() == 400.f);
        app::gMenuScale = 120;
        const std::string bundle = app::exportProfileJson();
        app::gMenuScale = 100;
        std::string error;
        CHECK(app::importProfileJsonText(bundle, error));
        CHECK(app::gMenuScale.load() == 120);
        app::gMenuScale = 100;
    }
    // 1.18: theme registry pure helpers + theme_id persistence.
    {
        CHECK(nf::parseThemeId("aurora") == 0);
        CHECK(nf::parseThemeId("midnight") == 1);
        CHECK(nf::parseThemeId("neon") == 2);
        CHECK(nf::parseThemeId("glass") == 3);
        CHECK(nf::parseThemeId("3") == 3);
        CHECK(nf::parseThemeId("unknown") == 0);
        CHECK(std::string(nf::themeName(0)) == "Aurora");
        CHECK(std::string(nf::themeName(1)) == "Midnight");
        CHECK(std::string(nf::themeName(2)) == "Neon");
        CHECK(std::string(nf::themeName(3)) == "Glass");
        const nf::ThemePalette aurora = nf::themePalette(0);
        const nf::ThemePalette midnight = nf::themePalette(1);
        const nf::ThemePalette neon = nf::themePalette(2);
        const nf::ThemePalette glass = nf::themePalette(3);
        CHECK(aurora.accent[2] > aurora.accent[0]);     // purple: blue > red
        CHECK(midnight.accent[2] > midnight.accent[0]); // blue accent
        CHECK(neon.accent[0] > neon.accent[1]);         // magenta: red > green
        CHECK(glass.accent[1] > glass.accent[0]);       // cyan: green > red
        CHECK(aurora.windowBg[0] != midnight.windowBg[0]);
        app::gSet.themeId = 2;
        const std::string bundle = app::exportProfileJson();
        app::gSet.themeId = 0;
        std::string error;
        CHECK(app::importProfileJsonText(bundle, error));
        CHECK(app::gSet.themeId.load() == 2);
        app::gSet.themeId = 0;
    }
    // 1.15: locked target HUD badge + target_hud persistence.
    {
        CHECK(nf::targetBadge("Bob", 27.4, false).empty());
        CHECK(nf::targetBadge("Bob", 27.4, true) == "locked  Bob  27 m");
        CHECK(nf::targetBadge("", 5.0, true) == "locked  target  5 m");
        CHECK(nf::targetBadge("x", 0.0, true) == "locked  x  0 m");
        CHECK(nf::targetBadge("x", -3.0, true) == "locked  x  0 m");
        const std::string longName(30, 'a');
        CHECK(nf::targetBadge(longName, 100.0, true) == "locked  aaaaaaaaaaaaaaa...  100 m");
        app::gSet.targetHud = false;
        const std::string bundle = app::exportProfileJson();
        app::gSet.targetHud = true;
        std::string error;
        CHECK(app::importProfileJsonText(bundle, error));
        CHECK(app::gSet.targetHud.load() == false);
        app::gSet.targetHud = true;
    }
    // 1.17: radar pulse setting round-trips through the profile bundle.
    {
        CHECK(app::gSet.radarPulse.load() == true);
        app::gSet.radarPulse = false;
        const std::string bundle = app::exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"].contains("radar_pulse"));
        CHECK(parsed["settings"]["radar_pulse"] == false);
        app::gSet.radarPulse = true;
        std::string error;
        CHECK(app::importProfileJsonText(bundle, error));
        CHECK(app::gSet.radarPulse.load() == false);
        app::gSet.radarPulse = true;
    }
    // 1.16: zero-decrypt names placeholder + zero_decrypt persistence.
    {
        CHECK(nf::namePlaceholder("Bob", 3, true) == "Bob");
        CHECK(nf::namePlaceholder("Bob", 3, false) == "Bob");
        CHECK(nf::namePlaceholder("", 4, true) == "player #4");
        CHECK(nf::namePlaceholder("", 0, true) == "player #0");
        CHECK(nf::namePlaceholder("", -1, true) == "player");
        CHECK(nf::namePlaceholder("", 4, false).empty());
        CHECK(app::gSet.zeroDecrypt.load() == false);
        app::gSet.zeroDecrypt = true;
        const std::string bundle = app::exportProfileJson();
        app::gSet.zeroDecrypt = false;
        std::string error;
        CHECK(app::importProfileJsonText(bundle, error));
        CHECK(app::gSet.zeroDecrypt.load() == true);
        app::gSet.zeroDecrypt = false;
    }
    // 1.14: RGB accent hue wheel + rgb_accent persistence through profile bundle.
    {
        int r = 0, g = 0, b = 0;
        nf::hueRgb(0.0f, r, g, b);
        CHECK(r == 245 && g == 73 && b == 73);
        nf::hueRgb(1.0f, r, g, b);
        CHECK(r == 245 && g == 73 && b == 73); // wraps
        nf::hueRgb(0.5f, r, g, b);
        CHECK(g > 200 && r > 60 && b > 60);
        int r2 = 0, g2 = 0, b2 = 0;
        nf::hueRgb(0.25f, r2, g2, b2);
        CHECK(g2 > r2 && g2 > b2);
        int r3 = 0, g3 = 0, b3 = 0;
        nf::hueRgb(-0.25f, r3, g3, b3);
        int r4 = 0, g4 = 0, b4 = 0;
        nf::hueRgb(0.75f, r4, g4, b4);
        CHECK(r3 == r4 && g3 == g4 && b3 == b4); // negative wraps to 0.75
        CHECK(b3 > r3 && b3 > g3);
        int rw = 0, gw = 0, bw = 0;
        nf::hueRgb(0.33f, rw, gw, bw, 0.f, 0.5f);
        CHECK(rw == 128 && gw == 128 && bw == 128); // zero saturation = grey at value 0.5
        app::gSet.rgbAccent = true;
        const std::string bundle = app::exportProfileJson();
        app::gSet.rgbAccent = false;
        std::string error;
        CHECK(app::importProfileJsonText(bundle, error));
        CHECK(app::gSet.rgbAccent.load() == true);
        app::gSet.rgbAccent = false;
    }
    // 1.13: profile import (full bundle, bare settings object, rejects) + update view defaults.
    {
        std::string error;
        CHECK(!app::importProfileJsonText("not json", error));
        CHECK(error.find("not valid JSON") != std::string::npos);
        CHECK(!app::importProfileJsonText("[]", error));
        CHECK(error.find("object") != std::string::npos);
        CHECK(!app::importProfileJsonText("{\"ui\":{}}", error));
        CHECK(error.find("no settings") != std::string::npos);
        // full bundle round trip: change a value, export, wipe, import, value restored
        app::gSet.aimFov = 144.f;
        app::gSet.lootEsp = true;
        app::gSet.minDistance = 12.f;
        app::setNameFilter("abc");
        const std::string bundle = app::exportProfileJson();
        app::gSet.aimFov = 100.f;
        app::gSet.lootEsp = false;
        app::gSet.minDistance = 0.f;
        app::setNameFilter("");
        CHECK(app::importProfileJsonText(bundle, error));
        CHECK(app::gSet.aimFov.load() == 144.f);
        CHECK(app::gSet.lootEsp.load() == true);
        CHECK(app::gSet.minDistance.load() == 12.f);
        CHECK(std::string(app::nameFilterPtr()) == "abc");
        // bare settings object also accepted
        CHECK(app::importProfileJsonText("{\"aim_fov\": 88.0}", error));
        CHECK(app::gSet.aimFov.load() == 88.f);
        // reset to defaults for later tests
        app::gSet.aimFov = 140.f;
        app::gSet.lootEsp = false;
        app::gSet.minDistance = 0.f;
        app::setNameFilter("");
        const app::UpdateCheckView idle = app::updateCheckView();
        CHECK(idle.checked == false && idle.available == false);
    }
    // 1.12: real GitHub asset objects nest "uploader":{...} before "name"; the old
    // brace scan missed every asset, which broke --verify-update and update checks.
    {
        const std::string feed = R"({"tag_name":"v9.9","body":"b","assets":[)"
            R"({"url":"https://api.github.com/repos/e/r/releases/assets/1","id":1,"node_id":"RA_x",)"
            R"("name":"nightfall.exe","label":"","uploader":{"login":"u","id":1,"node_id":"U_x"},)"
            R"("digest":"sha256:ede16680718b26806f4f2c3c2d01e2241dc7bb243e42ffa68cb8658c3d7923ee","size":122,)"
            R"("browser_download_url":"https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/nightfall.exe"},)"
            R"({"url":"https://api.github.com/repos/e/r/releases/assets/2","id":2,)"
            R"("name":"offsets.json","uploader":{"login":"u"},"browser_download_url":"https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/offsets.json"},)"
            R"({"name":"SHA256SUMS.txt","uploader":{"login":"u"},"browser_download_url":"https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/SHA256SUMS.txt"},)"
            R"({"name":"SHA256SUMS.txt.sig","uploader":{"login":"u"},"browser_download_url":"https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/SHA256SUMS.txt.sig"}]})";
        app::UpdateInfo real;
        CHECK(app::parseLatestRelease(feed, real));
        CHECK(real.latest == "9.9");
        CHECK(real.exeUrl == "https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/nightfall.exe");
        CHECK(real.sumsUrl == "https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/SHA256SUMS.txt");
        CHECK(real.sigUrl == "https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/SHA256SUMS.txt.sig");
        CHECK(real.offsetsUrl == "https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/offsets.json");
        CHECK(real.exeDigest == "ede16680718b26806f4f2c3c2d01e2241dc7bb243e42ffa68cb8658c3d7923ee");
        CHECK(real.exeSize == 122);
        CHECK(real.available);
    }
    // 1.12: profile export bundle, --info state JSON, verifyUpdate rejects.
    {
        const std::string profileText = app::exportProfileJson();
        nlohmann::json profile;
        bool parsed = true;
        try { profile = nlohmann::json::parse(profileText); } catch (...) { parsed = false; }
        CHECK(parsed);
        CHECK(profile.contains("version") && profile["version"] == "1.94");
        CHECK(profile.contains("preset"));
        CHECK(profile.contains("settings") && profile["settings"].is_object());
        CHECK(profile["settings"].contains("aim_fov"));
        CHECK(profile["settings"].contains("loot_esp"));
        CHECK(profile["settings"].contains("team_colors"));
        CHECK(profile["settings"].contains("min_distance"));
        CHECK(profile["settings"].contains("zero_decrypt"));
        CHECK(profile["settings"].contains("null_aim_fallback"));
        CHECK(profile["settings"].contains("radar_pulse"));
        CHECK(profile["settings"].contains("onboarding_done"));
        app::State emptyState;
        const std::string infoJson = app::stateJson(emptyState, "Fortnite+Release-44.10");
        nlohmann::json infoJ;
        parsed = true;
        try { infoJ = nlohmann::json::parse(infoJson); } catch (...) { parsed = false; }
        CHECK(parsed);
        CHECK(infoJ["offsets_build"] == "Fortnite+Release-44.10");
        CHECK(infoJ["players"].is_array() && infoJ["players"].empty());
        CHECK(infoJ["list_ok"] == false);
        CHECK(!infoJ.contains("world"));
        app::State withPlayer;
        withPlayer.listOk = true;
        nf::Player pl;
        pl.name = "tester";
        pl.team = 3;
        pl.distance = 41.5;
        pl.spectators = 2;
        withPlayer.players.push_back(pl);
        const nlohmann::json infoJ2 = nlohmann::json::parse(app::stateJson(withPlayer, "b"));
        CHECK(infoJ2["players"].size() == 1);
        CHECK(infoJ2["players"][0]["name"] == "tester");
        CHECK(infoJ2["players"][0]["team"] == 3);
        CHECK(infoJ2["players"][0]["spectators"] == 2);
        app::UpdateInfo info;
        info.checked = false;
        info.error = "offline";
        std::string message;
        CHECK(!app::verifyUpdate(info, message));
        CHECK(message.find("offline") != std::string::npos);
        app::UpdateInfo noExe;
        noExe.checked = true;
        CHECK(!app::verifyUpdate(noExe, message));
        CHECK(message.find("no nightfall.exe asset") != std::string::npos);
        app::UpdateInfo noSums;
        noSums.checked = true;
        noSums.exeUrl = "https://example.invalid/nightfall.exe";
        CHECK(!app::verifyUpdate(noSums, message));
        CHECK(message.find("SHA256SUMS") != std::string::npos);
    }
    // 1.11: distance/name filters, rarity colors, short loot name, team colors, spectator badge.
    CHECK(nf::passesDistanceFilter(50.0, 0.f));
    CHECK(nf::passesDistanceFilter(50.0, 40.f));
    CHECK(!nf::passesDistanceFilter(30.0, 40.f));
    CHECK(!nf::passesDistanceFilter(40.0, 40.001f));
    CHECK(nf::passesNameFilter("Player123", ""));
    CHECK(nf::passesNameFilter("Player123", "player"));
    CHECK(nf::passesNameFilter("Player123", "ER12"));
    CHECK(!nf::passesNameFilter("Player123", "zzz"));
    CHECK(nf::passesNameFilter("", nullptr));
    {
        int r = 0, g = 0, b = 0;
        nf::rarityColor(0, r, g, b); CHECK(r == 160 && g == 165 && b == 175);
        nf::rarityColor(4, r, g, b); CHECK(r == 255 && g == 190 && b == 60);
        nf::rarityColor(9, r, g, b); CHECK(r == 255 && g == 110 && b == 90);
        nf::rarityColor(-3, r, g, b); CHECK(r == 160);
        CHECK(nf::lootShortName("BP_AthenaPickup_Shotgun") == "AthenaPickup_Shotgun");
        CHECK(nf::lootShortName("BP_Shotgun_Athena_Child") == "Shotgun_Athena_Child");
        CHECK(nf::lootShortName("VeryLongNameOfAnUnusualWeaponItem") == "VeryLongNameOfAnUnusua");
        nf::teamColorRgb(1, 1, true, r, g, b); CHECK(r == 90 && g == 200 && b == 235);
        nf::teamColorRgb(2, 1, true, r, g, b); CHECK(r == 245 && g == 95 && b == 95);
        nf::teamColorRgb(2, 1, false, r, g, b); CHECK(r == 235 && g == 235 && b == 240);
        nf::teamColorRgb(2, -1, true, r, g, b); CHECK(r == 235);
        CHECK(nf::spectatorBadge(0).empty());
        CHECK(nf::spectatorBadge(-1).empty());
        CHECK(nf::spectatorBadge(2) == "SPECTATORS 2");
    }
    CHECK(normalizeVersion("v1.2") == "1.2");
    CHECK(normalizeVersion("V2.0.1") == "2.0.1");
    CHECK(normalizeVersion("release-1.2.0") == "1.2.0");
    CHECK(normalizeVersion("nightly").empty());
    CHECK(isNewerVersion("1.4", "1.3"));
    CHECK(isNewerVersion("v1.10", "1.9"));
    CHECK(!isNewerVersion("1.3", "1.3"));
    CHECK(!isNewerVersion("1.2", "1.3"));
    CHECK(!isNewerVersion("1.3.0", "1.3"));

    UpdateInfo info;
    info.current = versionString();
    const std::string feed =
        "{\"tag_name\":\"v9.9\",\"body\":\"Offsets updated.\\nLoot ESP.\","
        "\"assets\":[{\"name\":\"SHA256SUMS.txt\",\"browser_download_url\":\"https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/SHA256SUMS.txt\"},"
        "{\"name\":\"SHA256SUMS.txt.sig\",\"browser_download_url\":\"https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/SHA256SUMS.txt.sig\"},"
        "{\"name\":\"offsets.json\",\"browser_download_url\":\"https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/offsets.json\"},"
        "{\"name\":\"nightfall.exe\",\"browser_download_url\":\"https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/nightfall.exe\"}]}";
    CHECK(parseLatestRelease(feed, info));
    CHECK(info.tag == "v9.9" && info.latest == "9.9" && info.exeUrl == "https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/nightfall.exe");
    CHECK(info.sumsUrl == "https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/SHA256SUMS.txt" && info.offsetsUrl == "https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/offsets.json");
    CHECK(info.sigUrl == "https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/SHA256SUMS.txt.sig");
    CHECK(isNewerVersion(info.latest, info.current));
    CHECK(info.notes.find("Offsets updated.") != std::string::npos);
    CHECK(!parseLatestRelease("{\"message\":\"Not Found\"}", info));
    UpdateInfo empty;
    CHECK(parseLatestRelease("{\"tag_name\":\"v1.5\",\"assets\":[]}", empty));
    CHECK(empty.latest == "1.5" && empty.exeUrl.empty());

    const std::string sums =
        "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd  nightfall.exe\n"
        "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee *offsets.json\n";
    CHECK(checksumFor(sums, "nightfall.exe") == "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd");
    CHECK(checksumFor(sums, "offsets.json") == "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee");
    CHECK(checksumFor(sums, "missing.exe").empty());

    // 1.23: periodic auto-update schedule, short changelog, full auto policy.
    {
        CHECK(nf::autoCheckDue(0, 100000));
        CHECK(!nf::autoCheckDue(1000, 1000 + 599));
        CHECK(nf::autoCheckDue(1000, 1000 + 600));
        CHECK(nf::autoCheckDue(1000, 500)); // clock moved back
        CHECK(nf::focusCheckDue(0, 0, 0));
        CHECK(nf::focusCheckDue(1000, 0, 1000 + 60));
        CHECK(!nf::focusCheckDue(1000, 1000, 1000 + 59));
        CHECK(nf::focusCheckDue(1000, 1000, 1100));
        CHECK(nf::updateChangelogLine("\r\n  - First line  \r\nSecond") == "- First line");
        CHECK(nf::updateChangelogLine("").empty());
        const std::string longLine = std::string(120, 'x');
        CHECK(nf::updateChangelogLine(longLine, 90).size() == 93);
        CHECK(nf::updateChangelogShort("- one\n- two\n- three\n- four") == "one · two · three");
        CHECK(nf::updateChangelogShort("## heading\nhttps://x\nreal note") == "real note");
        CHECK(nf::updateChangelogShort("").empty());
        nf::AutoPlayState off = nf::autoPlayApply(false, false, false, true);
        CHECK(!off.aimbot && !off.triggerbot && off.esp && !off.changed);
        nf::AutoPlayState on = nf::autoPlayApply(true, false, false, false);
        CHECK(on.aimbot && on.triggerbot && on.esp && on.changed);
        nf::AutoPlayState already = nf::autoPlayApply(true, true, true, true);
        CHECK(!already.changed);
        // auto_play + rgb on by default round-trip through the profile bundle.
        app::gSet.autoPlay = true;
        app::gSet.rgbAccent = true;
        const std::string b1 = app::exportProfileJson();
        app::gSet.autoPlay = false;
        app::gSet.rgbAccent = false;
        std::string perr;
        CHECK(app::importProfileJsonText(b1, perr));
        CHECK(app::gSet.autoPlay.load() == true);
        CHECK(app::gSet.rgbAccent.load() == true);
        const nlohmann::json pj = nlohmann::json::parse(b1);
        CHECK(pj["settings"].contains("auto_play") && pj["settings"]["auto_play"] == true);
        app::resetSettingsDefaults();
        CHECK(app::gSet.autoPlay.load() == true);
        CHECK(app::gSet.rgbAccent.load() == true);
        // updateCheckView exposes the searched release only after a finished lookup.
        UpdateInfo forced;
        forced.current = versionString();
        forced.latest = "9.8";
        forced.checked = true;
        forced.available = true;
        forced.notes = "- line one\n- line two";
        app::setUpdateInfoForTest(forced);
        const app::UpdateCheckView view = app::updateCheckView();
        CHECK(view.checked && view.available && view.latest == "9.8");
        CHECK(view.changelog == "line one · line two");
    }
}

static void testEspModelAndHumanize18()
{
    using namespace nf;
    // 1.9: FOV arrow + nearest distance helpers.
    {
        const FovArrow right = fovArrow(10.f, 0.f, 500.f, 400.f, 100.f);
        CHECK(right.visible);
        CHECK_NEAR(right.x, 600.f, 1e-2f);
        CHECK_NEAR(right.y, 400.f, 1e-2f);
        CHECK_NEAR(right.angle, 0.f, 1e-3f);
        const FovArrow fwd = fovArrow(0.f, 10.f, 500.f, 400.f, 100.f);
        CHECK(fwd.visible);
        CHECK_NEAR(fwd.x, 500.f, 1e-2f);
        CHECK_NEAR(fwd.y, 300.f, 1e-2f);
        CHECK_NEAR(fwd.angle, -1.5707964f, 1e-3f);
        const FovArrow back = fovArrow(0.f, -10.f, 500.f, 400.f, 100.f);
        CHECK(back.visible && std::fabs(back.y - 500.f) < 1e-2f);
        const FovArrow zero = fovArrow(0.f, 0.f, 500.f, 400.f, 100.f);
        CHECK(!zero.visible);
        const FovArrow badRadius = fovArrow(1.f, 1.f, 0.f, 0.f, 0.f);
        CHECK(!badRadius.visible);
        const FovArrow nan = fovArrow(std::nanf(""), 1.f, 0.f, 0.f, 10.f);
        CHECK(!nan.visible);
        const double d1[] = { 120.0, 45.5, 300.0 };
        CHECK_NEAR(nearestDistance(d1, 3), 45.5, 1e-6);
        const double d2[] = { -1.0, 80.0 };
        CHECK_NEAR(nearestDistance(d2, 2), 80.0, 1e-6);
        CHECK(nearestDistance(nullptr, 3) < 0.0);
        CHECK(nearestDistance(d1, 0) < 0.0);
        const double d3[] = { -1.0, -2.0 };
        CHECK(nearestDistance(d3, 2) < 0.0);
    }

    // 1.8: smart radar view / class / bearing / fade helpers.
    {
        CHECK(smartRadarView(0.0f, 0.0f).inView);
        CHECK(smartRadarView(0.89f, 0.89f).inView);
        CHECK(!smartRadarView(0.9f, 0.0f).inView);
        CHECK(!smartRadarView(-0.9f, 0.0f).inView);
        CHECK(!smartRadarView(0.0f, 0.9f).inView);
        CHECK(!smartRadarView(std::nanf(""), 0.0f).inView);
        CHECK(smartRadarView(0.0f, 0.0f).inMap);
        CHECK(!smartRadarView(0.0f, 1.4f).inMap);
        CHECK(smartRadarView(0.0f, 1.36f).inMap);
        CHECK(smartRadarClass(true, false, 10.0, 400.f) == 0);
        CHECK(smartRadarClass(true, true, 10.0, 400.f) == 1);
        CHECK(smartRadarClass(true, false, 500.0, 400.f) == 1);
        CHECK(smartRadarClass(false, false, 10.0, 400.f) == 2);
        CHECK(smartRadarClass(true, false, 500.0, 0.f) == 0);
        CHECK_NEAR(radarBearing(0.f, 1.f), 0.f, 1e-3f);
        CHECK_NEAR(radarBearing(1.f, 0.f), 90.f, 1e-3f);
        CHECK_NEAR(radarBearing(0.f, -1.f), 180.f, 1e-3f);
        CHECK_NEAR(radarBearing(-1.f, 0.f), 270.f, 1e-3f);
        CHECK(radarBearing(std::nanf(""), 1.f) == 0.f);
        float a = pageFadeAlpha(0.f, 1.f / 60.f, true);
        CHECK(a == 0.f);
        for (int i = 0; i < 60; ++i) a = pageFadeAlpha(a, 1.f / 60.f, false);
        CHECK(a > 0.99f && a <= 1.f);
        CHECK(pageFadeAlpha(0.5f, 0.f, false) == 0.5f);
        CHECK(pageFadeAlpha(std::nanf(""), 0.016f, false) >= 0.f);
        CHECK(pageFadeAlpha(0.9f, 5.f, false) <= 1.f);
        float e = espFadeAlpha(1.f, 0.016f, true);
        CHECK(e == 0.f);
        for (int i = 0; i < 60; ++i) e = espFadeAlpha(e, 1.f / 60.f, false);
        CHECK(e > 0.99f);
    }

    // 1.17: radar blip size by distance + nearest-enemy pulse phase.
    {
        CHECK(radarBlipSize(0.0, 100.0) == 5);
        CHECK(radarBlipSize(50.0, 100.0) == 4);
        CHECK(radarBlipSize(100.0, 100.0) == 2);
        CHECK(radarBlipSize(250.0, 100.0) == 2);  // beyond range clamps small
        CHECK(radarBlipSize(-10.0, 100.0) == 5);  // negative clamps large
        CHECK(radarBlipSize(10.0, 100.0, 4) == 5); // valid range ignores base
        CHECK(radarBlipSize(10.0, 0.0) == 3);      // invalid range -> base
        CHECK(radarBlipSize(10.0, -50.0, 4) == 4);
        CHECK(radarBlipSize(std::nan(""), 100.0) == 3);
        CHECK(radarBlipSize(10.0, std::numeric_limits<double>::infinity()) == 3);
        CHECK(radarPulseActive(0.0f));
        CHECK(radarPulseActive(0.41f));
        CHECK(!radarPulseActive(0.421f));
        CHECK(!radarPulseActive(0.9f));
        CHECK(radarPulseActive(1.2f));   // next period start
        CHECK(radarPulseActive(2.5f));   // 2.5 % 1.2 = 0.1
        CHECK(!radarPulseActive(2.95f)); // 2.95 % 1.2 = 0.55
        CHECK(radarPulseActive(0.34f, 1000));
        CHECK(!radarPulseActive(0.36f, 1000));
        CHECK(!radarPulseActive(0.1f, 0));
        CHECK(!radarPulseActive(std::nanf(""), 1200));
        CHECK(!radarPulseActive(std::numeric_limits<float>::infinity(), 1200));
    }
}

static void testEspModelAndHumanize14()
{
    using namespace nf;
    // 1.4: radar blip circular clamp.
    {
        const RadarBlip in = radarBlip(30.f, 40.f, 100.f);
        CHECK_NEAR(in.x, 0.3f, 1e-5f);
        CHECK_NEAR(in.y, 0.4f, 1e-5f);
        CHECK(!in.onEdge);
        const RadarBlip out = radarBlip(300.f, 400.f, 100.f);
        CHECK(out.onEdge);
        CHECK_NEAR(std::sqrt(out.x * out.x + out.y * out.y), 1.f, 1e-5f);
        CHECK_NEAR(out.x, 0.6f, 1e-5f);
        const RadarBlip zero = radarBlip(0.f, 0.f, 0.f);
        CHECK(zero.x == 0.f && zero.y == 0.f && !zero.onEdge);
        const RadarBlip nan = radarBlip(std::nanf(""), 1.f, 100.f);
        CHECK(nan.x == 0.f && nan.y == 0.f);
    }
    // 1.4: feet-based box.
    {
        const ScreenBox pelvis = computeBox(500.f, 100.f, 500.f, 200.f, false, 0.f, 0.f);
        CHECK_NEAR(pelvis.top, 100.f - 100.f * 0.08f, 1e-4f);
        CHECK_NEAR(pelvis.bottom, 200.f + 100.f * 0.55f, 1e-4f);
        const ScreenBox feet = computeBox(500.f, 100.f, 500.f, 200.f, true, 500.f, 330.f);
        CHECK_NEAR(feet.bottom, 330.f, 1e-4f);
        CHECK(feet.height() > pelvis.height());
        CHECK_NEAR(feet.width(), feet.height() * 0.45f, 1e-3f);
        // Crouched sideways feet widen the box a little, capped at 50%.
        const ScreenBox wide = computeBox(500.f, 100.f, 500.f, 200.f, true, 560.f, 330.f);
        CHECK(wide.width() >= feet.width());
        CHECK(wide.width() <= feet.width() * 2.f);
        // Degenerate head/root (body clamped to 2 px) still yields a valid box.
        const ScreenBox flat = computeBox(10.f, 10.f, 10.f, 10.f, false, 0.f, 0.f);
        CHECK(flat.height() >= 2.f && flat.width() > 0.f);
    }
    // 1.4: visibility filter table.
    {
        CHECK(visiblePlayer(false, false, false, false, 1, 0, true, false, true, 10.0, 400.f));
        CHECK(!visiblePlayer(true, false, false, false, 1, 0, true, false, true, 10.0, 400.f));
        CHECK(!visiblePlayer(false, true, false, false, 1, 0, true, false, true, 10.0, 400.f));
        CHECK(!visiblePlayer(false, false, true, false, 1, 0, true, false, true, 10.0, 400.f));
        CHECK(visiblePlayer(false, false, true, false, 1, 0, true, true, true, 10.0, 400.f));
        CHECK(!visiblePlayer(false, false, false, true, 1, 0, true, false, false, 10.0, 400.f));
        CHECK(visiblePlayer(false, false, false, true, 1, 0, true, false, true, 10.0, 400.f));
        CHECK(!visiblePlayer(false, false, false, false, 0, 0, true, false, true, 10.0, 400.f));
        CHECK(visiblePlayer(false, false, false, false, 0, 0, false, false, true, 10.0, 400.f));
        CHECK(!visiblePlayer(false, false, false, false, 1, 0, true, false, true, 500.0, 400.f));
        CHECK(visiblePlayer(false, false, false, false, 1, 0, true, false, true, 500.0, 0.f));
        CHECK(!visiblePlayer(false, false, false, false, 1, 0, true, false, true, 10.0, 400.f, false, true));
        CHECK(visiblePlayer(false, false, false, false, 1, 0, true, false, true, 10.0, 400.f, false, false));
    }
    // 1.5: visibility heuristic and keybind conflicts.
    {
        CHECK(renderVisible(1.00f, 1.00f));
        CHECK(renderVisible(1.06f, 1.00f));      // boundary: +0.06 counts as visible
        CHECK(!renderVisible(1.061f, 1.00f));
        CHECK(renderVisible(0.f, 0.f));          // zeroed fields = no data, draw it
        CHECK(renderVisible(std::nanf(""), 1.f));
        CHECK(renderVisible(1.f, std::numeric_limits<float>::infinity()));
        const int keys[] = { 45, 2, 6, 35, 45, 46 };
        CHECK(keyConflictCount(keys, 6) == 1);
        const int unique[] = { 45, 2, 6, 35 };
        CHECK(keyConflictCount(unique, 4) == 0);
        const int dupes[] = { 1, 1, 1 };
        CHECK(keyConflictCount(dupes, 3) == 2);
        CHECK(keyConflictCount(nullptr, 4) == 0);
        CHECK(keyConflictCount(keys, 1) == 0);
    }
    // 1.4: fractional pixel accumulator keeps the remainder.
    {
        PixelAccumulator acc;
        int x = 0, y = 0;
        for (int i = 0; i < 4; ++i) acc.add(0.3f, -0.2f);
        acc.take(x, y);
        CHECK(x == 1 && y == 0);
        CHECK_NEAR(acc.x, 0.2f, 1e-4f);
        acc.take(x, y);
        CHECK(x == 0 && y == 0);
        acc.reset();
        CHECK(acc.x == 0.f && acc.y == 0.f);
        acc.add(2.7f, 3.0f);
        acc.take(x, y);
        // 2.7f is 2.6999998... in float: trunc gives 2 and 0.7 stays for later.
        CHECK((x == 2 || x == 3) && y == 3);
        CHECK_NEAR(acc.x + static_cast<float>(x), 2.7f, 1e-3f);
        acc.add(std::nanf(""), 1.f);
        CHECK_NEAR(acc.y, 1.f, 1e-4f);
        CHECK(std::isfinite(acc.x));
    }
    // 1.4: worker interval and jitter.
    {
        CHECK(workerIntervalMs(true, false, true, true) == 200);
        CHECK(workerIntervalMs(false, true, true, true) == 200);
        CHECK(workerIntervalMs(false, false, false, true) == 40);
        CHECK(workerIntervalMs(false, false, true, false) == 40);
        CHECK(workerIntervalMs(false, false, true, true) == 6);
        HumanRng rng(12345);
        for (int i = 0; i < 200; ++i) {
            const int v = jitteredIntervalMs(6, rng);
            CHECK(v >= 5 && v <= 7);
            const int w = jitteredIntervalMs(40, rng);
            CHECK(w >= 38 && w <= 42);
        }
        CHECK(jitteredIntervalMs(1, rng) == 1);
        HumanRng a(99), b(99);
        CHECK(jitteredIntervalMs(40, a) == jitteredIntervalMs(40, b));
    }
}

static void testRound10_24()
{
    using namespace app;
    // 1.24: base64 codec — RFC 4648 vectors, padding cases, whitespace + rejects.
    {
        using namespace nf::profile;
        CHECK(base64Encode("") == "");
        CHECK(base64Encode("f") == "Zg==");
        CHECK(base64Encode("fo") == "Zm8=");
        CHECK(base64Encode("foo") == "Zm9v");
        CHECK(base64Encode("foob") == "Zm9vYg==");
        CHECK(base64Encode("fooba") == "Zm9vYmE=");
        CHECK(base64Encode("foobar") == "Zm9vYmFy");
        std::string out;
        CHECK(base64Decode("Zm9vYmFy", out) && out == "foobar");
        CHECK(base64Decode("Zm9v Ym\r\nFy", out) && out == "foobar"); // whitespace tolerated
        CHECK(base64Decode("Zg==", out) && out == "f");
        CHECK(base64Decode("!!!!", out) == false);
        // binary round trip: every byte value, sizes straddling the pad cases
        for (int len = 0; len <= 257; ++len) {
            std::string raw;
            for (int i = 0; i < len; ++i) raw.push_back(static_cast<char>((i * 37 + 11) & 0xFF));
            CHECK(base64Decode(base64Encode(raw), out) && out == raw);
        }
    }
    // 1.24: gzip codec — round trip, magic, crc/isize trailer, garbage rejection.
    {
        using namespace nf::profile;
        const std::string payload = "{\"settings\":{\"aim_fov\":140.0}}\n";
        const std::string gz = gzipCompress(payload);
        CHECK(gz.size() >= 18);
        CHECK(static_cast<unsigned char>(gz[0]) == 0x1F && static_cast<unsigned char>(gz[1]) == 0x8B);
        CHECK(static_cast<unsigned char>(gz[2]) == 0x08); // CM = deflate
        std::string back;
        CHECK(gzipDecompress(gz, back) && back == payload);
        // multi stored-block payload (> 65535 bytes spans several blocks)
        std::string big;
        for (int i = 0; i < 200000; ++i) big.push_back(static_cast<char>((i * 7) & 0xFF));
        CHECK(gzipDecompress(gzipCompress(big), back) && back == big);
        // empty payload stays a valid gzip stream
        CHECK(gzipDecompress(gzipCompress(""), back) && back.empty());
        // a corrupted trailer (crc flip) is rejected
        std::string broken = gz;
        broken[broken.size() - 3] ^= 0x40;
        CHECK(!gzipDecompress(broken, back) && back.empty());
        // truncated stream and non-gzip garbage are rejected, not thrown
        CHECK(!gzipDecompress(gz.substr(0, gz.size() / 2), back));
        CHECK(!gzipDecompress("not gzip at all", back));
    }
    // 1.24: profile blob round trip through the real settings bundle.
    {
        app::gSet.fpsCap = 144;
        app::gSet.renderScale = 75;
        app::gSet.panicDisableKey = VK_F4;
        app::gSet.boxStyle = 3;
        const std::string blob = app::exportProfileBlob();
        CHECK(blob.rfind("NF1:", 0) == 0);
        app::gSet.fpsCap = 60;
        app::gSet.renderScale = 100;
        app::gSet.panicDisableKey = VK_F12;
        app::gSet.boxStyle = 0;
        std::string error;
        CHECK(app::importProfileBlobText(blob, error));
        CHECK(app::gSet.fpsCap.load() == 144);
        CHECK(app::gSet.renderScale.load() == 75);
        CHECK(app::gSet.panicDisableKey.load() == VK_F4);
        CHECK(app::gSet.boxStyle.load() == 3);
        // rejected pastes keep every current value
        app::gSet.fpsCap = 90;
        CHECK(!app::importProfileBlobText("hello world", error));
        CHECK(!app::importProfileBlobText("NF1:////", error));
        CHECK(app::gSet.fpsCap.load() == 90);
        app::gSet.fpsCap = 60;
        app::gSet.renderScale = 100;
        app::gSet.panicDisableKey = VK_F12;
        app::gSet.boxStyle = 0;
    }
    // 1.24: fps cap / render scale clamps + persistence through the bundle.
    {
        CHECK_NEAR(nf::frameIntervalMs(60), 1000.f / 60.f, 1e-4f);
        CHECK_NEAR(nf::frameIntervalMs(30), 1000.f / 30.f, 1e-4f);
        CHECK_NEAR(nf::frameIntervalMs(240), 1000.f / 240.f, 1e-4f);
        CHECK_NEAR(nf::frameIntervalMs(999), 1000.f / 240.f, 1e-4f); // clamped
        CHECK_NEAR(nf::frameIntervalMs(5), 1000.f / 30.f, 1e-4f);   // clamped
        CHECK(nf::clampRenderScale(100) == 100);
        CHECK(nf::clampRenderScale(50) == 50);
        CHECK(nf::clampRenderScale(150) == 150);
        CHECK(nf::clampRenderScale(10) == 50);
        CHECK(nf::clampRenderScale(999) == 150);
        CHECK(nf::clampRenderScale(-5) == 50);
        app::gSet.fpsCap = 200;
        app::gSet.renderScale = 125;
        const std::string bundle = app::exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["fps_cap"] == 200);
        CHECK(parsed["settings"]["render_scale"] == 125);
        app::gSet.fpsCap = 60;
        app::gSet.renderScale = 100;
        std::string error;
        CHECK(app::importProfileJsonText(bundle, error));
        CHECK(app::gSet.fpsCap.load() == 200);
        CHECK(app::gSet.renderScale.load() == 125);
        // hand-edited config values clamp on load (json load path)
        const nlohmann::json raw = nlohmann::json::parse(R"({"settings":{"fps_cap": 999, "render_scale": 400, "panic_disable_key": 300}})");
        app::loadSettings(raw);
        CHECK(app::gSet.fpsCap.load() == 240);
        CHECK(app::gSet.renderScale.load() == 150);
        CHECK(app::gSet.panicDisableKey.load() == 255);
        app::gSet.fpsCap = 60;
        app::gSet.renderScale = 100;
        app::gSet.panicDisableKey = VK_F12;
    }
    // 1.24: panic disable handler — edge fires once, hold does not re-flash.
    {
        nf::PanicDisableResult r = nf::panicDisableApply(false, true, true, true);
        CHECK(r.aimbot && r.triggerbot && r.esp && !r.flash); // no edge: nothing happens
        r = nf::panicDisableApply(true, true, true, true);
        CHECK(!r.aimbot && !r.triggerbot && !r.esp && r.flash); // edge: everything off + flash
        r = nf::panicDisableApply(true, false, false, false);
        CHECK(!r.aimbot && !r.triggerbot && !r.esp && r.flash); // already off: still feedback
        // flash envelope: opaque 0.8 s, linear to 0 at 1.5 s, clamped both ways
        CHECK(nf::panicFlashAlpha(0.0) == 1.f);
        CHECK(nf::panicFlashAlpha(0.8) == 1.f);
        CHECK_NEAR(nf::panicFlashAlpha(1.15), 0.5f, 1e-6f);
        CHECK(nf::panicFlashAlpha(1.5) == 0.f);
        CHECK(nf::panicFlashAlpha(9.0) == 0.f);
        CHECK(nf::panicFlashAlpha(-1.0) == 0.f);
    }
    // 1.24: 3D box corners — symmetric cage around the pawn, valid height.
    {
        const nf::Vec3 root{ 100.0, 200.0, 300.0 };
        const nf::Vec3 head{ 100.0, 200.0, 500.0 };
        const nf::Box3D b = nf::box3DCorners(root, head, 35.0);
        for (int i = 0; i < 8; ++i) {
            const double expectX = (i & 1) ? 135.0 : 65.0;
            const double expectY = (i & 2) ? 235.0 : 165.0;
            const double expectZ = (i & 4) ? 516.0 : 300.0; // 8% head margin on top
            CHECK(std::fabs(b.c[i].x - expectX) < 1e-9);
            CHECK(std::fabs(b.c[i].y - expectY) < 1e-9);
            CHECK(std::fabs(b.c[i].z - expectZ) < 1e-9);
        }
        // inverted / degenerate projections still produce a readable box
        const nf::Box3D flip = nf::box3DCorners(root, nf::Vec3{ 100.0, 200.0, 200.0 }, 35.0);
        CHECK(flip.c[7].z > flip.c[0].z);
        const nf::Box3D tiny = nf::box3DCorners(root, root, 35.0);
        CHECK(tiny.c[7].z - tiny.c[0].z >= 1.0);
        const nf::Box3D badWidth = nf::box3DCorners(root, head, std::numeric_limits<double>::quiet_NaN());
        CHECK(std::fabs(badWidth.c[1].x - 135.0) < 1e-9); // falls back to 35 cm
    }
}

static void testMenuUxPolish20()
{
    using namespace nf;
    // 1.20: Ctrl+1..5 page shortcuts (1-based digit -> 0-based page, -1 = no switch).
    {
        for (int d = 1; d <= 5; ++d) CHECK(pageForShortcut(d, 5) == d - 1);
        CHECK(pageForShortcut(0, 5) == -1);
        CHECK(pageForShortcut(6, 5) == -1);
        CHECK(pageForShortcut(-1, 5) == -1);
        CHECK(pageForShortcut(1, 0) == -1);
        CHECK(pageForShortcut(1, 3) == 0);
        CHECK(pageForShortcut(3, 3) == 2);
        CHECK(pageForShortcut(4, 3) == -1); // page not present in this menu
        CHECK(pageForShortcut(2, 1) == -1);
    }
    // 1.20: footer status fade: 1.0 up to 2.0 s, linear to 0 at 3.0 s.
    {
        CHECK(statusFadeAlpha(0.0) == 1.f);
        CHECK(statusFadeAlpha(1.25) == 1.f);
        CHECK(statusFadeAlpha(2.0) == 1.f);
        CHECK_NEAR(statusFadeAlpha(2.5), 0.5f, 1e-6f);
        CHECK_NEAR(statusFadeAlpha(2.25), 0.75f, 1e-6f);
        CHECK_NEAR(statusFadeAlpha(2.75), 0.25f, 1e-6f);
        CHECK(statusFadeAlpha(3.0) == 0.f);
        CHECK(statusFadeAlpha(10.0) == 0.f);
        CHECK(statusFadeAlpha(-5.0) == 1.f);
        CHECK(statusFadeAlpha(std::numeric_limits<double>::quiet_NaN()) == 1.f);
        CHECK(statusFadeAlpha(std::numeric_limits<double>::infinity()) == 0.f);
        // monotonic decay across the fade window
        float prev = 1.f;
        for (int i = 0; i <= 120; ++i) {
            const float a = statusFadeAlpha(2.0 + i / 120.0);
            CHECK(a <= prev + 1e-6f);
            CHECK(a >= 0.f && a <= 1.f);
            prev = a;
        }
    }
    // 1.20: sidebar hover tooltips: non-null, start with the page name, all distinct.
    {
        const char* const names[] = { "Visuals", "Aimbot", "Radar", "Config", "Info" };
        for (int i = 0; i < 5; ++i) {
            const char* tip = pageTooltip(i);
            CHECK(tip != nullptr);
            CHECK(std::string(tip).rfind(names[i], 0) == 0);
            for (int j = i + 1; j < 5; ++j)
                CHECK(std::string(tip) != std::string(pageTooltip(j)));
        }
        CHECK(pageTooltip(-1) != nullptr && pageTooltip(9) != nullptr);
        CHECK(std::string(pageTooltip(9)) == std::string(pageTooltip(4))); // unknown -> Info
    }
}

// 1.25: crosshair helpers, smoothing curve, sound cadence, HUD strip text.
static void testRound11_25()
{
    using namespace nf;
    // crosshair styles + arms
    {
        CHECK(crosshairStyleCount() == 4);
        CHECK(std::string(crosshairStyleName(0)) == "Dot");
        CHECK(std::string(crosshairStyleName(3)) == "Circle");
        CHECK(std::string(crosshairStyleName(99)) == "Dot");
        CrossArm arms[4];
        CHECK(crosshairArms(0, 7.f, 3.f, arms) == 0);            // dot: no arms
        CHECK(crosshairArms(1, 7.f, 3.f, arms) == 4);            // cross: 4 arms
        CHECK(crosshairArms(2, 7.f, 3.f, arms) == 3);            // T-shape: no bottom
        // top arm points up (y grows down): y1 = -gap, y2 = -(gap+size)
        CHECK(arms[0].y1 == -3.f && arms[0].y2 == -10.f);
        // invalid size -> no arms
        CHECK(crosshairArms(1, 0.f, 3.f, arms) == 0);
        CHECK(crosshairArms(1, -5.f, 3.f, arms) == 0);
        CHECK(crosshairArms(1, std::numeric_limits<float>::quiet_NaN(), 3.f, arms) == 0);
        // clamping: size over 100 is capped, gap over 50 capped, gap negative -> 0
        CHECK(crosshairArms(1, 500.f, -9.f, arms) == 4);
        CHECK(arms[0].y1 == 0.f);
        CHECK(arms[0].y2 == -100.f);
        // segments: circle keeps a clamped budget, straight styles return 0
        CHECK(crosshairSegments(3, 24) == 24);
        CHECK(crosshairSegments(3, 4) == 8);
        CHECK(crosshairSegments(3, 1000) == 64);
        CHECK(crosshairSegments(1, 24) == 0);
        CHECK(crosshairSegments(1, -5) == 0);
    }
    // smoothing curve
    {
        CHECK_NEAR(aimSmoothFactor(0.f), 0.f, 1e-6f);
        CHECK_NEAR(aimSmoothFactor(50.f), 0.5f, 1e-6f);
        CHECK_NEAR(aimSmoothFactor(100.f), 1.f, 1e-6f);
        CHECK_NEAR(aimSmoothFactor(-10.f), 0.f, 1e-6f);
        CHECK_NEAR(aimSmoothFactor(1000.f), 1.f, 1e-6f);
        CHECK_NEAR(aimSmoothFactor(std::numeric_limits<float>::quiet_NaN()), 0.f, 1e-6f);
        // reaction mapping: configured + 0..150 scaled, clamped 0..900
        CHECK(aimReactionTotalMs(110, 0.f) == 110);
        CHECK(aimReactionTotalMs(110, 50.f) == 185);
        CHECK(aimReactionTotalMs(110, 100.f) == 260);
        CHECK(aimReactionTotalMs(0, 100.f) == 150);
        CHECK(aimReactionTotalMs(-20, 0.f) == 0);
        CHECK(aimReactionTotalMs(900, 100.f) == 900);
        CHECK(aimReactionTotalMs(110, std::numeric_limits<float>::quiet_NaN()) == 110);
    }
    // sound cadence
    {
        CHECK(soundBeepAllowed(1000, 0));                    // never beeped -> allowed
        CHECK(!soundBeepAllowed(1000, 1000));                // same tick -> too soon
        CHECK(!soundBeepAllowed(1000, 999));                 // 1 ms gap -> too soon
        CHECK(soundBeepAllowed(1000, 700));                  // 300 ms gap -> allowed (>= 250)
        CHECK(!soundBeepAllowed(700, 500));                  // 200 ms gap -> too soon
        CHECK(soundVolumeLevel(0) == 0u);
        CHECK(soundVolumeLevel(100) == 0xFFFFu);
        CHECK(soundVolumeLevel(50) == 0xFFFFu / 2u);
        CHECK(soundVolumeLevel(-5) == 0u);
        CHECK(soundVolumeLevel(150) == 0xFFFFu);
        CHECK(soundVolumeLevel(-1) == 0u); // NaN via int cast path is clamped anyway
    }
    // HUD strip text
    {
        const std::string full = hudStripText(true, 7, 42.0, true, 60.f, "nightfall 1.25");
        CHECK(full.find("nightfall 1.25 | world ok | 7 players | nearest 42 m | camera ok | 60 fps") != std::string::npos);
        const std::string noNearest = hudStripText(true, 7, -1.0, true, 60.f, "nf");
        CHECK(noNearest.find("nearest") == std::string::npos);
        const std::string noWorld = hudStripText(false, 0, -1.0, false, 0.f, "nf");
        CHECK(noWorld.find("no world") != std::string::npos && noWorld.find("no camera") != std::string::npos);
        const std::string nullProfile = hudStripText(true, 1, -1.0, true, 60.f, nullptr);
        CHECK(nullProfile.rfind("nightfall", 0) == 0);
        // 1.54: the strip names the session peak only when it is clearly above.
        const std::string stripBase = hudStripText(true, 7, 42.0, true, 60.f, "nf");
        const std::string stripPeak = hudStripText(true, 7, 42.0, true, 60.f, "nf", 144.f);
        CHECK(stripPeak == stripBase + " | peak 144");
        CHECK(stripPeak.find(" | peak 144") != std::string::npos);
        CHECK(hudStripText(true, 7, 42.0, true, 60.f, "nf", 65.f) == stripBase);   // under the 10 % gap
        CHECK(hudStripText(true, 7, 42.0, true, 60.f, "nf", 60.f) == stripBase);   // steady rate: silent
        CHECK(hudStripText(true, 7, 42.0, true, 60.f, "nf", 0.f) == stripBase);    // no sample yet
        CHECK(hudStripText(false, 0, -1.0, false, 0.f, "nf", 120.f) == noWorld);   // paused: no current rate
        CHECK(hudStripText(true, 0, -1.0, true, 60.f, "nf", 144.f) == hudStripText(true, 0, -1.0, true, 60.f, "nf") + " | peak 144");
        CHECK(stripPeak.size() == stripBase.size() + 11);
        // 1.55: rolling fps window and 1% low on the strip, only on a real dip.
        FpsWindow win;
        CHECK(win.count == 0 && win.avg() == 0.f && win.low1() == 0.f);
        CHECK(fpsLowText(win.count, win.avg(), win.low1()).empty());
        win.add(60.f);
        CHECK(win.count == 1 && win.avg() == 60.f && win.low1() == 60.f);
        CHECK(fpsLowText(win.count, win.avg(), win.low1()).empty());    // too few samples
        for (int i = 0; i < 69; ++i) win.add(60.f);
        CHECK(win.count == 70 && win.avg() == 60.f && win.low1() == 60.f);
        CHECK(fpsLowText(win.count, win.avg(), win.low1()).empty());    // steady: silent
        for (int i = 0; i < 5; ++i) win.add(18.f);                      // stutter burst
        CHECK(win.low1() == 18.f);
        CHECK(win.avg() < 60.f && win.avg() > 50.f);
        const std::string lowText = fpsLowText(win.count, win.avg(), win.low1());
        CHECK(lowText.rfind(" | avg ", 0) == 0 && lowText.find(" | low 18") != std::string::npos);
        // Junk samples never enter the window.
        const size_t before = win.count;
        win.add(0.f); win.add(-4.f); win.add(std::numeric_limits<float>::quiet_NaN());
        win.add(std::numeric_limits<float>::infinity());
        CHECK(win.count == before && win.low1() == 18.f);
        win.add(5000.f);
        CHECK(win.count == before + 1);
        for (int i = 0; i < 100; ++i) win.add(30.f);                     // wrap past kCap
        CHECK(win.count == FpsWindow::kCap);
        CHECK(win.low1() == 18.f);                                       // oldest kept: the 18 fps burst
        CHECK(win.avg() > 40.f && win.avg() < 42.f);                     // 100x30 + 14x60 + 5x18 + 1x1000 (clamped) over 120
        win.clear();
        CHECK(win.count == 0 && win.avg() == 0.f && win.low1() == 0.f);
        CHECK(fpsLowText(120, 60.f, 59.f).empty());                      // within 10 %: silent
        CHECK(fpsLowText(120, 60.f, 54.f).empty());                      // exactly 90 %: silent
        CHECK(fpsLowText(120, 60.f, 53.f) == " | avg 60 | low 53");
        CHECK(fpsLowText(59, 60.f, 20.f).empty());                       // under 60 samples
        CHECK(fpsLowText(120, 0.f, 10.f).empty());
        CHECK(fpsLowText(120, std::numeric_limits<float>::quiet_NaN(), 10.f).empty());
        // 1.56: session uptime on the strip, silent for the first minute.
        CHECK(hudUptimeText(0ULL).empty());
        CHECK(hudUptimeText(59999ULL).empty());                     // under a minute: silent
        CHECK(hudUptimeText(60000ULL) == " | up 1m");                // first minute shown
        CHECK(hudClockText(-1, 0).empty());                          // failed local time: silent
        CHECK(hudClockText(24, 0).empty());                          // out-of-range hour
        CHECK(hudClockText(7, 60).empty());                          // out-of-range minute
        CHECK(hudClockText(0, 0) == " | 00:00");                     // midnight, padded
        CHECK(hudClockText(14, 5) == " | 14:05");
        CHECK(hudClockText(23, 59) == " | 23:59");
        CHECK(hitsText(0u).empty());                                   // silent before the first hit
        CHECK(hitsText(1u) == " | hits 1");
        CHECK(hitsText(12345u) == " | hits 12345");
        CHECK(bestStreakText(0).empty());                              // no chain: silent
        CHECK(bestStreakText(1).empty());                              // a single hit is not a streak
        CHECK(bestStreakText(2) == " | best x2");
        CHECK(bestStreakText(12) == " | best x12");
        CHECK(hitChainMsClamp(100) == 300);                            // floor
        CHECK(hitChainMsClamp(9999) == 2000);                          // ceiling
        CHECK(hitChainMsClamp(1000) == 1000);                          // default stays
        CHECK(hitChainMsClamp(750) == 750);
        CHECK(hudLowFpsText(0, 60.f).empty());   // no window yet
        CHECK(hudLowFpsText(59, 20.f).empty());  // window not real yet
        CHECK(hudLowFpsText(120, 60.f).empty()); // healthy
        CHECK(hudLowFpsText(120, 20.f) == " | LOW");
        CHECK(hudLowFpsText(120, 0.5f).empty()); // slideshow stays unnamed
        CHECK(app::recoveryPlan(true, true, true) == app::RecoveryPlan::Nothing);
        CHECK(app::recoveryPlan(false, true, true) == app::RecoveryPlan::RestoreNew);
        CHECK(app::recoveryPlan(false, false, true) == app::RecoveryPlan::RestoreOld);
        CHECK(app::recoveryPlan(false, false, false) == app::RecoveryPlan::Nothing);
        CHECK(hudPeakHitsText(0, 50).empty());      // no elapsed
        CHECK(hudPeakHitsText(60000, 10).empty());  // needs 2 minutes
        CHECK(hudPeakHitsText(130000, 0).empty());  // no hits
        CHECK(hudPeakHitsText(120000, 2) == " | peak 1");
        CHECK(hudPeakHitsText(180000, 9) == " | peak 3");
        CHECK(std::string(app::profileSlotPath("C:/x/nightfall-profile.txt", 1)) == "C:/x/nightfall-slot-1.txt");
        CHECK(std::string(app::profileSlotPath("C:/x/nightfall-profile.txt", 3)) == "C:/x/nightfall-slot-3.txt");
        CHECK(std::string(app::profileSlotPath("C:/x/nightfall-profile.txt", 0)).empty());   // out of range
        CHECK(std::string(app::profileSlotPath("C:/x/nightfall-profile.txt", 4)).empty());
        CHECK(std::string(app::profileSlotPath("bad-name.txt", 2)).empty());                 // not a profile path
        CHECK(frameMsText(0.f).empty());                                // no average yet
        CHECK(frameMsText(-5.f).empty());                               // nonsense average
        CHECK(frameMsText(200.f) == " | 5.0ms");                        // exactly 5.0 rounds to one decimal
        CHECK(frameMsText(178.f) == " | 5.6ms");                        // 1000/178 = 5.617...
        CHECK(frameMsText(60.f) == " | 16.7ms");                        // 1000/60 = 16.66..., one decimal
        CHECK(frameMsText(9.9f).empty());                               // 101ms slideshow: silent
        CHECK(hudUptimeText(12ULL * 60000ULL + 30000ULL) == " | up 12m");
        CHECK(hudUptimeText(59ULL * 60000ULL + 59000ULL) == " | up 59m");
        CHECK(hudUptimeText(60ULL * 60000ULL) == " | up 1h00m");
        CHECK(hudUptimeText(125ULL * 60000ULL) == " | up 2h05m");
        CHECK(hudUptimeText(600ULL * 60000ULL) == " | up 10h00m");
        CHECK(hudUptimeText(25ULL * 3600000ULL + 7ULL * 60000ULL) == " | up 25h07m");
    }
}

void testUndoStack()
{
    undo::Stack st;
    st.reset("A");
    CHECK(st.undoStates.empty() && st.redoStates.empty());
    st.commit("A");
    CHECK(st.undoStates.empty());
    st.commit("B");
    CHECK(st.undoStates.size() == 1 && st.undoStates[0] == "A");
    st.commit("C");
    CHECK(st.undoStates.size() == 2);
    std::string cur = "C";
    CHECK(st.step(cur, false) && cur == "B");
    CHECK(st.step(cur, false) && cur == "A");
    CHECK(!st.step(cur, false) && cur == "A");
    CHECK(st.step(cur, true) && cur == "B");
    CHECK(st.step(cur, true) && cur == "C");
    CHECK(!st.step(cur, true) && cur == "C");
    // New edit after undo clears the redo branch.
    CHECK(st.step(cur, false) && cur == "B");
    cur = "D"; // a real edit changes the serialized state, so the next frame differs
    st.commit(cur);
    CHECK(st.redoStates.empty());
    CHECK(!st.step(cur, true) && cur == "D");
    // Limit trims the oldest states.
    undo::Stack lim;
    lim.reset("0");
    for (int i = 1; i < 10; ++i) lim.commit(std::to_string(i));
    CHECK(lim.undoStates.size() == 9);
    lim.limit = 3;
    for (int i = 10; i < 13; ++i) lim.commit(std::to_string(i));
    // 0..12 committed; the three newest undo states are 9, 10, 11.
    CHECK(lim.undoStates.size() == 3 && lim.undoStates.front() == "9" && lim.undoStates.back() == "11");
    // Empty committed state is never pushed.
    undo::Stack fresh;
    fresh.commit("x");
    CHECK(fresh.undoStates.empty() && fresh.committed == "x");
}


static void testRound13_67()
{
    using namespace nf;
    // 1.67: key labels for the menu pills and the HUD hotkey strip.
    {
        CHECK(keyDisplayName(0) == "Unbound");
        CHECK(keyDisplayName(0x01) == "MOUSE1");
        CHECK(keyDisplayName(0x02) == "MOUSE2");
        CHECK(keyDisplayName(0x04) == "MOUSE3");
        CHECK(keyDisplayName(0x05) == "MOUSE4");
        CHECK(keyDisplayName(0x06) == "MOUSE5");
        CHECK(keyDisplayName(0x2D) == "INSERT");
        CHECK(keyDisplayName(0x2E) == "DELETE");
        CHECK(keyDisplayName(0x24) == "HOME");
        CHECK(keyDisplayName(0x23) == "END");
        CHECK(keyDisplayName(0x21) == "PGUP");
        CHECK(keyDisplayName(0x22) == "PGDN");
        CHECK(keyDisplayName(0x20) == "SPACE");
        CHECK(keyDisplayName(0xA0) == "LSHIFT");
        CHECK(keyDisplayName(0xA1) == "RSHIFT");
        CHECK(keyDisplayName(0xA2) == "LCTRL");
        CHECK(keyDisplayName(0xA3) == "RCTRL");
        CHECK(keyDisplayName(0x09) == "TAB");
        CHECK(keyDisplayName(0x14) == "CAPS");
        CHECK(keyDisplayName(0x70) == "F1");
        CHECK(keyDisplayName(0x7B) == "F12");
        CHECK(keyDisplayName('A') == "A");
        CHECK(keyDisplayName('Z') == "Z");
        CHECK(keyDisplayName('5') == "5");
        CHECK(keyDisplayName(0x1B) == "VK 0x1B");
        CHECK(keyDisplayName(0x100) == "VK 0x00");
    }
    // 1.67: WCAG 2.2 contrast math + every theme keeps text and accent readable.
    {
        CHECK_NEAR(contrastRatio(0, 0, 0, 0, 0, 0), 1.f, 1e-4f);
        CHECK_NEAR(contrastRatio(255, 255, 255, 255, 255, 255), 1.f, 1e-4f);
        CHECK_NEAR(contrastRatio(0, 0, 0, 255, 255, 255), 21.f, 1e-3f);
        CHECK_NEAR(contrastRatio(255, 255, 255, 0, 0, 0), 21.f, 1e-3f);
        CHECK_NEAR(contrastRatio(118, 118, 118, 255, 255, 255), 4.54f, 0.02f); // #767676 on white
        CHECK(contrastRatio(200, 50, 50, 20, 20, 20) > 1.f);
        CHECK_NEAR(contrastRatio(300, -5, 0, 255, 0, 0), 1.f, 1e-4f); // clamped inputs
        for (int id = 0; id <= 4; ++id) {
            const ThemePalette pal = themePalette(id);
            const int wr = static_cast<int>(pal.windowBg[0] * 255.f + 0.5f);
            const int wg = static_cast<int>(pal.windowBg[1] * 255.f + 0.5f);
            const int wb = static_cast<int>(pal.windowBg[2] * 255.f + 0.5f);
            const int tr = static_cast<int>(pal.text[0] * 255.f + 0.5f);
            const int tg = static_cast<int>(pal.text[1] * 255.f + 0.5f);
            const int tb = static_cast<int>(pal.text[2] * 255.f + 0.5f);
            const int ar = static_cast<int>(pal.accent[0] * 255.f + 0.5f);
            const int ag = static_cast<int>(pal.accent[1] * 255.f + 0.5f);
            const int ab = static_cast<int>(pal.accent[2] * 255.f + 0.5f);
            const int br = static_cast<int>(pal.accentBright[0] * 255.f + 0.5f);
            const int bg = static_cast<int>(pal.accentBright[1] * 255.f + 0.5f);
            const int bb = static_cast<int>(pal.accentBright[2] * 255.f + 0.5f);
            CHECK(contrastRatio(tr, tg, tb, wr, wg, wb) >= 7.f);       // body text: AAA
            CHECK(contrastRatio(ar, ag, ab, wr, wg, wb) >= 3.f);       // accent: UI parts
            CHECK(contrastRatio(br, bg, bb, wr, wg, wb) >= 4.5f);      // bright accent: small text
            CHECK(contrastRatio(164, 169, 190, wr, wg, wb) >= 4.5f);   // muted text: AA
        }
    }
    // 1.67: theme names and ids cover the new Ember theme.
    {
        CHECK(std::string(themeName(0)) == "Aurora");
        CHECK(std::string(themeName(1)) == "Midnight");
        CHECK(std::string(themeName(2)) == "Neon");
        CHECK(std::string(themeName(3)) == "Glass");
        CHECK(std::string(themeName(4)) == "Ember");
        CHECK(std::string(themeName(99)) == "Aurora");
        CHECK(parseThemeId("ember") == 4);
        CHECK(parseThemeId("4") == 4);
        CHECK(parseThemeId("glass") == 3);
        CHECK(parseThemeId("neon") == 2);
        CHECK(parseThemeId("midnight") == 1);
        CHECK(parseThemeId("aurora") == 0);
        CHECK(parseThemeId("unknown") == 0);
        const ThemePalette ember = themePalette(4);
        CHECK(ember.accent[0] > ember.accent[2]); // warm accent: red above blue
        CHECK(ember.windowBg[0] > ember.windowBg[2]); // warm dark surface
    }
    // 1.67: reduced motion snaps animations and pins the radar sweep.
    {
        CHECK_NEAR(animApproach(0.f, 1.f, 1.f / 60.f, 14.f, true), 1.f, 1e-6f);
        CHECK_NEAR(animApproach(0.25f, 1.f, 1.f / 60.f, 14.f, true), 1.f, 1e-6f);
        CHECK_NEAR(animApproach(0.f, 1.f, 1.f / 60.f, 14.f, false), 14.f / 60.f, 1e-5f);
        CHECK_NEAR(animApproach(0.f, 1.f, 0.f, 14.f, false), 1.f, 1e-6f);     // zero dt snaps
        CHECK_NEAR(animApproach(0.f, 1.f, -1.f, 14.f, false), 1.f, 1e-6f);    // bad dt snaps
        CHECK_NEAR(animApproach(0.f, 1.f, 1.f, 14.f, false), 1.f, 1e-6f);     // step clamped to 1
        CHECK_NEAR(animApproach(0.4f, 0.4f, 1.f / 60.f, 14.f, false), 0.4f, 1e-6f);
        CHECK_NEAR(radarSweepAngle(0.f, false), 0.f, 1e-6f);
        CHECK_NEAR(radarSweepAngle(1.f, false, 4.f), 1.5707963f, 1e-4f);
        CHECK_NEAR(radarSweepAngle(2.f, false, 4.f), 3.1415926f, 1e-4f);
        CHECK_NEAR(radarSweepAngle(4.f, false, 4.f), 0.f, 1e-4f);             // wraps
        CHECK_NEAR(radarSweepAngle(-1.f, false, 4.f), 4.712389f, 1e-4f);      // negative time wraps
        CHECK(radarSweepAngle(1.f, true) == 0.f);                             // reduced motion
        CHECK(radarSweepAngle(1.f, false, 0.f) == 0.f);                       // bad period
        CHECK(radarSweepAngle(std::numeric_limits<float>::quiet_NaN(), false) == 0.f);
    }
    // 1.67: HUD status card model (segments, tones, peak suffix).
    {
        const HudStatusModel m = hudStatusModel(true, 4, 6.4, true, 60.f);
        CHECK(m.tone == 1);
        CHECK(m.segments.size() == 5);
        CHECK(m.segments[0].label == "world" && m.segments[0].value == "ok" && m.segments[0].tone == 1);
        CHECK(m.segments[1].label == "players" && m.segments[1].value == "4" && m.segments[1].tone == 1);
        CHECK(m.segments[2].label == "nearest" && m.segments[2].value == "6 m" && m.segments[2].tone == 0);
        CHECK(m.segments[3].label == "camera" && m.segments[3].value == "ok" && m.segments[3].tone == 1);
        CHECK(m.segments[4].label == "fps" && m.segments[4].value == "60" && m.segments[4].tone == 1);
        const HudStatusModel peak = hudStatusModel(true, 4, 6.4, true, 60.f, 144.f);
        CHECK(peak.segments.size() == 6);
        CHECK(peak.segments[5].label == "peak" && peak.segments[5].value == "144");
        const HudStatusModel noWorld = hudStatusModel(false, 0, -1.0, false, 30.f);
        CHECK(noWorld.tone == 2);
        CHECK(noWorld.segments.size() == 4); // no nearest segment
        CHECK(noWorld.segments[0].value == "none" && noWorld.segments[0].tone == 2);
        CHECK(noWorld.segments[1].value == "0" && noWorld.segments[1].tone == 0);
        CHECK(noWorld.segments[2].value == "none" && noWorld.segments[2].tone == 2);
        CHECK(noWorld.segments[3].value == "30" && noWorld.segments[3].tone == 2);
        const HudStatusModel noCam = hudStatusModel(true, 2, -1.0, false, 0.f);
        CHECK(noCam.tone == 2);
        CHECK(noCam.segments[3].value == "0" && noCam.segments[3].tone == 0); // no fps yet
    }
    // 1.67: footer meta line (offsets, fps, session clock, read-only).
    {
        CHECK(footerMetaText("offsets current", 60.f, true, 61) == "offsets current  \u00b7  60 fps  \u00b7  session 01:01  \u00b7  read-only");
        CHECK(footerMetaText("offsets current", 60.f, false, 61) == "offsets current  \u00b7  60 fps  \u00b7  read-only");
        CHECK(footerMetaText("offsets current", 0.f, false, 61) == "offsets current  \u00b7  read-only");
        CHECK(footerMetaText("offsets current", std::numeric_limits<float>::quiet_NaN(), false, 0) == "offsets current  \u00b7  read-only");
        CHECK(footerMetaText("", 60.f, false, 0) == "60 fps  \u00b7  read-only");
        CHECK(footerMetaText("offsets stale", 30.f, true, 3661) == "offsets stale  \u00b7  30 fps  \u00b7  session 1:01:01  \u00b7  read-only");
    }
    // 1.67: theme id and reduce motion save, load and clamp.
    {
        using namespace app;
        gSet.themeId = 4;
        gSet.reduceMotion = true;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["theme_id"] == 4);
        CHECK(parsed["settings"]["reduce_motion"] == true);
        gSet.themeId = 0;
        gSet.reduceMotion = false;
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.themeId.load() == 4);
        CHECK(gSet.reduceMotion.load() == true);
        const nlohmann::json raw = nlohmann::json::parse(R"({"settings":{"theme_id": 99, "reduce_motion": true}})");
        loadSettings(raw);
        CHECK(gSet.themeId.load() == 4);
        CHECK(gSet.reduceMotion.load() == true);
        const nlohmann::json neg = nlohmann::json::parse(R"({"settings":{"theme_id": -3}})");
        loadSettings(neg);
        CHECK(gSet.themeId.load() == 0);
        resetSettingsDefaults();
        CHECK(gSet.themeId.load() == 0);
        CHECK(gSet.reduceMotion.load() == false);
    }
}

static void testRound12_66()
{
    using namespace app;
    // 1.66: re-attaching closes the previous handle (no leak in the auto loop).
    {
        wraith::Process proc;
        DWORD before = 0, after = 0;
        CHECK(GetProcessHandleCount(GetCurrentProcess(), &before));
        for (int i = 0; i < 5; ++i) CHECK(proc.attachPid(GetCurrentProcessId()));
        CHECK(GetProcessHandleCount(GetCurrentProcess(), &after));
        CHECK(after <= before + 1); // one live handle, not one per re-attach
        proc.detach();
        DWORD closed = 0;
        CHECK(GetProcessHandleCount(GetCurrentProcess(), &closed));
        CHECK(closed <= before);
    }
    // 1.66: aim velocity tracking falls back to the aimed bone without head data.
    {
        const nf::Vec3 head{ 0.0, 0.0, 0.0 };
        const nf::Vec3 aimed{ 10.0, 20.0, 30.0 };
        const nf::Vec3 withHead = nf::aimTrackPoint(true, { 1.0, 2.0, 3.0 }, aimed);
        CHECK(withHead.x == 1.0 && withHead.y == 2.0 && withHead.z == 3.0);
        const nf::Vec3 noHead = nf::aimTrackPoint(false, head, aimed);
        CHECK(noHead.x == 10.0 && noHead.y == 20.0 && noHead.z == 30.0);
    }
    // 1.66: every preset round-trips through detectPreset, even with fovArrows off.
    {
        for (int preset = 0; preset < 4; ++preset) {
            gSet.fovArrows = false;
            applyPreset(preset);
            CHECK(detectPreset() == preset);
            CHECK(gSet.fovArrows.load() == true);
        }
        resetSettingsDefaults();
    }
    // 1.66: profile export carries every setting (the 7 keys that were missing).
    {
        gSet.textPill = false;
        gSet.crosshairHideMenu = false;
        gSet.hitStreak = false;
        gSet.knockedTintOn = false;
        gSet.radarThreatOn = false;
        gSet.snaplineWidth = 4;
        gSet.hitChainMs = 1500;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"].contains("text_pill") && parsed["settings"]["text_pill"] == false);
        CHECK(parsed["settings"].contains("crosshair_hide_menu") && parsed["settings"]["crosshair_hide_menu"] == false);
        CHECK(parsed["settings"].contains("hit_streak") && parsed["settings"]["hit_streak"] == false);
        CHECK(parsed["settings"].contains("knocked_tint") && parsed["settings"]["knocked_tint"] == false);
        CHECK(parsed["settings"].contains("radar_threat") && parsed["settings"]["radar_threat"] == false);
        CHECK(parsed["settings"].contains("snapline_width") && parsed["settings"]["snapline_width"] == 4);
        CHECK(parsed["settings"].contains("hit_chain_ms") && parsed["settings"]["hit_chain_ms"] == 1500);
        resetSettingsDefaults();
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.textPill.load() == false);
        CHECK(gSet.crosshairHideMenu.load() == false);
        CHECK(gSet.hitStreak.load() == false);
        CHECK(gSet.knockedTintOn.load() == false);
        CHECK(gSet.radarThreatOn.load() == false);
        CHECK(gSet.snaplineWidth.load() == 4);
        CHECK(gSet.hitChainMs.load() == 1500);
        resetSettingsDefaults();
    }
    // 1.66: importProfileFile accepts JSON and NF1: blobs (the CLI path).
    {
        const std::string jsonPath = exeDir() + "nightfall-test-profile-json.tmp";
        const std::string blobPath = exeDir() + "nightfall-test-profile-blob.tmp";
        const std::string badPath = exeDir() + "nightfall-test-profile-bad.tmp";
        const std::string trickyPath = exeDir() + "nightfall-test-profile-tricky.tmp";
        gSet.fpsCap = 144;
        const std::string blob = exportProfileBlob();
        const std::string json = exportProfileJson();
        { std::ofstream out(jsonPath, std::ios::binary); out << json; }
        { std::ofstream out(blobPath, std::ios::binary); out << blob; }
        { std::ofstream out(badPath, std::ios::binary); out << "not a profile"; }
        { std::ofstream out(trickyPath, std::ios::binary);
          out << "{\"settings\":{\"name_filter\":\"NF1:abc\",\"fps_cap\":90}}"; }
        gSet.fpsCap = 60;
        std::string error;
        CHECK(importProfileFile(jsonPath, error));
        CHECK(gSet.fpsCap.load() == 144);
        gSet.fpsCap = 60;
        CHECK(importProfileFile(blobPath, error));
        CHECK(gSet.fpsCap.load() == 144);
        CHECK(!importProfileFile(badPath, error));
        CHECK(!error.empty());
        CHECK(importProfileFile(trickyPath, error));
        CHECK(gSet.fpsCap.load() == 90);
        std::remove(jsonPath.c_str());
        std::remove(blobPath.c_str());
        std::remove(badPath.c_str());
        std::remove(trickyPath.c_str());
        resetSettingsDefaults();
    }
    // 1.66: \uXXXX escapes consume exactly 6 chars; a null body is not the next key.
    {
        UpdateInfo info;
        const std::string feed = "{\"tag_name\":\"v9.9\",\"body\":\"A \\u2014 B\",\"assets\":[]}";
        CHECK(parseLatestRelease(feed, info));
        CHECK(info.notes == "A ? B");
        UpdateInfo nullBody;
        CHECK(parseLatestRelease("{\"tag_name\":\"v1.5\",\"body\":null,\"assets\":[]}", nullBody));
        CHECK(nullBody.notes.empty());
    }
    // 1.66: hand-edited config values clamp on load.
    {
        const nlohmann::json raw = nlohmann::json::parse(
            R"({"settings":{"aim_fov":9999,"aim_smooth":0,"max_distance":-5,"trigger_radius":999,"trigger_delay_ms":99999,"radar_size":5,"radar_range":9999,"theme_id":99,"menu_scale":999}})");
        loadSettings(raw);
        CHECK(gSet.aimFov.load() == 600.f);
        CHECK(gSet.aimSmooth.load() == 1.f);
        CHECK(gSet.maxDistance.load() == 0.f);
        CHECK(gSet.triggerRadius.load() == 40.f);
        CHECK(gSet.triggerDelay.load() == 1000);
        CHECK(gSet.radarSize.load() == 80.f);
        CHECK(gSet.radarRange.load() == 800.f);
        CHECK(gSet.themeId.load() == 4);
        CHECK(gMenuScale.load() == 140);
        resetSettingsDefaults();
    }
    // 1.66: the 800 m radar hotkey preset survives a reload (not clamped to 400).
    {
        loadSettings(nlohmann::json::parse(R"({"settings":{"radar_range":800}})"));
        CHECK(gSet.radarRange.load() == 800.f);
        resetSettingsDefaults();
    }
    // 1.66: offsets.json with a null meta object loads with defaults instead of throwing.
    {
        const std::string path = exeDir() + "nightfall-test-offsets-meta.tmp";
        std::ifstream in("offsets.json");
        if (!in) in.open(exeDir() + "offsets.json");
        nlohmann::json doc;
        in >> doc;
        doc["meta"] = nullptr;
        { std::ofstream out(path); out << doc.dump(); }
        nf::Offsets off;
        std::string error;
        CHECK(off.load(path, error));
        CHECK(off.module == "FortniteClient-Win64-Shipping.exe");
        CHECK(off.build.empty());
        std::remove(path.c_str());
    }
}

static void testAutoUpdate168()
{
    using namespace app;
    // 1.68: SHA-256 vectors.
    const std::string exeBytes = "MZ" + std::string(120, 'x');
    const std::string badExeBytes = "MZ" + std::string(120, 'y');
    const std::string nonMzBytes = "XX" + std::string(120, 'x');
    const std::string oldBytes = "MZold-exe";
    const std::string sumsA = "ede16680718b26806f4f2c3c2d01e2241dc7bb243e42ffa68cb8658c3d7923ee *nightfall.exe\n";
    const std::string sumsB = "c1a15b8c8b0dd300cdfde7198fddce41e185fcb81aa218931dfc713d374a4e7d *nightfall.exe\n";
    const std::string offsetsJson = "{\"meta\":{\"build\":\"test\"}}\n";
    const std::string sumsC = sumsA + "178ff7ef6ea039a812c6d240eef46013f4107343a2647fa67a5e2c39f0ef0557 *offsets.json\n";
    const std::string realSigA = "e7fd15baba8f0e6380340380c6db1eb611041c9673f8ba16ca25a195acad995b779846139988688eb9026bdab703abbee3046df4018fe710592a65ba513978fc";
    const std::string realSigB = "851853308ca7a0e66d72b1c32f8b598e2436614c6d5941a27a0e47f2307a64bc0b3b58ffa816e6eba3f842d6ea1c2e8787b83c22867047c299921388964275bd";
    const std::string realSigC = "2f1bbb7fbf701d6b836080b3bae41f9c45dc94cab52ac35053557e6397700fd7507ce002a8c80d133a2f8b0923d8d00a31403729b46978d6b6891abd0a3a5976";
    const std::string testSigA = "24ee2190de0cf04683845c37a73b829cbb47fef04f0b660665aee967640756cbec8979adb6dfa977199b57c4b6dacc9eafaca27ffc3547f0933431d14c504230";
    const std::string testSigB = "eabc36dddd618918676efe8d7971e20fda93ec2c71e9600cf67c1557381147bdb6db4917e7cabcaa46cd4e210ef2d4a1f0627bc02c889112ab3113d1016ab8f3";
    const unsigned char testKey[64] = {
        0xec, 0x0c, 0x69, 0xe6, 0x3d, 0x1a, 0x98, 0x41, 0xdd, 0x0b, 0x36, 0x6e, 0x66, 0x80, 0x3b, 0xa1,
        0xd1, 0x0f, 0x7b, 0x3d, 0x78, 0xce, 0xcf, 0x3f, 0xae, 0x00, 0x8e, 0x77, 0x77, 0xaa, 0x95, 0x94,
        0x09, 0xd3, 0xde, 0x73, 0x87, 0x77, 0xff, 0x1d, 0x5d, 0x81, 0x12, 0xc2, 0x72, 0x64, 0xcd, 0x02,
        0x6c, 0xd2, 0x64, 0x59, 0x48, 0xad, 0xf8, 0xe1, 0x93, 0xca, 0x1d, 0xa7, 0x5f, 0x5f, 0x6c, 0xa4,
    };
    {
        CHECK(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        CHECK(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        CHECK(sha256Hex(exeBytes) == "ede16680718b26806f4f2c3c2d01e2241dc7bb243e42ffa68cb8658c3d7923ee");
        CHECK(sha256Hex(nonMzBytes) == "c1a15b8c8b0dd300cdfde7198fddce41e185fcb81aa218931dfc713d374a4e7d");
    }

    // 1.68: signed checksums (ECDSA P-256).
    {
        CHECK(verifySumsSignatureWithKey(sumsA, testSigA, testKey, 64));
        CHECK(verifySumsSignatureWithKey(sumsA, testSigA + "\n", testKey, 64));
        CHECK(verifySumsSignatureWithKey(sumsB, testSigB, testKey, 64));
        std::string upperSig = testSigA;
        for (char& c : upperSig) if (c >= 'a' && c <= 'f') c = static_cast<char>(c - 'a' + 'A');
        CHECK(verifySumsSignatureWithKey(sumsA, upperSig, testKey, 64));
        CHECK(!verifySumsSignatureWithKey(sumsA + "x", testSigA, testKey, 64));
        CHECK(!verifySumsSignatureWithKey(sumsA, testSigB, testKey, 64));
        CHECK(!verifySumsSignatureWithKey(sumsA, testSigA.substr(0, 126), testKey, 64));
        CHECK(!verifySumsSignatureWithKey(sumsA, "zz" + testSigA.substr(2), testKey, 64));
        CHECK(!verifySumsSignatureWithKey(sumsA, "", testKey, 64));
        unsigned char badKey[64];
        std::memcpy(badKey, testKey, 64);
        badKey[0] ^= 0x01;
        CHECK(!verifySumsSignatureWithKey(sumsA, testSigA, badKey, 64));
        CHECK(!verifySumsSignatureWithKey(sumsA, testSigA, testKey, 32));
        CHECK(!verifySumsSignature(sumsA, testSigA)); // the real key is not the test key
        CHECK(verifySumsSignature(sumsA, realSigA));
        CHECK(verifySumsSignature(sumsB, realSigB));
        CHECK(verifySumsSignature(sumsC, realSigC));
        CHECK(!verifySumsSignature(sumsA, realSigB));
    }

    // 1.68: URL allowlist and redirects.
    {
        CHECK(isAllowedUpdateUrl(L"https://api.github.com/repos/ezurinho/nightfall-fortnite/releases/latest"));
        CHECK(isAllowedUpdateUrl(L"https://github.com/ezurinho/nightfall-fortnite/releases/download/v1.68/nightfall.exe"));
        CHECK(isAllowedUpdateUrl(L"https://release-assets.githubusercontent.com/github-production-release-asset/1/x"));
        CHECK(isAllowedUpdateUrl(L"https://objects.githubusercontent.com/x"));
        CHECK(isAllowedUpdateUrl(L"https://github.com:443/x"));
        CHECK(!isAllowedUpdateUrl(L"http://github.com/x"));
        CHECK(!isAllowedUpdateUrl(L"https://evil.example/x"));
        CHECK(!isAllowedUpdateUrl(L"https://github.com.evil.example/x"));
        CHECK(!isAllowedUpdateUrl(L"https://evilgithubusercontent.com/x"));
        CHECK(!isAllowedUpdateUrl(L"https://user@github.com/x"));
        CHECK(!isAllowedUpdateUrl(L"https://github.com:8443/x"));
        CHECK(!isAllowedUpdateUrl(L"file:///C:/nightfall.exe"));
        CHECK(!isAllowedUpdateUrl(L""));
        std::wstring target;
        CHECK(resolveRedirectTarget(L"https://github.com/a/b", L"https://release-assets.githubusercontent.com/x?y=1", target));
        CHECK(target == L"https://release-assets.githubusercontent.com/x?y=1");
        CHECK(resolveRedirectTarget(L"https://github.com/a/b", L"/new/path", target));
        CHECK(target == L"https://github.com/new/path");
        CHECK(resolveRedirectTarget(L"https://github.com/a/b", L"//objects.githubusercontent.com/x", target));
        CHECK(target == L"https://objects.githubusercontent.com/x");
        CHECK(!resolveRedirectTarget(L"https://github.com/a/b", L"http://github.com/x", target));
        CHECK(!resolveRedirectTarget(L"https://github.com/a/b", L"https://evil.example/x", target));
        CHECK(!resolveRedirectTarget(L"https://github.com/a/b", L"relative/path", target));
        CHECK(!resolveRedirectTarget(L"https://github.com/a/b", L"", target));
    }

    // 1.68: strict version tags (pre-release suffixes are not stable versions).
    {
        CHECK(normalizeVersion("v1.68-beta").empty());
        CHECK(normalizeVersion("1..2").empty());
        CHECK(normalizeVersion("1.").empty());
        CHECK(normalizeVersion(".1").empty());
        CHECK(normalizeVersion("1.2.3.4") == "1.2.3.4");
        CHECK(!isNewerVersion("v1.68-beta", "1.67"));
    }

    // 1.68: release JSON with digest, size, state and signature asset.
    const std::string apiUrl = "https://api.github.com/repos/ezurinho/nightfall-fortnite/releases/latest";
    const std::wstring apiUrlW = widen(apiUrl);
    const std::wstring latestPage = L"https://github.com/ezurinho/nightfall-fortnite/releases/latest";
    const std::wstring tagUrl = L"https://github.com/ezurinho/nightfall-fortnite/releases/tag/v9.9";
    const std::string exeUrl = "https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/nightfall.exe";
    const std::string sumsUrl = "https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/SHA256SUMS.txt";
    const std::string sigUrl = "https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/SHA256SUMS.txt.sig";
    const std::string offsetsUrl = "https://github.com/ezurinho/nightfall-fortnite/releases/download/v9.9/offsets.json";
    const std::string feed =
        "{\"tag_name\":\"v9.9\",\"name\":\"nightfall 9.9\",\"body\":\"Line one\\nLine two\","
        "\"assets\":["
        "{\"name\":\"nightfall.exe\",\"size\":122,\"state\":\"uploaded\","
        "\"digest\":\"sha256:EDE16680718B26806F4F2C3C2D01E2241DC7BB243E42FFA68CB8658C3D7923EE\","
        "\"uploader\":{\"login\":\"u\"},\"browser_download_url\":\"" + exeUrl + "\"},"
        "{\"name\":\"SHA256SUMS.txt\",\"size\":76,\"digest\":null,\"browser_download_url\":\"" + sumsUrl + "\"},"
        "{\"name\":\"SHA256SUMS.txt.sig\",\"size\":129,\"browser_download_url\":\"" + sigUrl + "\"},"
        "{\"name\":\"offsets.json\",\"size\":26,\"browser_download_url\":\"" + offsetsUrl + "\"}]}";
    {
        UpdateInfo parsed;
        CHECK(parseLatestRelease(feed, parsed));
        CHECK(parsed.latest == "9.9" && parsed.available);
        CHECK(parsed.exeUrl == exeUrl && parsed.sumsUrl == sumsUrl && parsed.sigUrl == sigUrl);
        CHECK(parsed.offsetsUrl == offsetsUrl);
        CHECK(parsed.exeDigest == "ede16680718b26806f4f2c3c2d01e2241dc7bb243e42ffa68cb8658c3d7923ee");
        CHECK(parsed.exeSize == 122);
        CHECK(parsed.notes.find("Line one\nLine two") != std::string::npos);

        UpdateInfo draft;
        const std::string draftFeed = "{\"tag_name\":\"v9.9\",\"draft\":true,\"assets\":["
            "{\"name\":\"nightfall.exe\",\"browser_download_url\":\"" + exeUrl + "\"},"
            "{\"name\":\"SHA256SUMS.txt\",\"browser_download_url\":\"" + sumsUrl + "\"},"
            "{\"name\":\"SHA256SUMS.txt.sig\",\"browser_download_url\":\"" + sigUrl + "\"}]}";
        CHECK(parseLatestRelease(draftFeed, draft));
        CHECK(!draft.available && draft.error.find("draft") != std::string::npos);

        UpdateInfo pre;
        const std::string preFeed = "{\"tag_name\":\"v9.9\",\"prerelease\":true,\"assets\":["
            "{\"name\":\"nightfall.exe\",\"browser_download_url\":\"" + exeUrl + "\"},"
            "{\"name\":\"SHA256SUMS.txt\",\"browser_download_url\":\"" + sumsUrl + "\"},"
            "{\"name\":\"SHA256SUMS.txt.sig\",\"browser_download_url\":\"" + sigUrl + "\"}]}";
        CHECK(parseLatestRelease(preFeed, pre));
        CHECK(!pre.available && pre.error.find("pre-release") != std::string::npos);

        UpdateInfo badTag;
        CHECK(parseLatestRelease("{\"tag_name\":\"v9.9-beta\",\"assets\":[]}", badTag));
        CHECK(!badTag.available && badTag.error.find("not a version") != std::string::npos);

        UpdateInfo evilAsset;
        const std::string evilFeed = "{\"tag_name\":\"v9.9\",\"assets\":["
            "{\"name\":\"nightfall.exe\",\"browser_download_url\":\"https://evil.example/nightfall.exe\"},"
            "{\"name\":\"SHA256SUMS.txt\",\"browser_download_url\":\"" + sumsUrl + "\"},"
            "{\"name\":\"SHA256SUMS.txt.sig\",\"browser_download_url\":\"" + sigUrl + "\"}]}";
        CHECK(parseLatestRelease(evilFeed, evilAsset));
        CHECK(evilAsset.exeUrl.empty() && !evilAsset.available);

        UpdateInfo noSig;
        const std::string noSigFeed = "{\"tag_name\":\"v9.9\",\"assets\":["
            "{\"name\":\"nightfall.exe\",\"browser_download_url\":\"" + exeUrl + "\"},"
            "{\"name\":\"SHA256SUMS.txt\",\"browser_download_url\":\"" + sumsUrl + "\"}]}";
        CHECK(parseLatestRelease(noSigFeed, noSig));
        CHECK(!noSig.available);
    }

    // 1.68: offline HTTP fake for the whole update path.
    struct FakeHttp {
        std::map<std::wstring, std::string> files;
        std::map<std::wstring, std::wstring> finalUrls;
        std::map<std::wstring, std::string> failures;
        bool offline = false;
        bool get(const std::wstring& url, HttpReply& reply, std::string& error, size_t maxBytes) const {
            if (offline) { error = "offline"; return false; }
            auto fail = failures.find(url);
            if (fail != failures.end()) { error = fail->second; return false; }
            auto it = files.find(url);
            if (it == files.end()) { error = "HTTP 404"; return false; }
            if (it->second.size() > maxBytes) { error = "response too large"; return false; }
            reply.body = it->second;
            auto fu = finalUrls.find(url);
            reply.finalUrl = fu != finalUrls.end() ? fu->second : url;
            return true;
        }
    };
    FakeHttp http;
    http.files[apiUrlW] = feed;
    http.files[widen(exeUrl)] = exeBytes;
    http.files[widen(sumsUrl)] = sumsA;
    http.files[widen(sigUrl)] = realSigA + "\n";
    http.files[widen(offsetsUrl)] = offsetsJson;
    auto getter = [&http](const std::wstring& url, HttpReply& reply, std::string& error, size_t maxBytes) {
        return http.get(url, reply, error, maxBytes);
    };

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "nightfall-update-test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const std::wstring exePath = (dir / "nightfall.exe").wstring();
    const std::wstring oldPath = exePath + L".old";
    const std::wstring newPath = exePath + L".new";
    const std::wstring statePath = updateStatePath(exePath);
    auto writeFile = [](const std::wstring& path, const std::string& data) {
        std::ofstream out(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
    };
    auto readFile = [](const std::wstring& path) {
        std::ifstream in(std::filesystem::path(path), std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    auto exists = [](const std::wstring& path) {
        return std::filesystem::exists(std::filesystem::path(path));
    };
    auto resetDir = [&]() {
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        writeFile(exePath, oldBytes);
    };
    resetDir();

    // Check: newer release with all assets is available.
    {
        const UpdateInfo found = checkForUpdateWith(getter, "1.67", exePath);
        CHECK(found.checked && found.available && found.latest == "9.9");
        CHECK(!found.fallback);
        CHECK(found.exeDigest == sha256Hex(exeBytes) && found.exeSize == exeBytes.size());
        const UpdateInfo same = checkForUpdateWith(getter, "9.9", exePath);
        CHECK(same.checked && !same.available && same.error.empty());
        const UpdateInfo older = checkForUpdateWith(getter, "10.0", exePath);
        CHECK(older.checked && !older.available && older.error.find("older than installed") != std::string::npos);
    }

    // Check: offline fails cleanly; API failure falls back to the release redirect.
    {
        FakeHttp offline;
        offline.offline = true;
        auto offlineGetter = [&offline](const std::wstring& u, HttpReply& r, std::string& e, size_t m) {
            return offline.get(u, r, e, m);
        };
        const UpdateInfo down = checkForUpdateWith(offlineGetter, "1.67", exePath);
        CHECK(!down.checked && !down.available && down.error.find("offline") != std::string::npos);

        FakeHttp fallback;
        fallback.failures[apiUrlW] = "HTTP 403";
        fallback.files[latestPage] = "<html>release</html>";
        fallback.finalUrls[latestPage] = tagUrl;
        auto fallbackGetter = [&fallback](const std::wstring& u, HttpReply& r, std::string& e, size_t m) {
            return fallback.get(u, r, e, m);
        };
        const UpdateInfo fb = checkForUpdateWith(fallbackGetter, "1.67", exePath);
        CHECK(fb.checked && fb.available && fb.fallback && fb.latest == "9.9");
        CHECK(fb.exeUrl == exeUrl && fb.sumsUrl == sumsUrl && fb.sigUrl == sigUrl && fb.offsetsUrl == offsetsUrl);
        CHECK(fb.exeDigest.empty() && fb.exeSize == 0);

        FakeHttp bothDown;
        bothDown.failures[apiUrlW] = "HTTP 403";
        auto bothGetter = [&bothDown](const std::wstring& u, HttpReply& r, std::string& e, size_t m) {
            return bothDown.get(u, r, e, m);
        };
        const UpdateInfo both = checkForUpdateWith(bothGetter, "1.67", exePath);
        CHECK(!both.checked && both.error.find("HTTP 403") != std::string::npos
            && both.error.find("HTTP 404") != std::string::npos);

        FakeHttp preFallback;
        preFallback.failures[apiUrlW] = "HTTP 403";
        preFallback.files[latestPage] = "x";
        preFallback.finalUrls[latestPage] = L"https://github.com/ezurinho/nightfall-fortnite/releases/tag/v9.9-beta";
        auto preGetter = [&preFallback](const std::wstring& u, HttpReply& r, std::string& e, size_t m) {
            return preFallback.get(u, r, e, m);
        };
        const UpdateInfo pre = checkForUpdateWith(preGetter, "1.67", exePath);
        CHECK(pre.checked && !pre.available && pre.error.find("not a version") != std::string::npos);

        FakeHttp evilFallback;
        evilFallback.failures[apiUrlW] = "HTTP 403";
        evilFallback.files[latestPage] = "x";
        evilFallback.finalUrls[latestPage] = L"https://evil.example/ezurinho/nightfall-fortnite/releases/tag/v9.9";
        auto evilGetter = [&evilFallback](const std::wstring& u, HttpReply& r, std::string& e, size_t m) {
            return evilFallback.get(u, r, e, m);
        };
        const UpdateInfo evil = checkForUpdateWith(evilGetter, "1.67", exePath);
        CHECK(!evil.checked && evil.error.find("no tag") != std::string::npos);
    }

    // Check: missing signature or digest fails closed.
    {
        const std::string noSigFeed = "{\"tag_name\":\"v9.9\",\"assets\":["
            "{\"name\":\"nightfall.exe\",\"digest\":\"sha256:" + sha256Hex(exeBytes) + "\",\"browser_download_url\":\"" + exeUrl + "\"},"
            "{\"name\":\"SHA256SUMS.txt\",\"browser_download_url\":\"" + sumsUrl + "\"}]}";
        FakeHttp noSigHttp;
        noSigHttp.files[apiUrlW] = noSigFeed;
        auto noSigGetter = [&noSigHttp](const std::wstring& u, HttpReply& r, std::string& e, size_t m) {
            return noSigHttp.get(u, r, e, m);
        };
        const UpdateInfo noSig = checkForUpdateWith(noSigGetter, "1.67", exePath);
        CHECK(noSig.checked && !noSig.available && noSig.error.find("SHA256SUMS.txt.sig") != std::string::npos);

        const std::string noDigestFeed = "{\"tag_name\":\"v9.9\",\"assets\":["
            "{\"name\":\"nightfall.exe\",\"browser_download_url\":\"" + exeUrl + "\"},"
            "{\"name\":\"SHA256SUMS.txt\",\"browser_download_url\":\"" + sumsUrl + "\"},"
            "{\"name\":\"SHA256SUMS.txt.sig\",\"browser_download_url\":\"" + sigUrl + "\"}]}";
        FakeHttp noDigestHttp;
        noDigestHttp.files[apiUrlW] = noDigestFeed;
        auto noDigestGetter = [&noDigestHttp](const std::wstring& u, HttpReply& r, std::string& e, size_t m) {
            return noDigestHttp.get(u, r, e, m);
        };
        const UpdateInfo noDigest = checkForUpdateWith(noDigestGetter, "1.67", exePath);
        CHECK(noDigest.checked && !noDigest.available && noDigest.error.find("digest") != std::string::npos);
    }

    // Check: rollback protection state file.
    {
        std::string stateError;
        CHECK(writeHighestVersion(exePath, "10.0", stateError));
        CHECK(readHighestVersion(exePath) == "10.0");
        const UpdateInfo blocked = checkForUpdateWith(getter, "1.67", exePath);
        CHECK(blocked.checked && !blocked.available && blocked.error.find("older than installed 10.0") != std::string::npos);
        std::filesystem::remove(std::filesystem::path(statePath), ec);
        CHECK(writeHighestVersion(exePath, "9.9", stateError));
        const UpdateInfo same = checkForUpdateWith(getter, "9.9", exePath);
        CHECK(same.checked && !same.available && same.error.empty());
        std::filesystem::remove(std::filesystem::path(statePath), ec);
    }

    // Verify: valid release passes, bad pieces fail closed.
    {
        const UpdateInfo found = checkForUpdateWith(getter, "1.67", exePath);
        std::string msg;
        CHECK(verifyUpdateWith(found, getter, msg));
        CHECK(msg.find("verified 9.9") != std::string::npos);
        CHECK(msg.find("sha256 ede16680718b") != std::string::npos);
        {
            FakeHttp bad = http;
            bad.files[widen(sigUrl)] = realSigB + "\n";
            auto badGetter = [&bad](const std::wstring& u, HttpReply& r, std::string& e, size_t m) {
                return bad.get(u, r, e, m);
            };
            CHECK(!verifyUpdateWith(found, badGetter, msg));
            CHECK(msg.find("signature") != std::string::npos);
        }
        {
            FakeHttp bad = http;
            bad.files[widen(exeUrl)] = badExeBytes;
            auto badGetter = [&bad](const std::wstring& u, HttpReply& r, std::string& e, size_t m) {
                return bad.get(u, r, e, m);
            };
            CHECK(!verifyUpdateWith(found, badGetter, msg));
            CHECK(msg.find("checksum mismatch") != std::string::npos);
        }
        {
            UpdateInfo badDigest = found;
            badDigest.exeDigest = std::string(64, '0');
            CHECK(!verifyUpdateWith(badDigest, getter, msg));
            CHECK(msg.find("digest mismatch") != std::string::npos);
        }
        {
            UpdateInfo noDigest = found;
            noDigest.exeDigest.clear();
            CHECK(!verifyUpdateWith(noDigest, getter, msg));
            CHECK(msg.find("no sha256 digest") != std::string::npos);
            noDigest.fallback = true;
            CHECK(verifyUpdateWith(noDigest, getter, msg));
        }
        {
            UpdateInfo badSize = found;
            badSize.exeSize = 999;
            CHECK(!verifyUpdateWith(badSize, getter, msg));
            CHECK(msg.find("size mismatch") != std::string::npos);
        }
        {
            FakeHttp bad = http;
            bad.files[widen(sumsUrl)] = sumsB;
            bad.files[widen(sigUrl)] = realSigB + "\n";
            bad.files[widen(exeUrl)] = nonMzBytes;
            auto badGetter = [&bad](const std::wstring& u, HttpReply& r, std::string& e, size_t m) {
                return bad.get(u, r, e, m);
            };
            UpdateInfo nonMz = found;
            nonMz.exeDigest = sha256Hex(nonMzBytes);
            nonMz.exeSize = nonMzBytes.size();
            CHECK(!verifyUpdateWith(nonMz, badGetter, msg));
            CHECK(msg.find("MZ header") != std::string::npos);
        }
        {
            UpdateInfo noSums = found;
            noSums.sumsUrl.clear();
            CHECK(!verifyUpdateWith(noSums, getter, msg));
            CHECK(msg.find("SHA256SUMS") != std::string::npos);
        }
        {
            UpdateInfo noSigUrl = found;
            noSigUrl.sigUrl.clear();
            CHECK(!verifyUpdateWith(noSigUrl, getter, msg));
            CHECK(msg.find("SHA256SUMS.txt.sig") != std::string::npos);
        }
        {
            UpdateInfo blocked = found;
            blocked.exeUrl = "https://evil.example/nightfall.exe";
            CHECK(!verifyUpdateWith(blocked, getter, msg));
            CHECK(msg.find("blocked update URL") != std::string::npos);
        }
        {
            FakeHttp bad = http;
            bad.failures[widen(exeUrl)] = "response too large";
            auto badGetter = [&bad](const std::wstring& u, HttpReply& r, std::string& e, size_t m) {
                return bad.get(u, r, e, m);
            };
            CHECK(!verifyUpdateWith(found, badGetter, msg));
            CHECK(msg.find("download failed") != std::string::npos);
        }
    }

    // Apply: swap, offsets refresh, rollback protection and recovery.
    {
        const UpdateInfo found = checkForUpdateWith(getter, "1.67", exePath);
        UpdateInfo good = found;
        good.current = "1.67";
        http.files[widen(sumsUrl)] = sumsC;
        http.files[widen(sigUrl)] = realSigC + "\n";
        http.files[widen(offsetsUrl)] = offsetsJson;
        std::string msg;
        CHECK(applyUpdateWith(good, getter, exePath, msg));
        CHECK(msg.find("updated 1.67 -> 9.9") != std::string::npos);
        CHECK(msg.find("offsets.json refreshed") != std::string::npos);
        CHECK(readFile(exePath) == exeBytes);
        CHECK(readFile(oldPath) == oldBytes);
        CHECK(!exists(newPath));
        CHECK(readFile(statePath).find("highest=9.9") != std::string::npos);
        CHECK(readFile((dir / "offsets.json").wstring()) == offsetsJson);

        // Bad signature: nothing changes on disk.
        resetDir();
        http.files[widen(sigUrl)] = realSigB + "\n";
        CHECK(!applyUpdateWith(good, getter, exePath, msg));
        CHECK(msg.find("signature") != std::string::npos);
        CHECK(readFile(exePath) == oldBytes);
        CHECK(!exists(newPath) && !exists(oldPath) && !exists(statePath));
        http.files[widen(sigUrl)] = realSigC + "\n";

        // Checksum mismatch: nothing changes on disk.
        resetDir();
        http.files[widen(exeUrl)] = badExeBytes;
        CHECK(!applyUpdateWith(good, getter, exePath, msg));
        CHECK(msg.find("checksum mismatch") != std::string::npos);
        CHECK(readFile(exePath) == oldBytes);
        CHECK(!exists(newPath) && !exists(oldPath));
        http.files[widen(exeUrl)] = exeBytes;

        // Digest mismatch: nothing changes on disk.
        resetDir();
        UpdateInfo badDigest = good;
        badDigest.exeDigest = std::string(64, '0');
        CHECK(!applyUpdateWith(badDigest, getter, exePath, msg));
        CHECK(msg.find("digest mismatch") != std::string::npos);
        CHECK(readFile(exePath) == oldBytes);
        CHECK(!exists(newPath) && !exists(oldPath));

        // Non-MZ payload: nothing changes on disk.
        resetDir();
        http.files[widen(sumsUrl)] = sumsB;
        http.files[widen(sigUrl)] = realSigB + "\n";
        http.files[widen(exeUrl)] = nonMzBytes;
        UpdateInfo nonMz = good;
        nonMz.exeDigest = sha256Hex(nonMzBytes);
        nonMz.exeSize = nonMzBytes.size();
        CHECK(!applyUpdateWith(nonMz, getter, exePath, msg));
        CHECK(msg.find("MZ header") != std::string::npos);
        CHECK(readFile(exePath) == oldBytes);
        CHECK(!exists(newPath) && !exists(oldPath));
        http.files[widen(sumsUrl)] = sumsC;
        http.files[widen(sigUrl)] = realSigC + "\n";
        http.files[widen(exeUrl)] = exeBytes;

        // Downgrade and same version are refused.
        resetDir();
        UpdateInfo older = good;
        older.latest = "1.66";
        CHECK(!applyUpdateWith(older, getter, exePath, msg));
        CHECK(msg.find("refusing downgrade") != std::string::npos);
        CHECK(readFile(exePath) == oldBytes);
        UpdateInfo same = good;
        same.latest = "1.67";
        CHECK(applyUpdateWith(same, getter, exePath, msg));
        CHECK(msg.find("already up to date") != std::string::npos);
        CHECK(readFile(exePath) == oldBytes);

        // State file blocks an older release even when the exe is old.
        resetDir();
        std::string stateError;
        CHECK(writeHighestVersion(exePath, "10.0", stateError));
        CHECK(!applyUpdateWith(good, getter, exePath, msg));
        CHECK(msg.find("refusing downgrade") != std::string::npos);
        CHECK(readFile(exePath) == oldBytes);

        // Bad offsets checksum: exe still updates, offsets refresh is reported.
        resetDir();
        http.files[widen(offsetsUrl)] = "bad";
        CHECK(applyUpdateWith(good, getter, exePath, msg));
        CHECK(msg.find("offsets.json refresh failed") != std::string::npos);
        CHECK(readFile(exePath) == exeBytes);
        CHECK(!exists((dir / "offsets.json").wstring()));
        http.files[widen(offsetsUrl)] = offsetsJson;
    }

    // Recovery and leftover cleanup.
    {
        resetDir();
        std::filesystem::remove(std::filesystem::path(exePath), ec);
        writeFile(newPath, exeBytes);
        recoverInterruptedUpdateAt(exePath);
        CHECK(readFile(exePath) == exeBytes);
        CHECK(!exists(newPath) && !exists(oldPath));

        resetDir();
        std::filesystem::remove(std::filesystem::path(exePath), ec);
        writeFile(newPath, "XXbad");
        writeFile(oldPath, oldBytes);
        recoverInterruptedUpdateAt(exePath);
        CHECK(readFile(exePath) == oldBytes);
        CHECK(!exists(newPath) && !exists(oldPath));

        resetDir();
        std::filesystem::remove(std::filesystem::path(exePath), ec);
        writeFile(oldPath, oldBytes);
        recoverInterruptedUpdateAt(exePath);
        CHECK(readFile(exePath) == oldBytes);
        CHECK(!exists(oldPath));

        resetDir();
        writeFile(newPath, exeBytes);
        writeFile(oldPath, exeBytes);
        recoverInterruptedUpdateAt(exePath);
        CHECK(readFile(exePath) == oldBytes);
        CHECK(!exists(newPath) && !exists(oldPath));

        resetDir();
        writeFile(exePath + L".new.tmp", "x");
        writeFile(statePath + L".tmp", "x");
        recoverInterruptedUpdateAt(exePath);
        CHECK(!exists(exePath + L".new.tmp") && !exists(statePath + L".tmp"));
    }

    // State helpers and auto-apply policy.
    {
        CHECK(parseStateVersion("highest=1.68\n") == "1.68");
        CHECK(parseStateVersion("1.67") == "1.67");
        CHECK(parseStateVersion("highest=bad").empty());
        CHECK(parseStateVersion("").empty());
        resetDir();
        std::string stateError;
        CHECK(writeHighestVersion(exePath, "1.68", stateError));
        CHECK(readHighestVersion(exePath) == "1.68");
        CHECK(writeHighestVersion(exePath, "1.67", stateError));
        CHECK(readHighestVersion(exePath) == "1.68");
        CHECK(shouldAutoApply(true, true, true, false));
        CHECK(!shouldAutoApply(false, true, true, false));
        CHECK(!shouldAutoApply(true, false, true, false));
        CHECK(!shouldAutoApply(true, true, false, false));
        CHECK(!shouldAutoApply(true, true, true, true));
    }

    // Update view exposes errors and restart state; auto_update setting round-trips.
    {
        UpdateInfo withErr;
        withErr.checked = true;
        withErr.error = "release v9.9 is missing SHA256SUMS.txt.sig";
        setUpdateInfoForTest(withErr);
        const UpdateCheckView errView = updateCheckView();
        CHECK(errView.checked && !errView.available && errView.error == withErr.error);
        CHECK(!errView.restarting && errView.message.empty());
        clearUpdateRestart();
        CHECK(!updateRestartRequested());
        CHECK(updateAppliedMessage().empty());

        resetSettingsDefaults();
        CHECK(gSet.autoUpdate.load() == true);
        gSet.autoUpdate = false;
        const std::string profileText = exportProfileJson();
        const nlohmann::json pj = nlohmann::json::parse(profileText);
        CHECK(pj["settings"].contains("auto_update") && pj["settings"]["auto_update"] == false);
        resetSettingsDefaults();
        CHECK(gSet.autoUpdate.load() == true);
        std::string perr;
        CHECK(importProfileJsonText(profileText, perr));
        CHECK(gSet.autoUpdate.load() == false);
        loadSettings(nlohmann::json::parse(R"({"settings":{"auto_update":true}})"));
        CHECK(gSet.autoUpdate.load() == true);
        resetSettingsDefaults();
    }

    std::filesystem::remove_all(dir, ec);
}

static void testRound14_69()
{
    using namespace nf;
    using namespace app;
    // 1.69: radar basis matches worldToScreen. Forward is up, right is right.
    {
        Camera cam;
        cam.valid = true;
        cam.fov = 90.f;
        cam.location = { 0.0, 0.0, 0.0 };
        const float yaws[] = { 0.f, 30.f, 90.f, 180.f, -45.f, 360.f };
        for (float yaw : yaws) {
            cam.angles = { 0.0, yaw, 0.0 };
            const float rad = yaw * 3.14159265f / 180.f;
            const Vec3 ahead{ std::cos(rad) * 1000.0, std::sin(rad) * 1000.0, 0.0 };
            const Vec3 right{ -std::sin(rad) * 1000.0, std::cos(rad) * 1000.0, 0.0 };
            float sx = 0.f, sy = 0.f;
            CHECK(worldToScreen(cam, ahead, 1920, 1080, sx, sy));
            CHECK_NEAR(sx, 960.f, 0.5f);
            CHECK_NEAR(sy, 540.f, 0.5f);
            float lat = 0.f, fwd = 0.f;
            groundLocal(static_cast<float>(ahead.x), static_cast<float>(ahead.y), yaw, lat, fwd);
            CHECK_NEAR(lat, 0.f, 0.01f);
            CHECK_NEAR(fwd, 1000.f, 0.01f);
            groundLocal(static_cast<float>(right.x), static_cast<float>(right.y), yaw, lat, fwd);
            CHECK_NEAR(lat, 1000.f, 0.01f);
            CHECK_NEAR(fwd, 0.f, 0.01f);
            const RadarBlip bAhead = radarBlipWorld(
                static_cast<float>(ahead.x), static_cast<float>(ahead.y), yaw, 100.f, false);
            CHECK_NEAR(bAhead.x, 0.f, 1e-4f);
            CHECK_NEAR(bAhead.y, 0.1f, 1e-4f);
            CHECK(!bAhead.onEdge);
            const RadarBlip bRight = radarBlipWorld(
                static_cast<float>(right.x), static_cast<float>(right.y), yaw, 100.f, false);
            CHECK_NEAR(bRight.x, 0.1f, 1e-4f);
            CHECK_NEAR(bRight.y, 0.f, 1e-4f);
        }
        // North-up: +X (north) is up, +Y (east) is right, whatever the yaw.
        const RadarBlip north = radarBlipWorld(1000.f, 0.f, 123.f, 100.f, true);
        CHECK_NEAR(north.x, 0.f, 1e-4f);
        CHECK_NEAR(north.y, 0.1f, 1e-4f);
        const RadarBlip east = radarBlipWorld(0.f, 1000.f, 123.f, 100.f, true);
        CHECK_NEAR(east.x, 0.1f, 1e-4f);
        CHECK_NEAR(east.y, 0.f, 1e-4f);
        const RadarBlip farBlip = radarBlipWorld(30000.f, 40000.f, 0.f, 100.f, false);
        CHECK(farBlip.onEdge);
        CHECK_NEAR(std::sqrt(farBlip.x * farBlip.x + farBlip.y * farBlip.y), 1.f, 1e-4f);
        const RadarBlip bad = radarBlipWorld(std::nanf(""), 1.f, 0.f, 100.f, false);
        CHECK(bad.x == 0.f && bad.y == 0.f && !bad.onEdge);
        CHECK(radarBlipWorld(1.f, 1.f, 0.f, 0.f, false).x == 0.f);
    }
    // 1.69: compass ring angles and player arrow.
    {
        CHECK_NEAR(radarCompassAngle(0, 0.f, false), 0.f, 1e-5f);
        CHECK_NEAR(radarCompassAngle(1, 0.f, false), 1.5707963f, 1e-4f);
        CHECK_NEAR(radarCompassAngle(0, 90.f, false), 4.712389f, 1e-4f);
        CHECK_NEAR(radarCompassAngle(0, 450.f, false), 4.712389f, 1e-4f);
        CHECK_NEAR(radarCompassAngle(0, -90.f, false), 1.5707963f, 1e-4f);
        CHECK_NEAR(radarCompassAngle(0, 90.f, true), 0.f, 1e-5f);
        CHECK_NEAR(radarCompassAngle(1, 90.f, true), 1.5707963f, 1e-4f);
        CHECK_NEAR(radarCompassAngle(2, 0.f, true), 3.1415926f, 1e-4f);
        CHECK_NEAR(radarCompassAngle(3, 0.f, true), 4.712389f, 1e-4f);
        CHECK_NEAR(radarArrowAngle(45.f, false), 0.f, 1e-6f);
        CHECK_NEAR(radarArrowAngle(45.f, true), 0.7853982f, 1e-4f);
        CHECK_NEAR(radarArrowAngle(-90.f, true), 4.712389f, 1e-4f);
        CHECK_NEAR(radarArrowAngle(std::nanf(""), true), 0.f, 1e-6f);
    }
    // 1.69: loot filter and label.
    {
        CHECK(lootVisible(0, 10.0, 0, 250.f));
        CHECK(!lootVisible(0, 10.0, 1, 250.f));
        CHECK(lootVisible(3, 10.0, 3, 250.f));
        CHECK(!lootVisible(2, 10.0, 3, 250.f));
        CHECK(lootVisible(5, 250.0, 5, 250.f));
        CHECK(!lootVisible(5, 250.1, 5, 250.f));
        CHECK(lootVisible(5, 999.0, 5, 0.f));
        CHECK(lootVisible(5, 10.0, -2, 250.f));
        CHECK(!lootVisible(0, 10.0, 9, 250.f));
        CHECK(lootLabel("BP_AssaultRifle", 22, 42.4, true) == "AssaultRifle  42 m");
        CHECK(lootLabel("Shield Potion", 22, 7.4, true) == "Shield Potion  7 m");
        CHECK(lootLabel("Shield Potion", 22, 7.4, false) == "Shield Potion");
        CHECK(lootLabel("Shield Potion", 22, -1.0, true) == "Shield Potion");
        CHECK(lootLabel("Shield Potion", 22, std::nan(""), true) == "Shield Potion");
    }
    // 1.69: hidden player tint.
    {
        CHECK(visibilityAlpha(true, true) == 1.f);
        CHECK(visibilityAlpha(false, false) == 1.f);
        CHECK_NEAR(visibilityAlpha(false, true), 0.45f, 1e-6f);
        CHECK_NEAR(visibilityAlpha(false, true, 0.6f), 0.6f, 1e-6f);
        CHECK_NEAR(visibilityAlpha(false, true, 0.01f), 0.15f, 1e-6f);
        CHECK_NEAR(visibilityAlpha(false, true, 5.f), 1.f, 1e-6f);
        CHECK_NEAR(visibilityAlpha(false, true, std::nanf("")), 0.45f, 1e-6f);
    }
    // 1.69: new settings round-trip through the profile and clamp on load.
    {
        resetSettingsDefaults();
        gSet.radarCompass = false;
        gSet.radarNorthUp = true;
        gSet.lootMinRarity = 4;
        gSet.lootMaxDistance = 180.f;
        gSet.lootDistance = false;
        gSet.dimHidden = false;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"].contains("radar_compass") && parsed["settings"]["radar_compass"] == false);
        CHECK(parsed["settings"].contains("radar_north_up") && parsed["settings"]["radar_north_up"] == true);
        CHECK(parsed["settings"].contains("loot_min_rarity") && parsed["settings"]["loot_min_rarity"] == 4);
        CHECK(parsed["settings"].contains("loot_max_distance") && parsed["settings"]["loot_max_distance"] == 180.f);
        CHECK(parsed["settings"].contains("loot_distance") && parsed["settings"]["loot_distance"] == false);
        CHECK(parsed["settings"].contains("dim_hidden") && parsed["settings"]["dim_hidden"] == false);
        resetSettingsDefaults();
        CHECK(gSet.radarCompass.load() == true);
        CHECK(gSet.radarNorthUp.load() == false);
        CHECK(gSet.lootMinRarity.load() == 0);
        CHECK(gSet.lootMaxDistance.load() == 250.f);
        CHECK(gSet.lootDistance.load() == true);
        CHECK(gSet.dimHidden.load() == true);
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.radarCompass.load() == false);
        CHECK(gSet.radarNorthUp.load() == true);
        CHECK(gSet.lootMinRarity.load() == 4);
        CHECK(gSet.lootMaxDistance.load() == 180.f);
        CHECK(gSet.lootDistance.load() == false);
        CHECK(gSet.dimHidden.load() == false);
        loadSettings(nlohmann::json::parse(
            R"({"settings":{"loot_min_rarity":99,"loot_max_distance":9999,"radar_compass":false,"radar_north_up":true,"dim_hidden":false,"loot_distance":false}})"));
        CHECK(gSet.lootMinRarity.load() == 5);
        CHECK(gSet.lootMaxDistance.load() == 500.f);
        CHECK(gSet.radarCompass.load() == false);
        CHECK(gSet.radarNorthUp.load() == true);
        CHECK(gSet.dimHidden.load() == false);
        CHECK(gSet.lootDistance.load() == false);
        resetSettingsDefaults();
    }
}

static void testRound15_71()
{
    using namespace nf;
    using namespace app;
    // 1.71: vitals bar helpers.
    {
        CHECK_NEAR(normalizeBar(0.f, 100.f), 0.f, 1e-6f);
        CHECK_NEAR(normalizeBar(50.f, 100.f), 0.5f, 1e-6f);
        CHECK_NEAR(normalizeBar(100.f, 100.f), 1.f, 1e-6f);
        CHECK_NEAR(normalizeBar(150.f, 100.f), 1.f, 1e-6f);
        CHECK_NEAR(normalizeBar(-5.f, 100.f), 0.f, 1e-6f);
        CHECK_NEAR(normalizeBar(50.f, 0.f), 0.f, 1e-6f);
        CHECK_NEAR(normalizeBar(50.f, -10.f), 0.f, 1e-6f);
        CHECK_NEAR(normalizeBar(std::numeric_limits<float>::quiet_NaN(), 100.f), 0.f, 1e-6f);
        CHECK_NEAR(normalizeBar(std::numeric_limits<float>::infinity(), 100.f), 0.f, 1e-6f);
        CHECK_NEAR(barFillHeight(100.f, 0.5f), 50.f, 1e-5f);
        CHECK_NEAR(barFillHeight(100.f, 0.f), 0.f, 1e-6f);
        CHECK_NEAR(barFillHeight(100.f, 1.f), 100.f, 1e-6f);
        CHECK_NEAR(barFillHeight(100.f, 1.5f), 100.f, 1e-6f);
        CHECK_NEAR(barFillHeight(100.f, -0.2f), 0.f, 1e-6f);
        CHECK_NEAR(barFillHeight(0.f, 0.5f), 0.f, 1e-6f);
        CHECK_NEAR(barFillHeight(100.f, std::numeric_limits<float>::quiet_NaN()), 0.f, 1e-6f);
        int r = 0, g = 0, b = 0;
        healthBarColor(0.8f, r, g, b);
        CHECK(r == 90 && g == 220 && b == 120); // green
        healthBarColor(0.61f, r, g, b);
        CHECK(r == 90 && g == 220 && b == 120); // still green
        healthBarColor(0.6f, r, g, b);
        CHECK(r == 255 && g == 200 && b == 70); // yellow at the boundary
        healthBarColor(0.31f, r, g, b);
        CHECK(r == 255 && g == 200 && b == 70);
        healthBarColor(0.3f, r, g, b);
        CHECK(r == 245 && g == 90 && b == 90); // red at the boundary
        healthBarColor(std::numeric_limits<float>::quiet_NaN(), r, g, b);
        CHECK(r == 245 && g == 90 && b == 90);
        CHECK(vitalsBarCount(false, false, false) == 0);
        CHECK(vitalsBarCount(true, false, false) == 1);
        CHECK(vitalsBarCount(true, true, false) == 2);
        CHECK(vitalsBarCount(true, true, true) == 3);
        CHECK(vitalsBarCount(false, true, true) == 2);
    }
    // 1.71: radar trail alpha, range bounds and saved pill offset.
    {
        CHECK(radarTrailAlpha(0, 1) == 90);
        CHECK(radarTrailAlpha(0, 0) == 90);
        CHECK(radarTrailAlpha(0, 2) == 20);
        CHECK(radarTrailAlpha(1, 2) == 90);
        CHECK(radarTrailAlpha(0, 12) == 20);
        CHECK(radarTrailAlpha(11, 12) == 90);
        CHECK(radarTrailAlpha(5, 12) == 20 + (70 * 5) / 11);
        CHECK(radarTrailAlpha(-3, 12) == 20);
        CHECK(radarTrailAlpha(99, 12) == 90);
        CHECK(kRadarRangeMin == 20.f);
        CHECK(kRadarRangeMax == 800.f);
        CHECK(radarRangeNext(400.f) == kRadarRangeMax);
        CHECK(radarRangeNext(kRadarRangeMax) == 100.f);
        CHECK_NEAR(savedPillTop(true, false), 48.f, 1e-6f);
        CHECK_NEAR(savedPillTop(true, true), 10.f, 1e-6f);
        CHECK_NEAR(savedPillTop(false, false), 10.f, 1e-6f);
        CHECK_NEAR(savedPillTop(false, true), 10.f, 1e-6f);
    }
    // 1.71: in-memory beep WAV header, size and volume amplitude.
    {
        const auto u16 = [](const std::vector<uint8_t>& v, size_t at) -> unsigned {
            return static_cast<unsigned>(v[at]) | (static_cast<unsigned>(v[at + 1]) << 8);
        };
        const auto u32 = [](const std::vector<uint8_t>& v, size_t at) -> unsigned long long {
            return static_cast<unsigned long long>(v[at])
                | (static_cast<unsigned long long>(v[at + 1]) << 8)
                | (static_cast<unsigned long long>(v[at + 2]) << 16)
                | (static_cast<unsigned long long>(v[at + 3]) << 24);
        };
        const auto maxAbs = [&u16](const std::vector<uint8_t>& v) -> int {
            int best = 0;
            for (size_t i = 44; i + 1 < v.size(); i += 2) {
                const int16_t s = static_cast<int16_t>(u16(v, i));
                const int a = s < 0 ? -static_cast<int>(s) : static_cast<int>(s);
                if (a > best) best = a;
            }
            return best;
        };
        const std::vector<uint8_t> wav = buildBeepWav();
        CHECK(wav.size() == 44u + 1764u * 2u); // 40 ms at 44100 Hz, 16-bit mono
        CHECK(std::memcmp(wav.data(), "RIFF", 4) == 0);
        CHECK(std::memcmp(wav.data() + 8, "WAVE", 4) == 0);
        CHECK(std::memcmp(wav.data() + 12, "fmt ", 4) == 0);
        CHECK(std::memcmp(wav.data() + 36, "data", 4) == 0);
        CHECK(u32(wav, 4) == 36u + 1764u * 2u);
        CHECK(u16(wav, 20) == 1u);   // PCM
        CHECK(u16(wav, 22) == 1u);   // mono
        CHECK(u32(wav, 24) == 44100u);
        CHECK(u32(wav, 28) == 88200u);
        CHECK(u16(wav, 32) == 2u);
        CHECK(u16(wav, 34) == 16u);
        CHECK(u32(wav, 40) == 1764u * 2u);
        const int loud = maxAbs(buildBeepWav(880, 40, 100));
        const int half = maxAbs(buildBeepWav(880, 40, 50));
        const int quiet = maxAbs(buildBeepWav(880, 40, 10));
        const int silent = maxAbs(buildBeepWav(880, 40, 0));
        CHECK(loud > half && half > quiet && quiet > 0);
        CHECK(silent == 0);
        CHECK(maxAbs(buildBeepWav(880, 40, -20)) == 0);
        CHECK(loud <= 32767);
        const std::vector<uint8_t> low = buildBeepWav(0, 0, 50, 0);
        CHECK(low.size() == 44u + 80u * 2u); // clamped to 200 Hz, 10 ms, 8000 Hz
        const std::vector<uint8_t> high = buildBeepWav(99999, 99999, 50, 99999);
        CHECK(high.size() == 44u + 24000u * 2u); // clamped to 4000 Hz, 500 ms, 48000 Hz
        CHECK(u32(high, 24) == 48000u);
    }
    // 1.71: new settings round-trip, clamp and save to offsets.json.
    {
        resetSettingsDefaults();
        CHECK(gSet.healthBar.load() && gSet.shieldBar.load() && gSet.overshieldBar.load());
        gSet.healthBar = false;
        gSet.shieldBar = false;
        gSet.overshieldBar = false;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"].contains("health_bar") && parsed["settings"]["health_bar"] == false);
        CHECK(parsed["settings"].contains("shield_bar") && parsed["settings"]["shield_bar"] == false);
        CHECK(parsed["settings"].contains("overshield_bar") && parsed["settings"]["overshield_bar"] == false);
        resetSettingsDefaults();
        CHECK(gSet.healthBar.load() && gSet.shieldBar.load() && gSet.overshieldBar.load());
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(!gSet.healthBar.load() && !gSet.shieldBar.load() && !gSet.overshieldBar.load());
        loadSettings(nlohmann::json::parse(R"({"settings":{"health_bar":true,"shield_bar":true,"overshield_bar":true}})"));
        CHECK(gSet.healthBar.load() && gSet.shieldBar.load() && gSet.overshieldBar.load());

        // saveSettings must keep auto_update and the new toggles.
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-save-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            out << "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
        }
        gSet.autoUpdate = false;
        gSet.healthBar = false;
        gSet.shieldBar = false;
        gSet.overshieldBar = false;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"].contains("auto_update") && saved["settings"]["auto_update"] == false);
        CHECK(saved["settings"].contains("health_bar") && saved["settings"]["health_bar"] == false);
        CHECK(saved["settings"].contains("shield_bar") && saved["settings"]["shield_bar"] == false);
        CHECK(saved["settings"].contains("overshield_bar") && saved["settings"]["overshield_bar"] == false);
        CHECK(saved["meta"]["build"] == "test");
        resetSettingsDefaults();
        CHECK(gSet.autoUpdate.load() && gSet.healthBar.load());
        loadSettings(saved);
        CHECK(!gSet.autoUpdate.load() && !gSet.healthBar.load() && !gSet.shieldBar.load() && !gSet.overshieldBar.load());
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
    // 1.71: --info JSON carries the vitals fields.
    {
        State st;
        Player p;
        p.name = "A";
        p.health = 80.f; p.maxHealth = 100.f;
        p.shield = 25.f; p.maxShield = 50.f;
        p.overshield = 10.f; p.maxOvershield = 25.f;
        p.hasHealth = true; p.hasShield = true; p.hasOvershield = true;
        st.players.push_back(p);
        const nlohmann::json j = nlohmann::json::parse(stateJson(st, "test"));
        CHECK(j["players"][0]["health"] == 80.f);
        CHECK(j["players"][0]["max_health"] == 100.f);
        CHECK(j["players"][0]["shield"] == 25.f);
        CHECK(j["players"][0]["max_shield"] == 50.f);
        CHECK(j["players"][0]["overshield"] == 10.f);
        CHECK(j["players"][0]["max_overshield"] == 25.f);
        CHECK(j["players"][0]["has_health"] == true);
        CHECK(j["players"][0]["has_shield"] == true);
        CHECK(j["players"][0]["has_overshield"] == true);
    }
}

static void testRound16_72()
{
    using namespace nf;
    // 1.72: responsive menu size and centering.
    {
        const MenuSize base = menuWindowSize(1920.f, 1080.f, 100);
        CHECK_NEAR(base.width, 820.f, 1e-4f);
        CHECK_NEAR(base.height, 700.f, 1e-4f);
        const MenuSize small = menuWindowSize(1920.f, 1080.f, 80);
        CHECK_NEAR(small.width, 656.f, 1e-4f);
        CHECK_NEAR(small.height, 560.f, 1e-4f);
        const MenuSize big = menuWindowSize(1920.f, 1080.f, 140);
        CHECK_NEAR(big.width, 1148.f, 1e-4f);
        CHECK_NEAR(big.height, 980.f, 1e-4f);
        const MenuSize clamped = menuWindowSize(1366.f, 768.f, 140);
        CHECK_NEAR(clamped.width, 1148.f, 1e-4f);
        CHECK_NEAR(clamped.height, 720.f, 1e-4f);
        const MenuSize laptop = menuWindowSize(800.f, 600.f, 100);
        CHECK_NEAR(laptop.width, 752.f, 1e-4f);
        CHECK_NEAR(laptop.height, 552.f, 1e-4f);
        const MenuSize lowScale = menuWindowSize(1920.f, 1080.f, 10);
        CHECK_NEAR(lowScale.width, 656.f, 1e-4f);
        CHECK_NEAR(lowScale.height, 560.f, 1e-4f);
        const MenuSize highScale = menuWindowSize(1920.f, 1080.f, 999);
        CHECK_NEAR(highScale.width, 1148.f, 1e-4f);
        CHECK_NEAR(highScale.height, 980.f, 1e-4f);
        const MenuSize fallback = menuWindowSize(0.f, 0.f, 100);
        CHECK_NEAR(fallback.width, 820.f, 1e-4f);
        CHECK_NEAR(fallback.height, 700.f, 1e-4f);
        const MenuSize nanSize = menuWindowSize(std::numeric_limits<float>::quiet_NaN(),
            std::numeric_limits<float>::quiet_NaN(), 100);
        CHECK_NEAR(nanSize.width, 820.f, 1e-4f);
        CHECK_NEAR(nanSize.height, 700.f, 1e-4f);

        const MenuRect r1080 = menuWindowRect(1920.f, 1080.f, 100);
        CHECK_NEAR(r1080.x, 550.f, 1e-4f);
        CHECK_NEAR(r1080.y, 190.f, 1e-4f);
        CHECK_NEAR(r1080.width, 820.f, 1e-4f);
        CHECK_NEAR(r1080.height, 700.f, 1e-4f);
        const MenuRect r900 = menuWindowRect(1440.f, 900.f, 100);
        CHECK_NEAR(r900.x, 310.f, 1e-4f);
        CHECK_NEAR(r900.y, 100.f, 1e-4f);
        const MenuRect r800 = menuWindowRect(1080.f, 800.f, 100);
        CHECK_NEAR(r800.x, 130.f, 1e-4f);
        CHECK_NEAR(r800.y, 50.f, 1e-4f);
        const MenuRect rSmall = menuWindowRect(800.f, 600.f, 100);
        CHECK_NEAR(rSmall.x, 24.f, 1e-4f);
        CHECK_NEAR(rSmall.y, 24.f, 1e-4f);
        const MenuRect rTiny = menuWindowRect(640.f, 480.f, 100);
        CHECK_NEAR(rTiny.width, 640.f, 1e-4f);
        CHECK_NEAR(rTiny.height, 520.f, 1e-4f);
        CHECK_NEAR(rTiny.x, 8.f, 1e-4f);
        CHECK_NEAR(rTiny.y, 8.f, 1e-4f);
    }
    // 1.72: compact layout thresholds.
    {
        CHECK_NEAR(menuSidebarWidth(820.f), 196.f, 1e-4f);
        CHECK_NEAR(menuSidebarWidth(760.f), 196.f, 1e-4f);
        CHECK_NEAR(menuSidebarWidth(759.f), 164.f, 1e-4f);
        CHECK_NEAR(menuSidebarWidth(656.f), 164.f, 1e-4f);
        CHECK(!menuCompact(820.f));
        CHECK(!menuCompact(760.f));
        CHECK(menuCompact(759.f));
        CHECK(menuCompact(656.f));
        CHECK_NEAR(menuContentPadding(820.f), 22.f, 1e-4f);
        CHECK_NEAR(menuContentPadding(760.f), 22.f, 1e-4f);
        CHECK_NEAR(menuContentPadding(759.f), 16.f, 1e-4f);
        CHECK_NEAR(menuContentPadding(656.f), 16.f, 1e-4f);
    }
    // 1.72: Simple / Advanced view preference saves to offsets.json and loads back.
    {
        app::resetSettingsDefaults();
        CHECK(app::gSet.advancedView.load() == false);
        app::gSet.advancedView = true;
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-view-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            out << "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
        }
        CHECK(app::saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved.contains("ui") && saved["ui"].contains("advanced") && saved["ui"]["advanced"] == true);
        app::resetSettingsDefaults();
        CHECK(app::gSet.advancedView.load() == false);
        app::loadSettings(saved);
        CHECK(app::gSet.advancedView.load() == true);
        app::loadSettings(nlohmann::json::parse(R"({"ui":{"advanced":false}})"));
        CHECK(app::gSet.advancedView.load() == false);
        std::filesystem::remove(savePath, ec);
        app::resetSettingsDefaults();
    }
}

static void testRound17_73()
{
    using namespace nf;
    using namespace app;
    // 1.73: platform short names.
    {
        CHECK(platformShortName("Windows") == "PC");
        CHECK(platformShortName("WIN") == "PC");
        CHECK(platformShortName("pc") == "PC");
        CHECK(platformShortName("PS5") == "PS");
        CHECK(platformShortName("PlayStation") == "PS");
        CHECK(platformShortName("PSN") == "PS");
        CHECK(platformShortName("XboxSeriesX") == "XB");
        CHECK(platformShortName("WINGDK") == "XB");
        CHECK(platformShortName("Switch") == "SW");
        CHECK(platformShortName("Android") == "MOB");
        CHECK(platformShortName("iOS") == "MOB");
        CHECK(platformShortName("Mac") == "MAC");
        CHECK(platformShortName("Linux").empty());
        CHECK(platformShortName("").empty());
    }
    // 1.73: weapon short names.
    {
        CHECK(weaponShortName("Default__Assault_Rifle") == "Assault Rifle");
        CHECK(weaponShortName("BP_Pump_Shotgun") == "Pump Shotgun");
        CHECK(weaponShortName("WID_SMG") == "SMG");
        CHECK(weaponShortName("Weapon_Assault_Rifle") == "Assault Rifle");
        CHECK(weaponShortName("Athena_Assault_Rifle") == "Assault Rifle");
        CHECK(weaponShortName("Item_Shield_Potion") == "Shield Potion");
        CHECK(weaponShortName("Pickup_Wood") == "Wood");
        CHECK(weaponShortName("  many___spaces  ") == "many spaces");
        CHECK(weaponShortName("") == "");
        CHECK(weaponShortName("___") == "");
        CHECK(weaponShortName("Very_Long_Weapon_Name_Here", 10) == "Very Long ");
        CHECK(weaponShortName("Assault_Rifle", 5) == "Assau");
    }
    // 1.73: info line.
    {
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true)
            == "PC \u00b7 7 kills \u00b7 Assault Rifle");
        CHECK(playerInfoText("Windows", true, 1, true, "Assault_Rifle", true, true, true, true)
            == "PC \u00b7 1 kill \u00b7 Assault Rifle");
        CHECK(playerInfoText("Windows", true, 0, true, "Assault_Rifle", true, true, true, true)
            == "PC \u00b7 0 kills \u00b7 Assault Rifle");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, false, false) == "PC");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, false, true, false) == "7 kills");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, false, false, true) == "Assault Rifle");
        CHECK(playerInfoText("Windows", false, 7, true, "Assault_Rifle", true, true, true, true) == "7 kills \u00b7 Assault Rifle");
        CHECK(playerInfoText("Windows", true, 7, false, "Assault_Rifle", true, true, true, true) == "PC \u00b7 Assault Rifle");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", false, true, true, true) == "PC \u00b7 7 kills");
        CHECK(playerInfoText("Linux", true, -1, true, "", true, true, true, true).empty());
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, false, false, false).empty());
    }
    // 1.73: loot categories.
    {
        CHECK(lootCategory("Assault Rifle") == LootCategory::Weapon);
        CHECK(lootCategory("Gold Scar") == LootCategory::Weapon);
        CHECK(lootCategory("Pump Shotgun") == LootCategory::Weapon);
        CHECK(lootCategory("Ammo: Shells") == LootCategory::Ammo);
        CHECK(lootCategory("Rockets") == LootCategory::Ammo);
        CHECK(lootCategory("Shield Potion") == LootCategory::Heal);
        CHECK(lootCategory("Med Kit") == LootCategory::Heal);
        CHECK(lootCategory("Slurp Juice") == LootCategory::Heal);
        CHECK(lootCategory("Wood") == LootCategory::Material);
        CHECK(lootCategory("Stone") == LootCategory::Material);
        CHECK(lootCategory("Metal") == LootCategory::Material);
        CHECK(lootCategory("Random Thing") == LootCategory::Other);
        CHECK(lootCategory("") == LootCategory::Other);
        CHECK(lootCategoryVisible(LootCategory::Weapon, true, false, false, false, false));
        CHECK(!lootCategoryVisible(LootCategory::Weapon, false, true, true, true, true));
        CHECK(lootCategoryVisible(LootCategory::Ammo, false, true, false, false, false));
        CHECK(lootCategoryVisible(LootCategory::Heal, false, false, true, false, false));
        CHECK(lootCategoryVisible(LootCategory::Material, false, false, false, true, false));
        CHECK(lootCategoryVisible(LootCategory::Other, false, false, false, false, true));
        CHECK(!lootCategoryVisible(LootCategory::Other, true, true, true, true, false));
    }
    // 1.73: visibility gate for aim and trigger.
    {
        CHECK(passesVisibilityGate(true, false, false));
        CHECK(passesVisibilityGate(true, true, true));
        CHECK(passesVisibilityGate(false, false, false));
        CHECK(!passesVisibilityGate(false, true, false));
        CHECK(!passesVisibilityGate(false, false, true));
        CHECK(!passesVisibilityGate(false, true, true));
    }
    // 1.73: trigger multi-bone order.
    {
        int slots[4] = { -1, -1, -1, -1 };
        CHECK(triggerBoneSlots(0, slots) == 4);
        CHECK(slots[0] == kBoneHead && slots[1] == kBoneNeck && slots[2] == kBoneSpine && slots[3] == kBonePelvis);
        CHECK(triggerBoneSlots(1, slots) == 4);
        CHECK(slots[0] == kBoneNeck && slots[1] == kBoneHead && slots[2] == kBoneSpine && slots[3] == kBonePelvis);
        CHECK(triggerBoneSlots(2, slots) == 4);
        CHECK(slots[0] == kBoneSpine && slots[1] == kBoneHead && slots[2] == kBoneNeck && slots[3] == kBonePelvis);
        CHECK(triggerBoneSlots(3, slots) == 4);
        CHECK(slots[0] == kBonePelvis && slots[1] == kBoneHead && slots[2] == kBoneNeck && slots[3] == kBoneSpine);
        CHECK(triggerBoneSlots(4, slots) == 4);
        CHECK(slots[0] == kBoneHead && slots[3] == kBonePelvis);
        CHECK(triggerBoneSlots(9, slots) == 4);
        CHECK(slots[0] == kBoneHead && slots[3] == kBonePelvis);
    }
    // 1.73: new settings round-trip, defaults and save to offsets.json.
    {
        resetSettingsDefaults();
        CHECK(gSet.showPlatform.load() == true);
        CHECK(gSet.showKills.load() == false);
        CHECK(gSet.showWeapon.load() == false);
        CHECK(gSet.aimVisibleOnly.load() == false);
        CHECK(gSet.triggerVisibleOnly.load() == false);
        CHECK(gSet.lootWeapons.load() && gSet.lootAmmo.load() && gSet.lootHeals.load()
            && gSet.lootMaterials.load() && gSet.lootOther.load());
        CHECK(gSet.radarLoot.load() == false);
        gSet.showPlatform = false;
        gSet.showKills = true;
        gSet.showWeapon = true;
        gSet.aimVisibleOnly = true;
        gSet.triggerVisibleOnly = true;
        gSet.lootWeapons = false;
        gSet.lootAmmo = false;
        gSet.lootHeals = false;
        gSet.lootMaterials = false;
        gSet.lootOther = false;
        gSet.radarLoot = true;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"].contains("show_platform") && parsed["settings"]["show_platform"] == false);
        CHECK(parsed["settings"].contains("show_kills") && parsed["settings"]["show_kills"] == true);
        CHECK(parsed["settings"].contains("show_weapon") && parsed["settings"]["show_weapon"] == true);
        CHECK(parsed["settings"].contains("aim_visible_only") && parsed["settings"]["aim_visible_only"] == true);
        CHECK(parsed["settings"].contains("trigger_visible_only") && parsed["settings"]["trigger_visible_only"] == true);
        CHECK(parsed["settings"].contains("loot_weapons") && parsed["settings"]["loot_weapons"] == false);
        CHECK(parsed["settings"].contains("loot_ammo") && parsed["settings"]["loot_ammo"] == false);
        CHECK(parsed["settings"].contains("loot_heals") && parsed["settings"]["loot_heals"] == false);
        CHECK(parsed["settings"].contains("loot_materials") && parsed["settings"]["loot_materials"] == false);
        CHECK(parsed["settings"].contains("loot_other") && parsed["settings"]["loot_other"] == false);
        CHECK(parsed["settings"].contains("radar_loot") && parsed["settings"]["radar_loot"] == true);
        resetSettingsDefaults();
        CHECK(gSet.showPlatform.load() == true && gSet.showKills.load() == false && gSet.showWeapon.load() == false);
        CHECK(gSet.radarLoot.load() == false);
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.showPlatform.load() == false && gSet.showKills.load() == true && gSet.showWeapon.load() == true);
        CHECK(gSet.aimVisibleOnly.load() == true && gSet.triggerVisibleOnly.load() == true);
        CHECK(!gSet.lootWeapons.load() && !gSet.lootAmmo.load() && !gSet.lootHeals.load()
            && !gSet.lootMaterials.load() && !gSet.lootOther.load());
        CHECK(gSet.radarLoot.load() == true);
        loadSettings(nlohmann::json::parse(R"({"settings":{"show_platform":true,"show_kills":false,"show_weapon":true,"aim_visible_only":true,"trigger_visible_only":false,"loot_weapons":false,"loot_ammo":true,"loot_heals":false,"loot_materials":true,"loot_other":false,"radar_loot":true}})"));
        CHECK(gSet.showPlatform.load() == true && gSet.showKills.load() == false && gSet.showWeapon.load() == true);
        CHECK(gSet.aimVisibleOnly.load() == true && gSet.triggerVisibleOnly.load() == false);
        CHECK(!gSet.lootWeapons.load() && gSet.lootAmmo.load() && !gSet.lootHeals.load()
            && gSet.lootMaterials.load() && !gSet.lootOther.load());
        CHECK(gSet.radarLoot.load() == true);

        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-info-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            out << "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
        }
        resetSettingsDefaults();
        gSet.showKills = true;
        gSet.showWeapon = true;
        gSet.radarLoot = true;
        gSet.lootAmmo = false;
        gSet.aimVisibleOnly = true;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"].contains("show_kills") && saved["settings"]["show_kills"] == true);
        CHECK(saved["settings"].contains("show_weapon") && saved["settings"]["show_weapon"] == true);
        CHECK(saved["settings"].contains("radar_loot") && saved["settings"]["radar_loot"] == true);
        CHECK(saved["settings"].contains("loot_ammo") && saved["settings"]["loot_ammo"] == false);
        CHECK(saved["settings"].contains("aim_visible_only") && saved["settings"]["aim_visible_only"] == true);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.showKills.load() == true && gSet.showWeapon.load() == true && gSet.radarLoot.load() == true);
        CHECK(!gSet.lootAmmo.load() && gSet.aimVisibleOnly.load() == true);
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
    // 1.73: --info JSON carries platform, kills and weapon.
    {
        State st;
        Player p;
        p.name = "A";
        p.platform = "Windows"; p.hasPlatform = true;
        p.kills = 7; p.hasKills = true;
        p.weapon = "Assault_Rifle"; p.hasWeapon = true;
        st.players.push_back(p);
        const nlohmann::json j = nlohmann::json::parse(stateJson(st, "test"));
        CHECK(j["players"][0]["platform"] == "Windows");
        CHECK(j["players"][0]["kills"] == 7);
        CHECK(j["players"][0]["weapon"] == "Assault_Rifle");
        CHECK(j["players"][0]["has_platform"] == true);
        CHECK(j["players"][0]["has_kills"] == true);
        CHECK(j["players"][0]["has_weapon"] == true);
    }
}

static void testRound18_74()
{
    using namespace nf;
    using namespace app;
    // 1.74: ammo and reload on the info line.
    {
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true, 24, true, false, true)
            == "PC \u00b7 7 kills \u00b7 Assault Rifle 24");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true, 24, true, true, true)
            == "PC \u00b7 7 kills \u00b7 Assault Rifle (reload)");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, false, 24, true, false, true)
            == "PC \u00b7 7 kills \u00b7 24 ammo");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, false, 24, true, true, true)
            == "PC \u00b7 7 kills \u00b7 reloading");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true, 24, true, false, false)
            == "PC \u00b7 7 kills \u00b7 Assault Rifle");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true, 24, false, false, true)
            == "PC \u00b7 7 kills \u00b7 Assault Rifle");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true, 0, true, false, true)
            == "PC \u00b7 7 kills \u00b7 Assault Rifle 0");
    }
    // 1.74: zone timer text.
    {
        CHECK(zoneTimerText(0.f) == "0:00");
        CHECK(zoneTimerText(-5.f) == "0:00");
        CHECK(zoneTimerText(7.9f) == "0:07");
        CHECK(zoneTimerText(84.f) == "1:24");
        CHECK(zoneTimerText(3599.f) == "59:59");
        CHECK(zoneTimerText(6000.f) == "99:59");
        CHECK(zoneTimerText(std::nanf("")) == "0:00");
    }
    // 1.74: zone view math and chip text.
    {
        SafeZone z;
        CHECK(!zoneView(z, 0.0, 0.0, true).valid);
        CHECK(zoneChipText(zoneView(z, 0.0, 0.0, true)).empty());
        z.valid = true;
        z.radiusCm = 6000.f;
        z.nextRadiusCm = 3000.f;
        z.nextNextRadiusCm = 3000.f;
        z.centerX = 2000.0; z.centerY = 1000.0;
        z.nextCenterX = 3000.0; z.nextCenterY = 1500.0;
        z.currentPhase = 2;
        z.phaseCount = 12;
        z.startShrinkTime = 100.f;
        z.finishShrinkTime = 160.f;
        z.worldTime = 50.f;
        z.hasNext = true;
        ZoneView v = zoneView(z, 1000.0, 2000.0, true);
        CHECK(v.valid && v.phase == 3 && v.phaseCount == 12);
        CHECK_NEAR(v.radiusM, 60.f, 1e-4f);
        CHECK_NEAR(v.nextRadiusM, 30.f, 1e-4f);
        CHECK_NEAR(v.distanceM, 14.1421f, 1e-3f);
        CHECK(v.inside && v.hasNext && v.nextInside);
        CHECK_NEAR(v.nextDistanceM, 20.6155f, 1e-3f);
        CHECK(!v.shrinking && !v.paused);
        CHECK_NEAR(v.timeLeft, 50.f, 1e-3f);
        CHECK(zoneChipText(v) == "ZONE 3/12 \u00b7 next 0:50 \u00b7 14 m \u00b7 inside");
        z.worldTime = 120.f;
        v = zoneView(z, 1000.0, 2000.0, true);
        CHECK(v.shrinking && !v.paused);
        CHECK_NEAR(v.timeLeft, 40.f, 1e-3f);
        CHECK(zoneChipText(v) == "ZONE 3/12 \u00b7 shrink 0:40 \u00b7 14 m \u00b7 inside");
        z.worldTime = 170.f;
        v = zoneView(z, 1000.0, 2000.0, true);
        CHECK(!v.shrinking && v.timeLeft == 0.f);
        CHECK(zoneChipText(v) == "ZONE 3/12 \u00b7 14 m \u00b7 inside");
        z.worldTime = 50.f;
        v = zoneView(z, 10000.0, 10000.0, true);
        CHECK(!v.inside);
        CHECK(zoneChipText(v) == "ZONE 3/12 \u00b7 next 0:50 \u00b7 120 m \u00b7 outside \u00b7 next 110 m");
        z.paused = true;
        z.timeRemainingPaused = 12.f;
        v = zoneView(z, 1000.0, 2000.0, true);
        CHECK(v.paused && !v.shrinking);
        CHECK_NEAR(v.timeLeft, 12.f, 1e-3f);
        CHECK(zoneChipText(v) == "ZONE 3/12 \u00b7 paused 0:12 \u00b7 14 m \u00b7 inside");
        z.paused = false;
        z.currentPhase = 99;
        v = zoneView(z, 1000.0, 2000.0, true);
        CHECK(v.phase == 12);
        z.currentPhase = -5;
        v = zoneView(z, 1000.0, 2000.0, true);
        CHECK(v.phase == 1);
        z.currentPhase = 2;
        z.phaseCount = 0;
        v = zoneView(z, 1000.0, 2000.0, true);
        CHECK(v.phase == 3 && v.phaseCount == 0);
        CHECK(zoneChipText(v) == "ZONE 3 \u00b7 next 0:50 \u00b7 14 m \u00b7 inside");
        z.phaseCount = 12;
        z.nextNextRadiusCm = 0.f;
        v = zoneView(z, 1000.0, 2000.0, true);
        CHECK(!v.hasNext);
        v = zoneView(z, 1000.0, 2000.0, false);
        CHECK_NEAR(v.distanceM, 0.f, 1e-6f);
        CHECK(!v.inside);
    }
    // 1.74: zone radar circle mapping.
    {
        ZoneRadarCircle c = zoneRadarCircle(1000.f, 2000.f, 30.f, 0.f, 100.f, true);
        CHECK(c.visible);
        CHECK_NEAR(c.x, 0.2f, 1e-5f);
        CHECK_NEAR(c.y, 0.1f, 1e-5f);
        CHECK_NEAR(c.r, 0.3f, 1e-5f);
        c = zoneRadarCircle(1000.f, 2000.f, 30.f, 0.f, 100.f, false);
        CHECK(c.visible);
        CHECK_NEAR(c.x, 0.2f, 1e-5f);
        CHECK_NEAR(c.y, 0.1f, 1e-5f);
        CHECK_NEAR(c.r, 0.3f, 1e-5f);
        c = zoneRadarCircle(1000.f, 2000.f, 30.f, 90.f, 100.f, false);
        CHECK(c.visible);
        CHECK_NEAR(c.x, -0.1f, 1e-5f);
        CHECK_NEAR(c.y, 0.2f, 1e-5f);
        CHECK(!zoneRadarCircle(1000.f, 2000.f, 30.f, 0.f, 0.f, true).visible);
        CHECK(!zoneRadarCircle(1000.f, 2000.f, 0.f, 0.f, 100.f, true).visible);
        CHECK(!zoneRadarCircle(std::nanf(""), 2000.f, 30.f, 0.f, 100.f, true).visible);
    }
    // 1.74: nearby player rows.
    {
        std::vector<Player> players;
        Player self; self.self = true; self.name = "me"; self.distance = 1.0; players.push_back(self);
        Player b; b.name = "B"; b.distance = 20.0; b.team = 2; b.hasPlatform = true; b.platform = "PS5";
        b.hasKills = true; b.kills = 3; b.hasWeapon = true; b.weapon = "Pump_Shotgun";
        b.hasAmmo = true; b.ammo = 5; b.reloading = true; players.push_back(b);
        Player a; a.name = "A"; a.distance = 5.0; a.team = 1; a.hasPlatform = true; a.platform = "Windows";
        a.hasKills = true; a.kills = 7; a.hasWeapon = true; a.weapon = "Assault_Rifle";
        a.hasAmmo = true; a.ammo = 24; players.push_back(a);
        Player c; c.name = "C"; c.distance = 5.0; c.team = 1; players.push_back(c);
        Player bot; bot.name = "Bot_42"; bot.distance = 10.0; bot.team = 2; bot.bot = true; bot.dbno = true;
        bot.visible = false; players.push_back(bot);
        Player unnamed; unnamed.distance = 30.0; unnamed.team = 1; players.push_back(unnamed);
        const std::vector<NearbyRow> rows = nearbyPlayerRows(players, 8);
        CHECK(rows.size() == 5u);
        CHECK(rows[0].name == "A" && rows[1].name == "C" && rows[2].name == "Bot_42"
            && rows[3].name == "B" && rows[4].name == "player");
        CHECK(rows[0].detail.find("5 m") != std::string::npos);
        CHECK(rows[0].detail.find("PC") != std::string::npos);
        CHECK(rows[0].detail.find("7 kills") != std::string::npos);
        CHECK(rows[0].detail.find("Assault Rifle 24") != std::string::npos);
        CHECK(rows[0].detail.find("team 1") != std::string::npos);
        CHECK(rows[2].detail.find("bot") != std::string::npos);
        CHECK(rows[2].detail.find("knocked") != std::string::npos);
        CHECK(rows[2].detail.find("hidden") != std::string::npos);
        CHECK(rows[3].detail.find("Pump Shotgun (reload)") != std::string::npos);
        CHECK(nearbyPlayerRows(players, 2).size() == 2u);
        CHECK(nearbyPlayerRows(players, 0).size() == 1u);
        CHECK(nearbyPlayerRows(players, 99).size() == 5u);
        CHECK(nearbyPlayerRows({}, 8).empty());
    }
    // 1.74: new settings round-trip, defaults and save to offsets.json.
    {
        resetSettingsDefaults();
        CHECK(gSet.showAmmo.load() == false);
        CHECK(gSet.stormEsp.load() == true);
        gSet.showAmmo = true;
        gSet.stormEsp = false;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"].contains("show_ammo") && parsed["settings"]["show_ammo"] == true);
        CHECK(parsed["settings"].contains("storm_esp") && parsed["settings"]["storm_esp"] == false);
        resetSettingsDefaults();
        CHECK(gSet.showAmmo.load() == false && gSet.stormEsp.load() == true);
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.showAmmo.load() == true && gSet.stormEsp.load() == false);
        loadSettings(nlohmann::json::parse(R"({"settings":{"show_ammo":false,"storm_esp":true}})"));
        CHECK(gSet.showAmmo.load() == false && gSet.stormEsp.load() == true);

        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-zone-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            out << "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
        }
        resetSettingsDefaults();
        gSet.showAmmo = true;
        gSet.stormEsp = false;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"].contains("show_ammo") && saved["settings"]["show_ammo"] == true);
        CHECK(saved["settings"].contains("storm_esp") && saved["settings"]["storm_esp"] == false);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.showAmmo.load() == true && gSet.stormEsp.load() == false);
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
    // 1.74: --info JSON carries ammo, reload and zone.
    {
        State st;
        Player p;
        p.name = "A";
        p.ammo = 24; p.hasAmmo = true; p.reloading = true;
        st.players.push_back(p);
        st.zone.valid = true;
        st.zone.radiusCm = 6000.f;
        st.zone.nextNextRadiusCm = 3000.f;
        st.zone.centerX = 2000.0; st.zone.centerY = 1000.0;
        st.zone.nextCenterX = 3000.0; st.zone.nextCenterY = 1500.0;
        st.zone.currentPhase = 2;
        st.zone.phaseCount = 12;
        st.zone.startShrinkTime = 100.f;
        st.zone.finishShrinkTime = 160.f;
        st.zone.worldTime = 120.f;
        const nlohmann::json j = nlohmann::json::parse(stateJson(st, "test"));
        CHECK(j["players"][0]["ammo"] == 24);
        CHECK(j["players"][0]["has_ammo"] == true);
        CHECK(j["players"][0]["reloading"] == true);
        CHECK(j["zone"]["valid"] == true);
        CHECK(j["zone"]["phase"] == 3);
        CHECK(j["zone"]["phase_count"] == 12);
        CHECK(j["zone"]["radius_m"] == 60.f);
        CHECK(j["zone"]["next_radius_m"] == 30.f);
        CHECK(j["zone"]["center_x"] == 2000.0);
        CHECK(j["zone"]["center_y"] == 1000.0);
        CHECK(j["zone"]["next_center_x"] == 3000.0);
        CHECK(j["zone"]["next_center_y"] == 1500.0);
        CHECK(j["zone"]["start_shrink_time"] == 100.f);
        CHECK(j["zone"]["finish_shrink_time"] == 160.f);
        CHECK(j["zone"]["world_time"] == 120.f);
        CHECK(j["zone"]["paused"] == false);
        State empty;
        const nlohmann::json ej = nlohmann::json::parse(stateJson(empty, "test"));
        CHECK(ej["zone"]["valid"] == false);
    }
}

static void testRound19_75()
{
    using namespace nf;
    using namespace app;
    // 1.75: player state text.
    {
        CHECK(playerStateText(false, false, false, false, false).empty());
        CHECK(playerStateText(true, false, false, false, false) == "crouch");
        CHECK(playerStateText(false, true, false, false, false) == "slide");
        CHECK(playerStateText(false, false, true, false, false) == "ADS");
        CHECK(playerStateText(false, false, false, true, false) == "skydive");
        CHECK(playerStateText(false, false, false, false, true) == "glide");
        CHECK(playerStateText(true, true, true, true, true)
            == "crouch \u00b7 slide \u00b7 ADS \u00b7 skydive \u00b7 glide");
        CHECK(playerStateText(true, true, true, true, true, false).empty());
    }
    // 1.75: clipText keeps UTF-8 code points whole.
    {
        CHECK(clipText("short", 16) == "short");
        CHECK(clipText("abcdefghij", 10) == "abcdefghij");
        CHECK(clipText("abcdefghijk", 10) == "abcdefg...");
        CHECK(clipText("abcdef", 3) == "abc");
        CHECK(clipText("abcdef", 2) == "ab");
        CHECK(clipText("a \u00b7 b \u00b7 c \u00b7 d \u00b7 e \u00b7 f", 12) == "a \u00b7 b \u00b7...");
        CHECK(clipText("ab\u00b7cd", 5) == "ab...");
        CHECK(clipText("a\u00b7bc", 4) == "a...");
    }
    // 1.75: next circle warning in the zone chip.
    {
        SafeZone z;
        z.valid = true;
        z.radiusCm = 6000.f;
        z.nextRadiusCm = 3000.f;
        z.nextNextRadiusCm = 3000.f;
        z.centerX = 2000.0; z.centerY = 1000.0;
        z.nextCenterX = 3000.0; z.nextCenterY = 1500.0;
        z.currentPhase = 2;
        z.phaseCount = 12;
        z.startShrinkTime = 100.f;
        z.finishShrinkTime = 160.f;
        z.worldTime = 50.f;
        z.hasNext = true;
        CHECK(zoneChipText(zoneView(z, 1000.0, 2000.0, true))
            == "ZONE 3/12 \u00b7 next 0:50 \u00b7 14 m \u00b7 inside");
        CHECK(zoneChipText(zoneView(z, 5000.0, 5000.0, true))
            == "ZONE 3/12 \u00b7 next 0:50 \u00b7 50 m \u00b7 inside \u00b7 next 40 m");
        CHECK(zoneChipText(zoneView(z, 10000.0, 10000.0, true))
            == "ZONE 3/12 \u00b7 next 0:50 \u00b7 120 m \u00b7 outside \u00b7 next 110 m");
        CHECK(zoneChipText(zoneView(z, 3000.0, 1500.0, true))
            == "ZONE 3/12 \u00b7 next 0:50 \u00b7 11 m \u00b7 inside");
        const std::string noLocal = zoneChipText(zoneView(z, 0.0, 0.0, false));
        CHECK(noLocal == "ZONE 3/12 \u00b7 next 0:50 \u00b7 0 m \u00b7 outside");
        CHECK(noLocal.find("next 0 m") == std::string::npos);
        z.hasNext = false;
        CHECK(zoneChipText(zoneView(z, 5000.0, 5000.0, true))
            == "ZONE 3/12 \u00b7 next 0:50 \u00b7 50 m \u00b7 inside");
    }
    // 1.75: nearby rows show state flags and clip long text.
    {
        std::vector<Player> players;
        Player p;
        p.name = "VeryLongPlayerName_12345";
        p.distance = 12.0;
        p.team = 2;
        p.hasPlatform = true; p.platform = "Windows";
        p.hasKills = true; p.kills = 4;
        p.hasWeapon = true; p.weapon = "Assault_Rifle";
        p.hasAmmo = true; p.ammo = 24;
        p.crouched = true; p.sliding = true; p.targeting = true;
        p.skydiving = true; p.parachute = true;
        players.push_back(p);
        const std::vector<NearbyRow> rows = nearbyPlayerRows(players, 8);
        CHECK(rows.size() == 1u);
        CHECK(rows[0].name == "VeryLongPlaye...");
        CHECK(rows[0].name.size() == 16u);
        CHECK(rows[0].detail.size() <= 72u);
        CHECK(rows[0].detail.find("crouch") != std::string::npos);
        CHECK(rows[0].detail.find("slide") != std::string::npos);
        CHECK(rows[0].detail.find("ADS") != std::string::npos);
        CHECK(rows[0].detail.find("skydive") != std::string::npos);
        CHECK(rows[0].detail.find("glide") != std::string::npos);
        CHECK(rows[0].detail.substr(rows[0].detail.size() - 3) == "...");
    }
    // 1.75: show_state setting round-trip, defaults and save to offsets.json.
    {
        resetSettingsDefaults();
        CHECK(gSet.showState.load() == true);
        gSet.showState = false;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"].contains("show_state") && parsed["settings"]["show_state"] == false);
        resetSettingsDefaults();
        CHECK(gSet.showState.load() == true);
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.showState.load() == false);
        loadSettings(nlohmann::json::parse(R"({"settings":{"show_state":true}})"));
        CHECK(gSet.showState.load() == true);

        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-state-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            out << "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
        }
        resetSettingsDefaults();
        gSet.showState = false;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"].contains("show_state") && saved["settings"]["show_state"] == false);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.showState.load() == false);
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
    // 1.75: --info JSON carries state flags and computed zone distance.
    {
        State st;
        Player p;
        p.name = "A";
        p.crouched = true; p.sliding = true; p.targeting = true;
        p.skydiving = true; p.parachute = true;
        st.players.push_back(p);
        Player self;
        self.self = true; self.hasRoot = true; self.root = { 1000.0, 2000.0, 0.0 };
        st.players.push_back(self);
        st.zone.valid = true;
        st.zone.radiusCm = 6000.f;
        st.zone.nextNextRadiusCm = 3000.f;
        st.zone.centerX = 2000.0; st.zone.centerY = 1000.0;
        st.zone.nextCenterX = 3000.0; st.zone.nextCenterY = 1500.0;
        st.zone.currentPhase = 2;
        st.zone.phaseCount = 12;
        st.zone.startShrinkTime = 100.f;
        st.zone.finishShrinkTime = 160.f;
        st.zone.worldTime = 50.f;
        st.zone.hasNext = true;
        const nlohmann::json j = nlohmann::json::parse(stateJson(st, "test"));
        CHECK(j["players"][0]["crouched"] == true);
        CHECK(j["players"][0]["sliding"] == true);
        CHECK(j["players"][0]["targeting"] == true);
        CHECK(j["players"][0]["skydiving"] == true);
        CHECK(j["players"][0]["parachute"] == true);
        CHECK(j["zone"]["inside"] == true);
        CHECK_NEAR(j["zone"]["distance_m"].get<float>(), 14.1421f, 1e-3f);
        CHECK(j["zone"]["next_inside"] == true);
        CHECK_NEAR(j["zone"]["next_distance_m"].get<float>(), 20.6155f, 1e-3f);
    }
}

static void testRound20_76()
{
    using namespace nf;
    using namespace app;
    // 1.76: player level on the info line.
    {
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true,
            24, true, false, true, 42, true, true) == "Lv 42 \u00b7 PC \u00b7 7 kills \u00b7 Assault Rifle 24");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true,
            24, true, false, true, 42, true, false) == "PC \u00b7 7 kills \u00b7 Assault Rifle 24");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true,
            24, true, false, true, 0, false, true) == "PC \u00b7 7 kills \u00b7 Assault Rifle 24");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true,
            24, true, false, true, -3, true, true) == "PC \u00b7 7 kills \u00b7 Assault Rifle 24");
        CHECK(playerInfoText("", false, 0, false, "", false, true, true, true,
            0, false, false, false, 42, true, true) == "Lv 42");
        CHECK(playerInfoText("", false, 0, false, "", false, true, true, true,
            0, false, false, false, 42, true, false).empty());
    }
    // 1.76: driving and storm state flags.
    {
        CHECK(playerStateText(false, false, false, false, false, true, true, false) == "driving");
        CHECK(playerStateText(false, false, false, false, false, true, false, true) == "storm");
        CHECK(playerStateText(false, false, false, false, false, true, true, true) == "driving \u00b7 storm");
        CHECK(playerStateText(true, true, true, true, true, true, true, true)
            == "crouch \u00b7 slide \u00b7 ADS \u00b7 skydive \u00b7 glide \u00b7 driving \u00b7 storm");
        CHECK(playerStateText(true, true, true, true, true, false, true, true).empty());
        CHECK(playerStateText(false, false, false, false, false).empty());
    }
    // 1.76: loot weapon classes.
    {
        CHECK(lootWeaponClass("Assault Rifle") == LootWeaponClass::Rifle);
        CHECK(lootWeaponClass("Gold Scar") == LootWeaponClass::Rifle);
        CHECK(lootWeaponClass("Ranger AR") == LootWeaponClass::Rifle);
        CHECK(lootWeaponClass("MK-Seven Assault Rifle") == LootWeaponClass::Rifle);
        CHECK(lootWeaponClass("Burst AR") == LootWeaponClass::Rifle);
        CHECK(lootWeaponClass("Scoped Assault Rifle") == LootWeaponClass::Rifle);
        CHECK(lootWeaponClass("Pump Shotgun") == LootWeaponClass::Shotgun);
        CHECK(lootWeaponClass("Tactical Shotgun") == LootWeaponClass::Shotgun);
        CHECK(lootWeaponClass("Thunderbolt of Zeus") == LootWeaponClass::Shotgun);
        CHECK(lootWeaponClass("SMG") == LootWeaponClass::Smg);
        CHECK(lootWeaponClass("Tactical SMG") == LootWeaponClass::Smg);
        CHECK(lootWeaponClass("Drum Gun") == LootWeaponClass::Smg);
        CHECK(lootWeaponClass("Stinger SMG") == LootWeaponClass::Smg);
        CHECK(lootWeaponClass("Pistol") == LootWeaponClass::Pistol);
        CHECK(lootWeaponClass("Hand Cannon") == LootWeaponClass::Pistol);
        CHECK(lootWeaponClass("Revolver") == LootWeaponClass::Pistol);
        CHECK(lootWeaponClass("Tactical Pistol") == LootWeaponClass::Pistol);
        CHECK(lootWeaponClass("Machine Pistol") == LootWeaponClass::Pistol);
        CHECK(lootWeaponClass("Sniper Rifle") == LootWeaponClass::Sniper);
        CHECK(lootWeaponClass("Hunting Rifle") == LootWeaponClass::Sniper);
        CHECK(lootWeaponClass("Bolt-Action Sniper") == LootWeaponClass::Sniper);
        CHECK(lootWeaponClass("DMR") == LootWeaponClass::Sniper);
        CHECK(lootWeaponClass("Marksman Rifle") == LootWeaponClass::Sniper);
        CHECK(lootWeaponClass("Rocket Launcher") == LootWeaponClass::Other);
        CHECK(lootWeaponClass("Grenade Launcher") == LootWeaponClass::Other);
        CHECK(lootWeaponClass("Pickaxe") == LootWeaponClass::Other);
        CHECK(lootWeaponClass("Harvesting Tool") == LootWeaponClass::Other);
        CHECK(lootWeaponClass("Bow") == LootWeaponClass::Other);
        CHECK(lootWeaponClass("Grappler") == LootWeaponClass::Other);
        CHECK(lootWeaponClass("") == LootWeaponClass::Other);
        CHECK(lootWeaponClassVisible(LootWeaponClass::Rifle, true, false, false, false, false, false));
        CHECK(lootWeaponClassVisible(LootWeaponClass::Shotgun, false, true, false, false, false, false));
        CHECK(lootWeaponClassVisible(LootWeaponClass::Smg, false, false, true, false, false, false));
        CHECK(lootWeaponClassVisible(LootWeaponClass::Pistol, false, false, false, true, false, false));
        CHECK(lootWeaponClassVisible(LootWeaponClass::Sniper, false, false, false, false, true, false));
        CHECK(lootWeaponClassVisible(LootWeaponClass::Other, false, false, false, false, false, true));
        CHECK(!lootWeaponClassVisible(LootWeaponClass::Rifle, false, true, true, true, true, true));
    }
    // 1.76: combined loot filter.
    {
        LootFilter f;
        CHECK(f.passes("Assault Rifle", 3, 10.0));
        CHECK(f.passes("Pump Shotgun", 2, 10.0));
        CHECK(f.passes("Shield Potion", 2, 10.0));
        CHECK(f.passes("Rocket Launcher", 4, 10.0));
        f.rifles = false;
        CHECK(!f.passes("Assault Rifle", 3, 10.0));
        CHECK(f.passes("Pump Shotgun", 2, 10.0));
        f.shotguns = false;
        CHECK(!f.passes("Pump Shotgun", 2, 10.0));
        CHECK(f.passes("Shield Potion", 2, 10.0));
        f.otherGuns = false;
        CHECK(!f.passes("Rocket Launcher", 4, 10.0));
        CHECK(f.passes("Shield Potion", 2, 10.0));
        f.weapons = false;
        CHECK(!f.passes("Assault Rifle", 3, 10.0));
        CHECK(f.passes("Shield Potion", 2, 10.0));
        f.weapons = true; f.rifles = true; f.shotguns = true; f.otherGuns = true;
        f.minRarity = 4;
        CHECK(!f.passes("Assault Rifle", 3, 10.0));
        CHECK(f.passes("Assault Rifle", 4, 10.0));
        f.minRarity = 0; f.maxDistance = 20.f;
        CHECK(!f.passes("Assault Rifle", 3, 25.0));
        CHECK(f.passes("Assault Rifle", 3, 20.0));
        f.maxDistance = 250.f; f.ammo = false;
        CHECK(!f.passes("Ammo: Shells", 1, 5.0));
        CHECK(f.passes("Assault Rifle", 3, 5.0));
    }
    // 1.76: radar arrow to the next safe zone.
    {
        SafeZone z;
        z.valid = true;
        z.radiusCm = 6000.f;
        z.nextRadiusCm = 3000.f;
        z.nextNextRadiusCm = 3000.f;
        z.centerX = 2000.0; z.centerY = 1000.0;
        z.nextCenterX = 3000.0; z.nextCenterY = 1500.0;
        z.currentPhase = 2;
        z.phaseCount = 12;
        z.hasNext = true;
        const ZoneView inside = zoneView(z, 3000.0, 1500.0, true);
        CHECK(inside.nextInside);
        CHECK(!zoneNextArrow(inside, 0.f, 0.f, 0.f, 100.f, false).active);
        const ZoneView outside = zoneView(z, 0.0, 0.0, true);
        CHECK(!outside.nextInside);
        const ZoneNextArrow arrow = zoneNextArrow(outside, 3000.f, 1500.f, 0.f, 100.f, false);
        CHECK(arrow.active);
        CHECK(!arrow.onEdge);
        CHECK_NEAR(arrow.x, 0.15f, 1e-4f);
        CHECK_NEAR(arrow.y, 0.30f, 1e-4f);
        const ZoneNextArrow farArrow = zoneNextArrow(outside, 20000.f, 0.f, 0.f, 100.f, false);
        CHECK(farArrow.active && farArrow.onEdge);
        CHECK_NEAR(farArrow.x, 0.f, 1e-4f);
        CHECK_NEAR(farArrow.y, 1.f, 1e-4f);
        z.hasNext = false;
        const ZoneView noNext = zoneView(z, 0.0, 0.0, true);
        CHECK(!zoneNextArrow(noNext, 3000.f, 1500.f, 0.f, 100.f, false).active);
    }
    // 1.76: nearby rows show level, driving and storm.
    {
        std::vector<Player> players;
        Player p;
        p.name = "Driver";
        p.distance = 9.0;
        p.team = 2;
        p.hasLevel = true; p.level = 42;
        p.driving = true; p.inStorm = true;
        players.push_back(p);
        const std::vector<NearbyRow> rows = nearbyPlayerRows(players, 8);
        CHECK(rows.size() == 1u);
        CHECK(rows[0].detail.find("Lv 42") != std::string::npos);
        CHECK(rows[0].detail.find("driving") != std::string::npos);
        CHECK(rows[0].detail.find("storm") != std::string::npos);
    }
    // 1.76: new settings round-trip, defaults and save to offsets.json.
    {
        resetSettingsDefaults();
        CHECK(gSet.showLevel.load() == true);
        CHECK(gSet.lootRifles.load() && gSet.lootShotguns.load() && gSet.lootSmgs.load()
            && gSet.lootPistols.load() && gSet.lootSnipers.load() && gSet.lootOtherGuns.load());
        gSet.showLevel = false;
        gSet.lootRifles = false;
        gSet.lootShotguns = false;
        gSet.lootSmgs = false;
        gSet.lootPistols = false;
        gSet.lootSnipers = false;
        gSet.lootOtherGuns = false;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"].contains("show_level") && parsed["settings"]["show_level"] == false);
        CHECK(parsed["settings"].contains("loot_rifles") && parsed["settings"]["loot_rifles"] == false);
        CHECK(parsed["settings"].contains("loot_shotguns") && parsed["settings"]["loot_shotguns"] == false);
        CHECK(parsed["settings"].contains("loot_smgs") && parsed["settings"]["loot_smgs"] == false);
        CHECK(parsed["settings"].contains("loot_pistols") && parsed["settings"]["loot_pistols"] == false);
        CHECK(parsed["settings"].contains("loot_snipers") && parsed["settings"]["loot_snipers"] == false);
        CHECK(parsed["settings"].contains("loot_other_guns") && parsed["settings"]["loot_other_guns"] == false);
        resetSettingsDefaults();
        CHECK(gSet.showLevel.load() == true && gSet.lootRifles.load() == true);
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.showLevel.load() == false);
        CHECK(!gSet.lootRifles.load() && !gSet.lootShotguns.load() && !gSet.lootSmgs.load()
            && !gSet.lootPistols.load() && !gSet.lootSnipers.load() && !gSet.lootOtherGuns.load());
        loadSettings(nlohmann::json::parse(R"({"settings":{"show_level":true,"loot_rifles":true,"loot_shotguns":false,"loot_smgs":true,"loot_pistols":false,"loot_snipers":true,"loot_other_guns":false}})"));
        CHECK(gSet.showLevel.load() == true && gSet.lootRifles.load() == true && !gSet.lootShotguns.load());
        CHECK(gSet.lootSmgs.load() == true && !gSet.lootPistols.load() && gSet.lootSnipers.load() && !gSet.lootOtherGuns.load());

        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-level-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            out << "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
        }
        resetSettingsDefaults();
        gSet.showLevel = false;
        gSet.lootSnipers = false;
        gSet.lootOtherGuns = false;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"].contains("show_level") && saved["settings"]["show_level"] == false);
        CHECK(saved["settings"].contains("loot_snipers") && saved["settings"]["loot_snipers"] == false);
        CHECK(saved["settings"].contains("loot_other_guns") && saved["settings"]["loot_other_guns"] == false);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.showLevel.load() == false && gSet.lootSnipers.load() == false && gSet.lootOtherGuns.load() == false);
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
    // 1.76: --info JSON carries level, driving and storm.
    {
        State st;
        Player p;
        p.name = "A";
        p.level = 42; p.hasLevel = true;
        p.driving = true; p.inStorm = true;
        st.players.push_back(p);
        const nlohmann::json j = nlohmann::json::parse(stateJson(st, "test"));
        CHECK(j["players"][0]["level"] == 42);
        CHECK(j["players"][0]["has_level"] == true);
        CHECK(j["players"][0]["driving"] == true);
        CHECK(j["players"][0]["in_storm"] == true);
    }
    // 1.77: FName decode helpers.
    {
        FNameParams p;
        CHECK(fnameIndexFromRaw(0) == 0);
        CHECK(fnameNumberFromRaw(0) == 0);
        const uint32_t idx = 0x1234;
        const uint32_t raw = fixture::fnameEncodeIndex(idx);
        CHECK(fnameIndexFromRaw(raw) == idx);
        const uint32_t num = 7;
        const uint32_t rawNum = fixture::fnameEncodeNumber(num);
        CHECK(fnameNumberFromRaw(rawNum) == num);
        const std::string text = "Tiered_Chest";
        const uint32_t len = static_cast<uint32_t>(text.size());
        const uint32_t hdr = (((len ^ 0x5Fu) & 0x3FFu) << 0);
        std::vector<uint8_t> entry(2 + len);
        entry[0] = static_cast<uint8_t>(hdr);
        entry[1] = static_cast<uint8_t>(hdr >> 8);
        const std::vector<uint8_t> chars = fixture::fnameEncodeChars(text, false);
        std::memcpy(entry.data() + 2, chars.data(), chars.size());
        std::string out;
        CHECK(fnameDecodeEntry(entry.data(), entry.size(), p, out));
        CHECK(out == text);
        const std::string wideText = "FortAthenaSupplyDrop";
        const uint32_t wlen = static_cast<uint32_t>(wideText.size());
        const uint32_t whdr = (((wlen ^ 0x5Fu) & 0x3FFu) << 0) | (1u << 15);
        std::vector<uint8_t> wentry(2 + wlen * 2);
        wentry[0] = static_cast<uint8_t>(whdr);
        wentry[1] = static_cast<uint8_t>(whdr >> 8);
        const std::vector<uint8_t> wchars = fixture::fnameEncodeChars(wideText, true);
        std::memcpy(wentry.data() + 2, wchars.data(), wchars.size());
        CHECK(fnameDecodeEntry(wentry.data(), wentry.size(), p, out));
        CHECK(out == wideText);
        const uint16_t nhdr = static_cast<uint16_t>((0x5Fu & 0x3FFu) << 0);
        CHECK(fnameEntryNumbered(nhdr, p));
        CHECK(!fnameEntryNumbered(static_cast<uint16_t>(hdr), p));
        CHECK(fnameEntryLen(static_cast<uint16_t>(hdr), p) == len);
        CHECK(!fnameEntryWide(static_cast<uint16_t>(hdr), p));
        CHECK(fnameEntryWide(static_cast<uint16_t>(whdr), p));
        CHECK(!fnameDecodeEntry(nullptr, 0, p, out));
        CHECK(!fnameDecodeEntry(entry.data(), 1, p, out));
        CHECK(!fnameDecodeChars(nullptr, 4, false, out));
        CHECK(!fnameDecodeChars(chars.data(), 0, false, out));
    }
    // 1.77: ammo type filters.
    {
        CHECK(lootAmmoClass("Ammo: Light Bullets") == LootAmmoClass::Light);
        CHECK(lootAmmoClass("Light Ammo") == LootAmmoClass::Light);
        CHECK(lootAmmoClass("Ammo: Medium Bullets") == LootAmmoClass::Medium);
        CHECK(lootAmmoClass("Medium Ammo") == LootAmmoClass::Medium);
        CHECK(lootAmmoClass("Ammo: Heavy Bullets") == LootAmmoClass::Heavy);
        CHECK(lootAmmoClass("Heavy Ammo") == LootAmmoClass::Heavy);
        CHECK(lootAmmoClass("Ammo: Shells") == LootAmmoClass::Shells);
        CHECK(lootAmmoClass("Shotgun Ammo") == LootAmmoClass::Shells);
        CHECK(lootAmmoClass("Ammo: Rockets") == LootAmmoClass::Rockets);
        CHECK(lootAmmoClass("Explosive Ammo") == LootAmmoClass::Rockets);
        CHECK(lootAmmoClass("Ammo: Grenades") == LootAmmoClass::Rockets);
        CHECK(lootAmmoClass("Ammo") == LootAmmoClass::Other);
        CHECK(lootAmmoClass("") == LootAmmoClass::Other);
        CHECK(lootAmmoClassVisible(LootAmmoClass::Light, true, false, false, false, false, false));
        CHECK(lootAmmoClassVisible(LootAmmoClass::Medium, false, true, false, false, false, false));
        CHECK(lootAmmoClassVisible(LootAmmoClass::Heavy, false, false, true, false, false, false));
        CHECK(lootAmmoClassVisible(LootAmmoClass::Shells, false, false, false, true, false, false));
        CHECK(lootAmmoClassVisible(LootAmmoClass::Rockets, false, false, false, false, true, false));
        CHECK(lootAmmoClassVisible(LootAmmoClass::Other, false, false, false, false, false, true));
        CHECK(!lootAmmoClassVisible(LootAmmoClass::Light, false, true, true, true, true, true));
        LootFilter f;
        CHECK(f.passes("Ammo: Shells", 1, 5.0));
        f.ammoShells = false;
        CHECK(!f.passes("Ammo: Shells", 1, 5.0));
        CHECK(f.passes("Ammo: Light Bullets", 1, 5.0));
        f.ammoLight = false;
        CHECK(!f.passes("Ammo: Light Bullets", 1, 5.0));
        CHECK(f.passes("Ammo: Medium Bullets", 1, 5.0));
        f.ammoMedium = false;
        CHECK(!f.passes("Ammo: Medium Bullets", 1, 5.0));
        CHECK(f.passes("Ammo: Heavy Bullets", 1, 5.0));
        f.ammoHeavy = false;
        CHECK(!f.passes("Ammo: Heavy Bullets", 1, 5.0));
        CHECK(f.passes("Ammo: Rockets", 1, 5.0));
        f.ammoRockets = false;
        CHECK(!f.passes("Ammo: Rockets", 1, 5.0));
        CHECK(f.passes("Ammo", 1, 5.0));
        f.ammoOther = false;
        CHECK(!f.passes("Ammo", 1, 5.0));
        CHECK(f.passes("Assault Rifle", 3, 5.0));
    }
    // 1.77: container class helpers and filter.
    {
        CHECK(isPickupClass("FortPickup"));
        CHECK(isPickupClass("FortPickupAthena"));
        CHECK(!isPickupClass("FortPickupEffect"));
        CHECK(!isPickupClass("FortPickupCapsuleComponent"));
        CHECK(isContainerClass("BuildingContainer"));
        CHECK(isContainerClass("Tiered_Chest"));
        CHECK(isContainerClass("Tiered_Ammo"));
        CHECK(isContainerClass("SupplyLlama"));
        CHECK(isSupplyDropClass("FortAthenaSupplyDrop"));
        CHECK(isVehicleClass("Valet_BasicCar_C"));
        CHECK(isVehicleClass("FortAthenaVehicle"));
        CHECK(isVehicleClass("MeatballVehicle"));
        CHECK(!isVehicleClass("FortPlayerPawnAthena"));
        std::string label;
        CHECK(containerKindFromClass("Tiered_Chest", "", label) == ContainerKind::Chest && label == "Chest");
        CHECK(containerKindFromClass("Tiered_Ammo", "", label) == ContainerKind::AmmoBox && label == "Ammo Box");
        CHECK(containerKindFromClass("SupplyLlama", "", label) == ContainerKind::Llama && label == "Llama");
        CHECK(containerKindFromClass("BuildingContainer", "Ammo Box", label) == ContainerKind::AmmoBox && label == "Ammo Box");
        CHECK(containerKindFromClass("BuildingContainer", "Chest", label) == ContainerKind::Chest && label == "Chest");
        CHECK(containerKindFromClass("BuildingContainer", "", label) == ContainerKind::Generic && label == "Container");
        CHECK(vehicleLabelFromClass("Valet_BasicCar_C") == "Car");
        CHECK(vehicleLabelFromClass("Motorboat_C") == "Boat");
        CHECK(vehicleLabelFromClass("Biplane_C") == "Plane");
        CHECK(vehicleLabelFromClass("FortAthenaVehicle") == "Vehicle");
        ContainerFilter cf;
        CHECK(cf.passes(ContainerKind::Chest, 10.0));
        CHECK(cf.passes(ContainerKind::AmmoBox, 10.0));
        CHECK(cf.passes(ContainerKind::Llama, 10.0));
        CHECK(cf.passes(ContainerKind::SupplyDrop, 10.0));
        CHECK(cf.passes(ContainerKind::Vehicle, 10.0));
        CHECK(!cf.passes(ContainerKind::Chest, 250.0));
        cf.chests = false;
        CHECK(!cf.passes(ContainerKind::Chest, 10.0));
        CHECK(cf.passes(ContainerKind::AmmoBox, 10.0));
        cf.ammo = false; cf.llamas = false; cf.supply = false; cf.vehicles = false;
        CHECK(!cf.passes(ContainerKind::AmmoBox, 10.0));
        CHECK(!cf.passes(ContainerKind::Llama, 10.0));
        CHECK(!cf.passes(ContainerKind::SupplyDrop, 10.0));
        CHECK(!cf.passes(ContainerKind::Vehicle, 10.0));
        cf.maxDistance = 0.f; cf.chests = true;
        CHECK(cf.passes(ContainerKind::Chest, 999.0));
    }
    // 1.77: spectator list text.
    {
        std::vector<Spectator> list;
        CHECK(spectatorListText(list).empty());
        list.push_back({ "Alice", "Windows", true });
        CHECK(spectatorListText(list) == "Alice (PC)");
        list.push_back({ "Bob", "PS5", true });
        CHECK(spectatorListText(list) == "Alice (PC), Bob (PS)");
        list.push_back({ "Cara", "", false });
        list.push_back({ "Dan", "XboxSeriesX", true });
        CHECK(spectatorListText(list, 2) == "Alice (PC), Bob (PS) +2");
        CHECK(spectatorListText(list, 3).find("Cara") != std::string::npos);
        CHECK(spectatorListText(list, 0) == "Alice (PC) +3");
    }
    // 1.77: redeploy and jetpack flags.
    {
        CHECK(playerStateText(false, false, false, false, false, true, false, false, true, false) == "redeploy");
        CHECK(playerStateText(false, false, false, false, false, true, false, false, false, true) == "jetpack");
        CHECK(playerStateText(false, false, false, false, false, true, true, true, true, true)
            == "driving \u00b7 storm \u00b7 redeploy \u00b7 jetpack");
        CHECK(playerStateText(true, true, true, true, true, false, true, true, true, true).empty());
    }
    // 1.77: new settings round-trip, defaults and save to offsets.json.
    {
        resetSettingsDefaults();
        CHECK(!gSet.containerEsp.load());
        CHECK(gSet.containerChests.load() && gSet.containerAmmo.load() && gSet.containerLlamas.load()
            && gSet.containerSupply.load() && gSet.containerVehicles.load());
        CHECK(gSet.containerRange.load() == 200.f);
        CHECK(gSet.containerDistance.load());
        CHECK(!gSet.radarContainers.load());
        CHECK(gSet.lootAmmoLight.load() && gSet.lootAmmoMedium.load() && gSet.lootAmmoHeavy.load()
            && gSet.lootAmmoShells.load() && gSet.lootAmmoRockets.load() && gSet.lootAmmoOther.load());
        gSet.containerEsp = true;
        gSet.containerChests = false;
        gSet.containerAmmo = false;
        gSet.containerLlamas = false;
        gSet.containerSupply = false;
        gSet.containerVehicles = false;
        gSet.containerRange = 123.f;
        gSet.containerDistance = false;
        gSet.radarContainers = true;
        gSet.lootAmmoLight = false;
        gSet.lootAmmoMedium = false;
        gSet.lootAmmoHeavy = false;
        gSet.lootAmmoShells = false;
        gSet.lootAmmoRockets = false;
        gSet.lootAmmoOther = false;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"].contains("container_esp") && parsed["settings"]["container_esp"] == true);
        CHECK(parsed["settings"].contains("container_chests") && parsed["settings"]["container_chests"] == false);
        CHECK(parsed["settings"].contains("container_ammo") && parsed["settings"]["container_ammo"] == false);
        CHECK(parsed["settings"].contains("container_llamas") && parsed["settings"]["container_llamas"] == false);
        CHECK(parsed["settings"].contains("container_supply") && parsed["settings"]["container_supply"] == false);
        CHECK(parsed["settings"].contains("container_vehicles") && parsed["settings"]["container_vehicles"] == false);
        CHECK(parsed["settings"].contains("container_range") && parsed["settings"]["container_range"] == 123.f);
        CHECK(parsed["settings"].contains("container_distance") && parsed["settings"]["container_distance"] == false);
        CHECK(parsed["settings"].contains("radar_containers") && parsed["settings"]["radar_containers"] == true);
        CHECK(parsed["settings"].contains("loot_ammo_light") && parsed["settings"]["loot_ammo_light"] == false);
        CHECK(parsed["settings"].contains("loot_ammo_medium") && parsed["settings"]["loot_ammo_medium"] == false);
        CHECK(parsed["settings"].contains("loot_ammo_heavy") && parsed["settings"]["loot_ammo_heavy"] == false);
        CHECK(parsed["settings"].contains("loot_ammo_shells") && parsed["settings"]["loot_ammo_shells"] == false);
        CHECK(parsed["settings"].contains("loot_ammo_rockets") && parsed["settings"]["loot_ammo_rockets"] == false);
        CHECK(parsed["settings"].contains("loot_ammo_other") && parsed["settings"]["loot_ammo_other"] == false);
        resetSettingsDefaults();
        CHECK(!gSet.containerEsp.load() && gSet.containerChests.load() && gSet.lootAmmoLight.load());
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.containerEsp.load() == true && !gSet.containerChests.load() && !gSet.lootAmmoLight.load());
        CHECK(gSet.containerRange.load() == 123.f && gSet.radarContainers.load() == true);
        loadSettings(nlohmann::json::parse(R"({"settings":{"container_esp":false,"container_chests":true,"loot_ammo_shells":false,"radar_containers":true}})"));
        CHECK(!gSet.containerEsp.load() && gSet.containerChests.load() && !gSet.lootAmmoShells.load() && gSet.radarContainers.load());
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-container-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            out << "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
        }
        resetSettingsDefaults();
        gSet.containerEsp = true;
        gSet.containerVehicles = false;
        gSet.lootAmmoRockets = false;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"].contains("container_esp") && saved["settings"]["container_esp"] == true);
        CHECK(saved["settings"].contains("container_vehicles") && saved["settings"]["container_vehicles"] == false);
        CHECK(saved["settings"].contains("loot_ammo_rockets") && saved["settings"]["loot_ammo_rockets"] == false);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.containerEsp.load() == true && !gSet.containerVehicles.load() && !gSet.lootAmmoRockets.load());
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
    // 1.77: --info JSON carries spectators, containers, redeploy and jetpack.
    {
        State st;
        Player p;
        p.name = "A";
        p.redeploy = true; p.jetpack = true;
        st.players.push_back(p);
        st.spectators.push_back({ "Watcher", "Windows", true });
        st.containers.push_back({ 0x1, ContainerKind::Chest, "Chest", { 1, 2, 3 }, 4.0, 4 });
        const nlohmann::json j = nlohmann::json::parse(stateJson(st, "test"));
        CHECK(j["players"][0]["redeploy"] == true);
        CHECK(j["players"][0]["jetpack"] == true);
        CHECK(j["spectators"].size() == 1);
        CHECK(j["spectators"][0]["name"] == "Watcher");
        CHECK(j["spectators"][0]["platform"] == "Windows");
        CHECK(j["spectators"][0]["has_platform"] == true);
        CHECK(j["containers"] == 1);
    }
}

static void testRound21_78()
{
    using namespace nf;
    using namespace app;
    // 1.78: per-weapon aim profiles.
    {
        CHECK(aimProfileIndex("Assault_Rifle") == 0);
        CHECK(aimProfileIndex("Pump_Shotgun") == 1);
        CHECK(aimProfileIndex("SMG") == 2);
        CHECK(aimProfileIndex("Pistol") == 3);
        CHECK(aimProfileIndex("Sniper_Rifle") == 4);
        CHECK(aimProfileIndex("") == 5);
        CHECK(aimProfileIndex("Rocket_Launcher") == 5);
        const AimTuning off = resolveAimTuning(false, 0, 140.f, 8.f, 0, true, 55.f, 3.f, 2);
        CHECK(off.fov == 140.f && off.smooth == 8.f && off.hitbox == 0 && off.prediction);
        const AimTuning on = resolveAimTuning(true, 4, 140.f, 8.f, 0, true, 55.f, 3.f, 2);
        CHECK(on.fov == 55.f && on.smooth == 3.f && on.hitbox == 2 && on.prediction);
        const AimTuning bad = resolveAimTuning(true, 1, 140.f, 8.f, 0, false, -1.f, 99.f, 9);
        CHECK(bad.fov == 140.f && bad.smooth == 8.f && bad.hitbox == 0 && !bad.prediction);
        const AimTuning badIdx = resolveAimTuning(true, 9, 140.f, 8.f, 0, true, 55.f, 3.f, 2);
        CHECK(badIdx.fov == 140.f && badIdx.smooth == 8.f && badIdx.hitbox == 0);
    }
    // 1.78: projectile lead and bullet drop.
    {
        const Vec3 p{ 0.0, 0.0, 0.0 };
        const Vec3 v{ 100.0, 0.0, 0.0 };
        const Vec3 lead = projectileLead(p, v, 100.0, 60000.f, 3.5f);
        CHECK_NEAR(lead.x, 100.0 * (10000.0 / 60000.0), 1e-6);
        CHECK_NEAR(lead.y, 0.0, 1e-9);
        CHECK_NEAR(lead.z, 0.5 * 3.5 * 980.0 * (10000.0 / 60000.0) * (10000.0 / 60000.0), 1e-4);
        const Vec3 flat = projectileLead(p, v, 100.0, 60000.f, 0.f);
        CHECK_NEAR(flat.z, 0.0, 1e-9);
        const Vec3 noSpeed = projectileLead(p, v, 100.0, 0.f, 3.5f);
        CHECK(noSpeed.x == 0.0 && noSpeed.y == 0.0 && noSpeed.z == 0.0);
        const Vec3 capped = projectileLead(p, v, 100000.0, 1.f, 0.f);
        CHECK_NEAR(capped.x, 200.0, 1e-6); // time capped at 2 s
    }
    // 1.78: radar corner placement and grid span.
    {
        const RadarCenter bl = radarCenter(1920.f, 1080.f, 85.f, 0);
        CHECK(bl.x == 109.f && bl.y == 1080.f - 24.f - 85.f);
        const RadarCenter br = radarCenter(1920.f, 1080.f, 85.f, 1);
        CHECK(br.x == 1920.f - 24.f - 85.f && br.y == 1080.f - 24.f - 85.f);
        const RadarCenter tl = radarCenter(1920.f, 1080.f, 85.f, 2);
        CHECK(tl.x == 109.f && tl.y == 109.f);
        const RadarCenter tr = radarCenter(1920.f, 1080.f, 85.f, 3);
        CHECK(tr.x == 1920.f - 24.f - 85.f && tr.y == 109.f);
        CHECK_NEAR(radarGridSpan(0.f), 1.f, 1e-6);
        CHECK_NEAR(radarGridSpan(0.5f), 0.8660254f, 1e-5f);
        CHECK(radarGridSpan(1.f) == 0.f && radarGridSpan(-1.f) == 0.f);
    }
    // 1.78: new container kinds and filter.
    {
        std::string label;
        CHECK(containerKindFromClass("ABuildingProp_VendingMachine_C", "", label) == ContainerKind::Vending && label == "Vending");
        CHECK(containerKindFromClass("ABuildingGameplayActorCampFire_C", "", label) == ContainerKind::Campfire && label == "Campfire");
        CHECK(containerKindFromClass("ABuildingGameplayActorNitroBarrel_C", "", label) == ContainerKind::NitroBarrel && label == "Nitro Barrel");
        CHECK(containerKindFromClass("AFortAscenderZipline_C", "", label) == ContainerKind::Zipline && label == "Zipline");
        CHECK(isContainerClass("ABuildingProp_VendingMachine_C"));
        CHECK(isContainerClass("ABuildingGameplayActorCampFire_C"));
        CHECK(isContainerClass("ABuildingGameplayActorNitroBarrel_C"));
        CHECK(isContainerClass("AFortAscenderZipline_C"));
        ContainerFilter f;
        CHECK(f.passes(ContainerKind::Vending, 10.0) && f.passes(ContainerKind::Campfire, 10.0));
        CHECK(f.passes(ContainerKind::NitroBarrel, 10.0) && f.passes(ContainerKind::Zipline, 10.0));
        f.vending = false; f.campfires = false; f.barrels = false; f.ziplines = false;
        CHECK(!f.passes(ContainerKind::Vending, 10.0) && !f.passes(ContainerKind::Campfire, 10.0));
        CHECK(!f.passes(ContainerKind::NitroBarrel, 10.0) && !f.passes(ContainerKind::Zipline, 10.0));
        CHECK(f.passes(ContainerKind::Chest, 10.0));
    }
    // 1.78: talking and reboot flags.
    {
        CHECK(playerStateText(false, false, false, false, false, true, false, false, false, false, true, false) == "talking");
        CHECK(playerStateText(false, false, false, false, false, true, false, false, false, false, false, true) == "reboot");
        CHECK(playerStateText(false, false, false, false, false, true, false, false, false, false, true, true)
            == "talking \u00b7 reboot");
        CHECK(playerStateText(false, false, false, false, false, false, false, false, false, false, true, true).empty());
    }
    // 1.78: new settings defaults, round-trip and save.
    {
        resetSettingsDefaults();
        CHECK(!gSet.aimWeaponProfiles.load() && !gSet.aimProjectile.load());
        for (int i = 0; i < 6; ++i) {
            CHECK(gSet.aimProfiles[i].fov.load() == 140.f);
            CHECK(gSet.aimProfiles[i].smooth.load() == 8.f);
            CHECK(gSet.aimProfiles[i].hitbox.load() == 0);
        }
        CHECK(!gSet.triggerScopedOnly.load() && !gSet.triggerHeadOnly.load() && gSet.triggerNeverWhileLmb.load());
        CHECK(gSet.containerVending.load() && gSet.containerCampfires.load()
            && gSet.containerBarrels.load() && gSet.containerZiplines.load());
        CHECK(!gSet.radarGrid.load() && gSet.radarCorner.load() == 0);
        gSet.aimWeaponProfiles = true;
        gSet.aimProjectile = true;
        gSet.aimProfiles[2].fov = 222.f;
        gSet.aimProfiles[2].smooth = 5.5f;
        gSet.aimProfiles[2].hitbox = 2;
        gSet.triggerScopedOnly = true;
        gSet.triggerHeadOnly = true;
        gSet.triggerNeverWhileLmb = false;
        gSet.containerVending = false;
        gSet.containerCampfires = false;
        gSet.containerBarrels = false;
        gSet.containerZiplines = false;
        gSet.radarGrid = true;
        gSet.radarCorner = 3;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["aim_weapon_profiles"] == true);
        CHECK(parsed["settings"]["aim_projectile"] == true);
        CHECK(parsed["settings"]["aim_profile_2_fov"] == 222.f);
        CHECK(parsed["settings"]["aim_profile_2_smooth"] == 5.5f);
        CHECK(parsed["settings"]["aim_profile_2_hitbox"] == 2);
        CHECK(parsed["settings"]["trigger_scoped_only"] == true);
        CHECK(parsed["settings"]["trigger_head_only"] == true);
        CHECK(parsed["settings"]["trigger_never_lmb"] == false);
        CHECK(parsed["settings"]["container_vending"] == false);
        CHECK(parsed["settings"]["container_campfires"] == false);
        CHECK(parsed["settings"]["container_barrels"] == false);
        CHECK(parsed["settings"]["container_ziplines"] == false);
        CHECK(parsed["settings"]["radar_grid"] == true);
        CHECK(parsed["settings"]["radar_corner"] == 3);
        resetSettingsDefaults();
        CHECK(!gSet.aimWeaponProfiles.load() && gSet.aimProfiles[2].fov.load() == 140.f);
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.aimWeaponProfiles.load() && gSet.aimProjectile.load());
        CHECK(gSet.aimProfiles[2].fov.load() == 222.f && gSet.aimProfiles[2].smooth.load() == 5.5f);
        CHECK(gSet.aimProfiles[2].hitbox.load() == 2);
        CHECK(gSet.triggerScopedOnly.load() && gSet.triggerHeadOnly.load() && !gSet.triggerNeverWhileLmb.load());
        CHECK(!gSet.containerVending.load() && !gSet.containerCampfires.load());
        CHECK(!gSet.containerBarrels.load() && !gSet.containerZiplines.load());
        CHECK(gSet.radarGrid.load() && gSet.radarCorner.load() == 3);
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-178-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            out << "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
        }
        resetSettingsDefaults();
        gSet.aimWeaponProfiles = true;
        gSet.aimProfiles[4].fov = 333.f;
        gSet.radarCorner = 2;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["aim_weapon_profiles"] == true);
        CHECK(saved["settings"]["aim_profile_4_fov"] == 333.f);
        CHECK(saved["settings"]["radar_corner"] == 2);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.aimWeaponProfiles.load() && gSet.aimProfiles[4].fov.load() == 333.f);
        CHECK(gSet.radarCorner.load() == 2);
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
    // 1.78: --info JSON carries talking, reboot and projectile fields.
    {
        State st;
        Player p;
        p.name = "A";
        p.talking = true; p.rebooting = true;
        p.hasProjectile = true; p.projectileSpeed = 60000.f; p.projectileGravity = 3.5f;
        st.players.push_back(p);
        const nlohmann::json j = nlohmann::json::parse(stateJson(st, "test"));
        CHECK(j["players"][0]["talking"] == true);
        CHECK(j["players"][0]["rebooting"] == true);
        CHECK(j["players"][0]["has_projectile"] == true);
        CHECK(j["players"][0]["projectile_speed"] == 60000.f);
        CHECK(j["players"][0]["projectile_gravity"] == 3.5f);
    }
}

static void testRound22_79()
{
    using namespace nf;
    using namespace app;
    // 1.79: aim deadzone and max speed.
    {
        CHECK(!aimDeadzoneBlock(0.f, 0.f, 0.f));
        CHECK(!aimDeadzoneBlock(0.f, 0.f, -5.f));
        CHECK(aimDeadzoneBlock(3.f, 4.f, 6.f));
        CHECK(!aimDeadzoneBlock(3.f, 4.f, 5.f));
        CHECK(!aimDeadzoneBlock(10.f, 0.f, 6.f));
        float dx = 100.f, dy = -100.f;
        clampAimStep(dx, dy, 60.f);
        CHECK(dx == 60.f && dy == -60.f);
        dx = 10.f; dy = -20.f; clampAimStep(dx, dy, 60.f);
        CHECK(dx == 10.f && dy == -20.f);
        dx = 100.f; dy = 100.f; clampAimStep(dx, dy, 0.f);
        CHECK(dx == 100.f && dy == 100.f);
    }
    // 1.79: trigger distance and shotgun-only.
    {
        CHECK(effectiveTriggerMaxDistance(0.f, 400.f) == 400.f);
        CHECK(effectiveTriggerMaxDistance(150.f, 400.f) == 150.f);
        CHECK(effectiveTriggerMaxDistance(-1.f, 400.f) == 400.f);
        CHECK(triggerWeaponAllowed(false, "Assault_Rifle"));
        CHECK(triggerWeaponAllowed(true, "Pump_Shotgun"));
        CHECK(triggerWeaponAllowed(true, "Tac_Shotgun"));
        CHECK(!triggerWeaponAllowed(true, "Assault_Rifle"));
        CHECK(!triggerWeaponAllowed(true, ""));
    }
    // 1.79: battle mode and compass bar.
    {
        CHECK(!battleModeActive(false, true, 10.0, 60.f));
        CHECK(battleModeActive(true, true, 100.0, 60.f));
        CHECK(battleModeActive(true, false, 30.0, 60.f));
        CHECK(!battleModeActive(true, false, 80.0, 60.f));
        CHECK(!battleModeActive(true, false, -1.0, 60.f));
        CHECK(!battleModeActive(true, false, 30.0, 0.f));
        CHECK_NEAR(compassBarOffset(0.f, 0.f, 100.f, 120.f), 0.f, 1e-6f);
        CHECK_NEAR(compassBarOffset(30.f, 0.f, 100.f, 120.f), 50.f, 1e-6f);
        CHECK_NEAR(compassBarOffset(330.f, 0.f, 100.f, 120.f), -50.f, 1e-6f);
        CHECK(compassBarOffset(90.f, 0.f, 100.f, 120.f) > 1.0e8f);
        CHECK_NEAR(compassBarOffset(0.f, 350.f, 100.f, 120.f), 100.f * (10.f / 60.f), 1e-5f);
        CHECK(compassBarOffset(0.f, 0.f, 0.f, 120.f) > 1.0e8f);
        CHECK(compassHeading(0.f) == 0);
        CHECK(compassHeading(90.f) == 90);
        CHECK(compassHeading(-10.f) == 350);
        CHECK(compassHeading(450.f) == 90);
        CHECK(compassHeading(359.6f) == 0);
        CHECK(compassHeading(std::numeric_limits<float>::quiet_NaN()) == 0);
    }
    // 1.79: new settings defaults, round-trip and save.
    {
        resetSettingsDefaults();
        CHECK(gSet.aimKey2.load() == 0);
        CHECK(gSet.aimDeadzone.load() == 0.f && !gSet.deadzoneCircle.load());
        CHECK(gSet.aimMaxSpeed.load() == 60.f && !gSet.fovFill.load());
        CHECK(!gSet.triggerShotgunOnly.load() && gSet.triggerMaxDistance.load() == 0.f);
        CHECK(!gSet.battleMode.load() && gSet.battleModeRange.load() == 60.f);
        CHECK(!gSet.compassBar.load());
        gSet.aimKey2 = 0x45;
        gSet.aimDeadzone = 12.f;
        gSet.deadzoneCircle = true;
        gSet.aimMaxSpeed = 90.f;
        gSet.fovFill = true;
        gSet.triggerShotgunOnly = true;
        gSet.triggerMaxDistance = 150.f;
        gSet.battleMode = true;
        gSet.battleModeRange = 80.f;
        gSet.compassBar = true;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["aim_key_2"] == 0x45);
        CHECK(parsed["settings"]["aim_deadzone"] == 12.f);
        CHECK(parsed["settings"]["deadzone_circle"] == true);
        CHECK(parsed["settings"]["aim_max_speed"] == 90.f);
        CHECK(parsed["settings"]["fov_fill"] == true);
        CHECK(parsed["settings"]["trigger_shotgun_only"] == true);
        CHECK(parsed["settings"]["trigger_max_distance"] == 150.f);
        CHECK(parsed["settings"]["battle_mode"] == true);
        CHECK(parsed["settings"]["battle_mode_range"] == 80.f);
        CHECK(parsed["settings"]["compass_bar"] == true);
        resetSettingsDefaults();
        CHECK(gSet.aimKey2.load() == 0 && gSet.aimDeadzone.load() == 0.f);
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.aimKey2.load() == 0x45 && gSet.aimDeadzone.load() == 12.f);
        CHECK(gSet.deadzoneCircle.load() && gSet.aimMaxSpeed.load() == 90.f && gSet.fovFill.load());
        CHECK(gSet.triggerShotgunOnly.load() && gSet.triggerMaxDistance.load() == 150.f);
        CHECK(gSet.battleMode.load() && gSet.battleModeRange.load() == 80.f && gSet.compassBar.load());
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-179-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            out << "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
        }
        resetSettingsDefaults();
        gSet.aimKey2 = 0x46;
        gSet.aimDeadzone = 9.f;
        gSet.battleMode = true;
        gSet.compassBar = true;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["aim_key_2"] == 0x46);
        CHECK(saved["settings"]["aim_deadzone"] == 9.f);
        CHECK(saved["settings"]["battle_mode"] == true);
        CHECK(saved["settings"]["compass_bar"] == true);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.aimKey2.load() == 0x46 && gSet.aimDeadzone.load() == 9.f);
        CHECK(gSet.battleMode.load() && gSet.compassBar.load());
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
}

static void testRound23_80()
{
    using namespace nf;
    using namespace app;
    // 1.80: loot buckets for throwables, consumables and traps.
    {
        CHECK(lootCategory("Grenade") == LootCategory::Throwable);
        CHECK(lootCategory("Shockwave Grenade") == LootCategory::Throwable);
        CHECK(lootCategory("Boogie Bomb") == LootCategory::Throwable);
        CHECK(lootCategory("Stink Bomb") == LootCategory::Throwable);
        CHECK(lootCategory("Grenade Launcher") == LootCategory::Weapon);
        CHECK(lootCategory("Rocket Launcher") == LootCategory::Weapon);
        CHECK(lootCategory("Ammo: Grenades") == LootCategory::Ammo);
        CHECK(lootCategory("Fish") == LootCategory::Consumable);
        CHECK(lootCategory("Banana") == LootCategory::Consumable);
        CHECK(lootCategory("Meat") == LootCategory::Consumable);
        CHECK(lootCategory("Launch Pad") == LootCategory::Trap);
        CHECK(lootCategory("Damage Trap") == LootCategory::Trap);
        CHECK(lootCategory("Shield Bubble") == LootCategory::Trap);
        CHECK(lootCategory("Mini Shield") == LootCategory::Heal);
        CHECK(lootCategoryVisible(LootCategory::Throwable, false, false, false, false, false, true, false, false));
        CHECK(!lootCategoryVisible(LootCategory::Throwable, true, true, true, true, true, false, true, true));
        CHECK(lootCategoryVisible(LootCategory::Consumable, false, false, false, false, false, false, true, false));
        CHECK(!lootCategoryVisible(LootCategory::Consumable, true, true, true, true, true, true, false, true));
        CHECK(lootCategoryVisible(LootCategory::Trap, false, false, false, false, false, false, false, true));
        CHECK(!lootCategoryVisible(LootCategory::Trap, true, true, true, true, true, true, true, false));
        LootFilter f;
        f.throwables = false;
        CHECK(!f.passes("Grenade", 0, 10.0));
        CHECK(!f.passes("Shockwave Grenade", 0, 10.0));
        CHECK(f.passes("Assault Rifle", 0, 10.0));
        f.throwables = true;
        f.consumables = false;
        CHECK(!f.passes("Fish", 0, 10.0));
        CHECK(f.passes("Wood", 0, 10.0));
        f.consumables = true;
        f.traps = false;
        CHECK(!f.passes("Launch Pad", 0, 10.0));
        CHECK(f.passes("Shield Potion", 0, 10.0));
    }
    // 1.80: smart heals split health, shield and both items.
    {
        CHECK(healItemKind("Med Kit") == HealKind::Health);
        CHECK(healItemKind("Bandage") == HealKind::Health);
        CHECK(healItemKind("Shield Potion") == HealKind::Shield);
        CHECK(healItemKind("Mini Shield") == HealKind::Shield);
        CHECK(healItemKind("Slurp Juice") == HealKind::Both);
        CHECK(healItemKind("Chug Jug") == HealKind::Both);
        CHECK(healItemKind("Chug Splash") == HealKind::Both);
        CHECK(healItemKind("") == HealKind::None);
        CHECK(smartHealVisible("Med Kit", 50.f, 100.f, 75.f, 75.f));
        CHECK(!smartHealVisible("Med Kit", 80.f, 20.f, 75.f, 75.f));
        CHECK(smartHealVisible("Shield Potion", 80.f, 50.f, 75.f, 75.f));
        CHECK(!smartHealVisible("Shield Potion", 50.f, 80.f, 75.f, 75.f));
        CHECK(smartHealVisible("Slurp Juice", 50.f, 100.f, 75.f, 75.f));
        CHECK(smartHealVisible("Slurp Juice", 100.f, 50.f, 75.f, 75.f));
        CHECK(!smartHealVisible("Slurp Juice", 100.f, 100.f, 75.f, 75.f));
        CHECK(smartHealVisible("Med Kit", std::nanf(""), 100.f, 75.f, 75.f));
        LootFilter f;
        f.smartHeals = true;
        f.haveVitals = true;
        f.selfHealth = 60.f;
        f.selfShield = 100.f;
        f.smartHealthThreshold = 75.f;
        f.smartShieldThreshold = 75.f;
        CHECK(f.passes("Med Kit", 0, 10.0));
        CHECK(!f.passes("Shield Potion", 0, 10.0));
        CHECK(f.passes("Slurp Juice", 0, 10.0));
        f.selfHealth = 100.f;
        f.selfShield = 100.f;
        CHECK(!f.passes("Med Kit", 0, 10.0));
        CHECK(!f.passes("Shield Potion", 0, 10.0));
        CHECK(!f.passes("Slurp Juice", 0, 10.0));
        CHECK(f.passes("Grenade", 0, 10.0));
        f.smartHeals = false;
        CHECK(f.passes("Med Kit", 0, 10.0));
        f.haveVitals = false;
        f.smartHeals = true;
        CHECK(f.passes("Med Kit", 0, 10.0));
    }
    // 1.80: hide loot on ADS and team ID on the info line.
    {
        CHECK(!adsHideActive(false, true));
        CHECK(!adsHideActive(true, false));
        CHECK(adsHideActive(true, true));
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true,
            24, true, false, true, 42, true, true, 3, true, true)
            == "Lv 42 \u00b7 PC \u00b7 7 kills \u00b7 Team 3 \u00b7 Assault Rifle 24");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true,
            24, true, false, true, 42, true, true, 3, true, false)
            == "Lv 42 \u00b7 PC \u00b7 7 kills \u00b7 Assault Rifle 24");
        CHECK(playerInfoText("Windows", true, 7, true, "Assault_Rifle", true, true, true, true,
            24, true, false, true, 42, true, true, 3, false, true)
            == "Lv 42 \u00b7 PC \u00b7 7 kills \u00b7 Assault Rifle 24");
    }
    // 1.80: new settings defaults, round-trip and save.
    {
        resetSettingsDefaults();
        CHECK(gSet.lootThrowables.load() && gSet.lootConsumables.load() && gSet.lootTraps.load());
        CHECK(!gSet.smartHeals.load() && gSet.smartHealthThreshold.load() == 75
            && gSet.smartShieldThreshold.load() == 75);
        CHECK(!gSet.lootAdsHide.load() && !gSet.showTeam.load());
        gSet.lootThrowables = false;
        gSet.lootConsumables = false;
        gSet.lootTraps = false;
        gSet.smartHeals = true;
        gSet.smartHealthThreshold = 60;
        gSet.smartShieldThreshold = 40;
        gSet.lootAdsHide = true;
        gSet.showTeam = true;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["loot_throwables"] == false);
        CHECK(parsed["settings"]["loot_consumables"] == false);
        CHECK(parsed["settings"]["loot_traps"] == false);
        CHECK(parsed["settings"]["smart_heals"] == true);
        CHECK(parsed["settings"]["smart_health_threshold"] == 60);
        CHECK(parsed["settings"]["smart_shield_threshold"] == 40);
        CHECK(parsed["settings"]["loot_ads_hide"] == true);
        CHECK(parsed["settings"]["show_team"] == true);
        resetSettingsDefaults();
        CHECK(gSet.lootThrowables.load() && gSet.lootConsumables.load() && gSet.lootTraps.load());
        CHECK(!gSet.smartHeals.load() && !gSet.lootAdsHide.load() && !gSet.showTeam.load());
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(!gSet.lootThrowables.load() && !gSet.lootConsumables.load() && !gSet.lootTraps.load());
        CHECK(gSet.smartHeals.load() && gSet.smartHealthThreshold.load() == 60
            && gSet.smartShieldThreshold.load() == 40);
        CHECK(gSet.lootAdsHide.load() && gSet.showTeam.load());
        loadSettings(nlohmann::json::parse(R"({"settings":{"loot_throwables":true,"loot_consumables":false,"loot_traps":false,"smart_heals":false,"smart_health_threshold":999,"smart_shield_threshold":-5,"loot_ads_hide":false,"show_team":false}})"));
        CHECK(gSet.lootThrowables.load() && !gSet.lootConsumables.load() && !gSet.lootTraps.load());
        CHECK(!gSet.smartHeals.load() && gSet.smartHealthThreshold.load() == 100
            && gSet.smartShieldThreshold.load() == 0);
        CHECK(!gSet.lootAdsHide.load() && !gSet.showTeam.load());
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-180-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            out << "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
        }
        resetSettingsDefaults();
        gSet.lootThrowables = false;
        gSet.smartHeals = true;
        gSet.smartHealthThreshold = 55;
        gSet.lootAdsHide = true;
        gSet.showTeam = true;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["loot_throwables"] == false);
        CHECK(saved["settings"]["smart_heals"] == true);
        CHECK(saved["settings"]["smart_health_threshold"] == 55);
        CHECK(saved["settings"]["loot_ads_hide"] == true);
        CHECK(saved["settings"]["show_team"] == true);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(!gSet.lootThrowables.load() && gSet.smartHeals.load()
            && gSet.smartHealthThreshold.load() == 55);
        CHECK(gSet.lootAdsHide.load() && gSet.showTeam.load());
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
}

static void testRound24_81()
{
    using namespace nf;
    using namespace app;
    // 1.81: health numbers on the info line.
    {
        CHECK(playerVitalsText(true, 75.f, true, 50.f) == "75 HP \u00b7 50 SH");
        CHECK(playerVitalsText(true, 75.f, true, 50.f, false).empty());
        CHECK(playerVitalsText(true, 100.f, false, 0.f) == "100 HP");
        CHECK(playerVitalsText(false, 0.f, true, 0.f) == "0 SH");
        CHECK(playerVitalsText(false, 0.f, false, 0.f).empty());
        CHECK(playerVitalsText(true, 74.6f, false, 0.f) == "75 HP");
        CHECK(playerVitalsText(true, -5.f, false, 0.f) == "0 HP");
        CHECK(playerVitalsText(true, 1200.f, false, 0.f) == "999 HP");
        CHECK(playerVitalsText(true, std::nanf(""), false, 0.f) == "0 HP");
    }
    // 1.81: loot FOV screen circle check.
    {
        CHECK(lootInFov(100.f, 100.f, 100.f, 100.f, 50.f, true));
        CHECK(lootInFov(150.f, 100.f, 100.f, 100.f, 50.f, true));
        CHECK(!lootInFov(151.f, 100.f, 100.f, 100.f, 50.f, true));
        CHECK(lootInFov(500.f, 500.f, 100.f, 100.f, 50.f, false));
        CHECK(lootInFov(500.f, 500.f, 100.f, 100.f, 0.f, true));
        CHECK(lootInFov(std::nanf(""), 100.f, 100.f, 100.f, 50.f, true));
    }
    // 1.81: target line and off-screen arrow radius.
    {
        const TargetLine line = targetLineTo(10.f, 20.f, 30.f, 40.f, true, true);
        CHECK(line.visible);
        CHECK(line.x0 == 10.f && line.y0 == 20.f && line.x1 == 30.f && line.y1 == 40.f);
        CHECK(!targetLineTo(10.f, 20.f, 30.f, 40.f, false, true).visible);
        CHECK(!targetLineTo(10.f, 20.f, 30.f, 40.f, true, false).visible);
        CHECK(!targetLineTo(std::nanf(""), 20.f, 30.f, 40.f, true, true).visible);
        CHECK(fovArrowRadiusFor(0.f, 180.f) == 180.f);
        CHECK(fovArrowRadiusFor(0.f, 30.f) == 140.f);
        CHECK(fovArrowRadiusFor(0.f, std::nanf("")) == 140.f);
        CHECK(fovArrowRadiusFor(250.f, 180.f) == 250.f);
        CHECK(fovArrowRadiusFor(-5.f, 180.f) == 180.f);
    }
    // 1.81: new settings defaults, round-trip, clamp and save.
    {
        resetSettingsDefaults();
        CHECK(!gSet.lootFov.load() && gSet.lootFovRadius.load() == 300.f && gSet.lootFovCircle.load());
        CHECK(!gSet.lootDotMode.load() && gSet.lootDotSize.load() == 3.f);
        CHECK(!gSet.targetLine.load() && !gSet.showVitalsText.load());
        CHECK(gSet.fovArrowRadius.load() == 0.f && gSet.fovArrowSize.load() == 7.f
            && !gSet.fovArrowDistance.load());
        gSet.lootFov = true;
        gSet.lootFovRadius = 420.f;
        gSet.lootFovCircle = false;
        gSet.lootDotMode = true;
        gSet.lootDotSize = 5.f;
        gSet.targetLine = true;
        gSet.showVitalsText = true;
        gSet.fovArrowRadius = 240.f;
        gSet.fovArrowSize = 10.f;
        gSet.fovArrowDistance = true;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["loot_fov"] == true);
        CHECK(parsed["settings"]["loot_fov_radius"] == 420.f);
        CHECK(parsed["settings"]["loot_fov_circle"] == false);
        CHECK(parsed["settings"]["loot_dot_mode"] == true);
        CHECK(parsed["settings"]["loot_dot_size"] == 5.f);
        CHECK(parsed["settings"]["target_line"] == true);
        CHECK(parsed["settings"]["show_vitals_text"] == true);
        CHECK(parsed["settings"]["fov_arrow_radius"] == 240.f);
        CHECK(parsed["settings"]["fov_arrow_size"] == 10.f);
        CHECK(parsed["settings"]["fov_arrow_distance"] == true);
        resetSettingsDefaults();
        CHECK(!gSet.lootFov.load() && !gSet.targetLine.load() && !gSet.showVitalsText.load());
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.lootFov.load() && gSet.lootFovRadius.load() == 420.f && !gSet.lootFovCircle.load());
        CHECK(gSet.lootDotMode.load() && gSet.lootDotSize.load() == 5.f);
        CHECK(gSet.targetLine.load() && gSet.showVitalsText.load());
        CHECK(gSet.fovArrowRadius.load() == 240.f && gSet.fovArrowSize.load() == 10.f
            && gSet.fovArrowDistance.load());
        loadSettings(nlohmann::json::parse(R"({"settings":{"loot_fov_radius":9999,"loot_dot_size":1,"fov_arrow_radius":999,"fov_arrow_size":1}})"));
        CHECK(gSet.lootFovRadius.load() == 900.f && gSet.lootDotSize.load() == 2.f);
        CHECK(gSet.fovArrowRadius.load() == 600.f && gSet.fovArrowSize.load() == 4.f);
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-181-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            out << "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
        }
        resetSettingsDefaults();
        gSet.lootFov = true;
        gSet.lootFovRadius = 350.f;
        gSet.targetLine = true;
        gSet.showVitalsText = true;
        gSet.fovArrowSize = 12.f;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["loot_fov"] == true);
        CHECK(saved["settings"]["loot_fov_radius"] == 350.f);
        CHECK(saved["settings"]["target_line"] == true);
        CHECK(saved["settings"]["show_vitals_text"] == true);
        CHECK(saved["settings"]["fov_arrow_size"] == 12.f);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.lootFov.load() && gSet.lootFovRadius.load() == 350.f);
        CHECK(gSet.targetLine.load() && gSet.showVitalsText.load() && gSet.fovArrowSize.load() == 12.f);
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
}

static void testRound25_82()
{
    using namespace nf;
    using namespace app;
    // 1.82: radar blip scale and backdrop opacity helpers.
    {
        CHECK(radarBlipScale(100) == 1.f);
        CHECK(radarBlipScale(50) == 0.5f);
        CHECK(radarBlipScale(200) == 2.f);
        CHECK(radarBlipScale(0) == 0.5f);
        CHECK(radarBlipScale(-20) == 0.5f);
        CHECK(radarBlipScale(300) == 2.f);
        CHECK(radarBackdropAlpha(178, 100) == 178);
        CHECK(radarBackdropAlpha(178, 50) == 89);
        CHECK(radarBackdropAlpha(178, 30) == 53);
        CHECK(radarBackdropAlpha(178, 0) == 53);
        CHECK(radarBackdropAlpha(178, 200) == 178);
        CHECK(radarBackdropAlpha(70, 50) == 35);
        CHECK(radarBackdropAlpha(0, 100) == 0);
        CHECK(radarBackdropAlpha(255, 50) == 128);
        CHECK(radarBackdropAlpha(300, 100) == 255);
        CHECK(radarBackdropAlpha(-10, 100) == 0);
    }
    // 1.82: box thickness clamp and bad input fallback.
    {
        CHECK(boxThicknessClamp(1.8f) == 1.8f);
        CHECK(boxThicknessClamp(0.2f) == 1.f);
        CHECK(boxThicknessClamp(9.f) == 4.f);
        CHECK(boxThicknessClamp(std::nanf("")) == 1.8f);
        CHECK(boxThicknessClamp(std::numeric_limits<float>::infinity()) == 1.8f);
    }
    // 1.82: new settings defaults, round-trip, clamp and save.
    {
        resetSettingsDefaults();
        CHECK(gSet.boxThickness.load() == 1.8f);
        CHECK(!gSet.radarDistance.load() && gSet.radarBlipPct.load() == 100 && gSet.radarOpacity.load() == 100);
        gSet.boxThickness = 2.5f;
        gSet.radarDistance = true;
        gSet.radarBlipPct = 150;
        gSet.radarOpacity = 70;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["box_thickness"] == 2.5f);
        CHECK(parsed["settings"]["radar_distance"] == true);
        CHECK(parsed["settings"]["radar_blip_pct"] == 150);
        CHECK(parsed["settings"]["radar_opacity"] == 70);
        resetSettingsDefaults();
        CHECK(!gSet.radarDistance.load());
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.boxThickness.load() == 2.5f);
        CHECK(gSet.radarDistance.load() && gSet.radarBlipPct.load() == 150 && gSet.radarOpacity.load() == 70);
        loadSettings(nlohmann::json::parse(R"({"settings":{"box_thickness":99,"radar_blip_pct":10,"radar_opacity":5}})"));
        CHECK(gSet.boxThickness.load() == 4.f && gSet.radarBlipPct.load() == 50 && gSet.radarOpacity.load() == 30);
        loadSettings(nlohmann::json::parse(R"({"settings":{"box_thickness":0.1,"radar_blip_pct":999,"radar_opacity":999}})"));
        CHECK(gSet.boxThickness.load() == 1.f && gSet.radarBlipPct.load() == 200 && gSet.radarOpacity.load() == 100);
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-182-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            const std::string init = "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
            out.write(init.data(), static_cast<std::streamsize>(init.size()));
        }
        resetSettingsDefaults();
        gSet.boxThickness = 3.f;
        gSet.radarDistance = true;
        gSet.radarBlipPct = 180;
        gSet.radarOpacity = 60;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["box_thickness"] == 3.f);
        CHECK(saved["settings"]["radar_distance"] == true);
        CHECK(saved["settings"]["radar_blip_pct"] == 180);
        CHECK(saved["settings"]["radar_opacity"] == 60);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.boxThickness.load() == 3.f && gSet.radarDistance.load());
        CHECK(gSet.radarBlipPct.load() == 180 && gSet.radarOpacity.load() == 60);
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
}

static void testRound26_83()
{
    using namespace nf;
    using namespace app;
    // 1.83: snapline endpoints and head marker helpers.
    {
        CHECK(snaplineEndCount() == 3);
        CHECK(std::string(snaplineEndName(0)) == "Feet");
        CHECK(std::string(snaplineEndName(1)) == "Middle");
        CHECK(std::string(snaplineEndName(2)) == "Head");
        CHECK(std::string(snaplineEndName(7)) == "Feet");
        CHECK(snaplineEndValid(0) && snaplineEndValid(1) && snaplineEndValid(2));
        CHECK(!snaplineEndValid(-1) && !snaplineEndValid(3));
        CHECK(headMarkerStyleCount() == 7);
        CHECK(std::string(headMarkerStyleName(0)) == "Dot");
        CHECK(std::string(headMarkerStyleName(1)) == "Circle");
        CHECK(std::string(headMarkerStyleName(2)) == "Cross");
        CHECK(std::string(headMarkerStyleName(3)) == "Box");
        CHECK(std::string(headMarkerStyleName(4)) == "Diamond");
        CHECK(std::string(headMarkerStyleName(5)) == "Triangle");
        CHECK(std::string(headMarkerStyleName(6)) == "X");
        CHECK(std::string(headMarkerStyleName(9)) == "Dot");
        CHECK(headMarkerStyleValid(0) && headMarkerStyleValid(3) && headMarkerStyleValid(6));
        CHECK(!headMarkerStyleValid(-1) && !headMarkerStyleValid(7));
        CHECK(headMarkerSizeClamp(3.4f) == 3.4f);
        CHECK(headMarkerSizeClamp(0.5f) == 2.f);
        CHECK(headMarkerSizeClamp(20.f) == 8.f);
        CHECK(headMarkerSizeClamp(std::nanf("")) == 3.4f);
        CHECK(vitalsBarSegmentCount(100.f) == 4);
        CHECK(vitalsBarSegmentCount(24.f) == 4);
        CHECK(vitalsBarSegmentCount(23.9f) == 1);
        CHECK(vitalsBarSegmentCount(std::nanf("")) == 1);
    }
    // 1.83: new settings defaults, round-trip, clamp and save.
    {
        resetSettingsDefaults();
        CHECK(gSet.headShape.load() == 0 && gSet.headSize.load() == 3.4f);
        CHECK(!gSet.vitalsSegmented.load() && !gSet.vitalsRight.load());
        CHECK(gSet.snaplineEnd.load() == 0 && !gSet.snaplineVisibleOnly.load());
        CHECK(!gSet.radarBearing.load() && !gSet.radarBlipOutline.load());
        gSet.headShape = 2;
        gSet.headSize = 5.5f;
        gSet.vitalsSegmented = true;
        gSet.vitalsRight = true;
        gSet.snaplineStyle = 3;
        gSet.snaplineEnd = 2;
        gSet.snaplineVisibleOnly = true;
        gSet.radarBearing = true;
        gSet.radarBlipOutline = true;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["head_shape"] == 2);
        CHECK(parsed["settings"]["head_size"] == 5.5f);
        CHECK(parsed["settings"]["vitals_segmented"] == true);
        CHECK(parsed["settings"]["vitals_right"] == true);
        CHECK(parsed["settings"]["snapline_style"] == 3);
        CHECK(parsed["settings"]["snapline_end"] == 2);
        CHECK(parsed["settings"]["snapline_visible_only"] == true);
        CHECK(parsed["settings"]["radar_bearing"] == true);
        CHECK(parsed["settings"]["radar_blip_outline"] == true);
        resetSettingsDefaults();
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.headShape.load() == 2 && gSet.headSize.load() == 5.5f);
        CHECK(gSet.vitalsSegmented.load() && gSet.vitalsRight.load());
        CHECK(gSet.snaplineStyle.load() == 3 && gSet.snaplineEnd.load() == 2 && gSet.snaplineVisibleOnly.load());
        CHECK(gSet.radarBearing.load() && gSet.radarBlipOutline.load());
        loadSettings(nlohmann::json::parse(R"({"settings":{"head_shape":9,"head_size":99,"snapline_style":9,"snapline_end":9}})"));
        CHECK(gSet.headShape.load() == 6 && gSet.headSize.load() == 8.f); // 1.88: all 7 shapes
        CHECK(gSet.snaplineStyle.load() == 3 && gSet.snaplineEnd.load() == 2);
        loadSettings(nlohmann::json::parse(R"({"settings":{"head_shape":-5,"head_size":0.2,"snapline_style":3,"snapline_end":-2}})"));
        CHECK(gSet.headShape.load() == 0 && gSet.headSize.load() == 2.f);
        CHECK(gSet.snaplineStyle.load() == 3 && gSet.snaplineEnd.load() == 0);
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-183-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            const std::string init = "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
            out.write(init.data(), static_cast<std::streamsize>(init.size()));
        }
        resetSettingsDefaults();
        gSet.headShape = 3;
        gSet.headSize = 6.f;
        gSet.vitalsSegmented = true;
        gSet.vitalsRight = true;
        gSet.snaplineStyle = 3;
        gSet.snaplineEnd = 1;
        gSet.snaplineVisibleOnly = true;
        gSet.radarBearing = true;
        gSet.radarBlipOutline = true;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["head_shape"] == 3 && saved["settings"]["head_size"] == 6.f);
        CHECK(saved["settings"]["vitals_segmented"] == true && saved["settings"]["vitals_right"] == true);
        CHECK(saved["settings"]["snapline_style"] == 3 && saved["settings"]["snapline_end"] == 1);
        CHECK(saved["settings"]["snapline_visible_only"] == true);
        CHECK(saved["settings"]["radar_bearing"] == true && saved["settings"]["radar_blip_outline"] == true);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.headShape.load() == 3 && gSet.headSize.load() == 6.f);
        CHECK(gSet.vitalsSegmented.load() && gSet.vitalsRight.load());
        CHECK(gSet.snaplineStyle.load() == 3 && gSet.snaplineEnd.load() == 1 && gSet.snaplineVisibleOnly.load());
        CHECK(gSet.radarBearing.load() && gSet.radarBlipOutline.load());
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
}

static void testRound27_84()
{
    using namespace nf;
    using namespace app;
    // 1.84: box shapes, near emphasis and arrow style helpers.
    {
        CHECK(boxShapeStyleCount() == 8);
        CHECK(std::string(boxShapeStyleName(0)) == "Full (2D)");
        CHECK(std::string(boxShapeStyleName(1)) == "Corners (2D)");
        CHECK(std::string(boxShapeStyleName(2)) == "Filled (2D)");
        CHECK(std::string(boxShapeStyleName(3)) == "3D box");
        CHECK(std::string(boxShapeStyleName(4)) == "Circle");
        CHECK(std::string(boxShapeStyleName(5)) == "Diamond");
        CHECK(std::string(boxShapeStyleName(6)) == "Capsule");
        CHECK(std::string(boxShapeStyleName(7)) == "Hexagon");
        CHECK(std::string(boxShapeStyleName(99)) == "Full (2D)");
        CHECK(boxShapeStyleValid(0) && boxShapeStyleValid(4) && boxShapeStyleValid(7));
        CHECK(!boxShapeStyleValid(-1) && !boxShapeStyleValid(8));
        CHECK(boxOutlinePointCount(0) == 0 && boxOutlinePointCount(3) == 0);
        CHECK(boxOutlinePointCount(4) == 28 && boxOutlinePointCount(5) == 4);
        CHECK(boxOutlinePointCount(6) == 24 && boxOutlinePointCount(7) == 6);
        float x = 0.f, y = 0.f;
        CHECK(boxOutlinePoint(4, 0.f, 0.f, 100.f, 200.f, 0, x, y));
        CHECK_NEAR(x, 50.f, 0.02f);
        CHECK_NEAR(y, 0.f, 0.02f);
        CHECK(boxOutlinePoint(5, 0.f, 0.f, 100.f, 200.f, 1, x, y));
        CHECK(x == 100.f && y == 100.f);
        CHECK(boxOutlinePoint(6, 0.f, 0.f, 100.f, 200.f, 0, x, y));
        CHECK_NEAR(x, 0.f, 0.01f);
        CHECK_NEAR(y, 50.f, 0.01f);
        CHECK(boxOutlinePoint(6, 0.f, 0.f, 100.f, 200.f, 12, x, y));
        CHECK_NEAR(x, 100.f, 0.01f);
        CHECK_NEAR(y, 150.f, 0.01f);
        CHECK(boxOutlinePoint(7, 0.f, 0.f, 100.f, 200.f, 0, x, y));
        CHECK(x == 50.f && y == 0.f);
        CHECK(boxOutlinePoint(7, 0.f, 0.f, 100.f, 200.f, 3, x, y));
        CHECK(x == 50.f && y == 200.f);
        CHECK(!boxOutlinePoint(0, 0.f, 0.f, 100.f, 200.f, 0, x, y));
        CHECK(!boxOutlinePoint(4, 0.f, 0.f, 100.f, 200.f, -1, x, y));
        CHECK(!boxOutlinePoint(4, 0.f, 0.f, 100.f, 200.f, 28, x, y));
        for (int style = 4; style != 8; ++style) {
            const int n = boxOutlinePointCount(style);
            for (int i = 0; i != n; ++i) {
                CHECK(boxOutlinePoint(style, 0.f, 0.f, 100.f, 200.f, i, x, y));
                CHECK(x >= -0.01f && std::max(-0.01f, std::min(100.01f, x)) == x);
                CHECK(y >= -0.01f && std::max(-0.01f, std::min(200.01f, y)) == y);
            }
        }
    }
    {
        CHECK(nearEmphasisBonus(10.0, false, 75.f) == 0.f);
        CHECK(nearEmphasisBonus(10.0, true, 75.f) == 0.6f);
        CHECK(nearEmphasisBonus(75.0, true, 75.f) == 0.6f);
        CHECK(nearEmphasisBonus(75.1, true, 75.f) == 0.f);
        CHECK(nearEmphasisBonus(-1.0, true, 75.f) == 0.f);
        CHECK(nearEmphasisBonus(std::nan(""), true, 75.f) == 0.f);
        CHECK(nearEmphasisBonus(10.0, true, 0.f) == 0.f);
        CHECK(nearEmphasisWidthScale(10.0, true, 75.f) == 1.25f);
        CHECK(nearEmphasisWidthScale(100.0, true, 75.f) == 1.f);
        CHECK(nearEmphasisWidthScale(10.0, false, 75.f) == 1.f);
    }
    {
        CHECK(fovArrowStyleCount() == 3);
        CHECK(std::string(fovArrowStyleName(0)) == "Triangle");
        CHECK(std::string(fovArrowStyleName(1)) == "Chevron");
        CHECK(std::string(fovArrowStyleName(2)) == "Outline");
        CHECK(std::string(fovArrowStyleName(9)) == "Triangle");
        CHECK(fovArrowStyleValid(0) && fovArrowStyleValid(2));
        CHECK(!fovArrowStyleValid(-1) && !fovArrowStyleValid(3));
    }
    // 1.84: new settings defaults, round-trip, clamp and save.
    {
        resetSettingsDefaults();
        CHECK(gSet.boxStyle.load() == 0);
        CHECK(!gSet.nearEmphasis.load() && gSet.nearRange.load() == 75.f);
        CHECK(gSet.fovArrowStyle.load() == 0);
        gSet.boxStyle = 7;
        gSet.nearEmphasis = true;
        gSet.nearRange = 42.f;
        gSet.fovArrowStyle = 2;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["box_style"] == 7);
        CHECK(parsed["settings"]["near_emphasis"] == true);
        CHECK(parsed["settings"]["near_range"] == 42.f);
        CHECK(parsed["settings"]["fov_arrow_style"] == 2);
        resetSettingsDefaults();
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.boxStyle.load() == 7 && gSet.nearEmphasis.load() && gSet.nearRange.load() == 42.f);
        CHECK(gSet.fovArrowStyle.load() == 2);
        loadSettings(nlohmann::json::parse(R"({"settings":{"box_style":99,"near_range":1,"fov_arrow_style":9}})"));
        CHECK(gSet.boxStyle.load() == 7 && gSet.nearRange.load() == 20.f && gSet.fovArrowStyle.load() == 2);
        loadSettings(nlohmann::json::parse(R"({"settings":{"box_style":-3,"near_range":999,"fov_arrow_style":-2}})"));
        CHECK(gSet.boxStyle.load() == 0 && gSet.nearRange.load() == 150.f && gSet.fovArrowStyle.load() == 0);
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-184-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            const std::string init = "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
            out.write(init.data(), static_cast<std::streamsize>(init.size()));
        }
        resetSettingsDefaults();
        gSet.boxStyle = 6;
        gSet.nearEmphasis = true;
        gSet.nearRange = 55.f;
        gSet.fovArrowStyle = 1;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["box_style"] == 6);
        CHECK(saved["settings"]["near_emphasis"] == true);
        CHECK(saved["settings"]["near_range"] == 55.f);
        CHECK(saved["settings"]["fov_arrow_style"] == 1);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.boxStyle.load() == 6 && gSet.nearEmphasis.load());
        CHECK(gSet.nearRange.load() == 55.f && gSet.fovArrowStyle.load() == 1);
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
}

static void testRound28_85()
{
    using namespace nf;
    using namespace app;
    // 1.85: aim hitbox, priority, skeleton and radar helpers.
    {
        CHECK(aimHitboxCount() == 5);
        CHECK(std::string(aimHitboxName(0)) == "Head");
        CHECK(std::string(aimHitboxName(1)) == "Neck");
        CHECK(std::string(aimHitboxName(2)) == "Chest");
        CHECK(std::string(aimHitboxName(3)) == "Pelvis");
        CHECK(std::string(aimHitboxName(4)) == "Closest bone");
        CHECK(std::string(aimHitboxName(9)) == "Head");
        CHECK(aimHitboxValid(0) && aimHitboxValid(4));
        CHECK(!aimHitboxValid(-1) && !aimHitboxValid(5));
        CHECK(aimPriorityCount() == 4);
        CHECK(std::string(aimPriorityName(0)) == "Crosshair");
        CHECK(std::string(aimPriorityName(1)) == "Physical");
        CHECK(std::string(aimPriorityName(2)) == "Visible first");
        CHECK(std::string(aimPriorityName(3)) == "Low health");
        CHECK(std::string(aimPriorityName(9)) == "Crosshair");
        CHECK(aimPriorityValid(0) && aimPriorityValid(3));
        CHECK(!aimPriorityValid(-1) && !aimPriorityValid(4));
        CHECK(aimPriorityScore(100.f, 10.f, true, AimPriority::LowHealth, 0.25f) == 350.f);
        CHECK(aimPriorityScore(100.f, 10.f, true, AimPriority::LowHealth, 1.f) == 1100.f);
        CHECK(aimPriorityScore(100.f, 10.f, true, AimPriority::LowHealth, 2.f) == 1100.f);
        CHECK(aimPriorityScore(100.f, 10.f, true, AimPriority::LowHealth, -1.f) == 1100.f);
        CHECK(aimPriorityScore(100.f, 10.f, true, AimPriority::LowHealth, std::nanf("")) == 1100.f);
    }
    {
        CHECK(skeletonStyleCount() == 3);
        CHECK(std::string(skeletonStyleName(0)) == "Lines");
        CHECK(std::string(skeletonStyleName(1)) == "Joints");
        CHECK(std::string(skeletonStyleName(2)) == "Both");
        CHECK(std::string(skeletonStyleName(9)) == "Lines");
        CHECK(skeletonStyleValid(0) && skeletonStyleValid(2));
        CHECK(!skeletonStyleValid(-1) && !skeletonStyleValid(3));
        CHECK(skeletonRangeAllows(10.0, 0.f));
        CHECK(skeletonRangeAllows(10.0, 20.f));
        CHECK(skeletonRangeAllows(20.0, 20.f));
        CHECK(!skeletonRangeAllows(20.1, 20.f));
        CHECK(!skeletonRangeAllows(-1.0, 20.f));
        CHECK(!skeletonRangeAllows(std::nan(""), 20.f));
        CHECK(skeletonRangeAllows(10.0, -5.f));
        CHECK(skeletonRangeAllows(10.0, std::nanf("")));
    }
    {
        CHECK(radarBlipStyleCount() == 3);
        CHECK(std::string(radarBlipStyleName(0)) == "Dots");
        CHECK(std::string(radarBlipStyleName(1)) == "Arrows");
        CHECK(std::string(radarBlipStyleName(2)) == "Both");
        CHECK(std::string(radarBlipStyleName(9)) == "Dots");
        CHECK(radarBlipStyleValid(0) && radarBlipStyleValid(2));
        CHECK(!radarBlipStyleValid(-1) && !radarBlipStyleValid(3));
        CHECK(radarBlipAlpha(false, 100.0, 100.f) == 1.f);
        CHECK_NEAR(radarBlipAlpha(true, 30.0, 100.f), 1.f, 1e-6f);
        CHECK_NEAR(radarBlipAlpha(true, 100.0, 100.f), 0.35f, 1e-6f);
        CHECK_NEAR(radarBlipAlpha(true, 80.0, 100.f), 1.f - 0.65f * (1.f - 0.25f), 1e-4f);
        CHECK_NEAR(radarBlipAlpha(true, 200.0, 100.f), 0.35f, 1e-6f);
    }
    // 1.85: new settings defaults, round-trip, clamp and save.
    {
        resetSettingsDefaults();
        CHECK(gSet.aimHitbox.load() == 0 && gSet.aimPriority.load() == 0);
        CHECK(gSet.skeletonStyle.load() == 2 && gSet.skeletonRange.load() == 0.f);
        CHECK(gSet.radarBlipStyle.load() == 0 && !gSet.radarFade.load());
        gSet.aimHitbox = 4;
        gSet.aimPriority = 3;
        gSet.skeletonStyle = 1;
        gSet.skeletonRange = 120.f;
        gSet.radarBlipStyle = 2;
        gSet.radarFade = true;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["aim_hitbox"] == 4);
        CHECK(parsed["settings"]["aim_priority"] == 3);
        CHECK(parsed["settings"]["skeleton_style"] == 1);
        CHECK(parsed["settings"]["skeleton_range"] == 120.f);
        CHECK(parsed["settings"]["radar_blip_style"] == 2);
        CHECK(parsed["settings"]["radar_fade"] == true);
        resetSettingsDefaults();
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.aimHitbox.load() == 4 && gSet.aimPriority.load() == 3);
        CHECK(gSet.skeletonStyle.load() == 1 && gSet.skeletonRange.load() == 120.f);
        CHECK(gSet.radarBlipStyle.load() == 2 && gSet.radarFade.load());
        loadSettings(nlohmann::json::parse(R"({"settings":{"aim_hitbox":99,"aim_priority":99,"skeleton_style":99,"skeleton_range":999,"radar_blip_style":99}})"));
        CHECK(gSet.aimHitbox.load() == 4 && gSet.aimPriority.load() == 3);
        CHECK(gSet.skeletonStyle.load() == 2 && gSet.skeletonRange.load() == 500.f);
        CHECK(gSet.radarBlipStyle.load() == 2);
        loadSettings(nlohmann::json::parse(R"({"settings":{"aim_hitbox":-5,"aim_priority":-2,"skeleton_style":-1,"skeleton_range":-10,"radar_blip_style":-1}})"));
        CHECK(gSet.aimHitbox.load() == 0 && gSet.aimPriority.load() == 0);
        CHECK(gSet.skeletonStyle.load() == 0 && gSet.skeletonRange.load() == 0.f);
        CHECK(gSet.radarBlipStyle.load() == 0);
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-185-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            const std::string init = "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
            out.write(init.data(), static_cast<std::streamsize>(init.size()));
        }
        resetSettingsDefaults();
        gSet.aimHitbox = 3;
        gSet.aimPriority = 3;
        gSet.skeletonStyle = 0;
        gSet.skeletonRange = 80.f;
        gSet.radarBlipStyle = 1;
        gSet.radarFade = true;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["aim_hitbox"] == 3 && saved["settings"]["aim_priority"] == 3);
        CHECK(saved["settings"]["skeleton_style"] == 0 && saved["settings"]["skeleton_range"] == 80.f);
        CHECK(saved["settings"]["radar_blip_style"] == 1 && saved["settings"]["radar_fade"] == true);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.aimHitbox.load() == 3 && gSet.aimPriority.load() == 3);
        CHECK(gSet.skeletonStyle.load() == 0 && gSet.skeletonRange.load() == 80.f);
        CHECK(gSet.radarBlipStyle.load() == 1 && gSet.radarFade.load());
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
}

static void testRound29_86()
{
    using namespace nf;
    using namespace app;
    // 1.86: distance units, FOV circle styles, key 2 hitbox, trigger cooldown and radar display helpers.
    {
        CHECK(distanceUnitCount() == 2);
        CHECK(std::string(distanceUnitName(0)) == "Metres");
        CHECK(std::string(distanceUnitName(1)) == "Feet");
        CHECK(std::string(distanceUnitName(9)) == "Metres");
        CHECK(distanceUnitValid(0) && distanceUnitValid(1));
        CHECK(!distanceUnitValid(-1) && !distanceUnitValid(2));
        CHECK(std::string(distanceUnitSuffix(0)) == "m");
        CHECK(std::string(distanceUnitSuffix(1)) == "ft");
        CHECK_NEAR(distanceUnitValue(10.0, 0), 10.0, 1e-9);
        CHECK_NEAR(distanceUnitValue(10.0, 1), 32.80839895, 1e-6);
        CHECK(distanceUnitValue(-5.0, 0) == 0.0);
        CHECK(distanceUnitValue(std::nan(""), 0) == 0.0);
        CHECK(distanceLabel(42.4, 0) == "42 m");
        CHECK(distanceLabel(42.4, 1) == "139 ft");
        CHECK(distanceLabel(42.4, 0, true) == "42m");
        CHECK(distanceLabel(42.4, 1, true) == "139ft");
        CHECK(targetBadge("Bob", 27.4, true, 1) == "locked  Bob  90 ft");
        CHECK(lootLabel("BP_AssaultRifle", 22, 42.4, true, 1) == "AssaultRifle  139 ft");
        CHECK(hudStripText(true, 7, 42.0, true, 60.f, "nf", 0.f, 1).find("nearest 138 ft") != std::string::npos);
        CHECK(hudNarrowText(true, 7, 42.0, true, 60.f, 0.f, 1).find("138 ft") != std::string::npos);
    }
    {
        CHECK(fovCircleStyleCount() == 4);
        CHECK(std::string(fovCircleStyleName(0)) == "Solid");
        CHECK(std::string(fovCircleStyleName(1)) == "Dashed");
        CHECK(std::string(fovCircleStyleName(2)) == "Gradient");
        CHECK(std::string(fovCircleStyleName(3)) == "RGB rotating");
        CHECK(std::string(fovCircleStyleName(9)) == "Solid");
        CHECK(fovCircleStyleValid(0) && fovCircleStyleValid(3));
        CHECK(!fovCircleStyleValid(-1) && !fovCircleStyleValid(4));
        CHECK(aimKey2HitboxCount() == 6);
        CHECK(std::string(aimKey2HitboxName(0)) == "Same as main");
        CHECK(std::string(aimKey2HitboxName(1)) == "Head");
        CHECK(std::string(aimKey2HitboxName(2)) == "Neck");
        CHECK(std::string(aimKey2HitboxName(3)) == "Chest");
        CHECK(std::string(aimKey2HitboxName(4)) == "Pelvis");
        CHECK(std::string(aimKey2HitboxName(5)) == "Closest bone");
        CHECK(std::string(aimKey2HitboxName(9)) == "Same as main");
        CHECK(aimKey2HitboxValid(0) && aimKey2HitboxValid(5));
        CHECK(!aimKey2HitboxValid(-1) && !aimKey2HitboxValid(6));
        CHECK(triggerCooldownClamp(-5) == 0);
        CHECK(triggerCooldownClamp(0) == 0);
        CHECK(triggerCooldownClamp(60) == 60);
        CHECK(triggerCooldownClamp(1000) == 1000);
        CHECK(triggerCooldownClamp(5000) == 1000);
        CHECK(radarConeLengthScale(0) == 0.25f);
        CHECK(radarConeLengthScale(25) == 0.25f);
        CHECK(radarConeLengthScale(75) == 0.75f);
        CHECK(radarConeLengthScale(100) == 1.f);
        CHECK(radarConeLengthScale(200) == 1.f);
    }
    // 1.86: new settings defaults, round-trip, clamp and save.
    {
        resetSettingsDefaults();
        CHECK(gSet.distanceUnit.load() == 0);
        CHECK(gSet.aimKey2Hitbox.load() == 0);
        CHECK(gSet.triggerCooldownMs.load() == 60);
        CHECK(gSet.fovCircleStyle.load() == 0);
        CHECK(gSet.radarConeLength.load() == 100 && gSet.radarRings.load() && !gSet.radarBorderOnly.load());
        gSet.distanceUnit = 1;
        gSet.aimKey2Hitbox = 5;
        gSet.triggerCooldownMs = 250;
        gSet.fovCircleStyle = 3;
        gSet.radarConeLength = 60;
        gSet.radarRings = false;
        gSet.radarBorderOnly = true;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["distance_unit"] == 1);
        CHECK(parsed["settings"]["aim_key2_hitbox"] == 5);
        CHECK(parsed["settings"]["trigger_cooldown_ms"] == 250);
        CHECK(parsed["settings"]["fov_circle_style"] == 3);
        CHECK(parsed["settings"]["radar_cone_length"] == 60);
        CHECK(parsed["settings"]["radar_rings"] == false);
        CHECK(parsed["settings"]["radar_border_only"] == true);
        resetSettingsDefaults();
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.distanceUnit.load() == 1 && gSet.aimKey2Hitbox.load() == 5);
        CHECK(gSet.triggerCooldownMs.load() == 250 && gSet.fovCircleStyle.load() == 3);
        CHECK(gSet.radarConeLength.load() == 60 && !gSet.radarRings.load() && gSet.radarBorderOnly.load());
        loadSettings(nlohmann::json::parse(R"({"settings":{"distance_unit":9,"aim_key2_hitbox":99,"trigger_cooldown_ms":9999,"fov_circle_style":99,"radar_cone_length":999}})"));
        CHECK(gSet.distanceUnit.load() == 1 && gSet.aimKey2Hitbox.load() == 5);
        CHECK(gSet.triggerCooldownMs.load() == 1000 && gSet.fovCircleStyle.load() == 3);
        CHECK(gSet.radarConeLength.load() == 100);
        loadSettings(nlohmann::json::parse(R"({"settings":{"distance_unit":-2,"aim_key2_hitbox":-1,"trigger_cooldown_ms":-5,"fov_circle_style":-1,"radar_cone_length":1}})"));
        CHECK(gSet.distanceUnit.load() == 0 && gSet.aimKey2Hitbox.load() == 0);
        CHECK(gSet.triggerCooldownMs.load() == 0 && gSet.fovCircleStyle.load() == 0);
        CHECK(gSet.radarConeLength.load() == 25);
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-186-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            const std::string init = "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
            out.write(init.data(), static_cast<std::streamsize>(init.size()));
        }
        resetSettingsDefaults();
        gSet.distanceUnit = 1;
        gSet.aimKey2Hitbox = 4;
        gSet.triggerCooldownMs = 180;
        gSet.fovCircleStyle = 2;
        gSet.radarConeLength = 80;
        gSet.radarRings = false;
        gSet.radarBorderOnly = true;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["distance_unit"] == 1 && saved["settings"]["aim_key2_hitbox"] == 4);
        CHECK(saved["settings"]["trigger_cooldown_ms"] == 180 && saved["settings"]["fov_circle_style"] == 2);
        CHECK(saved["settings"]["radar_cone_length"] == 80);
        CHECK(saved["settings"]["radar_rings"] == false && saved["settings"]["radar_border_only"] == true);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.distanceUnit.load() == 1 && gSet.aimKey2Hitbox.load() == 4);
        CHECK(gSet.triggerCooldownMs.load() == 180 && gSet.fovCircleStyle.load() == 2);
        CHECK(gSet.radarConeLength.load() == 80 && !gSet.radarRings.load() && gSet.radarBorderOnly.load());
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
}

static void testRound30_87()
{
    using namespace nf;
    using namespace app;
    // 1.87: crosshair dot and outline, hit marker styles and size.
    {
        CHECK(!crosshairDotVisible(0, true));   // dot style already has a centre dot
        CHECK(!crosshairDotVisible(1, false));
        CHECK(crosshairDotVisible(1, true));
        CHECK(crosshairDotVisible(2, true));
        CHECK(crosshairDotVisible(3, true));
        CHECK(crosshairDotVisible(99, true));
        CHECK_NEAR(crosshairOutlineWidth(2.f), 4.f, 1e-4f);
        CHECK_NEAR(crosshairOutlineWidth(1.f), 3.f, 1e-4f);
        CHECK_NEAR(crosshairOutlineWidth(8.f), 10.f, 1e-4f);
        CHECK_NEAR(crosshairOutlineWidth(20.f), 10.f, 1e-4f);
        CHECK_NEAR(crosshairOutlineWidth(0.f), 2.f, 1e-4f);
        CHECK_NEAR(crosshairOutlineWidth(std::numeric_limits<float>::quiet_NaN()), 4.f, 1e-4f);
        CHECK(hitMarkerStyleCount() == 4);
        CHECK(std::string(hitMarkerStyleName(0)) == "X");
        CHECK(std::string(hitMarkerStyleName(1)) == "Cross");
        CHECK(std::string(hitMarkerStyleName(2)) == "Circle");
        CHECK(std::string(hitMarkerStyleName(3)) == "Diamond");
        CHECK(std::string(hitMarkerStyleName(99)) == "X");
        CHECK_NEAR(hitMarkerRadius(7.f), 7.f, 1e-4f);
        CHECK_NEAR(hitMarkerRadius(1.f), 4.f, 1e-4f);
        CHECK_NEAR(hitMarkerRadius(40.f), 16.f, 1e-4f);
        CHECK_NEAR(hitMarkerRadius(std::numeric_limits<float>::quiet_NaN()), 7.f, 1e-4f);
        HitMarkerSeg segs[4];
        CHECK(hitMarkerSegments(2, 7.f, 2.5f, segs) == 0); // circle uses an arc
        CHECK(hitMarkerSegments(0, 7.f, 2.5f, segs) == 4); // X
        CHECK_NEAR(segs[0].x1, -2.5f, 1e-4f);
        CHECK_NEAR(segs[0].y1, -2.5f, 1e-4f);
        CHECK_NEAR(segs[0].x2, -9.5f, 1e-4f);
        CHECK_NEAR(segs[0].y2, -9.5f, 1e-4f);
        CHECK(hitMarkerSegments(1, 7.f, 2.5f, segs) == 4); // cross
        CHECK_NEAR(segs[0].x1, 0.f, 1e-4f);
        CHECK_NEAR(segs[0].y1, -2.5f, 1e-4f);
        CHECK_NEAR(segs[0].x2, 0.f, 1e-4f);
        CHECK_NEAR(segs[0].y2, -9.5f, 1e-4f);
        CHECK(hitMarkerSegments(3, 7.f, 2.5f, segs) == 4); // diamond
        CHECK_NEAR(segs[0].x1, 0.f, 1e-4f);
        CHECK_NEAR(segs[0].y1, -9.5f, 1e-4f);
        CHECK_NEAR(segs[0].x2, 9.5f, 1e-4f);
        CHECK_NEAR(segs[0].y2, 0.f, 1e-4f);
        CHECK(hitMarkerSegments(0, 500.f, -5.f, segs) == 4); // clamps
        CHECK_NEAR(segs[0].x1, 0.f, 1e-4f);
        CHECK_NEAR(segs[0].x2, -24.f, 1e-4f);
        CHECK(hitMarkerSegments(0, std::numeric_limits<float>::quiet_NaN(), 2.f, segs) == 0);
    }
    // 1.87: new settings defaults, round-trip, clamp and save.
    {
        resetSettingsDefaults();
        CHECK(gSet.crosshairDot.load() == false);
        CHECK(gSet.crosshairOutline.load() == false);
        CHECK(gSet.hitMarkerStyle.load() == 0);
        CHECK(gSet.hitMarkerSize.load() == 7.f);
        gSet.crosshairDot = true;
        gSet.crosshairOutline = true;
        gSet.hitMarkerStyle = 3;
        gSet.hitMarkerSize = 12.f;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["crosshair_dot"] == true);
        CHECK(parsed["settings"]["crosshair_outline"] == true);
        CHECK(parsed["settings"]["hit_marker_style"] == 3);
        CHECK(parsed["settings"]["hit_marker_size"] == 12.f);
        resetSettingsDefaults();
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.crosshairDot.load() && gSet.crosshairOutline.load());
        CHECK(gSet.hitMarkerStyle.load() == 3 && gSet.hitMarkerSize.load() == 12.f);
        loadSettings(nlohmann::json::parse(R"({"settings":{"hit_marker_style":99,"hit_marker_size":999}})"));
        CHECK(gSet.hitMarkerStyle.load() == 3 && gSet.hitMarkerSize.load() == 16.f);
        loadSettings(nlohmann::json::parse(R"({"settings":{"hit_marker_style":-4,"hit_marker_size":-3}})"));
        CHECK(gSet.hitMarkerStyle.load() == 0 && gSet.hitMarkerSize.load() == 4.f);
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-187-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            const std::string init = "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
            out.write(init.data(), static_cast<std::streamsize>(init.size()));
        }
        resetSettingsDefaults();
        gSet.crosshairDot = true;
        gSet.crosshairOutline = true;
        gSet.hitMarkerStyle = 2;
        gSet.hitMarkerSize = 10.f;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["crosshair_dot"] == true && saved["settings"]["crosshair_outline"] == true);
        CHECK(saved["settings"]["hit_marker_style"] == 2 && saved["settings"]["hit_marker_size"] == 10.f);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.crosshairDot.load() && gSet.crosshairOutline.load());
        CHECK(gSet.hitMarkerStyle.load() == 2 && gSet.hitMarkerSize.load() == 10.f);
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
}

static void testRound31_88()
{
    using namespace nf;
    using namespace app;
    // 1.88: target switch delay helpers.
    {
        CHECK(aimSwitchDelayClamp(-5) == 0);
        CHECK(aimSwitchDelayClamp(0) == 0);
        CHECK(aimSwitchDelayClamp(250) == 250);
        CHECK(aimSwitchDelayClamp(1000) == 1000);
        CHECK(aimSwitchDelayClamp(5000) == 1000);
        CHECK(aimSwitchDelayTotalMs(110, 0.f, 250, false) == aimReactionTotalMs(110, 0.f));
        CHECK(aimSwitchDelayTotalMs(110, 0.f, 250, true) == aimReactionTotalMs(110, 0.f) + 250);
        CHECK(aimSwitchDelayTotalMs(110, 50.f, 250, true) == aimReactionTotalMs(110, 50.f) + 250);
        CHECK(aimSwitchDelayTotalMs(110, 0.f, 0, true) == aimReactionTotalMs(110, 0.f));
        CHECK(aimSwitchDelayTotalMs(110, 0.f, -50, true) == aimReactionTotalMs(110, 0.f));
        CHECK(aimSwitchDelayTotalMs(900, 100.f, 1000, false) == 900);
        CHECK(aimSwitchDelayTotalMs(900, 100.f, 1000, true) == 1900);
        CHECK(aimSwitchDelayTotalMs(-20, 0.f, 100, false) == 0);
        CHECK(aimSwitchDelayTotalMs(110, std::numeric_limits<float>::quiet_NaN(), 250, true) == 360);
    }
    // 1.88: new setting defaults, round-trip, clamp and save.
    {
        resetSettingsDefaults();
        CHECK(gSet.aimSwitchDelayMs.load() == 0);
        gSet.aimSwitchDelayMs = 250;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["aim_switch_delay_ms"] == 250);
        resetSettingsDefaults();
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.aimSwitchDelayMs.load() == 250);
        loadSettings(nlohmann::json::parse(R"({"settings":{"aim_switch_delay_ms":9999}})"));
        CHECK(gSet.aimSwitchDelayMs.load() == 1000);
        loadSettings(nlohmann::json::parse(R"({"settings":{"aim_switch_delay_ms":-5}})"));
        CHECK(gSet.aimSwitchDelayMs.load() == 0);
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-188-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            const std::string init = "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
            out.write(init.data(), static_cast<std::streamsize>(init.size()));
        }
        resetSettingsDefaults();
        gSet.aimSwitchDelayMs = 350;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["aim_switch_delay_ms"] == 350);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.aimSwitchDelayMs.load() == 350);
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
    // 1.88: head marker shapes 4-6 survive load, save and profile round-trips.
    {
        for (int shape = 4; shape <= 6; ++shape) {
            resetSettingsDefaults();
            gSet.headShape = shape;
            const std::string bundle = exportProfileJson();
            const nlohmann::json parsed = nlohmann::json::parse(bundle);
            CHECK(parsed["settings"]["head_shape"] == shape);
            resetSettingsDefaults();
            std::string error;
            CHECK(importProfileJsonText(bundle, error));
            CHECK(gSet.headShape.load() == shape);
            loadSettings(nlohmann::json::parse("{\"settings\":{\"head_shape\":" + std::to_string(shape) + "}}"));
            CHECK(gSet.headShape.load() == shape);
        }
        loadSettings(nlohmann::json::parse(R"({"settings":{"head_shape":99}})"));
        CHECK(gSet.headShape.load() == 6);
        loadSettings(nlohmann::json::parse(R"({"settings":{"head_shape":-3}})"));
        CHECK(gSet.headShape.load() == 0);
        resetSettingsDefaults();
    }
}

static void testRound32_89()
{
    using namespace nf;
    using namespace app;
    // 1.89: trigger burst helpers.
    {
        CHECK(triggerBurstClamp(-3) == 1);
        CHECK(triggerBurstClamp(0) == 1);
        CHECK(triggerBurstClamp(1) == 1);
        CHECK(triggerBurstClamp(3) == 3);
        CHECK(triggerBurstClamp(5) == 5);
        CHECK(triggerBurstClamp(99) == 5);
        CHECK(!triggerBurstComplete(0, 1));
        CHECK(triggerBurstComplete(1, 1));
        CHECK(triggerBurstComplete(2, 1));
        CHECK(!triggerBurstComplete(2, 3));
        CHECK(triggerBurstComplete(3, 3));
        CHECK(!triggerBurstComplete(4, 9)); // 9 clamps to 5 -> one shot left
        CHECK(triggerBurstComplete(5, 9));
        CHECK(!triggerBurstComplete(-1, 2));
        CHECK(!triggerBurstComplete(0, 0)); // 0 clamps to 1 -> not fired yet
        CHECK(triggerBurstComplete(1, 0));
    }
    // 1.89: trigger reload safety helper.
    {
        CHECK(triggerReloadBlocked(true, true));
        CHECK(!triggerReloadBlocked(true, false));
        CHECK(!triggerReloadBlocked(false, true));
        CHECK(!triggerReloadBlocked(false, false));
    }
    // 1.89: hit marker duration clamp and window.
    {
        CHECK(hitMarkerWindowClamp(-100) == 80);
        CHECK(hitMarkerWindowClamp(0) == 80);
        CHECK(hitMarkerWindowClamp(79) == 80);
        CHECK(hitMarkerWindowClamp(80) == 80);
        CHECK(hitMarkerWindowClamp(180) == 180);
        CHECK(hitMarkerWindowClamp(500) == 500);
        CHECK(hitMarkerWindowClamp(501) == 500);
        CHECK(hitMarkerWindowClamp(99999) == 500);
        CHECK(hitMarkerVisible(1000, 900, static_cast<unsigned>(hitMarkerWindowClamp(240))));
        CHECK(hitMarkerVisible(1139, 900, static_cast<unsigned>(hitMarkerWindowClamp(240))));
        CHECK(!hitMarkerVisible(1140, 900, static_cast<unsigned>(hitMarkerWindowClamp(240))));
        CHECK(hitMarkerVisible(979, 900, static_cast<unsigned>(hitMarkerWindowClamp(80))));
        CHECK(!hitMarkerVisible(980, 900, static_cast<unsigned>(hitMarkerWindowClamp(80))));
        CHECK(!hitMarkerVisible(1240, 1000, static_cast<unsigned>(hitMarkerWindowClamp(240))));
        CHECK(hitMarkerVisible(1239, 1000, static_cast<unsigned>(hitMarkerWindowClamp(240))));
        CHECK(hitMarkerVisible(1499, 1000, static_cast<unsigned>(hitMarkerWindowClamp(9999))));
        CHECK(!hitMarkerVisible(1500, 1000, static_cast<unsigned>(hitMarkerWindowClamp(9999))));
        CHECK(hitMarkerVisible(1079, 1000, static_cast<unsigned>(hitMarkerWindowClamp(10))));
        CHECK(!hitMarkerVisible(1080, 1000, static_cast<unsigned>(hitMarkerWindowClamp(10))));
    }
    // 1.89: per-weapon profile hitbox accepts pelvis (3) and closest bone (4).
    {
        CHECK(resolveAimTuning(true, 0, 140.f, 8.f, 0, true, 55.f, 3.f, 3).hitbox == 3);
        CHECK(resolveAimTuning(true, 0, 140.f, 8.f, 0, true, 55.f, 3.f, 4).hitbox == 4);
        CHECK(resolveAimTuning(true, 0, 140.f, 8.f, 1, true, 55.f, 3.f, 5).hitbox == 1); // invalid keeps global
        CHECK(resolveAimTuning(true, 0, 140.f, 8.f, 1, true, 55.f, 3.f, -1).hitbox == 1);
        CHECK(resolveAimTuning(true, 0, 140.f, 8.f, 2, true, 55.f, 3.f, 0).hitbox == 0);
        CHECK(resolveAimTuning(false, 0, 140.f, 8.f, 2, true, 55.f, 3.f, 4).hitbox == 2);
        const AimTuning prof = resolveAimTuning(true, 4, 140.f, 8.f, 0, true, 55.f, 3.f, 4);
        CHECK(prof.fov == 55.f && prof.smooth == 3.f && prof.hitbox == 4);
    }
    // 1.89: radar shape helpers and square blip mapping.
    {
        CHECK(radarShapeCount() == 2);
        CHECK(std::string(radarShapeName(0)) == "Circle");
        CHECK(std::string(radarShapeName(1)) == "Square");
        CHECK(std::string(radarShapeName(7)) == "Circle");
        CHECK(radarShapeValid(0) && radarShapeValid(1));
        CHECK(!radarShapeValid(-1) && !radarShapeValid(2));
        const RadarBlip mid = radarBlipSquare(50.f, -25.f, 100.f);
        CHECK(mid.x == 0.5f && mid.y == -0.25f && !mid.onEdge);
        const RadarBlip corner = radarBlipSquare(120.f, 80.f, 100.f);
        CHECK(corner.x == 1.f && corner.y == 0.8f && corner.onEdge);
        const RadarBlip neg = radarBlipSquare(-300.f, 0.f, 100.f);
        CHECK(neg.x == -1.f && neg.y == 0.f && neg.onEdge);
        const RadarBlip badSq = radarBlipSquare(1.f, 1.f, 0.f);
        CHECK(badSq.x == 0.f && badSq.y == 0.f && !badSq.onEdge);
        // Diagonal: the circle pulls to the rim, the square keeps the corner.
        const RadarBlip circleDiag = radarBlipWorld(8000.f, 8000.f, 0.f, 100.f, true);
        const RadarBlip squareDiag = radarBlipWorld(8000.f, 8000.f, 0.f, 100.f, true, 1);
        CHECK_NEAR(circleDiag.x, 0.70710678f, 1e-4f);
        CHECK_NEAR(circleDiag.y, 0.70710678f, 1e-4f);
        CHECK(circleDiag.onEdge);
        CHECK_NEAR(squareDiag.x, 0.8f, 1e-6f);
        CHECK_NEAR(squareDiag.y, 0.8f, 1e-6f);
        CHECK(!squareDiag.onEdge);
        const RadarBlip squareFar = radarBlipWorld(20000.f, 0.f, 0.f, 100.f, true, 1);
        CHECK(squareFar.x == 0.f && squareFar.y == 1.f && squareFar.onEdge);
        const RadarBlip squareSide = radarBlipWorld(0.f, 20000.f, 0.f, 100.f, true, 1);
        CHECK(squareSide.x == 1.f && squareSide.y == 0.f && squareSide.onEdge);
        // Shape 2 falls back to the circle.
        const RadarBlip fallback = radarBlipWorld(8000.f, 8000.f, 0.f, 100.f, true, 2);
        CHECK_NEAR(fallback.x, 0.70710678f, 1e-4f);
        // Camera-up square mapping rotates with yaw.
        const RadarBlip yawSq = radarBlipWorld(0.f, 12000.f, 90.f, 100.f, false, 1);
        CHECK_NEAR(yawSq.x, 0.f, 1e-4f);
        CHECK_NEAR(yawSq.y, 1.f, 1e-4f);
        CHECK(yawSq.onEdge);
        const RadarBlip yawLeft = radarBlipWorld(10000.f, 0.f, 90.f, 100.f, false, 1);
        CHECK_NEAR(yawLeft.x, -1.f, 1e-4f);
        CHECK_NEAR(yawLeft.y, 0.f, 1e-4f);
        // Bad input still returns the zero blip.
        const RadarBlip badWorld = radarBlipWorld(1.f, 2.f, 0.f, 0.f, true, 1);
        CHECK(badWorld.x == 0.f && badWorld.y == 0.f);
    }
    // 1.89: radar rim point for circle and square.
    {
        const float pi = 3.14159265f;
        const RadarPoint cTop = radarEdgePoint(0.f, 100.f, false);
        CHECK_NEAR(cTop.x, 0.f, 1e-4f); CHECK_NEAR(cTop.y, -100.f, 1e-4f);
        const RadarPoint cRight = radarEdgePoint(pi * 0.5f, 100.f, false);
        CHECK_NEAR(cRight.x, 100.f, 1e-4f); CHECK_NEAR(cRight.y, 0.f, 1e-4f);
        const RadarPoint cDiag = radarEdgePoint(pi * 0.25f, 100.f, false);
        CHECK_NEAR(cDiag.x, 70.710678f, 1e-3f); CHECK_NEAR(cDiag.y, -70.710678f, 1e-3f);
        const RadarPoint sTop = radarEdgePoint(0.f, 100.f, true);
        CHECK_NEAR(sTop.x, 0.f, 1e-4f); CHECK_NEAR(sTop.y, -100.f, 1e-4f);
        const RadarPoint sRight = radarEdgePoint(pi * 0.5f, 100.f, true);
        CHECK_NEAR(sRight.x, 100.f, 1e-4f); CHECK_NEAR(sRight.y, 0.f, 1e-4f);
        const RadarPoint sDiag = radarEdgePoint(pi * 0.25f, 100.f, true);
        CHECK_NEAR(sDiag.x, 100.f, 1e-3f); CHECK_NEAR(sDiag.y, -100.f, 1e-3f);
        const RadarPoint sDown = radarEdgePoint(pi, 100.f, true);
        CHECK_NEAR(sDown.x, 0.f, 1e-4f); CHECK_NEAR(sDown.y, 100.f, 1e-4f);
        const RadarPoint sLeft = radarEdgePoint(-pi * 0.5f, 100.f, true);
        CHECK_NEAR(sLeft.x, -100.f, 1e-4f); CHECK_NEAR(sLeft.y, 0.f, 1e-4f);
        const RadarPoint zero = radarEdgePoint(1.f, 0.f, true);
        CHECK(zero.x == 0.f && zero.y == 0.f);
        const RadarPoint nanPt = radarEdgePoint(std::numeric_limits<float>::quiet_NaN(), 100.f, true);
        CHECK(nanPt.x == 0.f && nanPt.y == 0.f);
    }
    // 1.89: zone arrow follows the square rim too.
    {
        SafeZone z;
        z.valid = true;
        z.radiusCm = 6000.f;
        z.nextRadiusCm = 3000.f;
        z.nextNextRadiusCm = 3000.f;
        z.centerX = 2000.0; z.centerY = 1000.0;
        z.nextCenterX = 3000.0; z.nextCenterY = 1500.0;
        z.currentPhase = 2;
        z.phaseCount = 12;
        z.hasNext = true;
        const ZoneView outside = zoneView(z, 0.0, 0.0, true);
        const ZoneNextArrow sqArrow = zoneNextArrow(outside, 15000.f, 15000.f, 0.f, 100.f, false, 1);
        CHECK(sqArrow.active && sqArrow.onEdge);
        CHECK_NEAR(sqArrow.x, 1.f, 1e-4f);
        CHECK_NEAR(sqArrow.y, 1.f, 1e-4f);
        const ZoneNextArrow circleArrow = zoneNextArrow(outside, 15000.f, 15000.f, 0.f, 100.f, false);
        CHECK(circleArrow.active && circleArrow.onEdge);
        CHECK_NEAR(circleArrow.x, 0.70710678f, 1e-4f);
        CHECK_NEAR(circleArrow.y, 0.70710678f, 1e-4f);
        const ZoneNextArrow sqNear = zoneNextArrow(outside, 3000.f, 1500.f, 0.f, 100.f, false, 1);
        CHECK(sqNear.active && !sqNear.onEdge);
        CHECK_NEAR(sqNear.x, 0.15f, 1e-4f);
        CHECK_NEAR(sqNear.y, 0.30f, 1e-4f);
    }
    // 1.89: new setting defaults, clamps, save and profile round-trip.
    {
        resetSettingsDefaults();
        CHECK(gSet.triggerBurst.load() == 1);
        CHECK(gSet.triggerNoReload.load() == true);
        CHECK(gSet.radarShape.load() == 0);
        CHECK(gSet.hitMarkerMs.load() == 180);
        gSet.triggerBurst = 3; gSet.triggerNoReload = false; gSet.radarShape = 1; gSet.hitMarkerMs = 240;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["trigger_burst"] == 3);
        CHECK(parsed["settings"]["trigger_no_reload"] == false);
        CHECK(parsed["settings"]["radar_shape"] == 1);
        CHECK(parsed["settings"]["hit_marker_ms"] == 240);
        resetSettingsDefaults();
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.triggerBurst.load() == 3);
        CHECK(!gSet.triggerNoReload.load());
        CHECK(gSet.radarShape.load() == 1);
        CHECK(gSet.hitMarkerMs.load() == 240);
        loadSettings(nlohmann::json::parse(R"({"settings":{"trigger_burst":9,"trigger_no_reload":true,"radar_shape":5,"hit_marker_ms":9999}})"));
        CHECK(gSet.triggerBurst.load() == 5);
        CHECK(gSet.triggerNoReload.load());
        CHECK(gSet.radarShape.load() == 1);
        CHECK(gSet.hitMarkerMs.load() == 500);
        loadSettings(nlohmann::json::parse(R"({"settings":{"trigger_burst":-2,"radar_shape":-1,"hit_marker_ms":10}})"));
        CHECK(gSet.triggerBurst.load() == 1);
        CHECK(gSet.radarShape.load() == 0);
        CHECK(gSet.hitMarkerMs.load() == 80);
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-189-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            const std::string init = "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
            out.write(init.data(), static_cast<std::streamsize>(init.size()));
        }
        resetSettingsDefaults();
        gSet.triggerBurst = 4; gSet.triggerNoReload = false; gSet.radarShape = 1; gSet.hitMarkerMs = 320;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["trigger_burst"] == 4);
        CHECK(saved["settings"]["trigger_no_reload"] == false);
        CHECK(saved["settings"]["radar_shape"] == 1);
        CHECK(saved["settings"]["hit_marker_ms"] == 320);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.triggerBurst.load() == 4);
        CHECK(!gSet.triggerNoReload.load());
        CHECK(gSet.radarShape.load() == 1);
        CHECK(gSet.hitMarkerMs.load() == 320);
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
}

static void testRound33_90()
{
    using namespace nf;
    using namespace app;
    // 1.90: aim lead strength scale.
    {
        CHECK(aimLeadScale(0) == 0.f);
        CHECK(aimLeadScale(50) == 0.5f);
        CHECK(aimLeadScale(100) == 1.f);
        CHECK(aimLeadScale(150) == 1.5f);
        CHECK(aimLeadScale(200) == 2.f);
        CHECK(aimLeadScale(-20) == 0.f);
        CHECK(aimLeadScale(250) == 2.f);
        CHECK_NEAR(aimLeadScale(125), 1.25f, 1e-6f);
    }
    // 1.90: projectile lead scales linearly with lead strength.
    {
        const Vec3 p{ 1000.0, 2000.0, -500.0 };
        const Vec3 v{ 600.0, 0.0, 0.0 };
        const Vec3 full = projectileLead(p, v, 100.0, 60000.f, 3.5f);
        const Vec3 half = projectileLead(p, v, 100.0, 60000.f, 3.5f, 0.5f);
        const Vec3 zero = projectileLead(p, v, 100.0, 60000.f, 3.5f, 0.f);
        const Vec3 twice = projectileLead(p, v, 100.0, 60000.f, 3.5f, 2.f);
        CHECK(zero.x == p.x && zero.y == p.y && zero.z == p.z);
        CHECK_NEAR(half.x, p.x + (full.x - p.x) * 0.5, 1e-4);
        CHECK_NEAR(half.y, p.y + (full.y - p.y) * 0.5, 1e-4);
        CHECK_NEAR(half.z, p.z + (full.z - p.z) * 0.5, 1e-4);
        CHECK_NEAR(twice.x, p.x + (full.x - p.x) * 2.0, 1e-4);
        CHECK_NEAR(twice.z, p.z + (full.z - p.z) * 2.0, 1e-4);
        CHECK_NEAR(full.x, p.x + 600.0 * (10000.0 / 60000.0), 1e-4);
        const Vec3 nanScale = projectileLead(p, v, 100.0, 60000.f, 3.5f, std::numeric_limits<float>::quiet_NaN());
        CHECK_NEAR(nanScale.x, full.x, 1e-4);
        CHECK_NEAR(nanScale.z, full.z, 1e-4);
        const Vec3 negScale = projectileLead(p, v, 100.0, 60000.f, 3.5f, -1.f);
        CHECK(negScale.x == p.x && negScale.y == p.y && negScale.z == p.z);
        const Vec3 bigScale = projectileLead(p, v, 100.0, 60000.f, 3.5f, 9.f);
        CHECK_NEAR(bigScale.x, p.x + (full.x - p.x) * 2.0, 1e-4);
        CHECK_NEAR(bigScale.z, p.z + (full.z - p.z) * 2.0, 1e-4);
        const Vec3 noSpeed = projectileLead(p, v, 100.0, 0.f, 3.5f, 2.f);
        CHECK(noSpeed.x == p.x && noSpeed.y == p.y && noSpeed.z == p.z);
    }
    // 1.90: self HUD vitals text.
    {
        CHECK(selfVitalsText(false, 0.f, false, 0.f, false, 0.f).empty());
        CHECK(selfVitalsText(true, 100.f, false, 0.f, false, 0.f) == "100 HP");
        CHECK(selfVitalsText(true, 100.f, true, 50.f, false, 0.f) == "100 HP \u00b7 50 SH");
        CHECK(selfVitalsText(true, 100.f, true, 50.f, true, 25.f) == "100 HP \u00b7 50 SH \u00b7 25 OS");
        CHECK(selfVitalsText(false, 0.f, true, 75.4f, false, 0.f) == "75 SH");
        CHECK(selfVitalsText(false, 0.f, false, 0.f, true, 12.6f) == "13 OS");
        CHECK(selfVitalsText(true, -5.f, true, 1234.f, true, 999.6f) == "0 HP \u00b7 999 SH \u00b7 999 OS");
        CHECK(selfVitalsText(true, std::numeric_limits<float>::quiet_NaN(), false, 0.f, false, 0.f) == "0 HP");
    }
    // 1.90: self HUD weapon text.
    {
        CHECK(selfWeaponText("Assault_Rifle", true, 24, true, false) == "Assault Rifle 24");
        CHECK(selfWeaponText("Assault_Rifle", true, 24, true, true) == "Assault Rifle (reload)");
        CHECK(selfWeaponText("Assault_Rifle", true, 0, false, false) == "Assault Rifle");
        CHECK(selfWeaponText("Assault_Rifle", true, 0, false, true) == "Assault Rifle");
        CHECK(selfWeaponText("", false, 24, true, false) == "24 ammo");
        CHECK(selfWeaponText("", false, 0, true, true) == "reloading");
        CHECK(selfWeaponText("", false, 0, false, false).empty());
        CHECK(selfWeaponText("Assault_Rifle", true, -3, true, false) == "Assault Rifle 0");
        CHECK(selfWeaponText("Assault_Rifle", true, 200000, true, false) == "Assault Rifle 99999");
        CHECK(selfWeaponText("BP_SMG", true, 18, true, false) == "SMG 18");
    }
    // 1.90: self HUD model fractions, low health and active flag.
    {
        const SelfHudModel none = selfHudModel(false, 0.f, 0.f, false, 0.f, 0.f, false, 0.f, 0.f,
            "", false, 0, false, false);
        CHECK(!none.active);
        CHECK(!none.hasHealth && !none.hasShield && !none.hasOvershield);
        CHECK(none.vitals.empty() && none.weapon.empty());
        const SelfHudModel full = selfHudModel(true, 100.f, 100.f, true, 50.f, 100.f, true, 25.f, 50.f,
            "Assault_Rifle", true, 24, true, false);
        CHECK(full.active && full.hasHealth && full.hasShield && full.hasOvershield);
        CHECK_NEAR(full.healthFrac, 1.f, 1e-5f);
        CHECK_NEAR(full.shieldFrac, 0.5f, 1e-5f);
        CHECK_NEAR(full.overshieldFrac, 0.5f, 1e-5f);
        CHECK(!full.lowHealth && !full.reloading);
        CHECK(full.vitals == "100 HP \u00b7 50 SH \u00b7 25 OS");
        CHECK(full.weapon == "Assault Rifle 24");
        const SelfHudModel low = selfHudModel(true, 25.f, 100.f, false, 0.f, 0.f, false, 0.f, 0.f,
            "", false, 0, false, false);
        CHECK(low.active && low.lowHealth);
        CHECK_NEAR(low.healthFrac, 0.25f, 1e-5f);
        CHECK(low.weapon.empty());
        const SelfHudModel edgeLow = selfHudModel(true, 30.f, 100.f, false, 0.f, 0.f, false, 0.f, 0.f,
            "", false, 0, false, false);
        CHECK(edgeLow.lowHealth);
        const SelfHudModel edgeOk = selfHudModel(true, 31.f, 100.f, false, 0.f, 0.f, false, 0.f, 0.f,
            "", false, 0, false, false);
        CHECK(!edgeOk.lowHealth);
        const SelfHudModel reload = selfHudModel(false, 0.f, 0.f, false, 0.f, 0.f, false, 0.f, 0.f,
            "SMG", true, 18, true, true);
        CHECK(reload.active && reload.reloading && reload.vitals.empty());
        CHECK(reload.weapon == "SMG (reload)");
        const SelfHudModel ammoOnly = selfHudModel(false, 0.f, 0.f, false, 0.f, 0.f, false, 0.f, 0.f,
            "", false, 5, true, false);
        CHECK(ammoOnly.active && !ammoOnly.reloading);
        CHECK(ammoOnly.weapon == "5 ammo");
        const SelfHudModel weaponOnly = selfHudModel(false, 0.f, 0.f, false, 0.f, 0.f, false, 0.f, 0.f,
            "Gold_Scar", true, 0, false, false);
        CHECK(weaponOnly.active && weaponOnly.weapon == "Gold Scar");
        const SelfHudModel bad = selfHudModel(true, 50.f, 0.f, true, -10.f, 100.f, true,
            std::numeric_limits<float>::quiet_NaN(), 50.f, "", false, 0, false, false);
        CHECK(bad.active && bad.hasHealth && bad.hasShield && bad.hasOvershield);
        CHECK(bad.healthFrac == 0.f && bad.shieldFrac == 0.f && bad.overshieldFrac == 0.f);
        CHECK(bad.vitals == "50 HP \u00b7 0 SH \u00b7 0 OS");
    }
    // 1.90: shared knocked tint color helper.
    {
        const unsigned base = 0xAA40C080u; // alpha AA, b 40, g C0, r 80
        CHECK(applyKnockedTint(base, false, true) == base);
        CHECK(applyKnockedTint(base, true, false) == base);
        const unsigned tinted = applyKnockedTint(base, true, true);
        CHECK((tinted & 0xFF000000u) == (base & 0xFF000000u));
        unsigned r = 0x80, g = 0xC0, b = 0x40;
        knockedTint(r, g, b, true, true);
        CHECK((tinted & 0xFFu) == r);
        CHECK(((tinted >> 8) & 0xFFu) == g);
        CHECK(((tinted >> 16) & 0xFFu) == b);
        unsigned r2 = 0x44, g2 = 0x33, b2 = 0x22;
        knockedTint(r2, g2, b2, true, true);
        CHECK(applyKnockedTint(0x11223344u, true, true) == ((0x11u << 24) | (b2 << 16) | (g2 << 8) | r2));
    }
    // 1.90: radar shape note text.
    {
        CHECK(radarShapeNote(0, false) == "Blips beyond range sit on the rim (circular clamp).");
        CHECK(radarShapeNote(1, false) == "Blips beyond range sit on the rim (square clamp).");
        CHECK(radarShapeNote(0, true) == "Blips beyond range sit on the rim (circular clamp). Smart radar dims off-camera blips.");
        CHECK(radarShapeNote(1, true) == "Blips beyond range sit on the rim (square clamp). Smart radar dims off-camera blips.");
        CHECK(radarShapeNote(7, false) == "Blips beyond range sit on the rim (circular clamp).");
    }
    // 1.90: new setting defaults, clamps, save and profile round-trip.
    {
        resetSettingsDefaults();
        CHECK(gSet.selfHud.load() == false);
        CHECK(gSet.aimLeadPct.load() == 100);
        gSet.selfHud = true; gSet.aimLeadPct = 150;
        const std::string bundle = exportProfileJson();
        const nlohmann::json parsed = nlohmann::json::parse(bundle);
        CHECK(parsed["settings"]["self_hud"] == true);
        CHECK(parsed["settings"]["aim_lead_pct"] == 150);
        resetSettingsDefaults();
        std::string error;
        CHECK(importProfileJsonText(bundle, error));
        CHECK(gSet.selfHud.load() == true);
        CHECK(gSet.aimLeadPct.load() == 150);
        loadSettings(nlohmann::json::parse(R"({"settings":{"self_hud":true,"aim_lead_pct":999}})"));
        CHECK(gSet.selfHud.load());
        CHECK(gSet.aimLeadPct.load() == 200);
        loadSettings(nlohmann::json::parse(R"({"settings":{"self_hud":false,"aim_lead_pct":-10}})"));
        CHECK(!gSet.selfHud.load());
        CHECK(gSet.aimLeadPct.load() == 0);
        std::error_code ec;
        const std::filesystem::path savePath = std::filesystem::temp_directory_path(ec)
            / ("nightfall-190-test-" + std::to_string(GetCurrentProcessId()) + ".json");
        {
            std::ofstream out(savePath, std::ios::binary | std::ios::trunc);
            const std::string init = "{\"meta\":{\"build\":\"test\"},\"settings\":{}}\n";
            out.write(init.data(), static_cast<std::streamsize>(init.size()));
        }
        resetSettingsDefaults();
        gSet.selfHud = true; gSet.aimLeadPct = 80;
        CHECK(saveSettings(savePath.string()));
        nlohmann::json saved;
        {
            std::ifstream in(savePath, std::ios::binary);
            in >> saved;
        }
        CHECK(saved["settings"]["self_hud"] == true);
        CHECK(saved["settings"]["aim_lead_pct"] == 80);
        resetSettingsDefaults();
        loadSettings(saved);
        CHECK(gSet.selfHud.load() == true);
        CHECK(gSet.aimLeadPct.load() == 80);
        std::filesystem::remove(savePath, ec);
        resetSettingsDefaults();
    }
}

static std::string fixtureReadFile(const std::wstring& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::string out;
    char buf[4096];
    while (in.read(buf, sizeof(buf)) || in.gcount() > 0)
        out.append(buf, static_cast<size_t>(in.gcount()));
    return out;
}

static bool fixtureWriteFile(const std::wstring& path, const std::string& text)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << text;
    return out.good();
}

static void testProcessFixture()
{
    using namespace fixture;
    // 1.70: real process fixture. Copy the test exe under a unique module name,
    // start it with --fixture, attach and read the fake UE5 graph.
    wchar_t selfPath[MAX_PATH]{};
    CHECK(GetModuleFileNameW(nullptr, selfPath, MAX_PATH) > 0);
    std::error_code ec;
    const std::filesystem::path tempDir = std::filesystem::temp_directory_path(ec)
        / ("nightfall-fixture-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    CHECK(!ec);
    const std::wstring fixtureExe = (tempDir / "nightfall-fixture.exe").wstring();
    std::filesystem::copy_file(selfPath, fixtureExe, std::filesystem::copy_options::overwrite_existing, ec);
    CHECK(!ec);
    const std::wstring infoPath = (tempDir / "info.txt").wstring();
    const std::wstring stopPath = (tempDir / "stop.txt").wstring();
    const std::wstring resultPath = infoPath + L".result";

    std::wstring cmd = L"\"" + fixtureExe + L"\" --fixture \"" + infoPath + L"\" \"" + stopPath + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const BOOL started = CreateProcessW(fixtureExe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CHECK(started);
    if (!started) {
        std::filesystem::remove_all(tempDir, ec);
        return;
    }

    std::string info;
    for (int i = 0; i < 400; ++i) {
        info = fixtureReadFile(infoPath);
        if (info.find("region=") != std::string::npos) break;
        info.clear();
        Sleep(25);
    }
    CHECK(!info.empty());
    auto field = [&info](const char* key) -> uintptr_t {
        const std::string k = std::string(key) + "=";
        const size_t pos = info.find(k);
        if (pos == std::string::npos) return 0;
        return static_cast<uintptr_t>(std::strtoull(info.c_str() + pos + k.size(), nullptr, 0));
    };
    const DWORD fixturePid = static_cast<DWORD>(field("pid"));
    const uintptr_t fixtureBase = field("base");
    const uintptr_t region = field("region");
    const uintptr_t engineRva = field("engine_rva");
    const uintptr_t fnameRva = field("fname_rva");
    const uintptr_t patternRva = field("pattern_rva");
    CHECK(fixturePid != 0 && fixturePid != GetCurrentProcessId());
    CHECK(fixtureBase != 0 && region != 0 && engineRva != 0 && fnameRva != 0 && patternRva != 0);

    // attach() finds the fixture by module name; attachPid() by pid.
    wraith::Process proc;
    CHECK(proc.attach(L"nightfall-fixture.exe"));
    CHECK(proc.pid() == fixturePid);
    CHECK(proc.base() == fixtureBase);
    CHECK(proc.moduleName() == L"nightfall-fixture.exe");
    CHECK(proc.size() > 0);
    CHECK(proc.alive());
    proc.detach();
    CHECK(proc.pid() == 0 && proc.base() == 0);
    wraith::Process none;
    CHECK(!none.attach(L"nightfall-no-such-module-1.70.exe"));

    CHECK(proc.attachPid(fixturePid));
    CHECK(proc.base() == fixtureBase);
    DWORD before = 0, after = 0;
    CHECK(GetProcessHandleCount(GetCurrentProcess(), &before));
    for (int i = 0; i < 5; ++i) CHECK(proc.attachPid(fixturePid));
    CHECK(GetProcessHandleCount(GetCurrentProcess(), &after));
    CHECK(after <= before + 1);

    // Raw reads: good address, zero address, zero size, too large.
    uint64_t magic = 0;
    CHECK(proc.readT<uint64_t>(region + kMagic, magic));
    CHECK(magic == kMagicValue);
    CHECK(!proc.readT<uint64_t>(0, magic));
    CHECK(!proc.read(region + kMagic, &magic, 0));
    CHECK(!proc.read(region + kMagic, &magic, 0x1000001));
    CHECK(!proc.readT<uint64_t>(0x10, magic));

    // Image read and pattern scan find the pattern in the fixture image.
    const std::vector<uint8_t> image = proc.readImage();
    CHECK(image.size() == proc.size());
    CHECK(image.size() > 2 && image[0] == 'M' && image[1] == 'Z');
    const std::vector<size_t> hits = wraith::findPattern(image, kPatternText);
    bool patternFound = false;
    for (size_t h : hits) if (h == patternRva) patternFound = true;
    CHECK(patternFound);

    // Full reader against the fake UE5 graph.
    nf::Offsets off;
    off.module = "nightfall-fixture.exe";
    off.gEngine = engineRva;
    off.gameViewport = oGameViewport;
    off.viewportWorld = oViewportWorld;
    off.gameInstance = oGameInstance;
    off.gameState = oGameState;
    off.localPlayers = oLocalPlayers;
    off.playerController = oPlayerController;
    off.localPawn = oLocalPawn;
    off.playerState = oPlayerState;
    off.pawnPrivate = oPawnPrivate;
    off.mesh = oMesh;
    off.teamIndex = oTeamIndex;
    off.playerName = oPlayerName;
    off.bIsDying = oIsDying;
    off.bIsDBNO = oIsDBNO;
    off.bIsABot = oIsABot;
    off.botMask = 0x08;
    off.rootComponent = oRootComponent;
    off.componentToWorld = oComponentToWorld;
    off.boneArray = oBoneArray;
    off.boneArrayCache = 0;
    off.locationPointer = oLocationPointer;
    off.rotationPointer = oRotationPointer;
    off.rotationLayout = "spread";
    off.rotationB = oRotationB;
    off.rotationC = oRotationC;
    off.fov = oFov;
    off.seconds = oSeconds;
    off.lastRenderTime = oLastRenderTime;
    off.lastRenderTimeAlt = oLastRenderTimeAlt;
    off.playerArray = oPlayerArray;
    off.persistentLevel = oPersistentLevel;
    off.actors = oActors;
    off.actorLocation = oActorLocation;
    off.lootPickupDef = oLootPickupDef;
    off.rarityIndex = oRarityIndex;
    off.spectators = oSpectators;
    off.spectatorArray = oSpectatorArray;
    off.spectatorItemSize = oSpectatorItemSize;
    off.spectatorItemState = oSpectatorItemState;
    off.gnames = fnameRva;
    off.uobjectClass = oUObjectClass;
    off.uobjectName = oUObjectName;
    off.lootSearchedFlags = oLootSearchedFlags;
    off.lootSearchedMask = 0x10;
    off.lootSearchText = oLootSearchText;
    off.lootHighestRarity = oLootHighestRarity;
    off.bInGliderRedeploy = oIsRedeploy;
    off.redeployMask = 0x04;
    off.bIsUsingJetpack = oIsJetpack;
    off.jetpackMask = 0x40;
    off.bIsTalking = oIsTalking; // 1.78
    off.bActiveBeingRebooted = oIsRebooting;
    off.vehicleHasDriver = oVehicleFlags;
    off.vehicleHasDriverMask = 0x40;
    off.vehicleHasPassengers = oVehicleFlags;
    off.vehicleHasPassengersMask = 0x80;
    off.weaponProjectileSpeed = oWeaponProjectileSpeed;
    off.weaponProjectileGravity = oWeaponProjectileGravity;
    off.health = oHealth;
    off.maxHealth = oMaxHealth;
    off.shield = oShield;
    off.maxShield = oMaxShield;
    off.overshield = oOvershield;
    off.maxOvershield = oMaxOvershield;
    off.platform = oPlatform;
    off.killScore = oKillScore;
    off.seasonLevel = oSeasonLevel;
    off.currentVehicle = oCurrentVehicle;
    off.bIsInAnyStorm = oIsInAnyStorm;
    off.inStormMask = 0x01;
    off.weaponCurrent = oWeaponCurrent;
    off.weaponData = oWeaponData;
    off.weaponItemName = oWeaponItemName;
    off.weaponAmmo = oWeaponAmmo;
    off.weaponReloading = oWeaponReloading;
    off.bIsCrouched = oIsCrouched;
    off.crouchedMask = 0x02;
    off.bIsSliding = oIsSliding;
    off.slidingMask = 0x40;
    off.bIsSkydiving = oIsSkydiving;
    off.bIsParachuteOpen = oIsParachuteOpen;
    off.bIsTargeting = oIsTargeting;
    off.targetingMask = 0x40;
    off.zoneComponents = oZoneComponents;
    off.zoneComponentsAlt = oZoneComponentsAlt;
    off.zoneIndicator = oZoneIndicator;
    off.zoneRadius = oZoneRadius;
    off.zoneNextRadius = oZoneNextRadius;
    off.zoneNextNextRadius = oZoneNextNextRadius;
    off.zoneNextCenter = oZoneNextCenter;
    off.zoneNextNextCenter = oZoneNextNextCenter;
    off.zoneCurrentPhase = oZoneCurrentPhase;
    off.zonePhaseCount = oZonePhaseCount;
    off.zoneStartShrinkTime = oZoneStartShrinkTime;
    off.zoneFinishShrinkTime = oZoneFinishShrinkTime;
    off.zonePaused = oZonePaused;
    off.zoneTimeRemainingPaused = oZoneTimeRemainingPaused;
    off.boneStride = kBoneStride;
    off.boneCount = kBoneCount;
    off.boneTranslation = kBoneTranslation;

    nf::Game game(proc, off);
    CHECK(game.bootstrap());
    CHECK(game.gengine() == region + kEngine);
    CHECK(game.viewport() == region + kViewport);
    CHECK(game.world() == region + kWorld);
    CHECK(game.gameInstance() == region + kGameInstance);
    CHECK(game.localPlayer() == region + kLocalPlayer);
    CHECK(game.controller() == region + kController);
    CHECK(game.localPawn() == region + kLocalPawn);
    CHECK(game.gameState() == region + kGameState);

    const nf::Camera cam = game.readCamera();
    CHECK(cam.valid);
    CHECK_NEAR(cam.location.x, 1000.0, 1e-6);
    CHECK_NEAR(cam.location.y, 2000.0, 1e-6);
    CHECK_NEAR(cam.location.z, 400.0, 1e-6);
    CHECK_NEAR(cam.angles.x, 10.0, 1e-4);
    CHECK_NEAR(cam.angles.y, 30.0, 1e-4);
    CHECK_NEAR(cam.angles.z, 0.0, 1e-6);
    CHECK_NEAR(cam.fov, 90.f, 1e-4f);

    std::vector<nf::Player> players;
    CHECK(game.readPlayers(players, cam));
    CHECK(players.size() == 3);
    const nf::Player* self = nullptr;
    const nf::Player* enemy = nullptr;
    const nf::Player* alt = nullptr;
    for (const auto& p : players) {
        if (p.self) self = &p;
        else if (p.name == "Enemy 42") enemy = &p;
        else if (p.name == "Alt") alt = &p;
    }
    CHECK(self != nullptr && enemy != nullptr && alt != nullptr);
    if (self) {
        CHECK(self->name == "Me");
        CHECK(self->team == 1);
        CHECK(!self->bot && !self->dbno && !self->dying);
        CHECK(self->hasHead && self->hasRoot);
        CHECK_NEAR(self->head.x, 1000.0, 1e-6);
        CHECK_NEAR(self->head.y, 2000.0, 1e-6);
        CHECK_NEAR(self->head.z, 480.0, 1e-6);
        CHECK_NEAR(self->root.z, 300.0, 1e-6);
        CHECK(self->hasBone[nf::kBoneHead] && self->hasBone[nf::kBoneNeck] && self->hasBone[nf::kBoneSpine] && self->hasBone[nf::kBonePelvis]);
        CHECK(self->hasBone[nf::kBoneHandL]);
        CHECK_NEAR(self->bones[nf::kBoneHandL].x, 1045.0, 1e-6);
        CHECK(self->visible);
        CHECK(self->spectators == 2);
        CHECK_NEAR(self->distance, 1.0, 1e-6);
        CHECK_NEAR(self->renderPrimary, 9.98f, 1e-5f);
        // 1.71: vitals read from the PlayerState.
        CHECK(self->hasHealth && self->hasShield && self->hasOvershield);
        CHECK_NEAR(self->health, 100.f, 1e-5f);
        CHECK_NEAR(self->maxHealth, 100.f, 1e-5f);
        CHECK_NEAR(self->shield, 50.f, 1e-5f);
        CHECK_NEAR(self->maxShield, 100.f, 1e-5f);
        CHECK_NEAR(self->overshield, 25.f, 1e-5f);
        CHECK_NEAR(self->maxOvershield, 50.f, 1e-5f);
        // 1.73: platform, kills and held weapon.
        CHECK(self->hasPlatform && self->platform == "Windows");
        CHECK(self->hasKills && self->kills == 7);
        CHECK(self->hasLevel && self->level == 42); // 1.76
        CHECK(!self->driving && !self->inStorm); // 1.76
        CHECK(!self->redeploy && !self->jetpack); // 1.77
        CHECK(!self->talking && !self->rebooting); // 1.78
        CHECK(self->hasProjectile && self->projectileSpeed == 60000.f); // 1.78
        CHECK_NEAR(self->projectileGravity, 3.5f, 1e-5f);
        CHECK(self->hasWeapon && self->weapon == "Assault_Rifle");
        CHECK(self->hasAmmo && self->ammo == 24 && !self->reloading);
        CHECK(!self->crouched && !self->sliding && !self->targeting && !self->skydiving && !self->parachute);
    }
    if (enemy) {
        CHECK(enemy->team == 2);
        CHECK(enemy->bot && enemy->dbno && !enemy->dying);
        CHECK(!enemy->visible);
        CHECK(enemy->hasHead);
        CHECK_NEAR(enemy->head.x, 1500.0, 1e-6);
        CHECK_NEAR(enemy->head.z, 480.0, 1e-6);
        CHECK_NEAR(enemy->root.x, 1500.0, 1e-6);
        CHECK_NEAR(enemy->distance, std::sqrt(500.0 * 500.0 + 100.0 * 100.0) / 100.0, 1e-6);
        CHECK(enemy->spectators == 2);
        CHECK(enemy->hasHealth && enemy->hasShield && enemy->hasOvershield);
        CHECK_NEAR(enemy->health, 35.f, 1e-5f);
        CHECK_NEAR(enemy->maxHealth, 100.f, 1e-5f);
        CHECK_NEAR(enemy->shield, 0.f, 1e-5f);
        CHECK_NEAR(enemy->maxShield, 100.f, 1e-5f);
        CHECK_NEAR(enemy->overshield, 0.f, 1e-5f);
        CHECK_NEAR(enemy->maxOvershield, 50.f, 1e-5f);
        CHECK(enemy->hasPlatform && enemy->platform == "PS5");
        CHECK(enemy->hasKills && enemy->kills == 3);
        CHECK(enemy->hasLevel && enemy->level == 7); // 1.76
        CHECK(enemy->driving && enemy->inStorm); // 1.76
        CHECK(enemy->redeploy && enemy->jetpack); // 1.77
        CHECK(enemy->talking && !enemy->rebooting); // 1.78
        CHECK(enemy->hasWeapon && enemy->weapon == "Pump_Shotgun");
        CHECK(enemy->hasAmmo && enemy->ammo == 5 && enemy->reloading);
        CHECK(enemy->crouched && enemy->sliding && enemy->targeting && enemy->skydiving && enemy->parachute);
    }
    if (alt) {
        CHECK(alt->dying && !alt->bot && !alt->dbno);
        CHECK(!alt->hasHead);
        CHECK(alt->hasRoot);
        CHECK_NEAR(alt->root.x, 1000.0, 1e-6);
        CHECK_NEAR(alt->root.y, 2400.0, 1e-6);
        CHECK_NEAR(alt->root.z, 300.0, 1e-6);
        CHECK(alt->visible);
        CHECK_NEAR(alt->renderAlt, 9.99f, 1e-5f);
        CHECK_NEAR(alt->distance, std::sqrt(400.0 * 400.0 + 100.0 * 100.0) / 100.0, 1e-6);
        CHECK(alt->hasHealth && alt->hasShield && !alt->hasOvershield);
        CHECK_NEAR(alt->health, 75.f, 1e-5f);
        CHECK_NEAR(alt->shield, 25.f, 1e-5f);
        CHECK_NEAR(alt->maxShield, 50.f, 1e-5f);
        CHECK(!alt->hasPlatform && alt->platform.empty());
        CHECK(!alt->hasKills && alt->kills == 0);
        CHECK(!alt->hasLevel && alt->level == 0); // 1.76: negative level rejected
        CHECK(!alt->driving && !alt->inStorm); // 1.76
        CHECK(!alt->redeploy && !alt->jetpack); // 1.77
        CHECK(!alt->talking && alt->rebooting); // 1.78
        CHECK(!alt->hasProjectile && alt->projectileSpeed == 0.f);
        CHECK(!alt->hasWeapon && alt->weapon.empty());
        CHECK(!alt->hasAmmo && alt->ammo == 0 && !alt->reloading);
        CHECK(!alt->crouched && !alt->sliding && !alt->targeting && !alt->skydiving && !alt->parachute);
    }

    // 1.71: without the optional vitals offsets no extra reads happen and the
    // bars stay hidden (old offsets.json files keep working).
    {
        nf::Offsets noVitals = off;
        noVitals.health = 0; noVitals.maxHealth = 0;
        noVitals.shield = 0; noVitals.maxShield = 0;
        noVitals.overshield = 0; noVitals.maxOvershield = 0;
        game.setOffsets(noVitals);
        std::vector<nf::Player> plain;
        CHECK(game.readPlayers(plain, cam));
        CHECK(plain.size() == 3);
        for (const auto& p : plain)
            CHECK(!p.hasHealth && !p.hasShield && !p.hasOvershield);
        game.setOffsets(off);
    }

    // 1.73: without the optional info offsets no extra reads happen.
    {
        nf::Offsets noInfo = off;
        noInfo.platform = 0; noInfo.killScore = 0;
        noInfo.seasonLevel = 0; noInfo.currentVehicle = 0; noInfo.bIsInAnyStorm = 0;
        noInfo.bInGliderRedeploy = 0; noInfo.bIsUsingJetpack = 0;
        noInfo.bIsTalking = 0; noInfo.bActiveBeingRebooted = 0; // 1.78
        noInfo.weaponProjectileSpeed = 0; noInfo.weaponProjectileGravity = 0;
        noInfo.weaponCurrent = 0; noInfo.weaponData = 0; noInfo.weaponItemName = 0;
        noInfo.weaponAmmo = 0; noInfo.weaponReloading = 0;
        noInfo.bIsCrouched = 0; noInfo.bIsSliding = 0; noInfo.bIsSkydiving = 0;
        noInfo.bIsParachuteOpen = 0; noInfo.bIsTargeting = 0;
        noInfo.zoneIndicator = 0; noInfo.zoneRadius = 0;
        game.setOffsets(noInfo);
        std::vector<nf::Player> plain;
        CHECK(game.readPlayers(plain, cam));
        CHECK(plain.size() == 3);
        for (const auto& p : plain)
            CHECK(!p.hasPlatform && !p.hasKills && !p.hasLevel && !p.hasWeapon && !p.hasAmmo
                && !p.crouched && !p.sliding && !p.targeting && !p.skydiving && !p.parachute
                && !p.driving && !p.inStorm && !p.redeploy && !p.jetpack
                && !p.talking && !p.rebooting && !p.hasProjectile);
        nf::SafeZone noZone;
        CHECK(!game.readZone(noZone));
        CHECK(!noZone.valid);
        game.setOffsets(off);
    }

    // 1.74: safe zone read from the game state component.
    {
        nf::SafeZone zone;
        CHECK(game.readZone(zone));
        CHECK(zone.valid);
        CHECK_NEAR(zone.radiusCm, 6000.f, 1e-3f);
        CHECK_NEAR(zone.nextRadiusCm, 3000.f, 1e-3f);
        CHECK_NEAR(zone.nextNextRadiusCm, 3000.f, 1e-3f);
        CHECK_NEAR(zone.centerX, 2000.0, 1e-6);
        CHECK_NEAR(zone.centerY, 1000.0, 1e-6);
        CHECK_NEAR(zone.nextCenterX, 3000.0, 1e-6);
        CHECK_NEAR(zone.nextCenterY, 1500.0, 1e-6);
        CHECK(zone.currentPhase == 2);
        CHECK(zone.phaseCount == 12);
        CHECK_NEAR(zone.startShrinkTime, 100.f, 1e-3f);
        CHECK_NEAR(zone.finishShrinkTime, 160.f, 1e-3f);
        CHECK_NEAR(zone.worldTime, 10.f, 1e-4f);
        CHECK(!zone.paused);
        CHECK(zone.hasNext);
        const nf::ZoneView zv = nf::zoneView(zone, 1000.0, 2000.0, true);
        CHECK(zv.valid && zv.phase == 3 && zv.phaseCount == 12);
        CHECK_NEAR(zv.radiusM, 60.f, 1e-4f);
        CHECK_NEAR(zv.nextRadiusM, 30.f, 1e-4f);
        CHECK_NEAR(zv.distanceM, 14.1421f, 1e-3f);
        CHECK(zv.inside);
        CHECK(zv.hasNext);
        CHECK_NEAR(zv.nextDistanceM, 20.6155f, 1e-3f);
        CHECK(zv.nextInside);
        CHECK(!zv.shrinking && !zv.paused);
        CHECK_NEAR(zv.timeLeft, 90.f, 1e-3f);
    }

    // 1.73: readWeapon=false skips the weapon chain but keeps platform and kills.
    {
        std::vector<nf::Player> noWeapon;
        CHECK(game.readPlayers(noWeapon, cam, false));
        CHECK(noWeapon.size() == 3);
        for (const auto& p : noWeapon) {
            CHECK(!p.hasWeapon && !p.hasAmmo && !p.reloading);
            if (p.name == "Me") CHECK(p.hasPlatform && p.hasKills && p.kills == 7);
            if (p.name == "Enemy 42") CHECK(p.crouched && p.sliding && p.targeting && p.skydiving && p.parachute);
        }
    }

    std::vector<nf::LootItem> loot;
    CHECK(game.readLoot(loot, cam));
    CHECK(loot.size() == 1);
    if (!loot.empty()) {
        CHECK(loot[0].name == "Rifle");
        CHECK(loot[0].rarity == 4);
        CHECK_NEAR(loot[0].location.x, 1200.0, 1e-6);
        CHECK_NEAR(loot[0].location.y, 2100.0, 1e-6);
        CHECK_NEAR(loot[0].location.z, 320.0, 1e-6);
        CHECK_NEAR(loot[0].distance, std::sqrt(200.0 * 200.0 + 100.0 * 100.0 + 80.0 * 80.0) / 100.0, 1e-6);
    }

    // 1.77: spectator list with names and platforms.
    {
        std::vector<nf::Spectator> specs;
        CHECK(game.readSpectators(specs));
        CHECK(specs.size() == 2);
        if (specs.size() == 2) {
            CHECK(specs[0].name == "Enemy 42");
            CHECK(specs[0].hasPlatform && specs[0].platform == "PS5");
            CHECK(specs[1].name == "Alt");
            CHECK(!specs[1].hasPlatform && specs[1].platform.empty());
        }
    }

    // 1.77: container walk with FName class names.
    {
        std::vector<nf::LootItem> worldLoot;
        std::vector<nf::ContainerItem> containers;
        CHECK(game.readWorld(worldLoot, containers, cam));
        CHECK(worldLoot.size() == 1);
        CHECK(containers.size() == 9);
        int chests = 0, ammo = 0, supply = 0, vehicles = 0;
        int vending = 0, campfires = 0, barrels = 0, ziplines = 0;
        bool sawSearched = false, sawEffect = false;
        for (const auto& c : containers) {
            if (c.kind == nf::ContainerKind::Chest) { ++chests; CHECK(c.label == "Chest"); }
            if (c.kind == nf::ContainerKind::AmmoBox) { ++ammo; CHECK(c.label == "Ammo Box"); }
            if (c.kind == nf::ContainerKind::SupplyDrop) { ++supply; CHECK(c.label == "Supply Drop"); }
            if (c.kind == nf::ContainerKind::Vehicle) {
                ++vehicles; CHECK(c.label == "Car");
                CHECK(c.occupied); // 1.78: driver bit
            }
            if (c.kind == nf::ContainerKind::Vending) { ++vending; CHECK(c.label == "Vending"); } // 1.78
            if (c.kind == nf::ContainerKind::Campfire) { ++campfires; CHECK(c.label == "Campfire"); }
            if (c.kind == nf::ContainerKind::NitroBarrel) { ++barrels; CHECK(c.label == "Nitro Barrel"); }
            if (c.kind == nf::ContainerKind::Zipline) { ++ziplines; CHECK(c.label == "Zipline"); }
            if (c.actor == region + kChestSearchedActor) sawSearched = true;
            if (c.actor == region + kPickupEffectActor) sawEffect = true;
            if (c.actor == region + kChestActor) {
                CHECK(c.kind == nf::ContainerKind::Chest);
                CHECK(c.rarity == 4);
                CHECK_NEAR(c.location.x, 1400.0, 1e-6);
                CHECK_NEAR(c.distance, std::sqrt(400.0 * 400.0 + 100.0 * 100.0 + 80.0 * 80.0) / 100.0, 1e-6);
            }
            if (c.actor == region + kChestNumberedActor) CHECK(c.kind == nf::ContainerKind::Chest);
        }
        CHECK(chests == 2);
        CHECK(ammo == 1);
        CHECK(supply == 1);
        CHECK(vehicles == 1);
        CHECK(vending == 1 && campfires == 1 && barrels == 1 && ziplines == 1); // 1.78
        CHECK(!sawSearched && !sawEffect);
    }

    // 1.77: without GNames the old pickup-only walk still works.
    {
        nf::Offsets noNames = off;
        noNames.gnames = 0;
        game.setOffsets(noNames);
        std::vector<nf::LootItem> worldLoot;
        std::vector<nf::ContainerItem> containers;
        CHECK(game.readWorld(worldLoot, containers, cam));
        CHECK(worldLoot.size() == 1);
        CHECK(containers.empty());
        game.setOffsets(off);
    }

    // Swapping offsets on a live Game works, and a bad gEngine fails bootstrap.
    nf::Offsets swapped = off;
    swapped.gEngine = 0x10;
    game.setOffsets(swapped);
    CHECK(game.offsets().gEngine == 0x10);
    CHECK(!game.bootstrap());
    game.setOffsets(off);
    CHECK(game.bootstrap());

    // Write path: read-only handle refuses, enableWrite() allows a write.
    CHECK(!proc.writable());
    CHECK(!proc.writeT<uint64_t>(region + kScratch, 1ull));
    CHECK(proc.enableWrite());
    CHECK(proc.writable());
    CHECK(proc.writeT<uint64_t>(region + kScratch, 0x1122334455667788ull));
    uint64_t scratch = 0;
    CHECK(proc.readT<uint64_t>(region + kScratch, scratch));
    CHECK(scratch == 0x1122334455667788ull);

    // Stop the fixture and check the write landed in its memory.
    CHECK(fixtureWriteFile(stopPath, "stop\n"));
    const DWORD wait = WaitForSingleObject(pi.hProcess, 10000);
    CHECK(wait == WAIT_OBJECT_0);
    const std::string result = fixtureReadFile(resultPath);
    CHECK(result.find("scratch=1122334455667788") != std::string::npos);
    CHECK(!proc.alive());
    CHECK(!proc.attachPid(fixturePid));
    proc.detach();
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::filesystem::remove_all(tempDir, ec);
}

// ---- 1.91: repo agent, 1.92 upgrades -----------------------------------------

static std::string agentReadAll(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static void agentWriteAll(const std::filesystem::path& p, const std::string& text)
{
    std::error_code ec;
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << text;
}

static std::string agentOffsetsText()
{
    std::string text = agentReadAll("offsets.json");
    if (text.empty()) text = agentReadAll(std::filesystem::path(app::exeDir()) / "offsets.json");
    if (text.empty()) text = agentReadAll(std::filesystem::path(app::exeDir()) / ".." / "offsets.json");
    return text;
}

static std::string agentFixtureReadme()
{
    return R"NF(# nightfall

[![Download nightfall.exe](https://img.shields.io/badge/Download-v9.9-2f855a?style=for-the-badge&logo=github)](https://github.com/ezurinho/nightfall-fortnite/releases/latest)

## Quick start

```bat
build.bat        :: build nightfall.exe
tests.bat        :: headless checks (120 checks, 0 failures at 9.9)
```

## Repo agent

nightfall has a small self-learning agent. Memory: `agent-memory.json`.
Commands: `--agent-run`, `--agent-dry-run`, `--agent-status`, `--agent-json`.
Report line: `agent: Fix README claims · hit rate 67% (4/6) · 1 blocked`.

## Tested and not tested

- Tested headless: `tests.bat` prints **120 checks, 0 failures** at 9.9.

## Layout

```
src/selfupdate.cpp   version string
src/agent.hpp        repo agent
offsets.json         offsets
agent-memory.json    agent memory
```
)NF";
}

static std::string agentFixtureResult(int total, int failed)
{
    nlohmann::json j;
    j["version"] = "9.9";
    j["command"] = "tests.bat";
    j["total"] = total;
    j["passed"] = total - failed;
    j["failed"] = failed;
    j["skipped"] = 0;
    j["failures"] = nlohmann::json::array();
    if (failed > 0) j["failures"].push_back("fixture failure line");
    return j.dump(2) + "\n";
}

struct AgentFixture {
    std::filesystem::path root;

    void make()
    {
        std::error_code ec;
        root = std::filesystem::temp_directory_path(ec) / "nightfall-agent-test";
        std::filesystem::remove_all(root, ec);
        std::filesystem::create_directories(root / "src", ec);
        std::filesystem::create_directories(root / "docs", ec);
        std::filesystem::create_directories(root / "tools", ec);
        std::filesystem::create_directories(root / "build", ec);
        std::filesystem::create_directories(root / ".github" / "workflows", ec);
        std::filesystem::create_directories(root / "third_party" / "imgui", ec);
        std::filesystem::create_directories(root / "third_party" / "json" / "nlohmann", ec);
        agentWriteAll(root / "src" / "selfupdate.cpp", "namespace app {\nconst char* versionString()\n{\n    return \"9.9\";\n}\n}\n");
        agentWriteAll(root / "src" / "agent.hpp", "// fixture agent header\n");
        agentWriteAll(root / "README.md", agentFixtureReadme());
        agentWriteAll(root / "CHANGELOG.md", "# nightfall changelog\n\n## 9.9 - fixture\n\n- fixture entry; 120 checks.\n\n## 9.8 - old\n\n- old entry.\n");
        agentWriteAll(root / ".gitignore", "build/\nout/\n*.obj\n*.exe\n*.pdb\nSHA256SUMS.txt\n");
        agentWriteAll(root / "SECURITY.md", "# Security\n\nOnly the latest release, `v9.9` and newer, gets fixes.\n");
        agentWriteAll(root / "docs" / "OFFSETS-CURRENT.md", "# Offsets\n\n## 1. 9.9 notes (2026-12-29)\n\nNo new memory offsets were added in 9.9.\n");
        agentWriteAll(root / "docs" / "RESEARCH-NOTES.md", "# Research\n\n## 9.9 research: fixture\n\nFixture research notes.\n");
        agentWriteAll(root / "offsets.json", agentOffsetsText());
        agentWriteAll(root / "build" / "last-test-result.json", agentFixtureResult(120, 0));
        agentWriteAll(root / "tools" / "sign-update.mjs", "// fixture signer\n");
        agentWriteAll(root / "tools" / "release-notes.mjs", "// fixture release notes\n");
        agentWriteAll(root / ".github" / "workflows" / "release.yml",
            "name: release\n\non:\n  push:\n    tags: ['v*']\n\njobs:\n  release:\n    runs-on: windows-latest\n    steps:\n"
            "      - name: Tests\n        run: tests.bat\n"
            "      - name: Build\n        run: build.bat\n"
            "      - name: Version\n        run: |\n          nightfall.exe --version\n          if ($line -ne \"nightfall $version\") { exit 1 }\n"
            "      - name: Sign and notes\n        run: |\n          node tools/sign-update.mjs SHA256SUMS.txt SHA256SUMS.txt.sig\n          node tools/release-notes.mjs $version\n"
            "      - name: Publish\n        run: gh release create $tag nightfall.exe offsets.json README.md SHA256SUMS.txt SHA256SUMS.txt.sig\n");
        agentWriteAll(root / ".github" / "workflows" / "windows.yml", "name: windows\n");
        agentWriteAll(root / ".github" / "workflows" / "offsets-check.yml", "name: offsets-check\n");
        agentWriteAll(root / "third_party" / "imgui" / "imgui.cpp", "// vendored imgui\n");
        agentWriteAll(root / "third_party" / "json" / "nlohmann" / "json.hpp", "// vendored json\n");
    }

    void cleanup() const
    {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
};

static const agent::Check* agentCheck(const agent::Observation& obs, const std::string& name)
{
    return agent::findCheck(obs, name);
}

static agent::Candidate agentCandidate(const agent::Observation& obs, const std::string& kind)
{
    const agent::Memory empty;
    const std::vector<agent::Candidate> list = agent::decide(obs, &empty);
    for (const auto& c : list) {
        if (c.kind == kind) return c;
    }
    return agent::Candidate{};
}

static void agentReplaceOnce(std::string& text, const std::string& from, const std::string& to)
{
    const size_t p = text.find(from);
    if (p != std::string::npos) text.replace(p, from.size(), to);
}

static void testRound34_91()
{
    using namespace agent;

    // 1.91: initial rate is 0.5, scores use it, empty status line.
    {
        Memory fresh;
        CHECK(rateFor(fresh, "fix_readme_truth") == 0.5);
        CHECK(rateFor(fresh, "any_kind") == 0.5);
        CHECK_NEAR(scoreFor(0.8, fresh, "fix_readme_truth"), 0.8 * 0.625, 1e-9);
        Candidate c;
        c.kind = "fix_readme_truth";
        c.context = "readme_truth";
        c.base = 0.95;
        c.score = scoreFor(c.base, fresh, c.kind);
        CHECK_NEAR(c.score, 0.95 * 0.625, 1e-9);
        const MemorySummary empty = summarize(fresh);
        CHECK(empty.hit_rate == 0.0);
        CHECK(empty.wins == 0 && empty.tries == 0 && empty.blocked == 0);
        CHECK(!empty.has_last);
        CHECK(agentLine(fresh) == "agent: idle \u00b7 hit rate 0% (0/0) \u00b7 0 blocked");
        CHECK(agentLine(fresh).find("\u00b7") != std::string::npos);
        CHECK(kindTitle("fix_readme_truth") == "Fix README claims");
        CHECK(kindTitle("bump_version_consistency") == "Version sync");
        CHECK(kindTitle("") == "idle");
        // 4 wins in 6 tries rounds to 67% like the shared spec example.
        Memory mixed;
        mixed.stats["fix_readme_truth"] = KindStats{ 4, 2, 6, "ts" };
        const MemorySummary s = summarize(mixed);
        CHECK(s.wins == 4 && s.tries == 6);
        CHECK_NEAR(s.hit_rate, 4.0 / 6.0, 1e-9);
        CHECK(reportLineFor("Fix README claims", s) == "agent: Fix README claims \u00b7 hit rate 67% (4/6) \u00b7 0 blocked");
        mixed.blocked.push_back(BlockedEntry{ "fix_english_text", "english_check", 2, "since" });
        CHECK(reportLineFor("Fix README claims", summarize(mixed)) == "agent: Fix README claims \u00b7 hit rate 67% (4/6) \u00b7 1 blocked");
        CHECK(reportLineFor("", summarize(Memory{})) == "agent: nothing to do \u00b7 hit rate 0% (0/0) \u00b7 0 blocked");
    }

    // Memory save, load, atomic write and schema validation.
    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "nightfall-agent-memory-test";
    {
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        std::filesystem::create_directories(tmpDir, ec);
    }
    const std::string memPath = (tmpDir / "agent-memory.json").string();
    {
        bool ok = false;
        std::string why;
        loadMemory(memPath, &ok, &why);
        CHECK(!ok);
        CHECK(why.find("missing") != std::string::npos);
        Memory m;
        m.stats["fix_readme_truth"] = KindStats{ 3, 1, 4, "2026-12-29T20:00:00Z" };
        m.blocked.push_back(BlockedEntry{ "fix_english_text", "english_check", 2, "2026-12-29T19:00:00Z" });
        m.history.push_back(HistoryEntry{ "2026-12-29T20:00:00Z", "fix_readme_truth", "readme_truth", 0.59, true, "fixed" });
        CHECK(saveMemory(memPath, m));
        CHECK(fileExists(memPath));
        CHECK(!fileExists(memPath + ".tmp"));
        const Memory loaded = loadMemory(memPath, &ok, &why);
        CHECK(ok);
        CHECK(why.empty());
        CHECK(loaded.version == 1);
        CHECK(loaded.stats.at("fix_readme_truth").wins == 3);
        CHECK(loaded.stats.at("fix_readme_truth").losses == 1);
        CHECK(loaded.stats.at("fix_readme_truth").tries == 4);
        CHECK(loaded.stats.at("fix_readme_truth").last == "2026-12-29T20:00:00Z");
        CHECK(loaded.blocked.size() == 1 && loaded.blocked[0].kind == "fix_english_text");
        CHECK(loaded.blocked[0].failures == 2 && loaded.blocked[0].context == "english_check");
        CHECK(loaded.history.size() == 1 && loaded.history[0].ok && loaded.history[0].detail == "fixed");
        CHECK(isBlocked(loaded, "fix_english_text", "english_check"));
        CHECK(!isBlocked(loaded, "fix_english_text", "other_context"));
        const nlohmann::json j = nlohmann::json::parse(agentReadAll(memPath));
        CHECK(j["version"] == 1);
        CHECK(j["stats"]["fix_readme_truth"]["wins"] == 3);
        CHECK(j["stats"]["fix_readme_truth"]["losses"] == 1);
        CHECK(j["stats"]["fix_readme_truth"]["tries"] == 4);
        CHECK(j["blocked"][0]["failures"] == 2);
        CHECK(j["history"][0]["ok"] == true);
        // Corrupt memory is reported honestly.
        agentWriteAll(memPath, "not json");
        loadMemory(memPath, &ok, &why);
        CHECK(!ok);
        CHECK(why.find("not valid JSON") != std::string::npos);
        // Wrong schema version is reported.
        agentWriteAll(memPath, "{\"version\":2,\"stats\":{},\"blocked\":[],\"history\":[]}");
        loadMemory(memPath, &ok, &why);
        CHECK(!ok);
        CHECK(why.find("version") != std::string::npos);
        // A blocked entry below 2 failures is not valid.
        agentWriteAll(memPath, "{\"version\":1,\"stats\":{},\"blocked\":[{\"kind\":\"k\",\"context\":\"c\",\"failures\":1,\"since\":\"t\"}],\"history\":[]}");
        loadMemory(memPath, &ok, &why);
        CHECK(!ok);
        CHECK(why.find("failures") != std::string::npos);
        // History over 200 entries is trimmed on load and flagged.
        {
            Memory big;
            for (int i = 0; i < 205; ++i)
                big.history.push_back(HistoryEntry{ "ts" + std::to_string(i), "k", "c", 0.5, true, "d" });
            saveMemory(memPath, big);
            const Memory trimmed = loadMemory(memPath, &ok, &why);
            CHECK(!ok);
            CHECK(why.find("200") != std::string::npos);
            CHECK(trimmed.history.size() == 200);
            CHECK(trimmed.history.back().ts == "ts204");
            CHECK(trimmed.history.front().ts == "ts5");
        }
        std::error_code ec;
        std::filesystem::remove(memPath, ec);
    }

    AgentFixture fx;
    fx.make();
    Options fo;
    fo.root = fx.root.string();

    // Observe the fixture: every check passes except memory_valid (no memory yet).
    {
        const Observation obs = observe(fo);
        CHECK(obs.root == fx.root.string());
        CHECK(obs.version == "9.9");
        CHECK(obs.tests.known);
        CHECK(obs.tests.total == 120 && obs.tests.passed == 120 && obs.tests.failed == 0 && obs.tests.skipped == 0);
        CHECK(obs.tests.command == "tests.bat");
        CHECK(obs.timestamp.size() == 20 && obs.timestamp.back() == 'Z');
        CHECK(obs.timestamp[4] == '-' && obs.timestamp[7] == '-' && obs.timestamp[10] == 'T' && obs.timestamp[13] == ':' && obs.timestamp[16] == ':');
        CHECK(obs.checks.size() == 16);
        CHECK(agentCheck(obs, "version_consistency") && agentCheck(obs, "version_consistency")->ok);
        CHECK(agentCheck(obs, "readme_truth") && agentCheck(obs, "readme_truth")->ok);
        CHECK(agentCheck(obs, "changelog_truth") && agentCheck(obs, "changelog_truth")->ok);
        CHECK(agentCheck(obs, "readme_layout") && agentCheck(obs, "readme_layout")->ok);
        CHECK(agentCheck(obs, "agent_docs") && agentCheck(obs, "agent_docs")->ok);
        CHECK(agentCheck(obs, "offsets_check") && agentCheck(obs, "offsets_check")->ok);
        CHECK(agentCheck(obs, "settings_check") && agentCheck(obs, "settings_check")->ok);
        CHECK(agentCheck(obs, "english_check") && agentCheck(obs, "english_check")->ok);
        CHECK(agentCheck(obs, "docs_freshness") && agentCheck(obs, "docs_freshness")->ok);
        CHECK(agentCheck(obs, "memory_valid") && !agentCheck(obs, "memory_valid")->ok);
        CHECK(agentCheck(obs, "tests_result") && agentCheck(obs, "tests_result")->ok);
        CHECK(agentCheck(obs, "ci_workflows") && agentCheck(obs, "ci_workflows")->ok);
        CHECK(agentCheck(obs, "workflow_pins") && agentCheck(obs, "workflow_pins")->ok);
        CHECK(agentCheck(obs, "deps_vendored") && agentCheck(obs, "deps_vendored")->ok);
        CHECK(agentCheck(obs, "gitignore_hygiene") && agentCheck(obs, "gitignore_hygiene")->ok);
        CHECK(obs.checksOk == 15);
        CHECK(obs.observeMs >= 0.0);
        CHECK(obs.ci.find("3 of 3 workflows") != std::string::npos);
        CHECK(obs.ci.find("last run unknown") != std::string::npos);
        CHECK(obs.deps.pinned == 2 && obs.deps.missing == 0 && obs.deps.outdated == 0);
        CHECK(obs.deps.detail.find("2 of 2 vendored") != std::string::npos);
        CHECK(obs.errors.size() == 1);
        CHECK(obs.errors[0].find("memory_valid") != std::string::npos);
        CHECK(agentCheck(obs, "version_consistency")->detail.find("9.9") != std::string::npos);
        CHECK(agentCheck(obs, "offsets_check")->detail.find("Fortnite+Release-44.10") != std::string::npos);
        CHECK(agentCheck(obs, "tests_result")->detail == "120/120 passed, 0 failed (tests.bat)");
    }

    // Decide: only fix_agent_memory is emitted when memory is missing.
    {
        const Observation obs = observe(fo);
        const Memory empty;
        const std::vector<Candidate> list = decide(obs, &empty);
        CHECK(!list.empty());
        CHECK(list.size() == 1);
        const Candidate& top = list.front();
        CHECK(top.id == "fix_agent_memory@memory_valid");
        CHECK(top.kind == "fix_agent_memory");
        CHECK(top.context == "memory_valid");
        CHECK(top.title == "Repair agent memory");
        CHECK(top.reason.find("missing") != std::string::npos);
        CHECK_NEAR(top.base, 0.80, 1e-9);
        CHECK_NEAR(top.score, 0.80 * 0.625, 1e-9);
        CHECK(!top.expected.empty());
    }

    // Learn: successes raise the rate and the score, failures lower it.
    {
        Options lo = fo;
        lo.memoryPath = memPath;
        lo.timestamp = "2026-12-29T20:00:00Z";
        Candidate good;
        good.id = "fix_readme_truth@readme_truth";
        good.kind = "fix_readme_truth";
        good.context = "readme_truth";
        good.base = 0.95;
        good.score = scoreFor(good.base, Memory{}, good.kind);
        CHECK_NEAR(good.score, 0.59375, 1e-9);
        const Memory m1 = learn(good, result(true, true, "fixed"), lo);
        CHECK(m1.stats.at("fix_readme_truth").wins == 1);
        CHECK(m1.stats.at("fix_readme_truth").losses == 0);
        CHECK(m1.stats.at("fix_readme_truth").tries == 1);
        CHECK(m1.stats.at("fix_readme_truth").last == "2026-12-29T20:00:00Z");
        CHECK_NEAR(rateFor(m1, "fix_readme_truth"), 2.0 / 3.0, 1e-9);
        CHECK(scoreFor(0.95, m1, "fix_readme_truth") > good.score);
        CHECK_NEAR(scoreFor(0.95, m1, "fix_readme_truth"), 0.95 * 0.75, 1e-9);
        CHECK(m1.history.size() == 1);
        CHECK(m1.history[0].ok && m1.history[0].kind == "fix_readme_truth" && m1.history[0].detail == "fixed");
        CHECK(m1.blocked.empty());
        // Persists across loads.
        bool ok = false;
        const Memory reloaded = loadMemory(memPath, &ok);
        CHECK(ok);
        CHECK(reloaded.stats.at("fix_readme_truth").wins == 1);
        CHECK(reloaded.history.size() == 1);

        // Two failures of the same kind + context block the action.
        Candidate bad;
        bad.id = "fix_english_text@english_check";
        bad.kind = "fix_english_text";
        bad.context = "english_check";
        bad.base = 0.85;
        bad.score = scoreFor(bad.base, m1, bad.kind);
        Options lo2 = lo;
        lo2.timestamp = "2026-12-29T20:01:00Z";
        const Memory m2 = learn(bad, result(false, false, "still Spanish"), lo2);
        CHECK(m2.blocked.empty());
        CHECK(m2.stats.at("fix_english_text").losses == 1);
        CHECK_NEAR(rateFor(m2, "fix_english_text"), 1.0 / 3.0, 1e-9);
        CHECK(scoreFor(0.85, m2, "fix_english_text") < bad.score);
        Options lo3 = lo;
        lo3.timestamp = "2026-12-29T20:02:00Z";
        const Memory m3 = learn(bad, result(false, false, "still Spanish"), lo3);
        CHECK(m3.blocked.size() == 1);
        CHECK(m3.blocked[0].kind == "fix_english_text");
        CHECK(m3.blocked[0].context == "english_check");
        CHECK(m3.blocked[0].failures == 2);
        CHECK(m3.blocked[0].since == "2026-12-29T20:01:00Z");
        CHECK(isBlocked(m3, "fix_english_text", "english_check"));
        CHECK(m3.stats.at("fix_english_text").losses == 2);
        CHECK(m3.stats.at("fix_english_text").tries == 2);
        CHECK(m3.history.size() == 3);
        // A failure in another context does not block this one.
        Candidate other = bad;
        other.context = "docs";
        Options lo4 = lo;
        lo4.timestamp = "2026-12-29T20:03:00Z";
        const Memory m4 = learn(other, result(false, false, "manual"), lo4);
        CHECK(m4.blocked.size() == 1);
        CHECK(!isBlocked(m4, "fix_english_text", "docs"));
        // A success clears the block and raises the rate again.
        Options lo5 = lo;
        lo5.timestamp = "2026-12-29T20:04:00Z";
        const Memory m5 = learn(bad, result(true, true, "fixed now"), lo5);
        CHECK(m5.blocked.empty());
        CHECK(!isBlocked(m5, "fix_english_text", "english_check"));
        CHECK(m5.stats.at("fix_english_text").wins == 1);
        CHECK(m5.stats.at("fix_english_text").losses == 3);
        CHECK(m5.stats.at("fix_english_text").tries == 4);
        CHECK_NEAR(rateFor(m5, "fix_english_text"), 2.0 / 6.0, 1e-9);
        CHECK(m5.history.size() == 5);
        CHECK(m5.history.back().ok);
        // History is capped at 200 newest entries.
        Options lo6 = lo;
        Candidate health;
        health.kind = "memory_health";
        health.context = "memory_health";
        health.base = 0.2;
        health.score = 0.1;
        Memory m6;
        for (int i = 0; i < 205; ++i) {
            lo6.timestamp = "2026-12-29T21:" + std::string(i < 10 ? "0" : "") + std::to_string(i) + ":00Z";
            m6 = learn(health, result(true, false, "healthy"), lo6);
        }
        CHECK(m6.history.size() == 200);
        CHECK(m6.history.back().ts == "2026-12-29T21:204:00Z");
        CHECK(m6.history.front().ts == "2026-12-29T21:05:00Z");
        CHECK(m6.stats.at("memory_health").tries == 205);
        CHECK(m6.stats.at("memory_health").wins == 205);
        // Reset archives the old memory and starts fresh.
        Options ro = lo;
        ro.timestamp = "2026-12-29T22:00:00Z";
        const std::string archive = resetMemory(ro);
        CHECK(archive.find("agent-memory.archive-20261229T220000Z.json") != std::string::npos);
        CHECK(fileExists(archive));
        const Memory afterReset = loadMemory(memPath, &ok);
        CHECK(ok);
        CHECK(afterReset.history.empty());
        CHECK(afterReset.stats.empty());
        CHECK(afterReset.blocked.empty());
        const nlohmann::json archived = nlohmann::json::parse(agentReadAll(archive));
        CHECK(archived["history"].size() == 200);
        std::error_code ec;
        std::filesystem::remove(memPath, ec);
        std::filesystem::remove(archive, ec);
    }

    // Dry run changes nothing, real cycle fixes memory and records the outcome.
    {
        const Observation obs = observe(fo);
        const Memory emptyMemory;
        const std::vector<Candidate> list = decide(obs, &emptyMemory);
        CHECK(list.size() == 1 && list[0].kind == "fix_agent_memory");
        Options dry = fo;
        dry.dryRun = true;
        const CycleReport dryReport = run_cycle(dry);
        CHECK(dryReport.dryRun);
        CHECK(dryReport.hasChosen);
        CHECK(dryReport.chosen.kind == "fix_agent_memory");
        CHECK(!dryReport.result.ok && !dryReport.result.changed);
        CHECK(dryReport.report_line == "agent: Repair agent memory \u00b7 hit rate 0% (0/0) \u00b7 0 blocked");
        CHECK(!fileExists(joinPath(fx.root.string(), "agent-memory.json")));
        CHECK(!fileExists(joinPath(fx.root.string(), "offsets.json.tmp")));
        CHECK(dryReport.observation.checks.size() == 16);

        const CycleReport first = run_cycle(fo);
        CHECK(first.hasChosen);
        CHECK(first.chosen.kind == "fix_agent_memory");
        CHECK(first.result.ok && first.result.changed);
        CHECK(fileExists(joinPath(fx.root.string(), "agent-memory.json")));
        bool ok = false;
        Memory mem = loadMemory(joinPath(fx.root.string(), "agent-memory.json"), &ok);
        CHECK(ok);
        CHECK(mem.history.size() == 1);
        CHECK(mem.history.back().kind == "fix_agent_memory" && mem.history.back().ok);
        CHECK(mem.stats.at("fix_agent_memory").wins == 1 && mem.stats.at("fix_agent_memory").tries == 1);
        CHECK(first.memory.hit_rate == 1.0 && first.memory.wins == 1 && first.memory.tries == 1 && first.memory.blocked == 0);
        CHECK(first.report_line == "agent: Repair agent memory \u00b7 hit rate 100% (1/1) \u00b7 0 blocked");
        CHECK(first.memory.has_last && first.memory.last.kind == "fix_agent_memory");
        CHECK(first.report_line.find("hit rate 100% (1/1)") != std::string::npos);

        // Second cycle: memory is valid, so memory_health runs and changes nothing.
        const CycleReport second = run_cycle(fo);
        CHECK(second.hasChosen);
        CHECK(second.chosen.kind == "memory_health");
        CHECK(second.result.ok && !second.result.changed);
        CHECK(second.memory.wins == 2 && second.memory.tries == 2 && second.memory.hit_rate == 1.0);
        CHECK(second.report_line == "agent: Memory health check \u00b7 hit rate 100% (2/2) \u00b7 0 blocked");
        const MemorySummary st = status(fo);
        CHECK(st.has_last && st.last.kind == "memory_health");
        CHECK(st.wins == 2 && st.tries == 2 && st.blocked == 0);
        CHECK(st.line == "agent: Memory health check \u00b7 hit rate 100% (2/2) \u00b7 0 blocked");
        CHECK(st.per_kind.size() == 2);
        CHECK(st.per_kind.at("memory_health").wins == 1);
        CHECK(st.per_kind.at("memory_health").tries == 1);
        CHECK(st.per_kind.at("fix_agent_memory").wins == 1);
        CHECK(panelLine(fo.root) == st.line);
        // Re-running the same action is idempotent.
        const Candidate health = agentCandidate(observe(fo), "memory_health");
        CHECK(health.kind == "memory_health");
        const ActionResult again = act(health, fo);
        CHECK(again.ok && !again.changed);
        // JSON output shapes.
        const nlohmann::json rj = reportJson(second);
        CHECK(rj.contains("observation") && rj.contains("candidates") && rj.contains("chosen"));
        CHECK(rj.contains("result") && rj.contains("memory") && rj.contains("report_line"));
        CHECK(rj["dry_run"] == false);
        CHECK(rj["chosen"]["kind"] == "memory_health");
        CHECK(rj["memory"]["hit_rate"] == 1.0);
        CHECK(rj["memory"]["per_kind"].contains("memory_health"));
        CHECK(rj["observation"]["version"] == "9.9");
        CHECK(rj["observation"]["tests"]["total"] == 120);
        CHECK(rj["observation"]["checks"].size() == 16);
        CHECK(rj["observation"]["checks_ok"] == 16);
        CHECK(rj["observation"]["observe_ms"].get<double>() >= 0.0);
        CHECK(rj.contains("explored") && rj["explored"] == false);
        CHECK(rj.contains("retried") && rj["retried"] == false);
        CHECK(rj.contains("blocked_skipped") && rj["blocked_skipped"] == 0);
        CHECK(rj["observation"]["deps"]["pinned"] == 2);
        CHECK(rj["observation"]["errors"].empty());
        const nlohmann::json sj = statusJson(st);
        CHECK(sj["hit_rate"] == 1.0 && sj["wins"] == 2 && sj["tries"] == 2 && sj["blocked"] == 0);
        CHECK(sj["last"]["kind"] == "memory_health");
        CHECK(sj["line"] == st.line);
        const nlohmann::json oj = observationJson(second.observation);
        CHECK(oj["timestamp"].get<std::string>().size() == 20);
        CHECK(oj["ci"].get<std::string>().find("workflows") != std::string::npos);
    }

    // Version consistency: bump_version_consistency fixes README and SECURITY.
    {
        const std::filesystem::path readmePath = fx.root / "README.md";
        const std::filesystem::path securityPath = fx.root / "SECURITY.md";
        const std::filesystem::path changelogPath = fx.root / "CHANGELOG.md";
        std::string readme = agentReadAll(readmePath);
        agentReplaceOnce(readme, "Download-v9.9", "Download-v9.8");
        agentReplaceOnce(readme, "failures at 9.9)", "failures at 9.8)");
        agentReplaceOnce(readme, "0 failures** at 9.9.", "0 failures** at 9.8.");
        readme += "\n9.8 adds no new memory offsets in old builds.\n";
        agentWriteAll(readmePath, readme);
        agentWriteAll(securityPath, "# Security\n\nOnly the latest release, `v9.8` and newer, gets fixes.\n");
        Observation obs = observe(fo);
        CHECK(!agentCheck(obs, "version_consistency")->ok);
        CHECK(agentCheck(obs, "version_consistency")->detail.find("README badge says v9.8") != std::string::npos);
        CHECK(agentCheck(obs, "version_consistency")->detail.find("SECURITY.md says v9.8") != std::string::npos);
        CHECK(agentCheck(obs, "version_consistency")->detail.find("9.8 adds no new memory offsets") != std::string::npos);
        const Candidate bump = agentCandidate(obs, "bump_version_consistency");
        CHECK(bump.kind == "bump_version_consistency");
        CHECK(bump.title == "Sync version docs to 9.9");
        // The top candidate is the version bump.
        const Memory fixtureMemState = loadMemory(joinPath(fx.root.string(), "agent-memory.json"));
        const std::vector<Candidate> list = decide(obs, &fixtureMemState);
        CHECK(!list.empty() && list.front().kind == "bump_version_consistency");
        // Dry run computes the change without writing.
        Options dry = fo;
        dry.dryRun = true;
        const ActionResult dryAct = act(bump, dry);
        CHECK(dryAct.ok && dryAct.changed);
        CHECK(dryAct.detail.find("dry run") != std::string::npos);
        CHECK(agentReadAll(readmePath) == readme);
        // Real act updates README and SECURITY.
        const ActionResult fixed = act(bump, fo);
        CHECK(fixed.ok && fixed.changed);
        CHECK(agentReadAll(readmePath).find("Download-v9.9") != std::string::npos);
        CHECK(agentReadAll(readmePath).find("(120 checks, 0 failures at 9.9)") != std::string::npos);
        CHECK(agentReadAll(readmePath).find("**120 checks, 0 failures** at 9.9.") != std::string::npos);
        CHECK(agentReadAll(readmePath).find("9.9 adds no new memory offsets") != std::string::npos);
        CHECK(agentReadAll(securityPath).find("`v9.9` and newer") != std::string::npos);
        obs = observe(fo);
        CHECK(agentCheck(obs, "version_consistency")->ok);
        CHECK(agentCheck(obs, "readme_truth")->ok);
        const ActionResult fixedAgain = act(bump, fo);
        CHECK(fixedAgain.ok && !fixedAgain.changed);
        // CHANGELOG mismatch is reported honestly and never invented.
        std::string changelog = agentReadAll(changelogPath);
        agentReplaceOnce(changelog, "## 9.9 - fixture", "## 9.8 - old");
        agentWriteAll(changelogPath, changelog);
        obs = observe(fo);
        CHECK(!agentCheck(obs, "version_consistency")->ok);
        CHECK(agentCheck(obs, "version_consistency")->detail.find("CHANGELOG top entry says 9.8") != std::string::npos);
        const Candidate bumpChangelog = agentCandidate(obs, "bump_version_consistency");
        const ActionResult changelogResult = act(bumpChangelog, fo);
        CHECK(!changelogResult.ok && !changelogResult.changed);
        CHECK(changelogResult.detail.find("CHANGELOG") != std::string::npos);
        agentWriteAll(changelogPath, "# nightfall changelog\n\n## 9.9 - fixture\n\n- fixture entry; 120 checks.\n\n## 9.8 - old\n\n- old entry.\n");
        CHECK(agentCheck(observe(fo), "version_consistency")->ok);
    }

    // README truth: counts follow the saved test result and the agent section.
    {
        const std::filesystem::path readmePath = fx.root / "README.md";
        const std::filesystem::path resultPath = fx.root / "build" / "last-test-result.json";
        agentWriteAll(resultPath, agentFixtureResult(150, 0));
        Observation obs = observe(fo);
        CHECK(obs.tests.total == 150);
        CHECK(!agentCheck(obs, "readme_truth")->ok);
        CHECK(agentCheck(obs, "readme_truth")->detail.find("last test result has 150") != std::string::npos);
        const Candidate fixReadme = agentCandidate(obs, "fix_readme_truth");
        CHECK(fixReadme.kind == "fix_readme_truth");
        CHECK(fixReadme.title == "Fix README claims");
        const ActionResult r1 = act(fixReadme, fo);
        CHECK(r1.ok && r1.changed);
        CHECK(agentReadAll(readmePath).find("(150 checks, 0 failures at 9.9)") != std::string::npos);
        CHECK(agentReadAll(readmePath).find("**150 checks, 0 failures** at 9.9.") != std::string::npos);
        CHECK(agentCheck(observe(fo), "readme_truth")->ok);
        const ActionResult r2 = act(fixReadme, fo);
        CHECK(r2.ok && !r2.changed);
        // Missing Repo agent section is appended.
        std::string readme = agentReadAll(readmePath);
        agentReplaceOnce(readme, "## Repo agent", "## Notes");
        agentWriteAll(readmePath, readme);
        obs = observe(fo);
        CHECK(!agentCheck(obs, "readme_truth")->ok);
        CHECK(agentCheck(obs, "readme_truth")->detail.find("Repo agent") != std::string::npos);
        const ActionResult r3 = act(fixReadme, fo);
        CHECK(r3.ok && r3.changed);
        CHECK(agentReadAll(readmePath).find("## Repo agent") != std::string::npos);
        CHECK(agentReadAll(readmePath).find("agent-memory.json") != std::string::npos);
        CHECK(agentReadAll(readmePath).find("--agent-run") != std::string::npos);
        CHECK(agentCheck(observe(fo), "readme_truth")->ok);
        CHECK(!act(fixReadme, fo).changed);
        // Failing tests are never hidden by rewriting README.
        agentWriteAll(resultPath, agentFixtureResult(150, 3));
        obs = observe(fo);
        CHECK(!agentCheck(obs, "readme_truth")->ok);
        CHECK(!agentCheck(obs, "tests_result")->ok);
        const ActionResult r4 = act(fixReadme, fo);
        CHECK(!r4.ok && !r4.changed);
        CHECK(r4.detail.find("failures") != std::string::npos);
        const Candidate fixTests = agentCandidate(obs, "fix_failing_tests");
        CHECK(fixTests.kind == "fix_failing_tests");
        const ActionResult r5 = act(fixTests, fo);
        CHECK(!r5.ok && !r5.changed);
        CHECK(r5.detail.find("3 failures") != std::string::npos);
        agentWriteAll(resultPath, agentFixtureResult(120, 0));
        CHECK(!agentCheck(observe(fo), "readme_truth")->ok); // README still says 150
        CHECK(act(fixReadme, fo).ok);
        CHECK(agentCheck(observe(fo), "readme_truth")->ok);
    }

    // Settings check: out-of-range values are clamped, bad types reset.
    {
        const std::filesystem::path offsetsPath = fx.root / "offsets.json";
        const std::string original = agentReadAll(offsetsPath);
        nlohmann::json j = nlohmann::json::parse(original);
        j["settings"]["aim_lead_pct"] = 999;
        j["settings"]["trigger_burst"] = 0;
        j["settings"]["aim_fov"] = 5.0;
        j["settings"]["self_hud"] = "yes";
        agentWriteAll(offsetsPath, j.dump(2) + "\n");
        const std::string broken = agentReadAll(offsetsPath);
        Observation obs = observe(fo);
        CHECK(!agentCheck(obs, "settings_check")->ok);
        CHECK(agentCheck(obs, "settings_check")->detail.find("aim_lead_pct") != std::string::npos);
        CHECK(agentCheck(obs, "settings_check")->detail.find("trigger_burst") != std::string::npos);
        CHECK(agentCheck(obs, "settings_check")->detail.find("self_hud") != std::string::npos);
        const Candidate fixSettings = agentCandidate(obs, "fix_settings_defaults");
        CHECK(fixSettings.kind == "fix_settings_defaults");
        Options dry = fo;
        dry.dryRun = true;
        const ActionResult dryAct = act(fixSettings, dry);
        CHECK(dryAct.ok && dryAct.changed);
        CHECK(agentReadAll(offsetsPath) == broken);
        const ActionResult fixed = act(fixSettings, fo);
        CHECK(fixed.ok && fixed.changed);
        const nlohmann::json repaired = nlohmann::json::parse(agentReadAll(offsetsPath));
        CHECK(repaired["settings"]["aim_lead_pct"] == 200);
        CHECK(repaired["settings"]["trigger_burst"] == 1);
        CHECK(repaired["settings"]["aim_fov"].get<double>() == 10.0);
        CHECK(!repaired["settings"].contains("self_hud"));
        CHECK(agentCheck(observe(fo), "settings_check")->ok);
        const ActionResult again = act(fixSettings, fo);
        CHECK(again.ok && !again.changed);
        // Missing settings block is created.
        j = nlohmann::json::parse(original);
        j.erase("settings");
        agentWriteAll(offsetsPath, j.dump(2) + "\n");
        obs = observe(fo);
        CHECK(!agentCheck(obs, "settings_check")->ok);
        CHECK(agentCheck(obs, "settings_check")->detail.find("missing") != std::string::npos);
        const ActionResult created = act(fixSettings, fo);
        CHECK(created.ok && created.changed);
        const nlohmann::json withSettings = nlohmann::json::parse(agentReadAll(offsetsPath));
        CHECK(withSettings.contains("settings") && withSettings["settings"].is_object());
        CHECK(agentCheck(observe(fo), "settings_check")->ok);
        agentWriteAll(offsetsPath, original);
    }

    // Offsets check: metadata repair, honest failure on missing core keys.
    {
        const std::filesystem::path offsetsPath = fx.root / "offsets.json";
        const std::string original = agentReadAll(offsetsPath);
        nlohmann::json j = nlohmann::json::parse(original);
        j["meta"].erase("module");
        agentWriteAll(offsetsPath, j.dump(2) + "\n");
        Observation obs = observe(fo);
        CHECK(!agentCheck(obs, "offsets_check")->ok);
        CHECK(agentCheck(obs, "offsets_check")->detail.find("meta.module") != std::string::npos);
        const Candidate fixOffsets = agentCandidate(obs, "fix_offsets_file");
        CHECK(fixOffsets.kind == "fix_offsets_file");
        Options dry = fo;
        dry.dryRun = true;
        CHECK(act(fixOffsets, dry).ok);
        const ActionResult fixed = act(fixOffsets, fo);
        CHECK(fixed.ok && fixed.changed);
        const nlohmann::json repaired = nlohmann::json::parse(agentReadAll(offsetsPath));
        CHECK(repaired["meta"]["module"] == "FortniteClient-Win64-Shipping.exe");
        CHECK(agentCheck(observe(fo), "offsets_check")->ok);
        // Missing core key cannot be invented: honest failure.
        j = nlohmann::json::parse(original);
        j["core"].erase("gEngine");
        agentWriteAll(offsetsPath, j.dump(2) + "\n");
        obs = observe(fo);
        CHECK(!agentCheck(obs, "offsets_check")->ok);
        const Candidate fixOffsets2 = agentCandidate(obs, "fix_offsets_file");
        const ActionResult bad = act(fixOffsets2, fo);
        CHECK(!bad.ok && !bad.changed);
        CHECK(bad.detail.find("manual repair") != std::string::npos);
        CHECK(bad.detail.find("core.gEngine") != std::string::npos);
        // Missing build cannot be invented either.
        j = nlohmann::json::parse(original);
        j["meta"].erase("build");
        agentWriteAll(offsetsPath, j.dump(2) + "\n");
        obs = observe(fo);
        CHECK(!agentCheck(obs, "offsets_check")->ok);
        const ActionResult noBuild = act(agentCandidate(obs, "fix_offsets_file"), fo);
        CHECK(!noBuild.ok);
        CHECK(noBuild.detail.find("meta.build") != std::string::npos);
        agentWriteAll(offsetsPath, original);
        CHECK(agentCheck(observe(fo), "offsets_check")->ok);
    }

    // English check: docs words are replaced, code leftovers fail honestly.
    {
        const std::filesystem::path readmePath = fx.root / "README.md";
        const std::string goodReadme = agentReadAll(readmePath);
        agentWriteAll(readmePath, goodReadme + "\nLa configuraci\u00f3n cam" "bia la versi\u00f3n tambi\u00e9n.\n");
        Observation obs = observe(fo);
        CHECK(!agentCheck(obs, "english_check")->ok);
        CHECK(agentCheck(obs, "english_check")->detail.find("README.md") != std::string::npos);
        const Candidate fixEnglish = agentCandidate(obs, "fix_english_text");
        CHECK(fixEnglish.kind == "fix_english_text");
        Options dry = fo;
        dry.dryRun = true;
        const ActionResult dryAct = act(fixEnglish, dry);
        CHECK(dryAct.ok && dryAct.changed);
        CHECK(agentReadAll(readmePath).find("configuraci\u00f3n") != std::string::npos);
        const ActionResult fixed = act(fixEnglish, fo);
        CHECK(fixed.ok && fixed.changed);
        const std::string fixedReadme = agentReadAll(readmePath);
        CHECK(fixedReadme.find("The configuration changes the version also.") != std::string::npos);
        CHECK(agentCheck(observe(fo), "english_check")->ok);
        CHECK(!act(fixEnglish, fo).changed);
        // Accented text in a source file is reported but never rewritten.
        const std::filesystem::path srcPath = fx.root / "src" / "notes.hpp";
        agentWriteAll(srcPath, "// configuraci\u00f3n del jue" "go\ninline int value() { return 1; }\n");
        obs = observe(fo);
        CHECK(!agentCheck(obs, "english_check")->ok);
        CHECK(agentCheck(obs, "english_check")->detail.find("src/notes.hpp") != std::string::npos);
        const Candidate fixEnglish2 = agentCandidate(obs, "fix_english_text");
        const ActionResult codeLeft = act(fixEnglish2, fo);
        CHECK(!codeLeft.ok && !codeLeft.changed);
        CHECK(codeLeft.detail.find("manual edit") != std::string::npos);
        CHECK(agentReadAll(srcPath).find("configuraci\u00f3n") != std::string::npos);
        std::error_code ec;
        std::filesystem::remove(srcPath, ec);
        CHECK(agentCheck(observe(fo), "english_check")->ok);
    }

    // A blocked top candidate is skipped and the next useful action runs.
    {
        const std::filesystem::path resultPath = fx.root / "build" / "last-test-result.json";
        agentWriteAll(resultPath, agentFixtureResult(150, 0));
        {
            const std::filesystem::path changelogPath = fx.root / "CHANGELOG.md";
            std::string cl = agentReadAll(changelogPath);
            agentReplaceOnce(cl, "120 checks", "150 checks");
            agentWriteAll(changelogPath, cl);
        }
        const std::string fixtureMem = joinPath(fx.root.string(), "agent-memory.json");
        Memory mem = loadMemory(fixtureMem, nullptr);
        mem.blocked.push_back(BlockedEntry{ "fix_readme_truth", "readme_truth", 2, "2026-12-29T20:00:00Z" });
        saveMemory(fixtureMem, mem);
        const Observation obs = observe(fo);
        CHECK(!agentCheck(obs, "readme_truth")->ok);
        Options blockedOpts = fo;
        blockedOpts.timestamp = "2026-12-29T21:00:00Z"; // one hour in: still in cooldown
        const CycleReport report = run_cycle(blockedOpts);
        CHECK(report.hasChosen);
        CHECK(report.chosen.kind == "memory_health");
        CHECK(report.result.ok);
        CHECK(report.memory.blocked == 1);
        CHECK(report.report_line == "agent: Memory health check \u00b7 hit rate 100% (3/3) \u00b7 1 blocked");
        CHECK(report.explored && !report.retried && report.blockedSkipped == 1);
        CHECK(report.chosen.explored);
        const Memory after = loadMemory(fixtureMem, nullptr);
        CHECK(after.history.back().kind == "memory_health");
        CHECK(after.history.back().explored);
        CHECK(isBlocked(after, "fix_readme_truth", "readme_truth"));
        CHECK(after.lastObservation.valid && after.lastObservation.chosen == "memory_health");
        // With no unblocked candidate the cycle reports nothing to do honestly
        // and still keeps the observation in memory.
        Memory allBlocked;
        allBlocked.blocked.push_back(BlockedEntry{ "fix_readme_truth", "readme_truth", 2, "t" });
        allBlocked.blocked.push_back(BlockedEntry{ "memory_health", "memory_health", 2, "t" });
        allBlocked.stats["fix_readme_truth"] = KindStats{ 0, 2, 2, "t" };
        allBlocked.stats["memory_health"] = KindStats{ 0, 2, 2, "t" };
        saveMemory(fixtureMem, allBlocked);
        Options idleOpts = fo;
        idleOpts.timestamp = "2026-12-29T21:00:00Z";
        const CycleReport idle = run_cycle(idleOpts);
        CHECK(!idle.hasChosen);
        CHECK(idle.result.ok && !idle.result.changed);
        CHECK(idle.report_line == "agent: nothing to do \u00b7 hit rate 0% (0/4) \u00b7 2 blocked");
        CHECK(idle.blockedSkipped == 2);
        CHECK(idle.memory.hasObservation && idle.memory.lastObservation.chosen == "nothing to do");
        const Memory kept = loadMemory(fixtureMem, nullptr);
        CHECK(kept.lastObservation.valid && kept.lastObservation.version == "9.9");
        CHECK(kept.lastObservation.checksTotal == 16 && kept.lastObservation.testsTotal == 150);
        CHECK(kept.history.empty());
        agentWriteAll(resultPath, agentFixtureResult(120, 0));
        {
            const std::filesystem::path changelogPath = fx.root / "CHANGELOG.md";
            std::string cl = agentReadAll(changelogPath);
            agentReplaceOnce(cl, "150 checks", "120 checks");
            agentWriteAll(changelogPath, cl);
        }
    }

    // findRoot rejects a folder that is not a repo and finds the real one.
    CHECK(findRoot((tmpDir / "nope").string()).empty());
    CHECK(!findRoot().empty());

    // Real repo cycle: observe the real checks, run one cycle, restore memory.
    {
        const std::string realRoot = findRoot();
        CHECK(!realRoot.empty());
        const std::string realMemPath = joinPath(realRoot, "agent-memory.json");
        const bool hadMemory = fileExists(realMemPath);
        const std::string savedMemory = hadMemory ? agentReadAll(realMemPath) : std::string();
        const Observation obs = observe(Options{ realRoot, "", false, "" });
        CHECK(obs.version == std::string(app::versionString()));
        CHECK(obs.version == "1.94");
        CHECK(obs.checks.size() == 16);
        for (const auto& c : obs.checks) {
            if (c.name == "memory_valid" && !hadMemory) continue;
            CHECK(c.ok);
        }
        CHECK(obs.ci.find("3 of 3 workflows") != std::string::npos);
        CHECK(obs.deps.pinned == 2 && obs.deps.missing == 0);
        CHECK(obs.errors.size() <= 10);
        CHECK(agentCheck(obs, "version_consistency")->detail.find("1.94") != std::string::npos);
        CHECK(agentCheck(obs, "offsets_check")->ok);
        CHECK(agentCheck(obs, "settings_check")->ok);
        CHECK(agentCheck(obs, "english_check")->ok);
        CHECK(agentCheck(obs, "readme_truth")->ok);
        CHECK(agentCheck(obs, "readme_layout")->ok);
        CHECK(agentCheck(obs, "agent_docs")->ok);
        CHECK(agentCheck(obs, "docs_freshness")->ok);
        CHECK(obs.observeMs >= 0.0);
        if (obs.tests.known) {
            CHECK(obs.tests.total > 7000);
            CHECK(obs.tests.failed == 0);
        }
        const Options realOpts{ realRoot, "", false, "" };
        const std::vector<Candidate> list = decide(obs);
        CHECK(!list.empty());
        for (size_t i = 1; i < list.size(); ++i) {
            const bool ordered = list[i - 1].score > list[i].score
                || (list[i - 1].score == list[i].score && (list[i - 1].base > list[i].base
                    || (list[i - 1].base == list[i].base && list[i - 1].kind <= list[i].kind)));
            CHECK(ordered);
        }
        const CycleReport report = run_cycle(realOpts);
        CHECK(report.hasChosen);
        CHECK(report.result.ok);
        CHECK(report.report_line.rfind("agent: ", 0) == 0);
        CHECK(report.report_line.find("hit rate ") != std::string::npos);
        CHECK(report.report_line.find(" blocked") != std::string::npos);
        CHECK(fileExists(realMemPath));
        bool ok = false;
        std::string why;
        const Memory after = loadMemory(realMemPath, &ok, &why);
        CHECK(ok);
        CHECK(!after.history.empty());
        CHECK(after.history.back().kind == report.chosen.kind);
        CHECK(after.history.back().ok);
        CHECK(after.stats.count(report.chosen.kind) == 1);
        CHECK(after.stats.at(report.chosen.kind).wins >= 1);
        CHECK(after.lastObservation.valid);
        CHECK(after.lastObservation.version == "1.94");
        CHECK(after.lastObservation.checksTotal == 16);
        CHECK(after.lastObservation.checksOk == 16);
        CHECK(after.lastObservation.chosen == report.chosen.kind);
        CHECK(after.contexts.count(contextKey(report.chosen.kind, report.chosen.context)) == 1);
        CHECK(panelLine(realRoot).rfind("agent: ", 0) == 0);
        // Put the committed memory back exactly as it was.
        if (hadMemory) agentWriteAll(realMemPath, savedMemory);
        else {
            std::error_code ec;
            std::filesystem::remove(realMemPath, ec);
        }
    }

    fx.cleanup();
    {
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
    }
}

// ---- 1.92: repo agent upgrades ----------------------------------------------

static void testRound35_92()
{
    using namespace agent;

    // ISO timestamps and cooldown math.
    {
        long long e0 = 0, e1 = 0, e2 = 0;
        CHECK(isoToEpoch("1970-01-01T00:00:00Z", e0) && e0 == 0);
        CHECK(isoToEpoch("2026-12-29T20:00:00Z", e1));
        CHECK(isoToEpoch("2026-12-30T02:00:00Z", e2));
        CHECK(e2 - e1 == 6LL * 3600LL);
        CHECK(isoToEpoch("2024-02-29T23:59:59Z", e1) && isoToEpoch("2024-03-01T00:00:01Z", e2));
        CHECK(e2 - e1 == 2);
        CHECK(!isoToEpoch("t", e1));
        CHECK(!isoToEpoch("", e1));
        CHECK(!isoToEpoch("2026-13-40T99:99:99Z", e1));
        CHECK(kBlockCooldownSeconds == 6 * 60 * 60);
    }

    // 1.92: recency-weighted rate reacts faster than the lifetime Laplace rate.
    {
        Memory m;
        CHECK(recentRateFor(m, "k") == 0.5);
        CHECK(effectiveRateFor(m, "k", "ctx") == 0.5);
        Candidate c;
        c.kind = "k";
        c.context = "ctx";
        c.base = 0.9;
        c.score = scoreFor(c.base, m, c.kind, c.context);
        CHECK_NEAR(c.score, 0.9 * 0.625, 1e-9);

        const std::filesystem::path dir = std::filesystem::temp_directory_path() / "nightfall-agent-r35";
        {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
            std::filesystem::create_directories(dir, ec);
        }
        const std::string memPath = (dir / "agent-memory.json").string();
        Options o;
        o.root = dir.string();
        o.memoryPath = memPath;
        for (int i = 0; i < 5; ++i) {
            o.timestamp = "2026-12-29T20:0" + std::to_string(i) + ":00Z";
            m = learn(c, result(true, true, "ok"), o);
        }
        const double afterWinsRate = rateFor(m, "k");
        const double afterWinsEff = effectiveRateFor(m, "k", "ctx");
        const double recentAfterWins = recentRateFor(m, "k", "ctx");
        CHECK_NEAR(afterWinsRate, 6.0 / 7.0, 1e-9);
        CHECK_NEAR(recentAfterWins, (3.05078125 + 1.0) / (3.05078125 + 2.0), 1e-9);
        // 1.93: the blend weight is the confidence of the context tries.
        CHECK_NEAR(afterWinsEff, confidenceFor(5) * afterWinsRate + (1.0 - confidenceFor(5)) * recentAfterWins, 1e-9);
        CHECK(afterWinsEff > 0.75 && afterWinsEff < afterWinsRate);
        CHECK(m.stats.at("k").streak == 0);
        CHECK(m.contexts.at("k@ctx").tries == 5);

        o.timestamp = "2026-12-29T20:06:00Z";
        m = learn(c, result(false, false, "failed"), o);
        const double afterLossRate = rateFor(m, "k");
        const double afterLossEff = effectiveRateFor(m, "k", "ctx");
        CHECK_NEAR(afterLossRate, 6.0 / 8.0, 1e-9);
        CHECK_NEAR(recentRateFor(m, "k", "ctx"), (2.2880859375 + 1.0) / (2.2880859375 + 1.0 + 2.0), 1e-9);
        CHECK_NEAR(afterLossEff, confidenceFor(6) * afterLossRate + (1.0 - confidenceFor(6)) * recentRateFor(m, "k", "ctx"), 1e-9);
        CHECK(afterLossEff < afterLossRate);
        CHECK(scoreFor(0.9, m, "k", "ctx") < scoreFor(0.9, m, "k"));
        // Failure streak grows on losses and resets on a success.
        CHECK(m.stats.at("k").streak == 1);
        CHECK(m.contexts.at("k@ctx").streak == 1);
        o.timestamp = "2026-12-29T20:07:00Z";
        m = learn(c, result(false, false, "failed again"), o);
        CHECK(m.stats.at("k").streak == 2);
        CHECK(m.contexts.at("k@ctx").streak == 2);
        CHECK(m.blocked.size() == 1);
        o.timestamp = "2026-12-29T20:08:00Z";
        m = learn(c, result(true, true, "fixed"), o);
        CHECK(m.stats.at("k").streak == 0);
        CHECK(m.contexts.at("k@ctx").streak == 0);
        CHECK(m.blocked.empty());

        // Recency window keeps the 10 newest outcomes for the kind and context.
        Memory win;
        win.history.push_back(HistoryEntry{ "t", "k", "c", 0.5, false, "old loss" });
        for (int i = 0; i < kRecencyWindow; ++i)
            win.history.push_back(HistoryEntry{ "t", "k", "c", 0.5, true, "win" });
        double wSum = 0.0, weight = 1.0;
        for (int i = 0; i < kRecencyWindow; ++i) { wSum += weight; weight *= kRecencyDecay; }
        CHECK_NEAR(recentRateFor(win, "k", "c"), (wSum + 1.0) / (wSum + 2.0), 1e-9);
        // A fresh loss weighs more than an old one inside the window.
        Memory freshLoss = win;
        freshLoss.history.back().ok = false;
        CHECK(recentRateFor(freshLoss, "k", "c") < recentRateFor(win, "k", "c"));
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }

    // 1.92: context-aware success rates, persistence and 1.91 memory compat.
    {
        const std::filesystem::path dir = std::filesystem::temp_directory_path() / "nightfall-agent-r35-ctx";
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        const std::string memPath = (dir / "agent-memory.json").string();
        Options o;
        o.root = dir.string();
        o.memoryPath = memPath;
        Candidate a;
        a.kind = "fix_english_text";
        a.context = "docs";
        a.base = 0.85;
        Candidate b = a;
        b.context = "source";
        Memory m;
        for (int i = 0; i < 3; ++i) {
            o.timestamp = "2026-12-29T20:1" + std::to_string(i) + ":00Z";
            m = learn(a, result(true, true, "ok"), o);
        }
        o.timestamp = "2026-12-29T20:20:00Z";
        m = learn(b, result(false, false, "manual"), o);
        CHECK_NEAR(contextRateFor(m, "fix_english_text", "docs"), 4.0 / 5.0, 1e-9);
        CHECK_NEAR(contextRateFor(m, "fix_english_text", "source"), 1.0 / 3.0, 1e-9);
        CHECK_NEAR(rateFor(m, "fix_english_text"), 4.0 / 6.0, 1e-9);
        CHECK(effectiveRateFor(m, "fix_english_text", "docs") > effectiveRateFor(m, "fix_english_text", "source"));
        CHECK(scoreFor(0.85, m, "fix_english_text", "docs") > scoreFor(0.85, m, "fix_english_text", "source"));
        CHECK(contextRateFor(m, "fix_english_text", "never_seen") == rateFor(m, "fix_english_text"));
        CHECK(effectiveRateFor(m, "fix_english_text", "") == rateFor(m, "fix_english_text"));
        bool ok = false;
        const Memory loaded = loadMemory(memPath, &ok);
        CHECK(ok);
        CHECK(loaded.contexts.size() == 2);
        CHECK(loaded.contexts.at("fix_english_text@docs").wins == 3);
        CHECK(loaded.contexts.at("fix_english_text@source").losses == 1);
        CHECK_NEAR(contextRateFor(loaded, "fix_english_text", "docs"), 4.0 / 5.0, 1e-9);
        const nlohmann::json j = nlohmann::json::parse(agentReadAll(memPath));
        CHECK(j["contexts"]["fix_english_text@docs"]["wins"] == 3);
        CHECK(j["contexts"]["fix_english_text@source"]["losses"] == 1);
        CHECK(j["stats"]["fix_english_text"].contains("streak"));
        CHECK(j["stats"]["fix_english_text"]["streak"] == 1);
        CHECK(j["contexts"]["fix_english_text@source"]["streak"] == 1);
        // Memory written by 1.91 (no contexts, streak or last_observation) still loads.
        agentWriteAll(memPath, "{\"version\":1,\"stats\":{\"memory_health\":{\"wins\":2,\"losses\":0,\"tries\":2,\"last\":\"2026-12-29T23:13:04Z\"}},\"blocked\":[],\"history\":[{\"ts\":\"2026-12-29T23:13:04Z\",\"kind\":\"memory_health\",\"context\":\"memory_health\",\"score\":0.15,\"ok\":true,\"detail\":\"healthy\"}]}");
        std::string why;
        const Memory legacy = loadMemory(memPath, &ok, &why);
        CHECK(ok && why.empty());
        CHECK(legacy.stats.at("memory_health").wins == 2);
        CHECK(legacy.stats.at("memory_health").streak == 0);
        CHECK(legacy.contexts.empty());
        CHECK(!legacy.lastObservation.valid);
        CHECK(legacy.history.size() == 1 && !legacy.history[0].explored);
        CHECK_NEAR(rateFor(legacy, "memory_health"), 3.0 / 4.0, 1e-9);
        std::filesystem::remove_all(dir, ec);
    }

    // 1.92: cooldown, exploration of the next action and one retry after cooldown.
    {
        AgentFixture fx;
        fx.make();
        Options fo;
        fo.root = fx.root.string();
        const std::string memPath = joinPath(fo.root, "agent-memory.json");

        Memory seed;
        seed.stats["memory_health"] = KindStats{ 1, 0, 1, "2026-12-29T19:00:00Z" };
        seed.contexts["memory_health@memory_health"] = ContextStats{ 1, 0, 1, 0, "2026-12-29T19:00:00Z" };
        seed.history.push_back(HistoryEntry{ "2026-12-29T19:00:00Z", "memory_health", "memory_health", 0.15, true, "healthy" });
        seed.blocked.push_back(BlockedEntry{ "fix_readme_truth", "readme_truth", 2, "2026-12-29T20:00:00Z" });
        saveMemory(memPath, seed);

        CHECK(isBlocked(seed, "fix_readme_truth", "readme_truth"));
        CHECK(isBlockedActive(seed, "fix_readme_truth", "readme_truth", "2026-12-29T21:00:00Z"));
        CHECK(!isBlockedCooled(seed, "fix_readme_truth", "readme_truth", "2026-12-29T21:00:00Z"));
        CHECK(blockCooldownRemainingSeconds(seed, "fix_readme_truth", "readme_truth", "2026-12-29T21:00:00Z") == 5LL * 3600LL);
        CHECK(isBlockedActive(seed, "fix_readme_truth", "readme_truth", "2026-12-30T01:59:59Z"));
        CHECK(!isBlockedActive(seed, "fix_readme_truth", "readme_truth", "2026-12-30T02:00:00Z"));
        CHECK(isBlockedCooled(seed, "fix_readme_truth", "readme_truth", "2026-12-30T02:00:00Z"));
        CHECK(blockCooldownRemainingSeconds(seed, "fix_readme_truth", "readme_truth", "2026-12-30T02:00:00Z") == 0);
        CHECK(!isBlockedActive(seed, "fix_readme_truth", "other", "2026-12-29T21:00:00Z"));
        Memory badSince = seed;
        badSince.blocked[0].since = "not a date";
        CHECK(isBlockedActive(badSince, "fix_readme_truth", "readme_truth", "2026-12-30T03:00:00Z"));
        CHECK(!isBlockedCooled(badSince, "fix_readme_truth", "readme_truth", "2026-12-30T03:00:00Z"));

        // Break the README count so fix_readme_truth is the top action. The
        // CHANGELOG count follows the saved result so only readme_truth fails.
        agentWriteAll(fx.root / "build" / "last-test-result.json", agentFixtureResult(150, 0));
        {
            const std::filesystem::path changelogPath = fx.root / "CHANGELOG.md";
            std::string cl = agentReadAll(changelogPath);
            agentReplaceOnce(cl, "120 checks", "150 checks");
            agentWriteAll(changelogPath, cl);
        }
        const Observation obs = observe(fo);
        CHECK(!agentCheck(obs, "readme_truth")->ok);
        const std::vector<Candidate> ranked = decide(obs, &seed);
        CHECK(ranked.size() >= 2 && ranked.front().kind == "fix_readme_truth");

        // At 21:00 the top action is in cooldown: the next action runs, flagged explored.
        Options early = fo;
        early.timestamp = "2026-12-29T21:00:00Z";
        const CycleReport skipped = run_cycle(early);
        CHECK(skipped.hasChosen && skipped.chosen.kind == "memory_health");
        CHECK(skipped.explored && !skipped.retried && skipped.blockedSkipped == 1);
        CHECK(skipped.chosen.explored);
        CHECK(skipped.result.ok);
        const Memory afterEarly = loadMemory(memPath, nullptr);
        CHECK(afterEarly.history.back().kind == "memory_health");
        CHECK(afterEarly.history.back().explored);
        CHECK(isBlocked(afterEarly, "fix_readme_truth", "readme_truth"));
        CHECK(afterEarly.lastObservation.valid && afterEarly.lastObservation.checksOk == 15);

        // After the 6 hour cooldown the blocked action is retried once and succeeds.
        Options later = fo;
        later.timestamp = "2026-12-30T03:00:00Z";
        const CycleReport retried = run_cycle(later);
        CHECK(retried.hasChosen && retried.chosen.kind == "fix_readme_truth");
        CHECK(!retried.explored && retried.retried && retried.chosen.explored);
        CHECK(retried.result.ok && retried.result.changed);
        const Memory afterRetry = loadMemory(memPath, nullptr);
        CHECK(!isBlocked(afterRetry, "fix_readme_truth", "readme_truth"));
        CHECK(afterRetry.blocked.empty());
        CHECK(afterRetry.history.back().kind == "fix_readme_truth" && afterRetry.history.back().explored);
        CHECK(afterRetry.stats.at("fix_readme_truth").wins == 1 && afterRetry.stats.at("fix_readme_truth").streak == 0);
        CHECK(agentCheck(observe(fo), "readme_truth")->ok);

        // A failed retry after cooldown restarts the cooldown window.
        const std::string failPath = (fx.root / "fail-memory.json").string();
        Candidate bad;
        bad.kind = "fix_english_text";
        bad.context = "english_check";
        bad.base = 0.85;
        Options lo;
        lo.root = fo.root;
        lo.memoryPath = failPath;
        lo.timestamp = "2026-12-29T20:00:00Z";
        Memory fm = learn(bad, result(false, false, "manual"), lo);
        CHECK(fm.blocked.empty() && fm.stats.at("fix_english_text").streak == 1);
        lo.timestamp = "2026-12-29T20:01:00Z";
        fm = learn(bad, result(false, false, "manual"), lo);
        CHECK(fm.blocked.size() == 1 && fm.blocked[0].failures == 2 && fm.blocked[0].since == "2026-12-29T20:00:00Z");
        lo.timestamp = "2026-12-30T02:30:00Z";
        fm = learn(bad, result(false, false, "still manual"), lo);
        CHECK(fm.blocked.size() == 1 && fm.blocked[0].failures == 3);
        CHECK(fm.blocked[0].since == "2026-12-30T02:30:00Z");
        CHECK(isBlockedActive(fm, "fix_english_text", "english_check", "2026-12-30T03:00:00Z"));
        // 1.93: the cooldown doubles after a failed retry (12h for 3 failures).
        CHECK(isBlockedActive(fm, "fix_english_text", "english_check", "2026-12-30T08:30:00Z"));
        CHECK(blockCooldownRemainingSeconds(fm, "fix_english_text", "english_check", "2026-12-30T08:30:00Z") == 6LL * 3600LL);
        CHECK(!isBlockedCooled(fm, "fix_english_text", "english_check", "2026-12-30T14:29:59Z"));
        CHECK(isBlockedCooled(fm, "fix_english_text", "english_check", "2026-12-30T14:30:00Z"));
        CHECK(fm.stats.at("fix_english_text").streak == 3);
        CHECK(fm.contexts.at("fix_english_text@english_check").streak == 3);
        fx.cleanup();
    }

    // 1.92: new checks and actions (readme_layout, agent_docs, docs_freshness, test version).
    {
        AgentFixture fx;
        fx.make();
        Options fo;
        fo.root = fx.root.string();
        const std::filesystem::path readmePath = fx.root / "README.md";
        const std::filesystem::path researchPath = fx.root / "docs" / "RESEARCH-NOTES.md";
        const std::filesystem::path resultPath = fx.root / "build" / "last-test-result.json";

        // readme_layout: stale path and missing key file.
        std::string readme = agentReadAll(readmePath);
        agentReplaceOnce(readme, "src/agent.hpp        repo agent\n", "src/agent.hpp        repo agent\nsrc/ghost.hpp       not real\n");
        agentReplaceOnce(readme, "offsets.json         offsets\n", "");
        agentWriteAll(readmePath, readme);
        Observation obs = observe(fo);
        CHECK(!agentCheck(obs, "readme_layout")->ok);
        CHECK(agentCheck(obs, "readme_layout")->detail.find("src/ghost.hpp") != std::string::npos);
        CHECK(agentCheck(obs, "readme_layout")->detail.find("offsets.json") != std::string::npos);
        Candidate fixLayout = agentCandidate(obs, "fix_readme_layout");
        CHECK(fixLayout.kind == "fix_readme_layout" && fixLayout.title == "Fix README layout");
        CHECK(fixLayout.context == "readme_layout");
        CHECK_NEAR(fixLayout.base, 0.83, 1e-9);
        Options dry = fo;
        dry.dryRun = true;
        const std::string beforeLayout = agentReadAll(readmePath);
        const ActionResult layoutDry = act(fixLayout, dry);
        CHECK(layoutDry.ok && layoutDry.changed);
        CHECK(layoutDry.detail.find("dry run") != std::string::npos);
        CHECK(agentReadAll(readmePath) == beforeLayout);
        const ActionResult layoutFix = act(fixLayout, fo);
        CHECK(layoutFix.ok && layoutFix.changed);
        const std::string fixedReadme = agentReadAll(readmePath);
        CHECK(fixedReadme.find("src/ghost.hpp") == std::string::npos);
        CHECK(fixedReadme.find("offsets.json         version-dependent numbers") != std::string::npos);
        CHECK(fixedReadme.find("agent-memory.json    agent memory") != std::string::npos);
        CHECK(agentCheck(observe(fo), "readme_layout")->ok);
        const ActionResult layoutAgain = act(fixLayout, fo);
        CHECK(layoutAgain.ok && !layoutAgain.changed);

        // agent_docs: missing CLI tokens in the Repo agent section.
        readme = agentReadAll(readmePath);
        const size_t sec = readme.find("## Repo agent");
        const size_t next = readme.find("\n## ", sec + 3);
        std::string thin = readme.substr(0, sec) + "## Repo agent\n\nOld notes only.\n" + readme.substr(next + 1);
        agentWriteAll(readmePath, thin);
        obs = observe(fo);
        CHECK(!agentCheck(obs, "agent_docs")->ok);
        CHECK(agentCheck(obs, "agent_docs")->detail.find("--agent-run") != std::string::npos);
        Candidate fixDocs = agentCandidate(obs, "fix_agent_docs");
        CHECK(fixDocs.kind == "fix_agent_docs" && fixDocs.title == "Refresh Repo agent docs");
        CHECK_NEAR(fixDocs.base, 0.79, 1e-9);
        const ActionResult docsDry = act(fixDocs, dry);
        CHECK(docsDry.ok && docsDry.changed && docsDry.detail.find("dry run") != std::string::npos);
        CHECK(agentReadAll(readmePath) == thin);
        const ActionResult docsFix = act(fixDocs, fo);
        CHECK(docsFix.ok && docsFix.changed);
        const std::string docsFixed = agentReadAll(readmePath);
        CHECK(docsFixed.find("--agent-json") != std::string::npos);
        CHECK(docsFixed.find("hit rate") != std::string::npos);
        CHECK(docsFixed.find("## Layout") != std::string::npos);
        CHECK(agentCheck(observe(fo), "agent_docs")->ok);
        CHECK(agentCheck(observe(fo), "readme_layout")->ok);
        CHECK(!act(fixDocs, fo).changed);

        // docs_freshness: both docs must mention the current version.
        const std::string goodResearch = agentReadAll(researchPath);
        agentWriteAll(researchPath, "# Research\n\n## 9.8 research: old\n\nOld notes.\n");
        obs = observe(fo);
        CHECK(!agentCheck(obs, "docs_freshness")->ok);
        CHECK(agentCheck(obs, "docs_freshness")->detail.find("9.9 research") != std::string::npos);
        CHECK(obs.errors.size() >= 1);
        const Candidate docsFreshFix = agentCandidate(obs, "fix_docs_freshness");
        CHECK(docsFreshFix.kind == "fix_docs_freshness" && docsFreshFix.title == "Refresh docs version notes");
        agentWriteAll(researchPath, goodResearch);
        CHECK(agentCheck(observe(fo), "docs_freshness")->ok);

        // tests_result: a stale saved version is reported and never faked.
        const std::string goodResult = agentReadAll(resultPath);
        nlohmann::json stale = nlohmann::json::parse(goodResult);
        stale["version"] = "9.8";
        agentWriteAll(resultPath, stale.dump(2) + "\n");
        obs = observe(fo);
        CHECK(obs.tests.known && obs.tests.version == "9.8");
        CHECK(!agentCheck(obs, "tests_result")->ok);
        CHECK(agentCheck(obs, "tests_result")->detail.find("from 9.8") != std::string::npos);
        CHECK(obs.errors.size() >= 1);
        CHECK(agentCandidate(obs, "fix_failing_tests").kind.empty());
        Candidate staleFix;
        staleFix.kind = "fix_failing_tests";
        staleFix.context = "tests_result";
        const ActionResult staleAct = act(staleFix, fo);
        CHECK(!staleAct.ok && !staleAct.changed);
        CHECK(staleAct.detail.find("tests.bat") != std::string::npos);
        agentWriteAll(resultPath, goodResult);
        CHECK(agentCheck(observe(fo), "tests_result")->ok);
        fx.cleanup();
    }

    // 1.92: per-kind confidence in status and JSON, observation snapshot.
    {
        CHECK(confidenceFor(0) == 0.0);
        CHECK_NEAR(confidenceFor(1), 1.0 / 3.0, 1e-9);
        CHECK_NEAR(confidenceFor(2), 0.5, 1e-9);
        CHECK_NEAR(confidenceFor(4), 4.0 / 6.0, 1e-9);
        KindStats ks;
        ks.tries = 3;
        CHECK_NEAR(confidenceFor(ks), 0.6, 1e-9);
        Memory mem;
        mem.stats["fix_readme_truth"] = KindStats{ 3, 1, 4, "ts", 0 };
        mem.stats["memory_health"] = KindStats{ 1, 0, 1, "ts", 0 };
        mem.contexts["fix_readme_truth@readme_truth"] = ContextStats{ 3, 1, 4, 0, "ts" };
        mem.history.push_back(HistoryEntry{ "ts", "memory_health", "memory_health", 0.15, true, "healthy" });
        mem.lastObservation = ObservationSnapshot{ true, "ts", "9.9", 14, 15, 120, 0, 1, "memory_health" };
        const MemorySummary s = summarize(mem);
        CHECK_NEAR(s.confidence.at("fix_readme_truth"), 4.0 / 6.0, 1e-9);
        CHECK_NEAR(s.confidence.at("memory_health"), 1.0 / 3.0, 1e-9);
        CHECK(s.contexts.size() == 1);
        CHECK(s.hasObservation && s.lastObservation.checksOk == 14);
        const nlohmann::json sj = memorySummaryJson(s);
        CHECK(sj["per_kind"]["fix_readme_truth"].contains("confidence"));
        CHECK(sj["per_kind"]["fix_readme_truth"].contains("streak"));
        CHECK_NEAR(sj["per_kind"]["fix_readme_truth"]["confidence"].get<double>(), 4.0 / 6.0, 1e-9);
        CHECK(sj["per_kind"]["memory_health"]["confidence"].get<double>() < sj["per_kind"]["fix_readme_truth"]["confidence"].get<double>());
        CHECK(sj["contexts"].contains("fix_readme_truth@readme_truth"));
        CHECK(sj["contexts"]["fix_readme_truth@readme_truth"]["tries"] == 4);
        CHECK(sj["last_observation"]["checks_total"] == 15);
        CHECK(sj["last_observation"]["chosen"] == "memory_health");
        CHECK(sj["last"]["explored"] == false);

        AgentFixture fx;
        fx.make();
        CHECK(confidenceLine(fx.root.string()) == "no tries yet");
        Memory cf;
        cf.stats["memory_health"] = KindStats{ 2, 0, 2, "ts", 0 };
        cf.stats["fix_readme_truth"] = KindStats{ 3, 1, 4, "ts", 0 };
        saveMemory(joinPath(fx.root.string(), "agent-memory.json"), cf);
        const std::string line = confidenceLine(fx.root.string());
        CHECK(line.find("Fix README claims 67%") != std::string::npos);
        CHECK(line.find("Memory health check 50%") != std::string::npos);
        fx.cleanup();
    }
}

// ---- 1.93: repo agent upgrades ----------------------------------------------

static void testRound36_93()
{
    using namespace agent;

    // 1.93: confidence-weighted blend of the context rate and the recency rate.
    {
        Memory m;
        m.stats["k"] = KindStats{ 3, 1, 4, "ts", 0 };
        m.contexts["k@ctx"] = ContextStats{ 1, 0, 1, 0, "ts" };
        m.history.push_back(HistoryEntry{ "t1", "k", "ctx", 0.5, false, "old loss" });
        m.history.push_back(HistoryEntry{ "t2", "k", "ctx", 0.5, false, "old loss" });
        m.history.push_back(HistoryEntry{ "t3", "k", "ctx", 0.5, false, "old loss" });
        m.history.push_back(HistoryEntry{ "t4", "k", "ctx", 0.5, true, "fresh win" });
        const double ctxRate = 2.0 / 3.0; // laplace(1, 0)
        const double recRate = recentRateFor(m, "k", "ctx");
        CHECK_NEAR(recRate, (1.0 + 1.0) / (1.0 + 0.75 + 0.5625 + 0.421875 + 2.0), 1e-9);
        const double w = confidenceFor(1); // 1/3 from the single context try
        CHECK_NEAR(w, 1.0 / 3.0, 1e-9);
        CHECK_NEAR(effectiveRateFor(m, "k", "ctx"), w * ctxRate + (1.0 - w) * recRate, 1e-9);
        const double oldBlend = 0.5 * ctxRate + 0.5 * recRate;
        CHECK(effectiveRateFor(m, "k", "ctx") < oldBlend); // recency leads while tries are thin
        // With no context stats, the kind confidence sets the weight.
        Memory kindOnly;
        kindOnly.stats["k2"] = KindStats{ 4, 0, 4, "ts", 0 };
        kindOnly.history.push_back(HistoryEntry{ "t", "k2", "other", 0.5, true, "win" });
        const double w2 = confidenceFor(4);
        CHECK_NEAR(effectiveRateFor(kindOnly, "k2", "newctx"), w2 * rateFor(kindOnly, "k2") + (1.0 - w2) * 0.5, 1e-9);
        // More context tries move the effective rate toward the context rate.
        Memory many = m;
        many.contexts["k@ctx"] = ContextStats{ 8, 0, 8, 0, "ts" };
        const double ctxRateMany = 9.0 / 10.0;
        const double wMany = confidenceFor(8);
        CHECK_NEAR(effectiveRateFor(many, "k", "ctx"), wMany * ctxRateMany + (1.0 - wMany) * recRate, 1e-9);
        CHECK(effectiveRateFor(many, "k", "ctx") > effectiveRateFor(m, "k", "ctx"));
    }

    // 1.93: a recent failure streak cuts the score before the action is blocked.
    {
        Memory clean;
        clean.stats["k"] = KindStats{ 2, 0, 2, "ts", 0 };
        Memory once = clean;
        once.stats["k"].streak = 1;
        Memory twice = clean;
        twice.stats["k"].streak = 2;
        Memory capped = clean;
        capped.stats["k"].streak = 5;
        const double baseScore = scoreFor(0.9, clean, "k", "ctx");
        CHECK_NEAR(scoreFor(0.9, once, "k", "ctx"), baseScore * 0.92, 1e-9);
        CHECK_NEAR(scoreFor(0.9, twice, "k", "ctx"), baseScore * 0.84, 1e-9);
        CHECK_NEAR(scoreFor(0.9, capped, "k", "ctx"), baseScore * 0.84, 1e-9);
        CHECK_NEAR(scoreFor(0.9, capped, "k"), scoreFor(0.9, clean, "k"), 1e-9); // 3-arg stays plain Laplace
        CHECK(failureStreakFor(twice, "k", "ctx") == 2);
        Memory ctxStreak = clean;
        ctxStreak.contexts["k@ctx"] = ContextStats{ 2, 2, 4, 2, "ts" };
        CHECK(failureStreakFor(ctxStreak, "k", "ctx") == 2);
        CHECK(failureStreakFor(clean, "k", "ctx") == 0);
        // decide: a kind with two recent losses drops below a clean lower base.
        AgentFixture fx;
        fx.make();
        Options fo;
        fo.root = fx.root.string();
        Memory streakMem;
        streakMem.stats["fix_readme_truth"] = KindStats{ 0, 2, 2, "ts", 2 };
        streakMem.contexts["fix_readme_truth@readme_truth"] = ContextStats{ 0, 2, 2, 2, "ts" };
        saveMemory(joinPath(fo.root, "agent-memory.json"), streakMem);
        std::string readme = agentReadAll(fx.root / "README.md");
        agentReplaceOnce(readme, "tests.bat        :: headless checks (120 checks, 0 failures at 9.9)", "tests.bat        :: headless checks (150 checks, 0 failures at 9.9)");
        agentWriteAll(fx.root / "README.md", readme);
        std::string ignore = agentReadAll(fx.root / ".gitignore");
        agentReplaceOnce(ignore, "*.obj\n", "");
        agentWriteAll(fx.root / ".gitignore", ignore);
        const Observation obs = observe(fo);
        CHECK(!agentCheck(obs, "readme_truth")->ok);
        CHECK(!agentCheck(obs, "gitignore_hygiene")->ok);
        const std::vector<Candidate> ranked = decide(obs, &streakMem);
        CHECK(ranked.size() >= 2);
        CHECK(ranked.front().kind == "fix_gitignore");
        CHECK(ranked.front().title == "Fix .gitignore patterns");
        CHECK_NEAR(ranked.front().base, 0.82, 1e-9);
        // Without the streak, fix_readme_truth (higher base) wins again.
        Memory cleanMem;
        const std::vector<Candidate> rankedClean = decide(obs, &cleanMem);
        CHECK(rankedClean.front().kind == "fix_readme_truth");
        // run_cycle picks the clean gitignore fix and it works.
        Options runOpts = fo;
        runOpts.timestamp = "2026-12-30T10:00:00Z";
        const CycleReport rep = run_cycle(runOpts);
        CHECK(rep.hasChosen && rep.chosen.kind == "fix_gitignore");
        CHECK(!rep.explored && !rep.retried && rep.blockedSkipped == 0);
        CHECK(rep.result.ok && rep.result.changed);
        CHECK(agentCheck(observe(fo), "gitignore_hygiene")->ok);
        const Memory afterRep = loadMemory(joinPath(fo.root, "agent-memory.json"), nullptr);
        CHECK(afterRep.stats.at("fix_gitignore").wins == 1 && afterRep.stats.at("fix_gitignore").streak == 0);
        fx.cleanup();
    }

    // 1.93: cooldown doubles after each failed retry and stops at 48 hours.
    {
        CHECK(blockCooldownFor(0) == 6LL * 3600LL);
        CHECK(blockCooldownFor(2) == 6LL * 3600LL);
        CHECK(blockCooldownFor(3) == 12LL * 3600LL);
        CHECK(blockCooldownFor(4) == 24LL * 3600LL);
        CHECK(blockCooldownFor(5) == 48LL * 3600LL);
        CHECK(blockCooldownFor(6) == 48LL * 3600LL);
        CHECK(kMaxBlockCooldownSeconds == 48 * 60 * 60);
        Memory m;
        m.blocked.push_back(BlockedEntry{ "fix_english_text", "english_check", 4, "2026-12-30T00:00:00Z" });
        CHECK(isBlockedActive(m, "fix_english_text", "english_check", "2026-12-30T23:59:59Z"));
        CHECK(!isBlockedCooled(m, "fix_english_text", "english_check", "2026-12-30T23:59:59Z"));
        CHECK(blockCooldownRemainingSeconds(m, "fix_english_text", "english_check", "2026-12-30T20:00:00Z") == 4LL * 3600LL);
        CHECK(isBlockedCooled(m, "fix_english_text", "english_check", "2026-12-31T00:00:00Z"));
        m.blocked[0].failures = 6;
        CHECK(isBlockedActive(m, "fix_english_text", "english_check", "2026-12-31T23:59:59Z"));
        CHECK(isBlockedCooled(m, "fix_english_text", "english_check", "2027-01-01T00:00:00Z"));
        CHECK(blockCooldownRemainingSeconds(m, "fix_english_text", "english_check", "2026-12-31T23:00:00Z") == 3600LL);
        const MemorySummary s = summarize(m);
        const nlohmann::json sj = memorySummaryJson(s);
        CHECK(sj["blocked_list"][0]["cooldown_seconds"] == 48 * 60 * 60);
    }

    // 1.93: workflow_pins check (check-only, no fake fix).
    {
        AgentFixture fx;
        fx.make();
        Options fo;
        fo.root = fx.root.string();
        CHECK(agentCheck(observe(fo), "workflow_pins")->ok);
        CHECK(agentCheck(observe(fo), "workflow_pins")->detail.find("no workflow uses lines") != std::string::npos);
        const std::string sha = "3d3c42e5aac5ba805825da76410c181273ba90b1";
        agentWriteAll(fx.root / ".github" / "workflows" / "release.yml",
            "name: release\njobs:\n  rel:\n    steps:\n      - uses: actions/checkout@" + sha + " # v7.0.1\n      - uses: actions/setup-node@v4\n      - uses: ./local-action\n");
        Observation obs = observe(fo);
        CHECK(!agentCheck(obs, "workflow_pins")->ok);
        CHECK(agentCheck(obs, "workflow_pins")->detail.find("actions/setup-node@v4 is not pinned") != std::string::npos);
        CHECK(agentCheck(obs, "workflow_pins")->detail.find("local-action") == std::string::npos);
        CHECK(agentCandidate(obs, "workflow_pins").kind.empty());
        agentWriteAll(fx.root / ".github" / "workflows" / "release.yml",
            "name: release\njobs:\n  rel:\n    steps:\n      - uses: actions/checkout@" + sha + " # v7.0.1\n      - uses: \"actions/setup-node@" + sha + "\"\n      - uses: ./local-action\n      - uses: docker://alpine:3.20\n");
        obs = observe(fo);
        CHECK(agentCheck(obs, "workflow_pins")->ok);
        CHECK(agentCheck(obs, "workflow_pins")->detail == "2 of 2 workflow actions pinned to commit SHAs");
        agentWriteAll(fx.root / ".github" / "workflows" / "release.yml",
            "name: release\njobs:\n  rel:\n    steps:\n      - uses: actions/checkout@main\n");
        CHECK(!agentCheck(observe(fo), "workflow_pins")->ok);
        fx.cleanup();
    }

    // 1.93: gitignore_hygiene check and fix_gitignore action.
    {
        AgentFixture fx;
        fx.make();
        Options fo;
        fo.root = fx.root.string();
        CHECK(agentCheck(observe(fo), "gitignore_hygiene")->ok);
        CHECK(agentCheck(observe(fo), "gitignore_hygiene")->detail.find("build output") != std::string::npos);
        agentWriteAll(fx.root / ".gitignore", "build/\n*.exe\n");
        Observation obs = observe(fo);
        CHECK(!agentCheck(obs, "gitignore_hygiene")->ok);
        CHECK(agentCheck(obs, "gitignore_hygiene")->detail.find("*.obj") != std::string::npos);
        CHECK(agentCheck(obs, "gitignore_hygiene")->detail.find("*.pdb") != std::string::npos);
        CHECK(agentCheck(obs, "gitignore_hygiene")->detail.find("SHA256SUMS.txt") != std::string::npos);
        Candidate fixIgnore = agentCandidate(obs, "fix_gitignore");
        CHECK(fixIgnore.kind == "fix_gitignore" && fixIgnore.title == "Fix .gitignore patterns");
        CHECK(fixIgnore.context == "gitignore_hygiene");
        CHECK_NEAR(fixIgnore.base, 0.82, 1e-9);
        Options dry = fo;
        dry.dryRun = true;
        const ActionResult dryAct = act(fixIgnore, dry);
        CHECK(dryAct.ok && dryAct.changed && dryAct.detail.find("dry run") != std::string::npos);
        CHECK(agentReadAll(fx.root / ".gitignore") == "build/\n*.exe\n");
        const ActionResult fixed = act(fixIgnore, fo);
        CHECK(fixed.ok && fixed.changed);
        const std::string ignore = agentReadAll(fx.root / ".gitignore");
        CHECK(ignore.find("build/\n*.exe\n*.obj\n*.pdb\nSHA256SUMS.txt\n") != std::string::npos);
        CHECK(agentCheck(observe(fo), "gitignore_hygiene")->ok);
        const ActionResult again = act(fixIgnore, fo);
        CHECK(again.ok && !again.changed);
        // Missing .gitignore is created with every required pattern.
        std::error_code ec;
        std::filesystem::remove(fx.root / ".gitignore", ec);
        obs = observe(fo);
        CHECK(!agentCheck(obs, "gitignore_hygiene")->ok);
        CHECK(agentCheck(obs, "gitignore_hygiene")->detail.find("missing") != std::string::npos);
        const ActionResult created = act(agentCandidate(obs, "fix_gitignore"), fo);
        CHECK(created.ok && created.changed);
        CHECK(agentCheck(observe(fo), "gitignore_hygiene")->ok);
        fx.cleanup();
    }

    // 1.93: changelog_truth check and fix_changelog_count action.
    {
        AgentFixture fx;
        fx.make();
        Options fo;
        fo.root = fx.root.string();
        Observation obs = observe(fo);
        CHECK(agentCheck(obs, "changelog_truth") && agentCheck(obs, "changelog_truth")->ok);
        CHECK(agentCheck(obs, "changelog_truth")->detail.find("120 checks") != std::string::npos);
        agentWriteAll(fx.root / "build" / "last-test-result.json", agentFixtureResult(150, 0));
        obs = observe(fo);
        CHECK(!agentCheck(obs, "changelog_truth")->ok);
        CHECK(agentCheck(obs, "changelog_truth")->detail.find("CHANGELOG says 120 checks") != std::string::npos);
        CHECK(agentCheck(obs, "changelog_truth")->detail.find("150") != std::string::npos);
        Candidate fixCount = agentCandidate(obs, "fix_changelog_count");
        CHECK(fixCount.kind == "fix_changelog_count" && fixCount.title == "Fix CHANGELOG test count");
        CHECK(fixCount.context == "changelog_truth");
        CHECK_NEAR(fixCount.base, 0.81, 1e-9);
        Options dry = fo;
        dry.dryRun = true;
        const ActionResult dryAct = act(fixCount, dry);
        CHECK(dryAct.ok && dryAct.changed && dryAct.detail.find("dry run") != std::string::npos);
        CHECK(agentReadAll(fx.root / "CHANGELOG.md").find("120 checks") != std::string::npos);
        const ActionResult fixed = act(fixCount, fo);
        CHECK(fixed.ok && fixed.changed);
        const std::string cl = agentReadAll(fx.root / "CHANGELOG.md");
        CHECK(cl.find("- fixture entry; 150 checks.") != std::string::npos);
        CHECK(cl.find("## 9.8 - old") != std::string::npos);
        CHECK(cl.find("120 checks") == std::string::npos);
        CHECK(agentCheck(observe(fo), "changelog_truth")->ok);
        const ActionResult again = act(fixCount, fo);
        CHECK(again.ok && !again.changed);
        // A "N checks total" phrase (like the 1.93 entry) is not the result count.
        agentWriteAll(fx.root / "CHANGELOG.md", "# nightfall changelog\n\n## 9.9 - fixture\n\n- New checks: 15 checks total. Version 9.9; 150 checks.\n\n## 9.8 - old\n\n- old entry.\n");
        CHECK(agentCheck(observe(fo), "changelog_truth")->ok);
        CHECK(agentCheck(observe(fo), "changelog_truth")->detail.find("150 checks") != std::string::npos);
        // A top entry without a test count fails honestly and is never invented.
        agentWriteAll(fx.root / "CHANGELOG.md", "# nightfall changelog\n\n## 9.9 - fixture\n\n- no count here.\n\n## 9.8 - old\n\n- old entry; 150 checks.\n");
        obs = observe(fo);
        CHECK(!agentCheck(obs, "changelog_truth")->ok);
        CHECK(agentCheck(obs, "changelog_truth")->detail.find("no test count") != std::string::npos);
        const ActionResult manual = act(agentCandidate(obs, "fix_changelog_count"), fo);
        CHECK(!manual.ok && !manual.changed);
        CHECK(manual.detail.find("by hand") != std::string::npos);
        // Top version mismatch is reported and the count fix does not fake it.
        agentWriteAll(fx.root / "CHANGELOG.md", "# nightfall changelog\n\n## 9.8 - old\n\n- old entry; 150 checks.\n");
        obs = observe(fo);
        CHECK(!agentCheck(obs, "changelog_truth")->ok);
        CHECK(agentCheck(obs, "changelog_truth")->detail.find("top entry is 9.8") != std::string::npos);
        const ActionResult wrongTop = act(agentCandidate(obs, "fix_changelog_count"), fo);
        CHECK(!wrongTop.ok && !wrongTop.changed);
        CHECK(wrongTop.detail.find("CHANGELOG top entry says 9.8") != std::string::npos);
        fx.cleanup();
    }

    // 1.94: the real repo has 16 checks, all green, with the new checks passing.
    {
        const std::string realRoot = findRoot();
        CHECK(!realRoot.empty());
        const Observation obs = observe(Options{ realRoot, "", false, "" });
        CHECK(obs.version == "1.94");
        CHECK(obs.checks.size() == 16);
        for (const auto& c : obs.checks) {
            if (c.name == "memory_valid" && !fileExists(joinPath(realRoot, "agent-memory.json"))) continue;
            CHECK(c.ok);
        }
        CHECK(agentCheck(obs, "release_workflow_truth")->ok);
        CHECK(agentCheck(obs, "workflow_pins")->detail == "3 of 3 workflow actions pinned to commit SHAs");
        CHECK(agentCheck(obs, "gitignore_hygiene")->ok);
        CHECK(agentCheck(obs, "changelog_truth")->ok);
        if (obs.tests.known)
            CHECK(agentCheck(obs, "changelog_truth")->detail.find(std::to_string(obs.tests.total)) != std::string::npos);
    }
}

// ---- 1.94: repo agent upgrades ----------------------------------------------

static void testRound37_94()
{
    using namespace agent;

    // 1.94: time-aware recency. Old outcomes fade with a 7 day half-life when
    // the cycle time is known, so fresh results lead the recent rate.
    {
        CHECK(kRecencyHalfLifeHours == 24 * 7);
        const std::string now = "2026-12-31T00:00:00Z";
        Memory m;
        m.history.push_back(HistoryEntry{ "2026-12-24T00:00:00Z", "k", "ctx", 0.5, true, "win a week ago" });
        m.history.push_back(HistoryEntry{ "2026-12-31T00:00:00Z", "k", "ctx", 0.5, false, "loss today" });
        // Week-old win: 0.75 window weight times 0.5^(168/168) = 0.375.
        CHECK_NEAR(recentRateFor(m, "k", "ctx", now), (0.375 + 1.0) / (0.375 + 1.0 + 2.0), 1e-9);
        // Without a cycle time the plain window weights apply (old behavior kept).
        CHECK_NEAR(recentRateFor(m, "k", "ctx"), (0.75 + 1.0) / (0.75 + 1.0 + 2.0), 1e-9);
        CHECK(recentRateFor(m, "k", "ctx", now) < recentRateFor(m, "k", "ctx"));
        // Two weeks old: 0.75 * 0.5^2 = 0.1875.
        Memory old;
        old.history.push_back(HistoryEntry{ "2026-12-17T00:00:00Z", "k", "ctx", 0.5, true, "win two weeks ago" });
        old.history.push_back(HistoryEntry{ "2026-12-31T00:00:00Z", "k", "ctx", 0.5, false, "loss today" });
        CHECK_NEAR(recentRateFor(old, "k", "ctx", now), (0.1875 + 1.0) / (0.1875 + 1.0 + 2.0), 1e-9);
        // A future timestamp clamps to age zero and bad timestamps keep plain weight.
        Memory future;
        future.history.push_back(HistoryEntry{ "2027-01-10T00:00:00Z", "k", "ctx", 0.5, true, "future win" });
        CHECK_NEAR(recentRateFor(future, "k", "ctx", now), 2.0 / 3.0, 1e-9);
        Memory bad;
        bad.history.push_back(HistoryEntry{ "t", "k", "ctx", 0.5, false, "bad ts loss" });
        CHECK_NEAR(recentRateFor(bad, "k", "ctx", now), 1.0 / 3.0, 1e-9);
        // effectiveRateFor and scoreFor pass the cycle time through. A 60 day old
        // loss almost disappears next to a fresh loss.
        Memory blend;
        blend.stats["k"] = KindStats{ 2, 0, 2, "ts", 0 };
        blend.contexts["k@ctx"] = ContextStats{ 2, 0, 2, 0, "ts" };
        blend.history.push_back(HistoryEntry{ "2026-11-01T00:00:00Z", "k", "ctx", 0.5, false, "very old loss" });
        blend.history.push_back(HistoryEntry{ "2026-12-31T00:00:00Z", "k", "ctx", 0.5, false, "fresh loss" });
        const double w = confidenceFor(2);
        const double ctxRate = 3.0 / 4.0;
        const double oldLossWeight = 0.75 * std::pow(0.5, 60.0 * 24.0 / static_cast<double>(kRecencyHalfLifeHours));
        const double freshRecent = 1.0 / (oldLossWeight + 3.0);
        CHECK_NEAR(effectiveRateFor(blend, "k", "ctx", now), w * ctxRate + (1.0 - w) * freshRecent, 1e-9);
        CHECK(scoreFor(0.9, blend, "k", "ctx", now) > scoreFor(0.9, blend, "k", "ctx"));
        // decide uses the observation time: the failing README action scores with now.
        blend.stats["fix_readme_truth"] = KindStats{ 1, 1, 2, "ts", 0 };
        blend.history.push_back(HistoryEntry{ "2026-11-01T00:00:00Z", "fix_readme_truth", "readme_truth", 0.5, true, "old win" });
        blend.history.push_back(HistoryEntry{ "2026-12-31T00:00:00Z", "fix_readme_truth", "readme_truth", 0.5, false, "fresh loss" });
        AgentFixture fx;
        fx.make();
        Options fo;
        fo.root = fx.root.string();
        saveMemory(joinPath(fo.root, "agent-memory.json"), blend);
        std::string readme = agentReadAll(fx.root / "README.md");
        agentReplaceOnce(readme, "(120 checks, 0 failures at 9.9)", "(150 checks, 0 failures at 9.9)");
        agentWriteAll(fx.root / "README.md", readme);
        Options timed = fo;
        timed.timestamp = now;
        const Observation obs = observe(timed);
        CHECK(!agentCheck(obs, "readme_truth")->ok);
        const std::vector<Candidate> ranked = decide(obs, &blend);
        CHECK(!ranked.empty() && ranked.front().kind == "fix_readme_truth");
        CHECK_NEAR(ranked.front().score, scoreFor(ranked.front().base, blend, "fix_readme_truth", "readme_truth", now), 1e-9);
        CHECK(ranked.front().score < scoreFor(ranked.front().base, blend, "fix_readme_truth", "readme_truth"));
        fx.cleanup();
    }

    // 1.94: status adds the recent time-weighted rate per kind in the summary and JSON.
    {
        Memory mem;
        mem.stats["k"] = KindStats{ 2, 0, 2, "ts", 0 };
        mem.history.push_back(HistoryEntry{ "t", "k", "c", 0.5, true, "win" });
        const MemorySummary s = summarize(mem);
        CHECK(s.recent.count("k") == 1);
        CHECK_NEAR(s.recent.at("k"), 2.0 / 3.0, 1e-9);
        const nlohmann::json sj = memorySummaryJson(s);
        CHECK(sj["per_kind"]["k"].contains("recent_rate"));
        CHECK_NEAR(sj["per_kind"]["k"]["recent_rate"].get<double>(), 2.0 / 3.0, 1e-9);
        const MemorySummary empty = summarize(Memory{});
        CHECK(empty.recent.empty());
    }

    // 1.94: release_workflow_truth check (check-only, no fake fix).
    {
        AgentFixture fx;
        fx.make();
        Options fo;
        fo.root = fx.root.string();
        Observation obs = observe(fo);
        CHECK(agentCheck(obs, "release_workflow_truth") && agentCheck(obs, "release_workflow_truth")->ok);
        CHECK(agentCheck(obs, "release_workflow_truth")->detail == "release workflow runs tests, build, version check, signing, notes and 5 assets");
        CHECK(agentCandidate(obs, "release_workflow_truth").kind.empty());
        std::error_code ec;
        std::filesystem::remove(fx.root / "tools" / "release-notes.mjs", ec);
        obs = observe(fo);
        CHECK(!agentCheck(obs, "release_workflow_truth")->ok);
        CHECK(agentCheck(obs, "release_workflow_truth")->detail.find("tools/release-notes.mjs is missing") != std::string::npos);
        CHECK(agentCandidate(obs, "release_workflow_truth").kind.empty());
        agentWriteAll(fx.root / "tools" / "release-notes.mjs", "// fixture release notes\n");
        CHECK(agentCheck(observe(fo), "release_workflow_truth")->ok);
        const std::string good = agentReadAll(fx.root / ".github" / "workflows" / "release.yml");
        agentWriteAll(fx.root / ".github" / "workflows" / "release.yml", "name: release\njobs:\n  rel:\n    steps:\n      - run: build.bat\n");
        obs = observe(fo);
        CHECK(!agentCheck(obs, "release_workflow_truth")->ok);
        CHECK(agentCheck(obs, "release_workflow_truth")->detail.find("release.yml does not run tests.bat") != std::string::npos);
        CHECK(agentCheck(obs, "release_workflow_truth")->detail.find("release.yml does not publish SHA256SUMS.txt.sig") != std::string::npos);
        agentWriteAll(fx.root / ".github" / "workflows" / "release.yml", good);
        CHECK(agentCheck(observe(fo), "release_workflow_truth")->ok);
        std::filesystem::remove(fx.root / ".github" / "workflows" / "release.yml", ec);
        obs = observe(fo);
        CHECK(!agentCheck(obs, "release_workflow_truth")->ok);
        CHECK(agentCheck(obs, "release_workflow_truth")->detail == ".github/workflows/release.yml is missing");
        fx.cleanup();
    }

    // 1.94: fix_docs_freshness action for the docs_freshness check.
    {
        AgentFixture fx;
        fx.make();
        Options fo;
        fo.root = fx.root.string();
        saveMemory(joinPath(fo.root, "agent-memory.json"), Memory{});
        CHECK(agentCheck(observe(fo), "docs_freshness")->ok);
        CHECK(agentCandidate(observe(fo), "docs_freshness").kind.empty());
        const std::filesystem::path offsetsPath = fx.root / "docs" / "OFFSETS-CURRENT.md";
        const std::filesystem::path researchPath = fx.root / "docs" / "RESEARCH-NOTES.md";
        agentWriteAll(offsetsPath, "# Offsets\n\n## 1. 9.8 notes (2026-12-29)\n\nOld notes.\n");
        agentWriteAll(researchPath, "# Research\n\n## 9.8 research: old\n\nOld notes.\n");
        Observation obs = observe(fo);
        CHECK(!agentCheck(obs, "docs_freshness")->ok);
        CHECK(agentCheck(obs, "docs_freshness")->detail.find("9.9 notes") != std::string::npos);
        CHECK(agentCheck(obs, "docs_freshness")->detail.find("9.9 research") != std::string::npos);
        Candidate fixDocs = agentCandidate(obs, "fix_docs_freshness");
        CHECK(fixDocs.kind == "fix_docs_freshness" && fixDocs.title == "Refresh docs version notes");
        CHECK(fixDocs.context == "docs_freshness");
        CHECK_NEAR(fixDocs.base, 0.78, 1e-9);
        const Memory emptyMem;
        const std::vector<Candidate> ranked = decide(obs, &emptyMem);
        CHECK(!ranked.empty() && ranked.front().kind == "fix_docs_freshness");
        Options dry = fo;
        dry.dryRun = true;
        dry.timestamp = "2026-12-31T10:00:00Z";
        const ActionResult dryAct = act(fixDocs, dry);
        CHECK(dryAct.ok && dryAct.changed && dryAct.detail.find("dry run") != std::string::npos);
        CHECK(agentReadAll(offsetsPath) == "# Offsets\n\n## 1. 9.8 notes (2026-12-29)\n\nOld notes.\n");
        CHECK(agentReadAll(researchPath) == "# Research\n\n## 9.8 research: old\n\nOld notes.\n");
        Options runOpts = fo;
        runOpts.timestamp = "2026-12-31T10:00:00Z";
        const CycleReport rep = run_cycle(runOpts);
        CHECK(rep.hasChosen && rep.chosen.kind == "fix_docs_freshness");
        CHECK(rep.result.ok && rep.result.changed);
        CHECK(rep.result.detail.find("docs/OFFSETS-CURRENT.md") != std::string::npos);
        CHECK(rep.result.detail.find("docs/RESEARCH-NOTES.md") != std::string::npos);
        obs = observe(fo);
        CHECK(agentCheck(obs, "docs_freshness")->ok);
        const std::string offsetsText = agentReadAll(offsetsPath);
        CHECK(offsetsText.find("## 2. 9.9 notes (2026-12-31)") != std::string::npos);
        CHECK(offsetsText.find("No new memory offsets were added in 9.9.") != std::string::npos);
        CHECK(offsetsText.find("## 1. 9.8 notes") != std::string::npos);
        CHECK(agentReadAll(researchPath).find("## 9.9 research: docs sync") != std::string::npos);
        const ActionResult again = act(fixDocs, fo);
        CHECK(again.ok && !again.changed);
        CHECK(again.detail.find("already mention 9.9") != std::string::npos);
        // Only the doc that lacks the marker is touched.
        agentWriteAll(researchPath, "# Research\n\n## 9.8 research: old\n\nOld notes.\n");
        obs = observe(fo);
        CHECK(!agentCheck(obs, "docs_freshness")->ok);
        const ActionResult onlyResearch = act(agentCandidate(obs, "fix_docs_freshness"), fo);
        CHECK(onlyResearch.ok && onlyResearch.changed);
        CHECK(onlyResearch.detail.find("docs/RESEARCH-NOTES.md") != std::string::npos);
        CHECK(onlyResearch.detail.find("docs/OFFSETS-CURRENT.md") == std::string::npos);
        CHECK(agentCheck(observe(fo), "docs_freshness")->ok);
        const Memory afterFix = loadMemory(joinPath(fo.root, "agent-memory.json"), nullptr);
        CHECK(afterFix.stats.count("fix_docs_freshness") == 1 && afterFix.stats.at("fix_docs_freshness").wins >= 1);
        fx.cleanup();
    }

    // 1.94: the real repo has 16 checks, all green, with the new checks passing.
    {
        const std::string realRoot = findRoot();
        CHECK(!realRoot.empty());
        const Observation obs = observe(Options{ realRoot, "", false, "" });
        CHECK(obs.version == "1.94");
        CHECK(obs.checks.size() == 16);
        for (const auto& c : obs.checks) {
            if (c.name == "memory_valid" && !fileExists(joinPath(realRoot, "agent-memory.json"))) continue;
            CHECK(c.ok);
        }
        CHECK(agentCheck(obs, "release_workflow_truth")->ok);
        CHECK(agentCheck(obs, "workflow_pins")->detail == "3 of 3 workflow actions pinned to commit SHAs");
        CHECK(agentCheck(obs, "gitignore_hygiene")->ok);
        CHECK(agentCheck(obs, "changelog_truth")->ok);
        if (obs.tests.known)
            CHECK(agentCheck(obs, "changelog_truth")->detail.find(std::to_string(obs.tests.total)) != std::string::npos);
    }
}

int main(int argc, char** argv)
{
    // 1.70: fixture mode for the process integration test.
    if (argc >= 4 && std::strcmp(argv[1], "--fixture") == 0)
        return fixture::runFixture(argv[2], argv[3]);
    // 1.66: resolve offsets.json next to the exe when the cwd has none, so the
    // suite does not depend on being launched from the repo root.
    std::string offsetsPath = argc > 1 ? argv[1] : "offsets.json";
    if (argc <= 1) {
        std::ifstream probe(offsetsPath);
        if (!probe) offsetsPath = app::exeDir() + "offsets.json";
    }
    // 1.91: drop the previous saved result before the suite runs so a stale
    // failing run never skews the repo agent checks during this run. The new
    // result is written at the end of main.
    {
        std::error_code ec;
        std::filesystem::remove(std::filesystem::path("build") / "last-test-result.json", ec);
        std::filesystem::remove("last-test-result.json", ec);
    }
    testRotation();
    testProjection();
    testNameDecrypt();
    testJsonHex();
    testOffsets(offsetsPath);
    testOffsetsFeed();
    testHumanize();
    testPresets();

    testOffsetsAgeAndToggles();
    testSelfUpdate();
    testEspModelAndHumanize14();
    testEspModelAndHumanize18();
    testMenuUxPolish20();
    testRound10_24();
    testRound11_25();
    testRound12_66();
    testRound14_69();
    testRound15_71();
    testRound16_72();
    testRound17_73();
    testRound18_74();
    testRound19_75();
    testRound20_76();
    testRound21_78();
    testRound22_79();
    testRound23_80();
    testRound24_81();
    testRound25_82();
    testRound26_83();
    testRound27_84();
    testRound28_85();
    testRound29_86();
    testRound30_87();
    testRound31_88();
    testRound32_89();
    testRound33_90();
    testRound34_91(); // 1.91: repo agent
    testRound35_92(); // 1.92: repo agent upgrades
    testRound36_93(); // 1.93: repo agent upgrades
    testRound37_94(); // 1.94: repo agent upgrades
    // 1.70: offsets refresh schedule while waiting for the game.
    {
        CHECK(!nf::offsetsRefreshDue(0, false));
        CHECK(!nf::offsetsRefreshDue(15, false));
        CHECK(nf::offsetsRefreshDue(0, true));
        CHECK(!nf::offsetsRefreshDue(1, true));
        CHECK(!nf::offsetsRefreshDue(14, true));
        CHECK(nf::offsetsRefreshDue(15, true));
        CHECK(nf::offsetsRefreshDue(30, true));
        CHECK(!nf::offsetsRefreshDue(-1, true));
    }
    // 1.70: fixture name encryption is the inverse of decryptName.
    {
        const std::string name = "Enemy 42";
        const std::vector<uint16_t> enc = fixture::encryptName(name);
        CHECK(nf::decryptName(enc, static_cast<int>(name.size())) == name);
        CHECK(nf::decryptName(fixture::encryptName("Me"), 2) == "Me");
        CHECK(nf::decryptName(fixture::encryptName("A"), 1) == "A");
    }
    testProcessFixture();
    // 1.26: distance fade + crosshair style cycle.
    {
        using namespace nf;
        CHECK_NEAR(distanceFadeAlpha(30.0, 100.f), 1.f, 1e-6f);       // inside 60%
        CHECK_NEAR(distanceFadeAlpha(60.0, 100.f), 1.f, 1e-6f);       // band start
        CHECK_NEAR(distanceFadeAlpha(100.0, 100.f), 0.35f, 1e-6f);    // max range
        CHECK_NEAR(distanceFadeAlpha(80.0, 100.f), 1.f - 0.65f * (1.f - 0.25f), 1e-4f); // t=0.5 eased=0.4375
        CHECK_NEAR(distanceFadeAlpha(0.0, 0.f), 1.f, 1e-6f);          // no range set
        CHECK_NEAR(distanceFadeAlpha(-5.0, 100.f), 1.f, 1e-6f);       // clamped low
        CHECK_NEAR(distanceFadeAlpha(200.0, 100.f), 0.35f, 1e-6f);    // clamped high
        CHECK_NEAR(distanceFadeAlpha(std::numeric_limits<double>::quiet_NaN(), 100.f), 1.f, 1e-6f);
        CHECK(crosshairStyleNext(0) == 1);
        CHECK(crosshairStyleNext(1) == 2);
        CHECK(crosshairStyleNext(2) == 3);
        CHECK(crosshairStyleNext(3) == 0);
        CHECK(crosshairStyleNext(-1) == 0);
        CHECK(crosshairStyleNext(99) == 0);
    }

    // 1.27: snapline styles + FPS sparkline.
    {
        using namespace nf;
        CHECK(snaplineStyleCount() == 4);
        CHECK(std::string(snaplineStyleName(0)) == "Bottom");
        CHECK(std::string(snaplineStyleName(1)) == "Corner");
        CHECK(std::string(snaplineStyleName(2)) == "Top");
        CHECK(std::string(snaplineStyleName(3)) == "Crosshair");
        CHECK(std::string(snaplineStyleName(7)) == "Bottom");
        CHECK(snaplineStyleValid(0) && snaplineStyleValid(2) && snaplineStyleValid(3));
        CHECK(!snaplineStyleValid(-1) && !snaplineStyleValid(4));
        FpsSparkline spark;
        CHECK(!spark.push(std::numeric_limits<float>::quiet_NaN()));
        CHECK(!spark.push(-1.f));
        CHECK(!spark.push(2000.f));
        CHECK(spark.count == 0);
        for (int i = 1; i <= 80; ++i) CHECK(spark.push(static_cast<float>(i)));
        CHECK(spark.count == FpsSparkline::kCapacity);
        CHECK(spark.at(0) == 17.f); // oldest visible after the ring wrapped
        CHECK(spark.at(FpsSparkline::kCapacity - 1) == 80.f);
        float lo = 0.f, hi = 0.f;
        spark.minMax(lo, hi);
        CHECK(lo == 17.f && hi == 80.f);
        CHECK(spark.at(-1) == 0.f && spark.at(999) == 0.f);
        CHECK(!spark.push(std::numeric_limits<float>::infinity())); // +inf rejected
        CHECK(spark.count == FpsSparkline::kCapacity);
        CHECK_NEAR(sparklineBarHeight(50.f, 0.f, 100.f, 20.f), 10.f, 1e-6f);
        CHECK_NEAR(sparklineBarHeight(0.f, 0.f, 0.f, 20.f), 20.f, 1e-6f); // flat window
        CHECK_NEAR(sparklineBarHeight(-5.f, 0.f, 100.f, 20.f), 1.f, 1e-6f);
        CHECK_NEAR(sparklineBarHeight(std::numeric_limits<float>::quiet_NaN(), 0.f, 100.f, 20.f), 1.f, 1e-6f);
    }

    // 1.28: hit marker window + FOV pulse.
    {
        using namespace nf;
        CHECK(!hitMarkerVisible(1000, 0));                       // never fired
        CHECK(hitMarkerVisible(1000, 1000));                     // just fired
        CHECK(hitMarkerVisible(1000, 850));                      // 150 ms into the 180 window
        CHECK(!hitMarkerVisible(1180, 1000));                    // 180 ms -> expired
        CHECK(!hitMarkerVisible(900, 1000));                     // stamp in the future
        CHECK_NEAR(fovPulseScale(0.0, false), 1.f, 1e-6f);
        CHECK_NEAR(fovPulseScale(0.0, true), 1.f, 1e-6f);        // sine(0) = 0
        CHECK_NEAR(fovPulseScale(0.3, true, 6.f), 1.06f, 1e-4f); // sin(2pi*0.3/1.2) = sin(pi/2) = 1
        CHECK_NEAR(fovPulseScale(0.6, true, 6.f), 1.f, 1e-4f);   // full cycle phase -> sin(2pi*0.5)
        CHECK(fovPulseScale(0.15, true, 25.f) > fovPulseScale(0.15, true, 6.f));
        CHECK_NEAR(fovPulseScale(1.0, true, 100.f), 1.f - 0.25f * 0.8660254f, 1e-4f); // clamp 25 %, sin(300 deg)
        CHECK_NEAR(fovPulseScale(std::numeric_limits<double>::quiet_NaN(), true), 1.f, 1e-6f);
    }

    // 1.29: bind conflict resolver.
    {
        using namespace nf;
        int binds[4] = { 10, 20, 30, 40 };
        CHECK(!resolveBindConflict(binds, 4, 1, 99));   // free key -> nothing freed
        CHECK(binds[0] == 10 && binds[1] == 20);
        CHECK(resolveBindConflict(binds, 4, 0, 20));    // slot 0 takes 20, slot 1 freed
        CHECK(binds[0] == 10 && binds[1] == 0);
        CHECK(!resolveBindConflict(binds, 4, 2, 30));   // own key back -> no-op
        CHECK(binds[2] == 30);
        CHECK(!resolveBindConflict(binds, 4, 0, 0));    // vk 0 clears nothing
        int duo[2] = { 7, 7 };
        CHECK(resolveBindConflict(duo, 2, 1, 7));       // duplicate pair collapses
        CHECK(duo[0] == 0 && duo[1] == 7); // the other slot loses the key
        CHECK(!resolveBindConflict(nullptr, 4, 0, 5));  // null-safe
        CHECK(!resolveBindConflict(binds, 4, -1, 5));   // bad slot
        CHECK(!resolveBindConflict(binds, 4, 9, 5));    // out of range
    }

    // 1.30: preset cycle math.
    {
        using namespace nf;
        CHECK(presetCycleNext(0) == 1);
        CHECK(presetCycleNext(1) == 2);
        CHECK(presetCycleNext(2) == 3);
        CHECK(presetCycleNext(-1) == 0); // custom config restarts at Legit
        CHECK(presetCycleNext(9) == 0);
    }

    // 1.31: aim priority re-ranking.
    {
        using namespace nf;
        CHECK(aimPriorityScore(100.f, 10.f, true, AimPriority::Crosshair) == 100.f);
        // Physical: world distance weighs in (2 px per metre).
        CHECK(aimPriorityScore(100.f, 10.f, true, AimPriority::Physical) > 100.f);
        CHECK(aimPriorityScore(100.f, 0.f, true, AimPriority::Physical) == 100.f);
        // Visible first: unspotted takes the flat penalty.
        CHECK(aimPriorityScore(100.f, 0.f, false, AimPriority::Visible) == 1100.f);
        CHECK(aimPriorityScore(100.f, 0.f, true, AimPriority::Visible) == 100.f);
        // cycle
        CHECK(aimPriorityNext(0) == AimPriority::Physical);
        CHECK(aimPriorityNext(2) == AimPriority::LowHealth);
        CHECK(aimPriorityNext(3) == AimPriority::Crosshair);
    }

    // 1.32: session clock text + footer line.
    {
        using namespace nf;
        CHECK(sessionClockText(0) == "00:00");
        CHECK(sessionClockText(9) == "00:09");
        CHECK(sessionClockText(59) == "00:59");
        CHECK(sessionClockText(60) == "01:00");
        CHECK(sessionClockText(754) == "12:34");
        CHECK(sessionClockText(3599) == "59:59");
        CHECK(sessionClockText(3600) == "1:00:00");
        CHECK(sessionClockText(3725) == "1:02:05");
        CHECK(sessionClockText(360000ULL) == "100:00:00");
        CHECK(footerRightText("1.32", true, 65) == "session 01:05  ·  nightfall 1.32  ·  read-only");
        CHECK(footerRightText("1.32", false, 65) == "nightfall 1.32  ·  read-only");
    }

    // 1.33: radar zoom presets.
    {
        using namespace nf;
        CHECK(radarRangeNext(100.f) == 200.f);
        CHECK(radarRangeNext(200.f) == 400.f);
        CHECK(radarRangeNext(400.f) == 800.f);
        CHECK(radarRangeNext(800.f) == 100.f);   // wraps to the start
        CHECK(radarRangeNext(137.f) == 200.f);   // custom value -> next preset up
        CHECK(radarRangeNext(50.f) == 100.f);
    }

    // 1.34: name truncation + spectator alert edge.
    {
        using namespace nf;
        CHECK(truncateEspName("Reaper", 0) == "Reaper");   // 0 = full
        CHECK(truncateEspName("Reaper", 9) == "Reaper");   // under limit
        CHECK(truncateEspName("Reaper", 4) == "R...");     // clipped + dots
        CHECK(truncateEspName("abcdef", 3) == "abc");      // tiny limit, no dots
        CHECK(truncateEspName("", 5) == "");
        CHECK(spectatorAlertShouldFire(0, 1));
        CHECK(spectatorAlertShouldFire(-1, 2));            // first read
        CHECK(!spectatorAlertShouldFire(1, 2));            // growth: no edge
        CHECK(!spectatorAlertShouldFire(2, 0));            // settle: no edge
        CHECK(!spectatorAlertShouldFire(0, 0));
    }

    // 1.35: radar trail ring.
    {
        nf::RadarTrail tr;
        tr.push(1, 2, 3, 100);
        tr.push(4, 5, 6, 200);
        CHECK(tr.size == 2);
        CHECK(tr.xAt(0) == 1);             // oldest first
        CHECK(tr.xAt(1) == 4);
        CHECK(tr.stampAt(0) == 100);
        for (int i = 0; i < nf::RadarTrail::kCapacity + 3; ++i) tr.push(9, 9, 9, 300 + i);
        CHECK(tr.size == nf::RadarTrail::kCapacity); // capped
        CHECK(tr.xAt(nf::RadarTrail::kCapacity - 1) == 9); // newest
    }

    // 1.36: skeleton width + color cycle.
    {
        using namespace nf;
        CHECK(skeletonLineWidth(100) == 1.3f);   // classic default
        CHECK(skeletonLineWidth(50) == 0.65f);   // floor percent
        CHECK(skeletonLineWidth(10) == 0.65f);   // clamped to the floor
        CHECK(skeletonLineWidth(300) == 3.9f);   // ceiling percent
        CHECK(skeletonLineWidth(999) == 3.9f);
        CHECK(skeletonColorNext(0) == 1);
        CHECK(skeletonColorNext(2) == 0);        // wraps
    }

    // 1.37: box fill alpha.
    {
        using namespace nf;
        CHECK(boxFillAlpha(0) == 0);      // outline only
        CHECK(boxFillAlpha(100) == 120);  // the classic solid look
        CHECK(boxFillAlpha(50) == 67);    // mid ramp
        CHECK(boxFillAlpha(-5) == 0);     // clamped
        CHECK(boxFillAlpha(400) == 120);
    }

    // 1.38: box corner radius + dashed FOV geometry.
    {
        using namespace nf;
        CHECK(boxCornerRadius(0.f, 100.f, 200.f) == 0.f);   // square
        CHECK(boxCornerRadius(16.f, 100.f, 200.f) == 16.f); // within cap
        CHECK(boxCornerRadius(90.f, 100.f, 200.f) == 40.f); // 40% of short side
        CHECK(boxCornerRadius(-4.f, 100.f, 200.f) == 0.f);  // clamped
        CHECK(fovDashSegments(40.f) == 12);                 // floor
        CHECK(fovDashSegments(600.f) == 96);                // ceiling
        CHECK(fovDashSegments(120.f) == 20);                // scales
    }

    // 1.39: trigger fire modes.
    {
        using namespace nf;
        // Hold: fires whenever a target is present.
        CHECK(triggerShouldFire(0, true, false));
        CHECK(triggerShouldFire(0, true, true));
        CHECK(!triggerShouldFire(0, false, false));
        // Tap: one shot per entry; re-arms when the target leaves.
        CHECK(triggerShouldFire(1, true, false));
        CHECK(!triggerShouldFire(1, true, true));
        CHECK(!triggerShouldFire(1, false, false));
    }

    // 1.40: zen gate + gap bounce.
    {
        using namespace nf;
        CHECK(hudSectionVisible(true, true));
        CHECK(!hudSectionVisible(true, false));
        CHECK(hudSectionVisible(false, false));
        CHECK(crosshairGapBounce(8, 1000, 1000) == 12.f);   // fresh click
        CHECK(crosshairGapBounce(8, 1150, 1000) == 10.f);   // half decay
        CHECK(crosshairGapBounce(8, 1300, 1000) == 8.f);    // settled
        CHECK(crosshairGapBounce(8, 1000, 0) == 8.f);       // no clicks yet
    }

    // 1.41: text clamp + pill bounds.
    {
        CHECK(nf::clampCenteredTextX(500.f, 100.f, 1000.f, 6.f) == 450.f);
        CHECK(nf::clampCenteredTextX(100.f, 400.f, 1000.f, 6.f) == 6.f);
        CHECK(nf::clampCenteredTextX(990.f, 400.f, 1000.f, 6.f) == 594.f);
        CHECK(nf::clampCenteredTextX(500.f, 998.f, 1000.f, 6.f) == 6.f);
        float pr[4]{};
        nf::textPillBounds(10.f, 20.f, 30.f, 15.f, 3.f, pr);
        CHECK(pr[0] == 7.f && pr[1] == 17.f && pr[2] == 43.f && pr[3] == 38.f);
    }

    // 1.42: crosshair hide-while-menu gate.
    {
        using nf::crosshairVisible;
        CHECK(crosshairVisible(true, true, true, false) == false);
        CHECK(crosshairVisible(false, true, true, false) == true);
        CHECK(crosshairVisible(true, false, true, false) == true);
        CHECK(crosshairVisible(false, true, false, false) == false);
        CHECK(crosshairVisible(false, true, true, true) == false);
    }

    // 1.43: hit streak chaining + tint.
    {
        CHECK(nf::hitStreakNext(0, 1000, 0) == 1);          // first ever
        CHECK(nf::hitStreakNext(3, 1500, 1200) == 4);       // chained
        CHECK(nf::hitStreakNext(3, 3000, 1200) == 1);       // gap reset
        CHECK(nf::hitStreakNext(3, 1000, 1200) == 4);       // clock behind
        CHECK(nf::hitStreakColor(1) == nf::hitStreakColor(1));
        CHECK(nf::hitStreakColor(9) == nf::hitStreakColor(5)); // cap
        CHECK(nf::hitStreakColor(2) != nf::hitStreakColor(1)); // tint moves
    }

    // 1.44: knocked tint channel math.
    {
        unsigned r = 100, g = 100, b = 100;
        nf::knockedTint(r, g, b, true, true);
        CHECK(r == 193 && g == 130 && b == 82);
        unsigned r2 = 100, g2 = 100, b2 = 100;
        nf::knockedTint(r2, g2, b2, false, true);
        CHECK(r2 == 100 && g2 == 100 && b2 == 100); // untouched
        unsigned r3 = 100, g3 = 100, b3 = 100;
        nf::knockedTint(r3, g3, b3, true, false);
        CHECK(r3 == 100 && g3 == 100 && b3 == 100); // disabled
    }

    // 1.45: spectator chip text.
    {
        CHECK(nf::spectatorChipText(0) == "eyes");
        CHECK(nf::spectatorChipText(1) == "eyes");
        CHECK(nf::spectatorChipText(2) == "eyes x2");
        CHECK(nf::spectatorChipText(5) == "eyes x5");
    }

    // 1.46: radar threat ring.
    {
        CHECK(nf::radarThreatColor(false, true, 10.f, 100.f) == nf::radarThreatColor(false, true, 10.f, 100.f));
        CHECK(nf::radarThreatColor(false, true, 10.f, 100.f) != nf::radarThreatColor(true, true, 10.f, 100.f));
        CHECK(nf::radarThreatColor(true, false, 10.f, 100.f) == nf::radarThreatColor(false, true, 10.f, 100.f));
        CHECK(nf::radarThreatColor(true, true, -1.f, 100.f) == nf::radarThreatColor(true, false, 0.f, 100.f));
        // closer enemy -> redder (higher alpha byte)
        const unsigned farC = nf::radarThreatColor(true, true, 90.f, 100.f);
        const unsigned nearC = nf::radarThreatColor(true, true, 10.f, 100.f);
        CHECK(((nearC >> 24) & 0xFFu) > ((farC >> 24) & 0xFFu));
    }

    // 1.47: lock age suffix.
    {
        CHECK(nf::lockAgeSuffix(0, 1000) == "");       // no lock
        CHECK(nf::lockAgeSuffix(2000, 1000) == "");    // clock behind
        CHECK(nf::lockAgeSuffix(1000, 1500) == " 0s");
        CHECK(nf::lockAgeSuffix(1000, 8300) == " 7s");
        CHECK(nf::lockAgeSuffix(1000, 61000) == " 1:00");
        CHECK(nf::lockAgeSuffix(1000, 95000) == " 1:34");
    }

    // 1.48: auto-save pill fade.
    {
        CHECK(nf::savedFlashAlpha(500, 0) == 0.f);       // never saved
        CHECK(nf::savedFlashAlpha(1500, 1000) == 1.f);   // fresh
        CHECK(nf::savedFlashAlpha(2250, 1000) == 0.5f);  // mid fade
        CHECK(nf::savedFlashAlpha(2600, 1000) == 0.f);   // gone
        CHECK(nf::savedFlashAlpha(500, 1000) == 0.f);    // clock behind
    }

    // 1.49: snapline width clamp.
    {
        CHECK(nf::snaplineWidthClamp(0) == 1);
        CHECK(nf::snaplineWidthClamp(2) == 2);
        CHECK(nf::snaplineWidthClamp(4) == 4);
        CHECK(nf::snaplineWidthClamp(9) == 4);
        CHECK(nf::snaplineWidthClamp(-3) == 1);
    }

    // 1.50: narrow HUD layout (390 px wide displays).
    {
        CHECK(nf::narrowHud(390.f));
        CHECK(nf::narrowHud(479.9f));
        CHECK(!nf::narrowHud(480.f));
        CHECK(!nf::narrowHud(1280.f));
        CHECK(!nf::narrowHud(1920.f));
        // Compact status line keeps every field and is shorter than the wide one.
        const std::string compact = nf::hudNarrowText(true, 7, 42.0, true, 60.f);
        CHECK(compact == "world ok  p 7  42 m  cam ok  60 fps");
        const std::string compactNoNearest = nf::hudNarrowText(true, 3, -1.0, true, 60.f);
        CHECK(compactNoNearest == "world ok  p 3  cam ok  60 fps");
        CHECK(compactNoNearest.find(" m ") == std::string::npos);
        const std::string compactNoWorld = nf::hudNarrowText(false, 0, -1.0, false, 0.f);
        CHECK(compactNoWorld.find("world none") != std::string::npos && compactNoWorld.find("cam none") != std::string::npos);
        const std::string wide = hudStripText(true, 7, 42.0, true, 60.f, "nightfall 1.25");
        CHECK(compact.size() < wide.size());
        // At 390 px the compact line fits at 15 px and the wide line does not.
        CHECK(nf::hudLineFits(compact.size(), 8.5f, 370.f));
        CHECK(!nf::hudLineFits(wide.size(), 8.5f, 370.f));
        // Hint per state.
        CHECK(std::string(nf::hudNarrowHint(true, true, true, true)).empty());
        CHECK(std::string(nf::hudNarrowHint(false, false, false, false)).find("launch Fortnite") != std::string::npos);
        CHECK(std::string(nf::hudNarrowHint(true, false, false, false)).find("list") != std::string::npos);
        CHECK(std::string(nf::hudNarrowHint(true, true, false, false)).find("lobby") != std::string::npos);
        CHECK(std::string(nf::hudNarrowHint(true, true, true, false)).find("camera") != std::string::npos);
        // Hotkey strip: full strip fits inside 51 chars, long binds drop the tail.
        const std::vector<std::pair<std::string, std::string>> shortBinds = {
            { "menu", "INS" }, { "panic", "F8" }, { "esp", "F2" }, { "aim", "F4" }, { "aim key", "F6" } };
        const std::string allKeys = nf::hudKeyLine(shortBinds, 51);
        CHECK(allKeys == "menu INS  panic F8  esp F2  aim F4  aim key F6");
        CHECK(allKeys.size() <= 51);
        std::vector<std::pair<std::string, std::string>> longBinds = {
            { "menu", "INSERT" }, { "panic", "DELETE" }, { "esp", "INSERT" }, { "aim", "DELETE" }, { "aim key", "MOUSE4" } };
        const std::string cut = nf::hudKeyLine(longBinds, 51);
        CHECK(cut.size() <= 51);
        CHECK(cut == "menu INSERT  panic DELETE  esp INSERT  aim DELETE");
        CHECK(cut.find("aim key") == std::string::npos);
        CHECK(nf::hudKeyLine(longBinds, 51).size() < nf::hudKeyLine(longBinds, 200).size());
        CHECK(nf::hudKeyLine({ { "menu", "INS" } }, 3).empty());   // not even the first pair fits
        CHECK(nf::hudKeyLine({}, 50).empty());
    }

    // 1.51: sidebar preset block clears the shortcut hint; low-FPS warning.
    {
        const nf::PresetBlock pb = nf::presetBlockLayout(727.f, 28.f, 30.f, 4, 22.f, 10.f);
        CHECK_NEAR(pb.firstPillY + 28.f + 3.f * 30.f, 727.f - 22.f - 10.f, 1e-3f); // last pill above the hint with the gap
        CHECK(pb.firstPillY + 28.f + 3.f * 30.f <= 727.f - 22.f - 10.f + 0.001f);
        CHECK(pb.labelY == pb.firstPillY - 22.f);
        CHECK(pb.labelY > 0.f);
        CHECK(nf::presetBlockLayout(900.f, 28.f, 30.f, 1, 22.f, 10.f).firstPillY == 900.f - 32.f - 28.f);
        CHECK(nf::presetBlockLayout(727.f, 28.f, 30.f, 0, 22.f, 10.f).firstPillY == nf::presetBlockLayout(727.f, 28.f, 30.f, 1, 22.f, 10.f).firstPillY);
        // Old layout put the last pill bottom at bodyBottom-18 and the hint at bodyBottom-22 -> overlapped.
        const float oldLastBottom = 727.f - 14.f - 4.f * 32.f - 22.f + 22.f + 3.f * 32.f + 28.f;
        CHECK(oldLastBottom > 727.f - 22.f);
        // Low fps warning: only after 2 s under 45 fps.
        CHECK(nf::lowFpsWarning(60.f, 1000, 9000).empty());          // fps fine
        CHECK(nf::lowFpsWarning(45.f, 1000, 9000).empty());          // exactly the threshold is fine
        CHECK(nf::lowFpsWarning(30.f, 0, 9000).empty());             // never low
        CHECK(nf::lowFpsWarning(30.f, 9000, 9000).empty());          // just went low
        CHECK(nf::lowFpsWarning(30.f, 9000, 10999).empty());         // under 2 s
        CHECK(nf::lowFpsWarning(30.f, 9000, 11000) == "low fps 30  (2s)");
        CHECK(nf::lowFpsWarning(24.4f, 9000, 13500) == "low fps 24  (4s)");
        CHECK(nf::lowFpsWarning(30.f, 9000, 8000).empty());          // clock behind
    }

    // 1.52: session peak fps next to the current rate in the HUD strip.
    {
        CHECK(nf::hudPeakFps(60.f, 0.f) == 60.f);
        CHECK(nf::hudPeakFps(30.f, 60.f) == 60.f);
        CHECK(nf::hudPeakFps(144.f, 60.f) == 144.f);
        CHECK(nf::hudPeakFps(0.f, 60.f) == 60.f);                    // paused frame time
        CHECK(nf::hudPeakFps(-5.f, 60.f) == 60.f);
        CHECK(nf::hudPeakFps(0.f, 0.f) == 0.f);
        CHECK(nf::hudShowPeak(60.f, 60.f) == false);                 // same rate: no suffix
        CHECK(nf::hudShowPeak(60.f, 65.f) == false);                 // only 8 % higher
        CHECK(nf::hudShowPeak(60.f, 66.f) == true);                  // 10 % higher
        CHECK(nf::hudShowPeak(144.f, 144.5f) == false);              // under 1 fps gap
        CHECK(nf::hudShowPeak(0.f, 120.f) == false);                 // no current rate
        CHECK(nf::hudShowPeak(60.f, 0.f) == false);
    }

    // 1.53: narrow HUD keeps the compact peak suffix only when it is clear.
    {
        const std::string narrowBase = nf::hudNarrowText(true, 7, 42.0, true, 60.f);
        const std::string narrowPeak = nf::hudNarrowText(true, 7, 42.0, true, 60.f, 144.f);
        CHECK(narrowPeak == narrowBase + "  pk 144");
        CHECK(narrowPeak.find("pk 144") != std::string::npos);
        CHECK(nf::hudNarrowText(true, 7, 42.0, true, 60.f, 65.f) == narrowBase);     // under the 10 % gap
        CHECK(nf::hudNarrowText(true, 7, 42.0, true, 60.f, 0.f) == narrowBase);      // no peak yet
        CHECK(nf::hudNarrowText(true, 7, 42.0, true, 60.f, 60.f) == narrowBase);     // same rate
        CHECK(nf::hudNarrowText(true, 3, -1.0, true, 60.f, 144.f) == "world ok  p 3  cam ok  60 fps  pk 144");
        CHECK(narrowPeak.size() == 43);
        CHECK(nf::hudLineFits(narrowPeak.size(), 8.5f, 370.f));                       // still fits 390 px wide
        CHECK(nf::hudLineFits(nf::hudNarrowText(true, 3, -1.0, true, 60.f, 144.f).size(), 8.5f, 370.f));
    }

    testRound13_67();
    testUndoStack();
    testAutoUpdate168();
    // 1.91: save the last headless result next to the build so the repo agent
    // can read it without running a full native build inside a cycle.
    {
        std::error_code ec;
        const std::filesystem::path outDir = std::filesystem::exists("build") ? std::filesystem::path("build") : std::filesystem::path(".");
        nlohmann::json result;
        result["version"] = app::versionString();
        result["command"] = "tests.bat";
        result["total"] = gChecks;
        result["passed"] = gChecks - gFailures;
        result["failed"] = gFailures;
        result["skipped"] = 0;
        result["timestamp"] = agent::nowIso();
        result["failures"] = gFailureLines;
        std::ofstream out(outDir / "last-test-result.json", std::ios::binary | std::ios::trunc);
        if (out) out << result.dump(2) << "\n";
        (void)ec;
    }
    std::printf("\n%d checks, %d failures\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
