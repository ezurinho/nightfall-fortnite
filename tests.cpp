// Pure-helper tests: no game, no overlay, no process needed.
#include "sdk.hpp"
#include "app.hpp"
#include "humanize.hpp"
#include "selfupdate.hpp"
#include "espmodel.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>
#include <limits>

using namespace nf;

static int gFailures = 0;
static int gChecks = 0;

#define CHECK(cond) do { ++gChecks; if (!(cond)) { ++gFailures; \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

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
        CHECK(off.gEngine == 0x1BDD1CC8ull);
        CHECK(off.gameViewport == 0xB70u);
        CHECK(off.gameInstance == 0x248u);
        CHECK(off.gameState == 0x1D0u);
        CHECK(off.localPlayers == 0x38u);
        CHECK(off.localPawn == 0x320u);
        CHECK(off.pawnPrivate == 0x2F0u);
        CHECK(off.boneArray == 0x660u);
        CHECK(off.boneHead == 68);
        CHECK(off.boneStride == 96);
        CHECK(off.boneTranslation == 32);
        CHECK(off.playerArray == 0x290u);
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
}

static void testSelfUpdate()
{
    using namespace app;
    CHECK(std::string(versionString()) == "1.5");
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
        "\"assets\":[{\"name\":\"SHA256SUMS.txt\",\"browser_download_url\":\"https://example.test/SHA256SUMS.txt\"},"
        "{\"name\":\"offsets.json\",\"browser_download_url\":\"https://example.test/offsets.json\"},"
        "{\"name\":\"nightfall.exe\",\"browser_download_url\":\"https://example.test/nightfall.exe\"}]}";
    CHECK(parseLatestRelease(feed, info));
    CHECK(info.tag == "v9.9" && info.latest == "9.9" && info.exeUrl == "https://example.test/nightfall.exe");
    CHECK(info.sumsUrl == "https://example.test/SHA256SUMS.txt" && info.offsetsUrl == "https://example.test/offsets.json");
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

int main()
{
    testRotation();
    testProjection();
    testNameDecrypt();
    testJsonHex();
    testOffsets("offsets.json");
    testHumanize();
    testPresets();

    testOffsetsAgeAndToggles();
    testSelfUpdate();
    testEspModelAndHumanize14();
    std::printf("\n%d checks, %d failures\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
