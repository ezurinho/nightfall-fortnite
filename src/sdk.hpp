#pragma once

#include "memory.hpp"
#include "espmodel.hpp"
#include "fname.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

// Fortnite (Unreal Engine 5) external reader.
//
// Pointer chain, per the public dump this offsets.json is based on:
//   base + gEngine -> UEngine + GameViewport -> UGameViewportClient + 0x78 -> UWorld
//   UWorld + GameInstance -> LocalPlayers[0] -> PlayerController -> LocalPawn
//   UWorld + GameState    -> PlayerArray (TArray<AFortPlayerStateAthena*>)
//   PlayerState + PawnPrivate -> pawn + Mesh -> BoneArray (TArray<FTransform>)
// Everything is read-only.
namespace nf {

constexpr double kPi = 3.14159265358979323846;

struct Vec3 {
    double x = 0.0, y = 0.0, z = 0.0;
};

// 1.24: 3D box corners for ESP box style 3. Axis-aligned world box around the
// pawn: x/y centred on the root, z from root to head with the same 8% head
// margin computeBox uses. Corners indexed by bit: 1 = +x, 2 = +y, 4 = top.
struct Box3D {
    Vec3 c[8]{};
};

inline Box3D box3DCorners(const Vec3& root, const Vec3& head, double halfWidth = 35.0)
{
    Box3D b;
    if (!std::isfinite(halfWidth) || halfWidth <= 0.0) halfWidth = 35.0;
    double z0 = root.z;
    double z1 = head.z + (head.z - root.z) * 0.08;
    if (!std::isfinite(z0) || !std::isfinite(z1)) { z0 = 0.0; z1 = 100.0; }
    if (z1 < z0) { const double t = z0; z0 = z1; z1 = t; }
    if (z1 - z0 < 1.0) z1 = z0 + 1.0; // degenerate projection keeps a readable box
    for (int i = 0; i < 8; ++i) {
        b.c[i].x = root.x + ((i & 1) ? halfWidth : -halfWidth);
        b.c[i].y = root.y + ((i & 2) ? halfWidth : -halfWidth);
        b.c[i].z = (i & 4) ? z1 : z0;
    }
    return b;
}

inline Vec3 operator-(const Vec3& a, const Vec3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3 operator+(const Vec3& a, const Vec3& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline bool finite(const Vec3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
inline bool plausibleVec(const Vec3& v)
{
    if (!finite(v)) return false;
    const double m = std::fabs(v.x) + std::fabs(v.y) + std::fabs(v.z);
    return m > 1.0 && m < 5.0e6; // reject 0,0,0 and garbage doubles
}

// 1.78: projectile lead. Uses the weapon projectile speed (cm/s) and gravity
// scale (1.0 = 980 cm/s^2) to predict travel time and bullet drop. Falls back
// to the plain point when the speed is missing or invalid.
inline Vec3 projectileLead(const Vec3& point, const Vec3& velocity, double distanceM,
    float speed, float gravityScale, float leadScale = 1.f)
{
    if (!(speed > 0.f) || !std::isfinite(speed) || !std::isfinite(distanceM) || distanceM < 0.0)
        return point;
    double t = (distanceM * 100.0) / static_cast<double>(speed);
    if (!std::isfinite(t) || t < 0.0) return point;
    if (t > 2.0) t = 2.0;
    // 1.90: lead strength multiplier (0 = raw point, 1 = full lead, 2 = double).
    if (!std::isfinite(leadScale)) leadScale = 1.f;
    if (leadScale < 0.f) leadScale = 0.f;
    if (leadScale > 2.f) leadScale = 2.f;
    const double k = static_cast<double>(leadScale);
    Vec3 out{ point.x + velocity.x * t * k, point.y + velocity.y * t * k, point.z + velocity.z * t * k };
    if (gravityScale > 0.f && std::isfinite(gravityScale)) {
        const double g = static_cast<double>(gravityScale) * 980.0;
        out.z += 0.5 * g * t * t * k;
    }
    if (!finite(out)) return point;
    return out;
}

// 1.66: point used for aim velocity tracking. The head when it was read,
// otherwise the aimed bone: a player without head data has head = {0,0,0},
// and tracking that zero point produced a bogus velocity/lead.
inline Vec3 aimTrackPoint(bool hasHead, const Vec3& head, const Vec3& aimed)
{
    return hasHead ? head : aimed;
}

// Camera angles in Unreal convention: x = pitch, y = yaw, degrees.
struct Camera {
    Vec3 location{};
    Vec3 angles{};
    float fov = 90.f;
    bool valid = false;
};

struct Mat4 {
    float m[4][4]{};
};

// 1.7: bone transforms are component-space in current builds. FTransform is
// 0x60 bytes: FQuat (double x,y,z,w) at +0x00, translation at +0x20, scale at
// +0x40. The public recipe composes each bone with the mesh ComponentToWorld
// (mesh + core.ComponentToWorld, 0x1E0 in 44.10) using ToMatrixWithScale.
// Row-vector convention, matching the public Matrix.h helpers.
struct RawTransform {
    double q[4]{ 0.0, 0.0, 0.0, 1.0 }; // x, y, z, w
    double tx = 0.0, ty = 0.0, tz = 0.0;
    double pad0 = 0.0;
    double sx = 1.0, sy = 1.0, sz = 1.0;
    double pad1 = 0.0;
};
static_assert(sizeof(RawTransform) == 0x60, "FTransform must be 0x60 bytes");

inline bool transformValid(const RawTransform& t)
{
    if (!std::isfinite(t.q[0]) || !std::isfinite(t.q[1]) || !std::isfinite(t.q[2]) || !std::isfinite(t.q[3]))
        return false;
    if (!std::isfinite(t.tx) || !std::isfinite(t.ty) || !std::isfinite(t.tz)) return false;
    if (!std::isfinite(t.sx) || !std::isfinite(t.sy) || !std::isfinite(t.sz)) return false;
    const double norm = t.q[0] * t.q[0] + t.q[1] * t.q[1] + t.q[2] * t.q[2] + t.q[3] * t.q[3];
    return norm > 0.25 && norm < 4.0;
}

// Transforms a component-space point by a ComponentToWorld transform.
inline Vec3 transformPoint(const RawTransform& t, double px, double py, double pz)
{
    const double sx = t.sx == 0.0 ? 1.0 : t.sx;
    const double sy = t.sy == 0.0 ? 1.0 : t.sy;
    const double sz = t.sz == 0.0 ? 1.0 : t.sz;
    const double qx = t.q[0], qy = t.q[1], qz = t.q[2], qw = t.q[3];
    const double x2 = qx + qx, y2 = qy + qy, z2 = qz + qz;
    const double xx2 = qx * x2, yy2 = qy * y2, zz2 = qz * z2;
    const double yz2 = qy * z2, wx2 = qw * x2, xy2 = qx * y2;
    const double wz2 = qw * z2, xz2 = qx * z2, wy2 = qw * y2;

    const double x11 = (1.0 - (yy2 + zz2)) * sx;
    const double x21 = (xy2 - wz2) * sy;
    const double x31 = (xz2 + wy2) * sz;
    const double x12 = (xy2 + wz2) * sx;
    const double x22 = (1.0 - (xx2 + zz2)) * sy;
    const double x32 = (yz2 - wx2) * sz;
    const double x13 = (xz2 - wy2) * sx;
    const double x23 = (yz2 + wx2) * sy;
    const double x33 = (1.0 - (xx2 + yy2)) * sz;

    // row vector * matrix (translation lives in row 3 = WPlane)
    Vec3 out;
    out.x = px * x11 + py * x21 + pz * x31 + t.tx;
    out.y = px * x12 + py * x22 + pz * x32 + t.ty;
    out.z = px * x13 + py * x23 + pz * x33 + t.tz;
    return out;
}

// Rotation -> basis matrix, same layout the public dump's world-to-screen uses:
// row 0 is forward, row 1 is right, row 2 is up.
inline Mat4 rotationMatrix(const Vec3& rot)
{
    const float pitch = static_cast<float>(rot.x * kPi / 180.0);
    const float yaw = static_cast<float>(rot.y * kPi / 180.0);
    const float roll = static_cast<float>(rot.z * kPi / 180.0);
    const float sp = std::sin(pitch), cp = std::cos(pitch);
    const float sy = std::sin(yaw), cy = std::cos(yaw);
    const float sr = std::sin(roll), cr = std::cos(roll);

    Mat4 out{};
    out.m[0][0] = cp * cy;
    out.m[0][1] = cp * sy;
    out.m[0][2] = sp;

    out.m[1][0] = sr * sp * cy - cr * sy;
    out.m[1][1] = sr * sp * sy + cr * cy;
    out.m[1][2] = -sr * cp;

    out.m[2][0] = -(cr * sp * cy + sr * sy);
    out.m[2][1] = cy * sr - cr * sp * sy;
    out.m[2][2] = cr * cp;

    out.m[3][3] = 1.f;
    return out;
}

// Projects a world point (Unreal units, cm) into overlay pixels.
// Returns false when the point is behind the camera.
inline bool worldToScreen(const Camera& cam, const Vec3& world, int width, int height,
    float& sx, float& sy)
{
    if (!cam.valid || width <= 0 || height <= 0) return false;
    const Mat4 basis = rotationMatrix(cam.angles);
    const Vec3 forward{ basis.m[0][0], basis.m[0][1], basis.m[0][2] };
    const Vec3 right{ basis.m[1][0], basis.m[1][1], basis.m[1][2] };
    const Vec3 up{ basis.m[2][0], basis.m[2][1], basis.m[2][2] };

    const Vec3 delta = world - cam.location;
    const double depth = dot(delta, forward);
    if (depth < 1.0) return false;

    const double tx = dot(delta, right);
    const double ty = dot(delta, up);
    const double fovRad = cam.fov * kPi / 360.0; // half-fov in radians
    const double scale = (width * 0.5) / std::tan(fovRad);
    sx = static_cast<float>(width * 0.5 + tx * scale / depth);
    sy = static_cast<float>(height * 0.5 - ty * scale / depth);
    return std::isfinite(sx) && std::isfinite(sy);
}

// FString name decryption from the public dump (PlayerName.h). The stored
// UTF-16 code units have a repeating (i & 7) offset added to all but the last.
inline std::string decryptName(const std::vector<uint16_t>& chars, int length)
{
    if (length <= 0 || length > 255) return "AI";
    const size_t count = static_cast<size_t>(length);
    const int limit = length - 1;
    const int base = limit & 3;

    std::string out;
    out.reserve(count);
    for (int k = 0; k < length; ++k) {
        if (static_cast<size_t>(k) >= chars.size()) break;
        uint16_t c = chars[static_cast<size_t>(k)];
        if (k < limit) {
            const int i = base + 3 * (k + 1);
            c = static_cast<uint16_t>(c + (i & 7));
        }
        if (c == 0) break;
        if (c < 0x20 || c > 0x7E) c = L'?';
        out.push_back(static_cast<char>(c));
    }
    if (out.empty()) return "AI";
    if (out.size() > 24) out.resize(24);
    return out;
}

// 1.73: plain UTF-16 -> UTF-8 for platform strings, FText and item names.
inline std::string utf16ToUtf8(const std::vector<uint16_t>& chars, size_t maxChars = 64)
{
    std::string out;
    const size_t limit = std::min(chars.size(), maxChars);
    out.reserve(limit);
    for (size_t i = 0; i < limit; ++i) {
        const uint16_t c = chars[i];
        if (c == 0) break;
        if (c >= 32 && c < 127) out.push_back(static_cast<char>(c));
        else if (c >= 0x80 && c <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (c >> 6)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        } else if (c > 0x7FF) {
            out.push_back(static_cast<char>(0xE0 | (c >> 12)));
            out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
    }
    return out;
}

inline bool textLooksValid(const std::string& s)
{
    if (s.empty() || s.size() > 64) return false;
    for (unsigned char c : s)
        if (c < 0x20 || c == 0x7F) return false;
    return true;
}

// ---- offsets ----------------------------------------------------------------

inline uintptr_t jsonHex(const nlohmann::json& section, const char* key, uintptr_t fallback)
{
    if (!section.is_object() || !section.contains(key)) return fallback;
    const auto& value = section[key];
    try {
        if (value.is_string()) return static_cast<uintptr_t>(std::stoull(value.get<std::string>(), nullptr, 16));
        if (value.is_number_unsigned()) return static_cast<uintptr_t>(value.get<uint64_t>());
        if (value.is_number_integer()) return static_cast<uintptr_t>(value.get<int64_t>());
    } catch (const std::exception&) {
        return fallback;
    }
    return fallback;
}

inline int jsonInt(const nlohmann::json& section, const char* key, int fallback)
{
    if (!section.is_object() || !section.contains(key) || !section[key].is_number()) return fallback;
    return section[key].get<int>();
}

// 1.75: bit mask in a bitfield byte (1..0xFF); bad values keep the fallback.
inline uintptr_t jsonMask(const nlohmann::json& section, const char* key, uintptr_t fallback)
{
    if (!section.is_object() || !section.contains(key)) return fallback;
    const uintptr_t value = jsonHex(section, key, fallback);
    return (value > 0 && value <= 0xFF) ? value : fallback;
}

struct Offsets {
    std::string module = "FortniteClient-Win64-Shipping.exe";
    std::string build;

    // core
    uintptr_t gEngine = 0, uworldStatic = 0, gameViewport = 0, viewportWorld = 0;
    uintptr_t gameInstance = 0, gameState = 0, playerArray = 0;
    uintptr_t rootComponent = 0, componentToWorld = 0, boneArray = 0, boneArrayCache = 0;
    uintptr_t locationPointer = 0, rotationPointer = 0, fov = 0;
    uintptr_t persistentLevel = 0, levels = 0, actors = 0;
    uintptr_t deltaSeconds = 0, actorLocation = 0; // 1.11: level actor walk + world clock
    // 1.7: public 44.x visibility pair: UWorld.Seconds vs mesh LastRenderTime.
    // LastRenderTimeAlt is the secondary candidate when public dumps disagree
    // (44.10: 0x328 in the live SDK viewer and sihost, 0x32C in itsunderscores);
    // the reader picks whichever value looks like a render timestamp.
    uintptr_t seconds = 0, lastRenderTime = 0, lastRenderTimeAlt = 0;
    // 1.4: camera rotation layout. Public 44.x dumps use a spread layout
    // (a @ +0x00, b @ +0x20, c @ +0x1D0 relative to RotationPointer); older
    // builds used three contiguous doubles starting at +0x00. The offsets.json
    // `core.RotationLayout` / `core.RotationB` / `core.RotationC` keys choose it
    // and both are covered by the fixture tests.
    // 1.7: default to the 44.x spread layout; readRotation still falls back to
    // contiguous when the spread values are not a valid unit rotation.
    std::string rotationLayout = "spread";
    uintptr_t rotationB = 0x20, rotationC = 0x1D0;

    // player
    uintptr_t localPlayers = 0, playerController = 0, localPawn = 0, playerState = 0;
    uintptr_t pawnPrivate = 0, mesh = 0, teamIndex = 0, playerName = 0;
    uintptr_t bIsDying = 0, bIsDBNO = 0, bIsABot = 0, platform = 0;
    uintptr_t killScore = 0; // 1.73: AFortPlayerStateAthena::KillScore (int32)
    uintptr_t seasonLevel = 0; // 1.76: AFortPlayerStateAthena::SeasonLevelUIDisplay (int32)
    uintptr_t botMask = 0x08; // 44.x bIsABot is a bitfield byte (old dump mask 0x8)
    // 1.75: optional player state flags (0 = off).
    uintptr_t bIsCrouched = 0, bIsSliding = 0, bIsSkydiving = 0, bIsParachuteOpen = 0;
    uintptr_t crouchedMask = 0x02, slidingMask = 0x40; // ACharacter bit 1, AFortPawn bit 6
    // 1.76: optional driving and storm flags (0 = off).
    uintptr_t currentVehicle = 0, bIsInAnyStorm = 0, inStormMask = 0x01;
    uintptr_t spectators = 0, spectatorArray = 0x48; // 1.11: local pawn spectator list
    // 1.71: optional vitals on the PlayerState (AFortPlayerStateZone). 0 = off.
    uintptr_t health = 0, maxHealth = 0, shield = 0, maxShield = 0;
    uintptr_t overshield = 0, maxOvershield = 0;
    // 1.5: optional visibility heuristic offsets on the mesh (0 = disabled).
    uintptr_t meshLastSubmit = 0, meshLastRender = 0;

    // aim
    uintptr_t targetedFortPawn = 0, locationUnderReticle = 0;
    // 1.73: held weapon name: pawn -> CurrentWeapon -> WeaponData -> ItemName (FText).
    uintptr_t weaponCurrent = 0, weaponData = 0, weaponItemName = 0;
    uintptr_t weaponAmmo = 0, weaponReloading = 0; // 1.74: AmmoCount int32, bIsReloadingWeapon bit 0
    uintptr_t bIsTargeting = 0, targetingMask = 0x40; // 1.75: AFortWeapon bIsTargeting bit 6
    // 1.74: safe zone / storm circle (optional; 0 = off).
    uintptr_t zoneComponents = 0x258, zoneComponentsAlt = 0x268;
    uintptr_t zoneIndicator = 0, zoneRadius = 0, zoneNextRadius = 0, zoneNextNextRadius = 0;
    uintptr_t zoneNextCenter = 0, zoneNextNextCenter = 0;
    uintptr_t zoneCurrentPhase = 0, zonePhaseCount = 0;
    uintptr_t zoneStartShrinkTime = 0, zoneFinishShrinkTime = 0;
    uintptr_t zonePaused = 0, zoneTimeRemainingPaused = 0;
    // 1.11: world loot ESP
    uintptr_t lootPickupDef = 0, rarityIndex = 0;
    // 1.77: container ESP, FName class names and spectator names.
    uintptr_t lootSearchedFlags = 0, lootSearchedMask = 0x10;
    uintptr_t lootSearchText = 0, lootHighestRarity = 0;
    uintptr_t gnames = 0, uobjectClass = 0x20, uobjectName = 0x18;
    FNameParams fname{};
    uintptr_t spectatorItemSize = 0x18, spectatorItemState = 0x10;
    uintptr_t bInGliderRedeploy = 0, redeployMask = 0x04;
    uintptr_t bIsUsingJetpack = 0, jetpackMask = 0x40;
    // 1.78: talking and reboot flags, vehicle occupancy and projectile lead.
    uintptr_t bIsTalking = 0, bActiveBeingRebooted = 0;
    uintptr_t vehicleHasDriver = 0, vehicleHasDriverMask = 0x40;
    uintptr_t vehicleHasPassengers = 0, vehicleHasPassengersMask = 0x80;
    uintptr_t weaponProjectileSpeed = 0, weaponProjectileGravity = 0;

    // bones
    int boneHead = 68, boneNeck = 67, boneSpine = 5, bonePelvis = 2;
    int boneUpperArmL = 9, boneLowerArmL = 10, boneHandL = 11;
    int boneUpperArmR = 38, boneLowerArmR = 39, boneHandR = 40;
    int boneThighL = 71, boneCalfL = 72, boneFootL = 75;
    int boneThighR = 78, boneCalfR = 79, boneFootR = 82;
    int boneCount = 135, boneStride = 96, boneTranslation = 32;

    bool load(const std::string& path, std::string& error)
    {
        std::ifstream in(path);
        if (!in) {
            error = "cannot open " + path;
            return false;
        }
        nlohmann::json j;
        try {
            in >> j;
        } catch (const std::exception& e) {
            error = std::string("offsets.json parse error: ") + e.what();
            return false;
        }

        if (j.contains("meta") && j["meta"].is_object()) {
            module = j["meta"].value("module", module);
            build = j["meta"].value("build", build);
        }

        const auto& c = j.contains("core") ? j["core"] : nlohmann::json::object();
        gEngine = jsonHex(c, "gEngine", gEngine);
        uworldStatic = jsonHex(c, "UWORLD", uworldStatic);
        gameViewport = jsonHex(c, "GameViewport", gameViewport);
        viewportWorld = jsonHex(c, "ViewportWorld", 0x78);
        gameInstance = jsonHex(c, "GameInstance", gameInstance);
        gameState = jsonHex(c, "GameState", gameState);
        playerArray = jsonHex(c, "PlayerArray", playerArray);
        rootComponent = jsonHex(c, "RootComponent", rootComponent);
        componentToWorld = jsonHex(c, "ComponentToWorld", componentToWorld);
        boneArray = jsonHex(c, "BoneArray", boneArray);
        boneArrayCache = jsonHex(c, "BoneArrayCache", boneArrayCache);
        locationPointer = jsonHex(c, "LocationPointer", locationPointer);
        rotationPointer = jsonHex(c, "RotationPointer", rotationPointer);
        fov = jsonHex(c, "FOV", fov);
        persistentLevel = jsonHex(c, "PersistentLevel", persistentLevel);
        levels = jsonHex(c, "Levels", levels);
        actors = jsonHex(c, "Actors", actors);
        deltaSeconds = jsonHex(c, "DeltaSeconds", deltaSeconds);
        actorLocation = jsonHex(c, "ActorLocation", actorLocation);
        seconds = jsonHex(c, "Seconds", seconds);
        lastRenderTime = jsonHex(c, "LastRenderTime", lastRenderTime);
        lastRenderTimeAlt = jsonHex(c, "LastRenderTimeAlt", lastRenderTimeAlt);
        if (c.contains("RotationLayout") && c["RotationLayout"].is_string())
            rotationLayout = c["RotationLayout"].get<std::string>();
        rotationB = jsonHex(c, "RotationB", rotationB);
        rotationC = jsonHex(c, "RotationC", rotationC);
        gnames = jsonHex(c, "GNames", gnames);
        uobjectClass = jsonHex(c, "UObjectClass", uobjectClass);
        uobjectName = jsonHex(c, "UObjectName", uobjectName);

        const auto& fn = j.contains("fname") ? j["fname"] : nlohmann::json::object();
        fname.pool = jsonHex(fn, "Pool", fname.pool);
        fname.chunkOff = jsonHex(fn, "ChunkOff", fname.chunkOff);
        fname.entryStride = jsonHex(fn, "EntryStride", fname.entryStride);
        fname.hdrShift = jsonHex(fn, "HdrShift", fname.hdrShift);
        fname.hdrMask = jsonHex(fn, "HdrMask", fname.hdrMask);
        fname.hdrXor = jsonHex(fn, "HdrXor", fname.hdrXor);
        fname.wideBit = jsonHex(fn, "WideBit", fname.wideBit);
        fname.numberedIdOff = jsonHex(fn, "NumberedIdOff", fname.numberedIdOff);
        fname.numberedNumOff = jsonHex(fn, "NumberedNumOff", fname.numberedNumOff);
        fname.numberedSize = jsonHex(fn, "NumberedSize", fname.numberedSize);
        fname.indexFallback = jsonHex(fn, "IndexFallback", fname.indexFallback);
        if (gnames == 0) gnames = fname.pool;
        if (fname.pool == 0) fname.pool = gnames;
        if (fname.entryStride < 1 || fname.entryStride > 8) fname.entryStride = 2;
        if (fname.hdrMask == 0 || fname.hdrMask > 0xFFFF) fname.hdrMask = 0x3FF;
        if (fname.hdrShift > 15) fname.hdrShift = 0;
        if (fname.wideBit > 15) fname.wideBit = 15;

        const auto& p = j.contains("player") ? j["player"] : nlohmann::json::object();
        localPlayers = jsonHex(p, "LocalPlayers", localPlayers);
        playerController = jsonHex(p, "PlayerController", playerController);
        localPawn = jsonHex(p, "LocalPawn", localPawn);
        playerState = jsonHex(p, "PlayerState", playerState);
        pawnPrivate = jsonHex(p, "PawnPrivate", pawnPrivate);
        mesh = jsonHex(p, "Mesh", mesh);
        teamIndex = jsonHex(p, "TeamIndex", teamIndex);
        playerName = jsonHex(p, "PlayerName", playerName);
        bIsDying = jsonHex(p, "bIsDying", bIsDying);
        bIsDBNO = jsonHex(p, "bIsDBNO", bIsDBNO);
        bIsABot = jsonHex(p, "bIsABot", bIsABot);
        if (p.contains("bIsABotMask")) {
            const uintptr_t loadedMask = jsonHex(p, "bIsABotMask", 0x08);
            if (loadedMask > 0 && loadedMask <= 0xFF) botMask = loadedMask;
        }
        bIsCrouched = jsonHex(p, "bIsCrouched", bIsCrouched);
        bIsSliding = jsonHex(p, "bIsSliding", bIsSliding);
        bIsSkydiving = jsonHex(p, "bIsSkydiving", bIsSkydiving);
        bIsParachuteOpen = jsonHex(p, "bIsParachuteOpen", bIsParachuteOpen);
        crouchedMask = jsonMask(p, "bIsCrouchedMask", crouchedMask);
        slidingMask = jsonMask(p, "bIsSlidingMask", slidingMask);
        platform = jsonHex(p, "Platform", platform);
        killScore = jsonHex(p, "KillScore", killScore);
        seasonLevel = jsonHex(p, "SeasonLevel", seasonLevel);
        currentVehicle = jsonHex(p, "CurrentVehicle", currentVehicle);
        bIsInAnyStorm = jsonHex(p, "bIsInAnyStorm", bIsInAnyStorm);
        inStormMask = jsonMask(p, "bIsInAnyStormMask", inStormMask);
        spectators = jsonHex(p, "Spectators", spectators);
        spectatorArray = jsonHex(p, "SpectatorArray", spectatorArray);
        spectatorItemSize = jsonHex(p, "SpectatorItemSize", spectatorItemSize);
        spectatorItemState = jsonHex(p, "SpectatorItemState", spectatorItemState);
        if (spectatorItemSize < 8 || spectatorItemSize > 64) spectatorItemSize = 0x18;
        bInGliderRedeploy = jsonHex(p, "bInGliderRedeploy", bInGliderRedeploy);
        redeployMask = jsonMask(p, "bInGliderRedeployMask", redeployMask);
        bIsUsingJetpack = jsonHex(p, "bIsUsingJetpack", bIsUsingJetpack);
        jetpackMask = jsonMask(p, "bIsUsingJetpackMask", jetpackMask);
        bIsTalking = jsonHex(p, "bIsTalking", bIsTalking);
        bActiveBeingRebooted = jsonHex(p, "bActiveBeingRebooted", bActiveBeingRebooted);
        health = jsonHex(p, "Health", health);
        maxHealth = jsonHex(p, "MaxHealth", maxHealth);
        shield = jsonHex(p, "Shield", shield);
        maxShield = jsonHex(p, "MaxShield", maxShield);
        overshield = jsonHex(p, "Overshield", overshield);
        maxOvershield = jsonHex(p, "MaxOvershield", maxOvershield);
        meshLastSubmit = jsonHex(p, "MeshLastSubmit", meshLastSubmit);
        meshLastRender = jsonHex(p, "MeshLastRender", meshLastRender);

        const auto& a = j.contains("aim") ? j["aim"] : nlohmann::json::object();
        targetedFortPawn = jsonHex(a, "TargetedFortPawn", targetedFortPawn);
        locationUnderReticle = jsonHex(a, "LocationUnderReticle", locationUnderReticle);

        const auto& w = j.contains("weapon") ? j["weapon"] : nlohmann::json::object();
        weaponCurrent = jsonHex(w, "CurrentWeapon", weaponCurrent);
        weaponData = jsonHex(w, "WeaponData", weaponData);
        weaponItemName = jsonHex(w, "ItemName", weaponItemName);
        weaponAmmo = jsonHex(w, "AmmoCount", weaponAmmo);
        weaponReloading = jsonHex(w, "bIsReloadingWeapon", weaponReloading);
        bIsTargeting = jsonHex(w, "bIsTargeting", bIsTargeting);
        targetingMask = jsonMask(w, "bIsTargetingMask", targetingMask);
        weaponProjectileSpeed = jsonHex(w, "ProjectileSpeed", weaponProjectileSpeed);
        weaponProjectileGravity = jsonHex(w, "ProjectileGravity", weaponProjectileGravity);

        const auto& v = j.contains("vehicle") ? j["vehicle"] : nlohmann::json::object();
        vehicleHasDriver = jsonHex(v, "HasDriver", vehicleHasDriver);
        vehicleHasDriverMask = jsonMask(v, "HasDriverMask", vehicleHasDriverMask);
        vehicleHasPassengers = jsonHex(v, "HasPassengers", vehicleHasPassengers);
        vehicleHasPassengersMask = jsonMask(v, "HasPassengersMask", vehicleHasPassengersMask);

        const auto& z = j.contains("zone") ? j["zone"] : nlohmann::json::object();
        zoneComponents = jsonHex(z, "Components", zoneComponents);
        zoneComponentsAlt = jsonHex(z, "ComponentsAlt", zoneComponentsAlt);
        zoneIndicator = jsonHex(z, "Indicator", zoneIndicator);
        zoneRadius = jsonHex(z, "Radius", zoneRadius);
        zoneNextRadius = jsonHex(z, "NextRadius", zoneNextRadius);
        zoneNextNextRadius = jsonHex(z, "NextNextRadius", zoneNextNextRadius);
        zoneNextCenter = jsonHex(z, "NextCenter", zoneNextCenter);
        zoneNextNextCenter = jsonHex(z, "NextNextCenter", zoneNextNextCenter);
        zoneCurrentPhase = jsonHex(z, "CurrentPhase", zoneCurrentPhase);
        zonePhaseCount = jsonHex(z, "PhaseCount", zonePhaseCount);
        zoneStartShrinkTime = jsonHex(z, "StartShrinkTime", zoneStartShrinkTime);
        zoneFinishShrinkTime = jsonHex(z, "FinishShrinkTime", zoneFinishShrinkTime);
        zonePaused = jsonHex(z, "Paused", zonePaused);
        zoneTimeRemainingPaused = jsonHex(z, "TimeRemainingPaused", zoneTimeRemainingPaused);

        const auto& b = j.contains("bones") ? j["bones"] : nlohmann::json::object();
        boneHead = jsonInt(b, "head", boneHead);
        boneNeck = jsonInt(b, "neck", boneNeck);
        boneSpine = jsonInt(b, "spine", boneSpine);
        bonePelvis = jsonInt(b, "pelvis", bonePelvis);
        boneUpperArmL = jsonInt(b, "upperarm_l", boneUpperArmL);
        boneLowerArmL = jsonInt(b, "lowerarm_l", boneLowerArmL);
        boneHandL = jsonInt(b, "hand_l", boneHandL);
        boneUpperArmR = jsonInt(b, "upperarm_r", boneUpperArmR);
        boneLowerArmR = jsonInt(b, "lowerarm_r", boneLowerArmR);
        boneHandR = jsonInt(b, "hand_r", boneHandR);
        boneThighL = jsonInt(b, "thigh_l", boneThighL);
        boneCalfL = jsonInt(b, "calf_l", boneCalfL);
        boneFootL = jsonInt(b, "foot_l", boneFootL);
        boneThighR = jsonInt(b, "thigh_r", boneThighR);
        boneCalfR = jsonInt(b, "calf_r", boneCalfR);
        boneFootR = jsonInt(b, "foot_r", boneFootR);
        boneCount = jsonInt(b, "count", boneCount);
        boneStride = jsonInt(b, "stride", boneStride);
        boneTranslation = jsonInt(b, "translation", boneTranslation);

        const auto& l = j.contains("loot") ? j["loot"] : nlohmann::json::object();
        lootPickupDef = jsonHex(l, "PickupItemDef", lootPickupDef);
        lootSearchedFlags = jsonHex(l, "SearchedFlags", lootSearchedFlags);
        lootSearchedMask = jsonMask(l, "SearchedMask", lootSearchedMask);
        lootSearchText = jsonHex(l, "SearchText", lootSearchText);
        lootHighestRarity = jsonHex(l, "HighestRarity", lootHighestRarity);
        const auto& pk = j.contains("pickup") ? j["pickup"] : nlohmann::json::object();
        rarityIndex = jsonHex(pk, "RarityIndex", rarityIndex);

        // UWorld needs a game state and a game instance; without those offsets the
        // chain cannot be followed at all.
        if (gEngine == 0 || gameViewport == 0 || gameInstance == 0 || gameState == 0) {
            error = "offsets.json is missing core.gEngine / core.GameViewport / core.GameInstance / core.GameState";
            return false;
        }
        if (playerArray == 0) playerArray = 0x290;
        if (boneStride < 32 || boneStride > 512 || boneCount < 16 || boneCount > 1024) {
            error = "offsets.json bones.stride / bones.count are out of range";
            return false;
        }
        return true;
    }
};

// ---- players ----------------------------------------------------------------

enum BoneSlot : int {
    kBoneHead = 0,
    kBoneNeck,
    kBoneSpine,
    kBonePelvis,
    kBoneUpperArmL,
    kBoneLowerArmL,
    kBoneHandL,
    kBoneUpperArmR,
    kBoneLowerArmR,
    kBoneHandR,
    kBoneThighL,
    kBoneCalfL,
    kBoneFootL,
    kBoneThighR,
    kBoneCalfR,
    kBoneFootR,
    kBoneSlots
};

// 1.73: triggerbot tests several bones: the chosen hitbox first, then head,
// neck, spine and pelvis. Returns the number of slots written (always 4).
inline int triggerBoneSlots(int hitbox, int out[4])
{
    const int chosen = hitbox == 1 ? kBoneNeck : (hitbox == 2 ? kBoneSpine : (hitbox == 3 ? kBonePelvis : kBoneHead));
    const int order[5] = { chosen, kBoneHead, kBoneNeck, kBoneSpine, kBonePelvis };
    int n = 0;
    for (int i = 0; i < 5; ++i) {
        bool dup = false;
        for (int j = 0; j < n; ++j)
            if (out[j] == order[i]) dup = true;
        if (!dup && n != 4) out[n++] = order[i];
    }
    return n;
}

struct Player {
    uintptr_t state = 0;
    uintptr_t pawn = 0;
    int team = 0;
    std::string name;
    bool bot = false;
    bool dbno = false;
    bool dying = false;
    bool self = false;
    bool hasHead = false;
    bool hasRoot = false;
    bool visible = true; // 1.5: render-time visibility heuristic (true when no offsets)
    float renderPrimary = 0.f; // 1.7: raw visibility readouts for --verify
    float renderAlt = 0.f;
    Vec3 head{};
    Vec3 root{};
    Vec3 bones[kBoneSlots]{};
    bool hasBone[kBoneSlots]{};
    double distance = 0.0; // metres
    int spectators = -1; // 1.11: local pawn spectator count (-1 = offset missing)
    // 1.73: optional target info from the PlayerState and held weapon.
    std::string platform;
    int kills = 0;
    int level = 0; // 1.76: season level (SeasonLevelUIDisplay)
    std::string weapon;
    bool hasPlatform = false;
    bool hasKills = false;
    bool hasLevel = false;
    bool hasWeapon = false;
    int ammo = 0; // 1.74: current ammo in the held weapon
    bool hasAmmo = false;
    bool reloading = false;
    // 1.75: optional player state flags.
    bool crouched = false;
    bool sliding = false;
    bool targeting = false;
    bool skydiving = false;
    bool parachute = false;
    bool driving = false; // 1.76: CurrentVehicle is a valid pointer
    bool inStorm = false; // 1.76: bIsInAnyStorm bit
    bool redeploy = false; // 1.77: bInGliderRedeploy bit
    bool jetpack = false; // 1.77: bIsUsingJetpack bit
    bool talking = false; // 1.78: bIsTalking
    bool rebooting = false; // 1.78: bActiveBeingRebooted
    float projectileSpeed = 0.f; // 1.78: held weapon projectile speed (cm/s)
    float projectileGravity = 0.f; // 1.78: held weapon gravity scale
    bool hasProjectile = false;
    // 1.71: optional vitals from the PlayerState (AFortPlayerStateZone).
    float health = 0.f, maxHealth = 0.f;
    float shield = 0.f, maxShield = 0.f;
    float overshield = 0.f, maxOvershield = 0.f;
    bool hasHealth = false;
    bool hasShield = false;
    bool hasOvershield = false;
};

// 1.74: nearby player rows for the Info page. Sorted by distance, self skipped.
struct NearbyRow {
    std::string name;
    std::string detail;
    double distance = 0.0;
    bool visible = true;
    bool bot = false;
};

inline std::vector<NearbyRow> nearbyPlayerRows(const std::vector<Player>& players, size_t maxRows = 8, int unit = 0)
{
    std::vector<const Player*> list;
    for (const auto& p : players) {
        if (p.self) continue;
        list.push_back(&p);
    }
    std::sort(list.begin(), list.end(), [](const Player* a, const Player* b) {
        if (a->distance != b->distance) return a->distance < b->distance;
        return a->name < b->name;
    });
    if (maxRows == 0) maxRows = 1;
    if (maxRows > 16) maxRows = 16;
    std::vector<NearbyRow> out;
    for (const Player* p : list) {
        if (out.size() >= maxRows) break;
        NearbyRow row;
        row.name = clipText(p->name.empty() ? "player" : p->name, 16);
        row.distance = p->distance;
        row.visible = p->visible;
        row.bot = p->bot;
        std::string detail = distanceLabel(p->distance, unit);
        if (p->hasLevel && p->level > 0) detail += " \u00b7 Lv " + std::to_string(p->level);
        const std::string state = playerStateText(p->crouched, p->sliding, p->targeting,
            p->skydiving, p->parachute, true, p->driving, p->inStorm, p->redeploy, p->jetpack,
            p->talking, p->rebooting);
        if (!state.empty()) detail += " \u00b7 " + state;
        const std::string info = playerInfoText(p->platform, p->hasPlatform, p->kills, p->hasKills,
            p->weapon, p->hasWeapon, true, true, true, p->ammo, p->hasAmmo, p->reloading, true,
            p->level, p->hasLevel, false);
        if (!info.empty()) detail += " \u00b7 " + info;
        if (p->team >= 0) detail += " \u00b7 team " + std::to_string(p->team);
        if (p->dbno) detail += " \u00b7 knocked";
        if (p->bot) detail += " \u00b7 bot";
        if (!p->visible) detail += " \u00b7 hidden";
        row.detail = clipText(detail, 72);
        out.push_back(std::move(row));
    }
    return out;
}

// 1.11: world loot
struct LootItem {
    uintptr_t actor = 0;
    std::string name;
    Vec3 location{};
    double distance = 0.0;
    int rarity = 0; // 0..5 (grey, green, blue, purple, gold, mythic)
};

// 1.77: world containers and vehicles.
struct ContainerItem {
    uintptr_t actor = 0;
    ContainerKind kind = ContainerKind::Generic;
    std::string label;
    Vec3 location{};
    double distance = 0.0;
    int rarity = 0;
    bool occupied = false; // 1.78: vehicle has a driver or passenger
};

// 1.77: class name helpers for the world actor walk.
inline bool isPickupClass(const std::string& cls)
{
    if (!containsNoCase(cls, "FortPickup")) return false;
    return !containsNoCase(cls, "Effect") && !containsNoCase(cls, "Component")
        && !containsNoCase(cls, "Capsule") && !containsNoCase(cls, "Movement");
}

inline bool isContainerClass(const std::string& cls)
{
    return containsNoCase(cls, "BuildingContainer") || containsNoCase(cls, "Tiered_Chest")
        || containsNoCase(cls, "Tiered_Ammo") || containsNoCase(cls, "Llama")
        || containsNoCase(cls, "VendingMachine") || containsNoCase(cls, "CampFire")
        || containsNoCase(cls, "NitroBarrel") || containsNoCase(cls, "AscenderZipline");
}

// 1.78: only real loot containers have the searched flag and rarity fields.
inline bool isSearchableContainerKind(ContainerKind kind)
{
    return kind == ContainerKind::Chest || kind == ContainerKind::AmmoBox || kind == ContainerKind::Llama;
}

inline bool isSupplyDropClass(const std::string& cls)
{
    return containsNoCase(cls, "SupplyDrop");
}

inline bool isVehicleClass(const std::string& cls)
{
    return containsNoCase(cls, "Vehicle") || containsNoCase(cls, "Valet_")
        || containsNoCase(cls, "Meatball") || containsNoCase(cls, "Motorboat")
        || containsNoCase(cls, "Biplane") || containsNoCase(cls, "Helicopter")
        || containsNoCase(cls, "Tank");
}

inline std::string vehicleLabelFromClass(const std::string& cls)
{
    if (containsNoCase(cls, "Valet_")) return "Car";
    if (containsNoCase(cls, "Motorboat") || containsNoCase(cls, "Boat")) return "Boat";
    if (containsNoCase(cls, "Biplane") || containsNoCase(cls, "Plane")) return "Plane";
    if (containsNoCase(cls, "Helicopter") || containsNoCase(cls, "Chopper")) return "Heli";
    if (containsNoCase(cls, "Tank")) return "Tank";
    if (containsNoCase(cls, "Meatball")) return "Vehicle";
    return "Vehicle";
}

inline ContainerKind containerKindFromClass(const std::string& cls, const std::string& searchText, std::string& label)
{
    if (containsNoCase(cls, "VendingMachine")) {
        label = "Vending";
        return ContainerKind::Vending;
    }
    if (containsNoCase(cls, "CampFire")) {
        label = "Campfire";
        return ContainerKind::Campfire;
    }
    if (containsNoCase(cls, "NitroBarrel")) {
        label = "Nitro Barrel";
        return ContainerKind::NitroBarrel;
    }
    if (containsNoCase(cls, "AscenderZipline")) {
        label = "Zipline";
        return ContainerKind::Zipline;
    }
    const std::string text = searchText.empty() ? cls : searchText;
    if (containsNoCase(cls, "Tiered_Chest") || containsNoCase(text, "chest")) {
        label = "Chest";
        return ContainerKind::Chest;
    }
    if (containsNoCase(cls, "Tiered_Ammo") || containsNoCase(text, "ammo")) {
        label = "Ammo Box";
        return ContainerKind::AmmoBox;
    }
    if (containsNoCase(cls, "Llama") || containsNoCase(text, "llama")) {
        label = "Llama";
        return ContainerKind::Llama;
    }
    label = "Container";
    return ContainerKind::Generic;
}

class Game {
public:
    Game(wraith::Process& process, const Offsets& offsets)
        : pm_(process), off_(offsets) {}

    // Resolves GEngine -> GameViewport -> UWorld and the local player chain.
    bool bootstrap()
    {
        engine_ = 0;
        viewport_ = 0;
        world_ = 0;
        return walkWorld();
    }

    // Cheap per-frame refresh: follows level changes and respawns.
    bool refresh() { return walkWorld(); }

    uintptr_t gengine() const { return engine_; }
    uintptr_t viewport() const { return viewport_; }
    uintptr_t world() const { return world_; }
    uintptr_t gameInstance() const { return gameInstance_; }
    uintptr_t localPlayer() const { return localPlayer_; }
    uintptr_t controller() const { return controller_; }
    uintptr_t localPawn() const { return localPawn_; }
    uintptr_t gameState() const { return gameState_; }
    const Offsets& offsets() const { return off_; }
    // 1.70: swap in freshly loaded offsets after an auto-refresh.
    void setOffsets(const Offsets& offsets) { off_ = offsets; }

    Camera readCamera() const
    {
        Camera cam;
        if (!wraith::Process::plausible(world_) || !wraith::Process::plausible(controller_))
            return cam;

        uintptr_t locPtr = 0, rotPtr = 0;
        if (!pm_.readT(world_ + off_.locationPointer, locPtr) || !wraith::Process::plausible(locPtr))
            return cam;
        if (!pm_.readT(world_ + off_.rotationPointer, rotPtr) || !wraith::Process::plausible(rotPtr))
            return cam;

        Vec3 location{};
        RotationData rot{};
        if (!pm_.readT(locPtr, location) || !readRotation(rotPtr, rot))
            return cam;
        if (!finite(location) || !std::isfinite(rot.a) || !std::isfinite(rot.b) || !std::isfinite(rot.c))
            return cam;
        if (rot.c < -1.0001 || rot.c > 1.0001) return cam;

        double sinPitch = rot.c;
        if (sinPitch > 1.0) sinPitch = 1.0;
        if (sinPitch < -1.0) sinPitch = -1.0;

        cam.location = location;
        cam.angles.x = std::asin(sinPitch) * 180.0 / kPi;
        cam.angles.y = std::atan2(-rot.a, rot.b) * 180.0 / kPi;
        cam.angles.z = 0.0;

        float fovRaw = pm_.readOr<float>(controller_ + off_.fov, 0.f);
        float fovDeg = fovRaw * 90.f;
        if (!(fovDeg >= 30.f && fovDeg <= 150.f)) fovDeg = 90.f;
        cam.fov = fovDeg;
        cam.valid = true;
        return cam;
    }

    // 1.77: reads the actor class name from UObject::Class -> UClass::Name (FName).
    std::string readClassName(uintptr_t actor) const
    {
        if (off_.gnames == 0 || off_.uobjectClass == 0 || off_.uobjectName == 0) return {};
        const uintptr_t cls = pm_.readOr<uintptr_t>(actor + off_.uobjectClass, 0);
        if (!wraith::Process::plausible(cls)) return {};
        const auto it = classNameCache_.find(cls);
        if (it != classNameCache_.end()) return it->second;
        const uint32_t raw = pm_.readOr<uint32_t>(cls + off_.uobjectName, 0);
        std::string name = readFName(raw);
        if (classNameCache_.size() > 4096) classNameCache_.clear();
        classNameCache_[cls] = name;
        return name;
    }

    // 1.77: spectator list with names and platforms from the local pawn.
    bool readSpectators(std::vector<Spectator>& out) const
    {
        out.clear();
        if (off_.spectators == 0 || !wraith::Process::plausible(localPawn_)) return false;
        const uintptr_t list = pm_.readOr<uintptr_t>(localPawn_ + off_.spectators, 0);
        if (!wraith::Process::plausible(list)) return false;
        const uintptr_t data = pm_.readOr<uintptr_t>(list + off_.spectatorArray, 0);
        int32_t count = 0;
        if (!wraith::Process::plausible(data) || !pm_.readT(list + off_.spectatorArray + 8, count)) return false;
        if (count <= 0 || count > 16) return false;
        for (int i = 0; i < count; ++i) {
            const uintptr_t item = data + static_cast<uintptr_t>(i) * off_.spectatorItemSize;
            const uintptr_t state = pm_.readOr<uintptr_t>(item + off_.spectatorItemState, 0);
            if (!wraith::Process::plausible(state)) continue;
            Spectator s;
            s.name = readName(state);
            if (off_.platform != 0) {
                const std::string plat = readFString(state + off_.platform);
                if (!plat.empty()) {
                    s.platform = plat;
                    s.hasPlatform = true;
                }
            }
            out.push_back(std::move(s));
        }
        return true;
    }

    // 1.77: one actor walk for pickups, containers, supply drops and vehicles.
    bool readWorld(std::vector<LootItem>& loot, std::vector<ContainerItem>& containers, const Camera& cam) const
    {
        loot.clear();
        containers.clear();
        if (!off_.actors || !wraith::Process::plausible(world_)) return false;
        uintptr_t level = 0;
        if (off_.persistentLevel != 0)
            level = pm_.readOr<uintptr_t>(world_ + off_.persistentLevel, 0);
        const uintptr_t actorsOwner = wraith::Process::plausible(level) ? level : world_;
        const uintptr_t actorsArray = actorsOwner + off_.actors;
        const uintptr_t data = pm_.readOr<uintptr_t>(actorsArray, 0);
        int32_t count = 0;
        if (!wraith::Process::plausible(data) || !pm_.readT(actorsArray + 8, count)) return false;
        if (count <= 0 || count > 20000) return false;
        const int limit = count > 6000 ? 6000 : count;
        const bool useNames = off_.gnames != 0 && off_.uobjectClass != 0 && off_.uobjectName != 0;
        for (int i = 0; i < limit; ++i) {
            const uintptr_t actor = pm_.readOr<uintptr_t>(data + static_cast<uintptr_t>(i) * 8, 0);
            if (!wraith::Process::plausible(actor)) continue;
            std::string cls;
            if (useNames) {
                cls = readClassName(actor);
                if (cls.empty()) {
                    // FName failed: keep the old pickup-only path so loot ESP still works.
                    cls.clear();
                }
            }
            const bool pickup = !useNames || cls.empty() || isPickupClass(cls);
            const bool container = useNames && !cls.empty() && isContainerClass(cls);
            const bool supply = useNames && !cls.empty() && isSupplyDropClass(cls);
            const bool vehicle = useNames && !cls.empty() && isVehicleClass(cls);
            if (!pickup && !container && !supply && !vehicle) continue;
            Vec3 loc{};
            if (!readActorLocation(actor, loc)) continue;
            double dist = 0.0;
            if (cam.valid) {
                const Vec3 d = loc - cam.location;
                dist = std::sqrt(dot(d, d)) / 100.0;
            }
            if (pickup) {
                LootItem item;
                item.actor = actor;
                uintptr_t def = 0;
                if (off_.lootPickupDef != 0)
                    def = pm_.readOr<uintptr_t>(actor + off_.lootPickupDef, 0);
                if (!wraith::Process::plausible(def)) continue;
                item.name = readFStringName(def);
                if (item.name.empty() || item.name.size() < 3) continue;
                if (item.name.find("Default") != std::string::npos) continue;
                item.location = loc;
                if (off_.rarityIndex != 0)
                    item.rarity = pm_.readOr<int32_t>(actor + off_.rarityIndex, 0);
                item.distance = dist;
                loot.push_back(std::move(item));
                continue;
            }
            if (container) {
                std::string searchText;
                if (off_.lootSearchText != 0)
                    searchText = readFText(actor + off_.lootSearchText);
                ContainerItem item;
                item.actor = actor;
                item.kind = containerKindFromClass(cls, searchText, item.label);
                if (isSearchableContainerKind(item.kind)) {
                    if (off_.lootSearchedFlags != 0) {
                        const uint8_t flags = pm_.readOr<uint8_t>(actor + off_.lootSearchedFlags, 0);
                        if ((flags & static_cast<uint8_t>(off_.lootSearchedMask)) != 0) continue;
                    }
                    if (off_.lootHighestRarity != 0) {
                        const int32_t r = pm_.readOr<int32_t>(actor + off_.lootHighestRarity, 0);
                        if (r >= 0 && r <= 5) item.rarity = r;
                    }
                }
                item.location = loc;
                item.distance = dist;
                containers.push_back(std::move(item));
                continue;
            }
            if (supply) {
                ContainerItem item;
                item.actor = actor;
                item.kind = ContainerKind::SupplyDrop;
                item.label = "Supply Drop";
                item.location = loc;
                item.distance = dist;
                item.rarity = 5;
                containers.push_back(std::move(item));
                continue;
            }
            if (vehicle) {
                ContainerItem item;
                item.actor = actor;
                item.kind = ContainerKind::Vehicle;
                item.label = vehicleLabelFromClass(cls);
                item.location = loc;
                item.distance = dist;
                if (off_.vehicleHasDriver != 0) {
                    const uint8_t flags = pm_.readOr<uint8_t>(actor + off_.vehicleHasDriver, 0);
                    if ((flags & static_cast<uint8_t>(off_.vehicleHasDriverMask)) != 0) item.occupied = true;
                }
                if (!item.occupied && off_.vehicleHasPassengers != 0) {
                    const uint8_t flags = pm_.readOr<uint8_t>(actor + off_.vehicleHasPassengers, 0);
                    if ((flags & static_cast<uint8_t>(off_.vehicleHasPassengersMask)) != 0) item.occupied = true;
                }
                containers.push_back(std::move(item));
            }
        }
        return true;
    }

    // 1.11: world loot walk (pickups only; kept for callers and tests).
    bool readLoot(std::vector<LootItem>& out, const Camera& cam) const
    {
        std::vector<ContainerItem> ignored;
        return readWorld(out, ignored, cam);
    }

    // 1.74: safe zone / storm circle. The indicator lives on the game state
    // component UFortGameStateComponent_BattleRoyaleGamePhaseLogic. Scan the
    // game state actor's component arrays and keep the first component whose
    // +Indicator pointer looks like a safe zone indicator.
    bool readZone(SafeZone& out) const
    {
        out = SafeZone{};
        if (!wraith::Process::plausible(gameState_) || off_.zoneIndicator == 0 || off_.zoneRadius == 0)
            return false;
        const auto coordOk = [](const Vec3& v) {
            return std::isfinite(v.x) && std::isfinite(v.y)
                && std::fabs(v.x) < 5.0e6 && std::fabs(v.y) < 5.0e6;
        };
        const uintptr_t arrays[2] = { off_.zoneComponents, off_.zoneComponentsAlt };
        for (uintptr_t arrayOff : arrays) {
            if (arrayOff == 0) continue;
            const uintptr_t data = pm_.readOr<uintptr_t>(gameState_ + arrayOff, 0);
            int32_t count = 0;
            if (!wraith::Process::plausible(data) || !pm_.readT(gameState_ + arrayOff + 8, count)) continue;
            if (count <= 0 || count > 128) continue;
            for (int i = 0; i < count; ++i) {
                const uintptr_t comp = pm_.readOr<uintptr_t>(data + static_cast<uintptr_t>(i) * 8, 0);
                if (!wraith::Process::plausible(comp)) continue;
                const uintptr_t ind = pm_.readOr<uintptr_t>(comp + off_.zoneIndicator, 0);
                if (!wraith::Process::plausible(ind)) continue;
                const float radius = pm_.readOr<float>(ind + off_.zoneRadius, 0.f);
                if (!std::isfinite(radius) || radius <= 0.f || radius > 1.0e7f) continue;
                SafeZone z;
                z.radiusCm = radius;
                if (off_.zoneNextRadius != 0) {
                    const float nr = pm_.readOr<float>(ind + off_.zoneNextRadius, 0.f);
                    if (std::isfinite(nr) && nr >= 0.f && nr <= 1.0e7f) z.nextRadiusCm = nr;
                }
                if (off_.zoneNextNextRadius != 0) {
                    const float nnr = pm_.readOr<float>(ind + off_.zoneNextNextRadius, 0.f);
                    if (std::isfinite(nnr) && nnr >= 0.f && nnr <= 1.0e7f) z.nextNextRadiusCm = nnr;
                }
                Vec3 center{};
                if (off_.zoneNextCenter == 0 || !pm_.readT(ind + off_.zoneNextCenter, center) || !coordOk(center))
                    continue;
                z.centerX = center.x;
                z.centerY = center.y;
                if (off_.zoneNextNextCenter != 0) {
                    Vec3 nextCenter{};
                    if (pm_.readT(ind + off_.zoneNextNextCenter, nextCenter) && coordOk(nextCenter)
                        && (nextCenter.x != 0.0 || nextCenter.y != 0.0)) {
                        z.nextCenterX = nextCenter.x;
                        z.nextCenterY = nextCenter.y;
                        z.hasNext = z.nextNextRadiusCm > 0.f;
                    }
                }
                if (off_.zoneCurrentPhase != 0) {
                    const int32_t phase = pm_.readOr<int32_t>(ind + off_.zoneCurrentPhase, 0);
                    if (phase >= 0 && phase <= 64) z.currentPhase = phase;
                }
                if (off_.zonePhaseCount != 0) {
                    const int32_t pc = pm_.readOr<int32_t>(ind + off_.zonePhaseCount, 0);
                    if (pc >= 0 && pc <= 64) z.phaseCount = pc;
                }
                if (off_.zoneStartShrinkTime != 0) {
                    const float t = pm_.readOr<float>(ind + off_.zoneStartShrinkTime, 0.f);
                    if (std::isfinite(t) && t >= 0.f && t < 1.0e7f) z.startShrinkTime = t;
                }
                if (off_.zoneFinishShrinkTime != 0) {
                    const float t = pm_.readOr<float>(ind + off_.zoneFinishShrinkTime, 0.f);
                    if (std::isfinite(t) && t >= 0.f && t < 1.0e7f) z.finishShrinkTime = t;
                }
                if (off_.zonePaused != 0) z.paused = pm_.readOr<uint8_t>(ind + off_.zonePaused, 0) != 0;
                if (off_.zoneTimeRemainingPaused != 0) {
                    const float t = pm_.readOr<float>(ind + off_.zoneTimeRemainingPaused, 0.f);
                    if (std::isfinite(t) && t >= 0.f && t < 1.0e7f) z.timeRemainingPaused = t;
                }
                if (off_.seconds != 0 && wraith::Process::plausible(world_)) {
                    const double wt = pm_.readOr<double>(world_ + off_.seconds, 0.0);
                    if (std::isfinite(wt) && wt >= 0.0 && wt < 1.0e9) z.worldTime = static_cast<float>(wt);
                }
                z.valid = true;
                out = z;
                return true;
            }
        }
        return false;
    }

    bool readPlayers(std::vector<Player>& out, const Camera& cam, bool readWeapon = true) const
    {
        out.clear();
        if (!wraith::Process::plausible(gameState_)) return false;

        uintptr_t data = 0;
        int32_t count = 0;
        if (!pm_.readT(gameState_ + off_.playerArray, data) || !wraith::Process::plausible(data))
            return false;
        if (!pm_.readT(gameState_ + off_.playerArray + 8, count)) return false;
        if (count <= 0 || count > 200) return false;

        std::vector<uintptr_t> states(static_cast<size_t>(count));
        if (!pm_.read(data, states.data(), states.size() * sizeof(uintptr_t))) return false;

        const uintptr_t localState = wraith::Process::plausible(controller_)
            ? pm_.readOr<uintptr_t>(controller_ + off_.playerState, 0)
            : 0;
        // 1.7: world clock for the public visibility check (read once per list).
        const double worldSeconds = (off_.seconds != 0 && off_.lastRenderTime != 0)
            ? pm_.readOr<double>(world_ + off_.seconds, 0.0) : 0.0;
        // 1.11: spectator count of the local pawn, read once and attached to every player.
        int localSpectators = -1;
        if (off_.spectators != 0 && wraith::Process::plausible(localPawn_)) {
            const uintptr_t list = pm_.readOr<uintptr_t>(localPawn_ + off_.spectators, 0);
            if (wraith::Process::plausible(list)) {
                int32_t spectatorCount = 0;
                if (pm_.readT(list + off_.spectatorArray + 8, spectatorCount)
                    && spectatorCount >= 0 && spectatorCount <= 16)
                    localSpectators = spectatorCount;
            }
        }

        for (uintptr_t statePtr : states) {
            if (!wraith::Process::plausible(statePtr)) continue;

            Player p;
            p.state = statePtr;
            p.pawn = pm_.readOr<uintptr_t>(statePtr + off_.pawnPrivate, 0);
            if (!wraith::Process::plausible(p.pawn)) continue;

            p.self = (statePtr == localState) || (p.pawn == localPawn_);
            p.team = pm_.readOr<int32_t>(statePtr + off_.teamIndex, 0);
            // 1.7: bIsABot is a bitfield byte; mask it (default 0x08 for 44.x).
            const uint8_t botFlags = pm_.readOr<uint8_t>(statePtr + off_.bIsABot, 0);
            p.bot = (botFlags & static_cast<uint8_t>(off_.botMask)) != 0;
            p.dying = pm_.readOr<uint8_t>(statePtr + off_.bIsDying, 0) != 0;
            p.dbno = pm_.readOr<uint8_t>(statePtr + off_.bIsDBNO, 0) != 0;
            p.name = readName(statePtr);
            p.spectators = localSpectators;

            // 1.73: optional platform string, kill score and held weapon.
            if (off_.platform != 0) {
                const std::string plat = readFString(statePtr + off_.platform);
                if (!plat.empty()) {
                    p.platform = plat;
                    p.hasPlatform = true;
                }
            }
            if (off_.killScore != 0) {
                const int32_t ks = pm_.readOr<int32_t>(statePtr + off_.killScore, -1);
                if (ks >= 0 && ks <= 100000) {
                    p.kills = ks;
                    p.hasKills = true;
                }
            }
            if (off_.seasonLevel != 0) {
                const int32_t lv = pm_.readOr<int32_t>(statePtr + off_.seasonLevel, 0);
                if (lv > 0 && lv <= 100000) {
                    p.level = lv;
                    p.hasLevel = true;
                }
            }
            // 1.75: optional state flags on the pawn (bitfield masks from offsets).
            if (off_.bIsCrouched != 0) {
                const uint8_t flags = pm_.readOr<uint8_t>(p.pawn + off_.bIsCrouched, 0);
                p.crouched = (flags & static_cast<uint8_t>(off_.crouchedMask)) != 0;
            }
            if (off_.bIsSliding != 0) {
                const uint8_t flags = pm_.readOr<uint8_t>(p.pawn + off_.bIsSliding, 0);
                p.sliding = (flags & static_cast<uint8_t>(off_.slidingMask)) != 0;
            }
            if (off_.bIsSkydiving != 0)
                p.skydiving = pm_.readOr<uint8_t>(p.pawn + off_.bIsSkydiving, 0) != 0;
            if (off_.bIsParachuteOpen != 0)
                p.parachute = pm_.readOr<uint8_t>(p.pawn + off_.bIsParachuteOpen, 0) != 0;
            if (off_.currentVehicle != 0) {
                const uintptr_t vehicle = pm_.readOr<uintptr_t>(p.pawn + off_.currentVehicle, 0);
                p.driving = wraith::Process::plausible(vehicle) && vehicle != p.pawn;
            }
            if (off_.bIsInAnyStorm != 0) {
                const uint8_t flags = pm_.readOr<uint8_t>(p.pawn + off_.bIsInAnyStorm, 0);
                p.inStorm = (flags & static_cast<uint8_t>(off_.inStormMask)) != 0;
            }
            if (off_.bInGliderRedeploy != 0) {
                const uint8_t flags = pm_.readOr<uint8_t>(p.pawn + off_.bInGliderRedeploy, 0);
                p.redeploy = (flags & static_cast<uint8_t>(off_.redeployMask)) != 0;
            }
            if (off_.bIsUsingJetpack != 0) {
                const uint8_t flags = pm_.readOr<uint8_t>(p.pawn + off_.bIsUsingJetpack, 0);
                p.jetpack = (flags & static_cast<uint8_t>(off_.jetpackMask)) != 0;
            }
            if (off_.bIsTalking != 0)
                p.talking = pm_.readOr<uint8_t>(statePtr + off_.bIsTalking, 0) != 0;
            if (off_.bActiveBeingRebooted != 0)
                p.rebooting = pm_.readOr<uint8_t>(statePtr + off_.bActiveBeingRebooted, 0) != 0;

            uintptr_t weapon = 0;
            if (off_.weaponCurrent != 0 && (readWeapon || off_.bIsTargeting != 0)) {
                weapon = pm_.readOr<uintptr_t>(p.pawn + off_.weaponCurrent, 0);
                if (!wraith::Process::plausible(weapon)) weapon = 0;
            }
            if (readWeapon && weapon != 0) {
                if (off_.weaponData != 0 && off_.weaponItemName != 0) {
                    const uintptr_t weaponDataPtr = pm_.readOr<uintptr_t>(weapon + off_.weaponData, 0);
                    if (wraith::Process::plausible(weaponDataPtr)) {
                        const std::string wname = readFText(weaponDataPtr + off_.weaponItemName);
                        if (!wname.empty()) {
                            p.weapon = wname;
                            p.hasWeapon = true;
                        }
                    }
                }
                if (off_.weaponAmmo != 0) {
                    const int32_t ammo = pm_.readOr<int32_t>(weapon + off_.weaponAmmo, -1);
                    if (ammo >= 0 && ammo <= 100000) {
                        p.ammo = ammo;
                        p.hasAmmo = true;
                    }
                }
                if (off_.weaponReloading != 0) {
                    const uint8_t flags = pm_.readOr<uint8_t>(weapon + off_.weaponReloading, 0);
                    p.reloading = (flags & 1u) != 0;
                }
            }
            if (weapon != 0 && off_.bIsTargeting != 0) {
                const uint8_t flags = pm_.readOr<uint8_t>(weapon + off_.bIsTargeting, 0);
                p.targeting = (flags & static_cast<uint8_t>(off_.targetingMask)) != 0;
            }
            if (p.self && readWeapon && weapon != 0 && off_.weaponProjectileSpeed != 0) {
                const float speed = pm_.readOr<float>(weapon + off_.weaponProjectileSpeed, 0.f);
                if (std::isfinite(speed) && speed > 0.f && speed <= 1.0e7f) {
                    p.projectileSpeed = speed;
                    if (off_.weaponProjectileGravity != 0) {
                        const float gravity = pm_.readOr<float>(weapon + off_.weaponProjectileGravity, 0.f);
                        if (std::isfinite(gravity) && gravity >= 0.f && gravity <= 100.f)
                            p.projectileGravity = gravity;
                    }
                    p.hasProjectile = true;
                }
            }

            // 1.71: optional vitals on the PlayerState. Offsets default to 0,
            // so an old offsets.json does no extra reads and the bars stay off.
            if (off_.health != 0 && off_.maxHealth != 0) {
                const float hp = pm_.readOr<float>(statePtr + off_.health, 0.f);
                const float maxHp = pm_.readOr<float>(statePtr + off_.maxHealth, 0.f);
                if (std::isfinite(hp) && std::isfinite(maxHp) && maxHp > 0.f && maxHp <= 100000.f
                    && hp >= 0.f && hp <= 100000.f) {
                    p.health = hp;
                    p.maxHealth = maxHp;
                    p.hasHealth = true;
                }
            }
            if (off_.shield != 0 && off_.maxShield != 0) {
                const float sh = pm_.readOr<float>(statePtr + off_.shield, 0.f);
                const float maxSh = pm_.readOr<float>(statePtr + off_.maxShield, 0.f);
                if (std::isfinite(sh) && std::isfinite(maxSh) && maxSh > 0.f && maxSh <= 100000.f
                    && sh >= 0.f && sh <= 100000.f) {
                    p.shield = sh;
                    p.maxShield = maxSh;
                    p.hasShield = true;
                }
            }
            if (off_.overshield != 0 && off_.maxOvershield != 0) {
                const float os = pm_.readOr<float>(statePtr + off_.overshield, 0.f);
                const float maxOs = pm_.readOr<float>(statePtr + off_.maxOvershield, 0.f);
                if (std::isfinite(os) && std::isfinite(maxOs) && maxOs > 0.f && maxOs <= 100000.f
                    && os >= 0.f && os <= 100000.f) {
                    p.overshield = os;
                    p.maxOvershield = maxOs;
                    p.hasOvershield = true;
                }
            }

            readBones(p, worldSeconds);
            if (!p.hasHead && p.hasBone[kBonePelvis]) {
                p.head = p.bones[kBonePelvis];
                p.hasHead = true;
            }
            if (p.hasBone[kBonePelvis]) {
                p.root = p.bones[kBonePelvis];
                p.hasRoot = true;
            }
            if (!p.hasRoot) {
                const uintptr_t rootComp = pm_.readOr<uintptr_t>(p.pawn + off_.rootComponent, 0);
                if (wraith::Process::plausible(rootComp)) {
                    Vec3 location{};
                    if (pm_.readT(rootComp + off_.componentToWorld + 0x20, location) && plausibleVec(location)) {
                        p.root = location;
                        p.hasRoot = true;
                    }
                }
            }
            if (!p.hasRoot && !p.hasHead) continue;

            if (cam.valid) {
                const Vec3 origin = p.hasRoot ? p.root : p.head;
                p.distance = std::sqrt(dot(origin - cam.location, origin - cam.location)) / 100.0;
            }
            out.push_back(std::move(p));
        }
        return true;
    }

private:
    struct RotationData {
        double a = 0.0, b = 0.0, c = 0.0;
    };

    bool readRotation(uintptr_t rotPtr, RotationData& rot) const
    {
        if (off_.rotationLayout == "spread") {
            double a = 0.0, b = 0.0, c = 0.0;
            if (pm_.readT(rotPtr, a) && pm_.readT(rotPtr + off_.rotationB, b)
                && pm_.readT(rotPtr + off_.rotationC, c)
                && std::isfinite(a) && std::isfinite(b) && std::isfinite(c)
                && c >= -1.0001 && c <= 1.0001) {
                rot.a = a;
                rot.b = b;
                rot.c = c;
                return true;
            }
            // 1.7: fall back to the contiguous layout when the spread slots do
            // not hold a unit rotation (older builds or a layout change).
        }
        return pm_.readT(rotPtr, rot);
    }

    bool readActorLocation(uintptr_t actor, Vec3& loc) const
    {
        if (off_.actorLocation != 0 && pm_.readT(actor + off_.actorLocation, loc) && plausibleVec(loc))
            return true;
        if (off_.rootComponent != 0 && off_.componentToWorld != 0) {
            const uintptr_t root = pm_.readOr<uintptr_t>(actor + off_.rootComponent, 0);
            if (wraith::Process::plausible(root)
                && pm_.readT(root + off_.componentToWorld + 0x20, loc) && plausibleVec(loc))
                return true;
        }
        return false;
    }

    std::string readFName(uint32_t raw) const
    {
        if (off_.gnames == 0 || raw == 0) return {};
        const uint32_t index = fnameIndexFromRaw(raw, static_cast<uint32_t>(off_.fname.indexFallback));
        return readFNameByIndex(index, 0);
    }

    std::string readFNameByIndex(uint32_t index, int depth) const
    {
        if (index == 0 || depth > 2) return {};
        const uintptr_t pool = pm_.base() + off_.gnames;
        const uintptr_t chunk = index >> 16;
        const uintptr_t offset = index & 0xFFFFu;
        const uintptr_t block = pm_.readOr<uintptr_t>(pool + off_.fname.chunkOff + chunk * 8, 0);
        if (!wraith::Process::plausible(block)) return {};
        const uintptr_t entry = block + offset * off_.fname.entryStride;
        uint16_t hdr = 0;
        if (!pm_.readT(entry, hdr)) return {};
        if (fnameEntryNumbered(hdr, off_.fname)) {
            uint32_t baseId = 0, rawNum = 0;
            if (!pm_.readT(entry + off_.fname.numberedIdOff, baseId)) return {};
            if (!pm_.readT(entry + off_.fname.numberedNumOff, rawNum)) return {};
            const uint32_t num = fnameNumberFromRaw(rawNum);
            std::string base = readFNameByIndex(baseId, depth + 1);
            if (base.empty())
                base = readFNameByIndex(fnameIndexFromRaw(baseId, static_cast<uint32_t>(off_.fname.indexFallback)), depth + 1);
            if (base.empty()) return {};
            if (num > 0) base += "_" + std::to_string(num - 1);
            return base;
        }
        const uint32_t len = fnameEntryLen(hdr, off_.fname);
        const bool wide = fnameEntryWide(hdr, off_.fname);
        if (len == 0 || len > 1024) return {};
        const uint32_t bytes = wide ? len * 2u : len;
        std::vector<uint8_t> data(bytes);
        if (!pm_.read(entry + 2, data.data(), data.size())) return {};
        std::string out;
        if (!fnameDecodeChars(data.data(), len, wide, out)) return {};
        return out;
    }

    bool walkWorld()
    {
        engine_ = pm_.readOr<uintptr_t>(pm_.base() + off_.gEngine, 0);
        if (!wraith::Process::plausible(engine_)) {
            engine_ = 0;
            world_ = 0;
            gameState_ = 0;
            gameInstance_ = 0;
            localPlayer_ = 0;
            controller_ = 0;
            localPawn_ = 0;
            return false;
        }

        viewport_ = pm_.readOr<uintptr_t>(engine_ + off_.gameViewport, 0);
        uintptr_t world = 0;
        if (wraith::Process::plausible(viewport_))
            world = pm_.readOr<uintptr_t>(viewport_ + off_.viewportWorld, 0);
        // 1.7: no static UWORLD fallback. The static at base + core.UWORLD holds
        // encrypted ciphertext in 44.x; reading it as a pointer can only yield
        // garbage. The GEngine -> GameViewport -> World chain is the public way.

        if (!wraith::Process::plausible(world)) {
            world_ = 0;
            gameState_ = 0;
            gameInstance_ = 0;
            localPlayer_ = 0;
            controller_ = 0;
            localPawn_ = 0;
            return false;
        }
        world_ = world;

        gameState_ = pm_.readOr<uintptr_t>(world_ + off_.gameState, 0);
        gameInstance_ = pm_.readOr<uintptr_t>(world_ + off_.gameInstance, 0);
        localPlayer_ = 0;
        controller_ = 0;
        localPawn_ = 0;

        if (wraith::Process::plausible(gameInstance_)) {
            const uintptr_t listData = pm_.readOr<uintptr_t>(gameInstance_ + off_.localPlayers, 0);
            int32_t listCount = 0;
            if (wraith::Process::plausible(listData)
                && pm_.readT(gameInstance_ + off_.localPlayers + 8, listCount)
                && listCount > 0 && listCount <= 8) {
                localPlayer_ = pm_.readOr<uintptr_t>(listData, 0);
            }
        }
        if (wraith::Process::plausible(localPlayer_)) {
            controller_ = pm_.readOr<uintptr_t>(localPlayer_ + off_.playerController, 0);
            if (wraith::Process::plausible(controller_))
                localPawn_ = pm_.readOr<uintptr_t>(controller_ + off_.localPawn, 0);
        }
        return wraith::Process::plausible(world_);
    }

    // 1.73: plain FString (data ptr at +0, count at +8) for the platform field.
    std::string readFString(uintptr_t addr) const
    {
        uintptr_t data = 0;
        int32_t count = 0;
        if (!pm_.readT(addr, data) || !pm_.readT(addr + 8, count)) return {};
        if (!wraith::Process::plausible(data) || count <= 0 || count > 64) return {};
        std::vector<uint16_t> chars(static_cast<size_t>(count));
        if (!pm_.read(data, chars.data(), chars.size() * sizeof(uint16_t))) return {};
        const std::string out = utf16ToUtf8(chars, 64);
        return textLooksValid(out) ? out : std::string{};
    }

    // 1.73: FText (pointer to FTextData, then an FString). Stock UE5 keeps the
    // FString at +0x8; some builds place it at +0x28 or +0x30. Try each and
    // keep the first one that reads as clean text.
    std::string readFText(uintptr_t addr) const
    {
        uintptr_t data = 0;
        if (!pm_.readT(addr, data) || !wraith::Process::plausible(data)) return {};
        for (uintptr_t off : { uintptr_t(0x8), uintptr_t(0x20), uintptr_t(0x28), uintptr_t(0x30) }) {
            const std::string s = readFString(data + off);
            if (!s.empty()) return s;
        }
        return {};
    }

    // 1.11: reads a TArray<FString>-like item name (data ptr + count at +0x08).
    // 1.70: the string object keeps the text pointer at +0x8 and the length at
    // +0x10 (same layout as the player name); read the chars from the pointer.
    std::string readFStringName(uintptr_t holder) const
    {
        uintptr_t data = 0;
        int32_t count = 0;
        if (!pm_.readT(holder + 0x00, data) || !pm_.readT(holder + 0x08, count)) return {};
        if (!wraith::Process::plausible(data) || count <= 0 || count > 64) return {};
        const uintptr_t first = pm_.readOr<uintptr_t>(data, 0);
        if (!wraith::Process::plausible(first)) return {};
        const int32_t length = pm_.readOr<int32_t>(first + 0x10, 0);
        if (length <= 0 || length > 128) return {};
        const uintptr_t textPtr = pm_.readOr<uintptr_t>(first + 0x8, 0);
        if (!wraith::Process::plausible(textPtr)) return {};
        std::vector<uint16_t> chars(static_cast<size_t>(length));
        if (!pm_.read(textPtr, chars.data(), chars.size() * sizeof(uint16_t))) return {};
        std::string out;
        out.reserve(chars.size());
        for (uint16_t c : chars) {
            if (c >= 32 && c < 127) out.push_back(static_cast<char>(c));
            else if (c >= 0x80 && c <= 0x7FF) {
                out.push_back(static_cast<char>(0xC0 | (c >> 6)));
                out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            } else if (c > 0x7FF) {
                out.push_back(static_cast<char>(0xE0 | (c >> 12)));
                out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            }
        }
        return out;
    }

    std::string readName(uintptr_t statePtr) const
    {
        const uintptr_t namePtr = pm_.readOr<uintptr_t>(statePtr + off_.playerName, 0);
        if (!wraith::Process::plausible(namePtr)) return "AI";
        const int32_t length = pm_.readOr<int32_t>(namePtr + 0x10, 0);
        if (length <= 0 || length > 255) return "AI";
        const uintptr_t textPtr = pm_.readOr<uintptr_t>(namePtr + 0x8, 0);
        if (!wraith::Process::plausible(textPtr)) return "AI";
        std::vector<uint16_t> chars(static_cast<size_t>(length));
        if (!pm_.read(textPtr, chars.data(), chars.size() * sizeof(uint16_t))) return "AI";
        return decryptName(chars, length);
    }

    void readBones(Player& p, double worldSeconds) const
    {
        const uintptr_t meshPtr = pm_.readOr<uintptr_t>(p.pawn + off_.mesh, 0);
        if (!wraith::Process::plausible(meshPtr)) return;

        // 1.7: public 44.x visibility check first (UWorld.Seconds - mesh
        // LastRenderTime <= 0.06). Two candidate render-time offsets are read
        // (core.LastRenderTime and core.LastRenderTimeAlt) and the one that
        // looks like a real render timestamp wins. The older lastSubmit /
        // lastRender pair stays as a fallback for builds without these keys.
        if (off_.seconds != 0 && (off_.lastRenderTime != 0 || off_.lastRenderTimeAlt != 0)) {
            const float primary = off_.lastRenderTime != 0
                ? pm_.readOr<float>(meshPtr + off_.lastRenderTime, 0.f) : 0.f;
            const float alt = off_.lastRenderTimeAlt != 0
                ? pm_.readOr<float>(meshPtr + off_.lastRenderTimeAlt, 0.f) : 0.f;
            p.renderPrimary = primary;
            p.renderAlt = alt;
            p.visible = renderVisibleAt(worldSeconds, pickRenderTime(worldSeconds, primary, alt));
        } else if (off_.meshLastSubmit != 0 && off_.meshLastRender != 0) {
            const float lastSubmit = pm_.readOr<float>(meshPtr + off_.meshLastSubmit, 0.f);
            const float lastRender = pm_.readOr<float>(meshPtr + off_.meshLastRender, 0.f);
            p.visible = renderVisible(lastSubmit, lastRender);
        }

        // Bone array: 0x660 TArray in 44.10, with 0x670 as the documented
        // cache fallback when the primary pointer is null.
        uintptr_t boneData = 0;
        int32_t boneCount = 0;
        bool haveCount = false;
        if (off_.boneArray != 0)
            pm_.readT(meshPtr + off_.boneArray, boneData);
        if (wraith::Process::plausible(boneData)) {
            if (pm_.readT(meshPtr + off_.boneArray + 8, boneCount)) haveCount = true;
        } else if (off_.boneArrayCache != 0) {
            boneData = 0;
            if (pm_.readT(meshPtr + off_.boneArrayCache, boneData) && wraith::Process::plausible(boneData))
                haveCount = false; // cache pointer has no count header: use the fixed bone table
        }
        if (!wraith::Process::plausible(boneData)) return;
        if (haveCount && (boneCount <= 0 || boneCount > off_.boneCount + 64)) return;
        if (!haveCount) boneCount = off_.boneCount;

        // 1.7: compose component-space bones with the mesh ComponentToWorld
        // (mesh + core.ComponentToWorld). Falls back to raw translations when
        // the transform is unreadable for this mesh.
        RawTransform c2w{};
        bool compose = false;
        if (off_.componentToWorld != 0
            && pm_.readT(meshPtr + off_.componentToWorld, c2w) && transformValid(c2w)) {
            compose = true;
        }

        const int ids[kBoneSlots] = {
            off_.boneHead, off_.boneNeck, off_.boneSpine, off_.bonePelvis,
            off_.boneUpperArmL, off_.boneLowerArmL, off_.boneHandL,
            off_.boneUpperArmR, off_.boneLowerArmR, off_.boneHandR,
            off_.boneThighL, off_.boneCalfL, off_.boneFootL,
            off_.boneThighR, off_.boneCalfR, off_.boneFootR
        };
        for (int slot = 0; slot < kBoneSlots; ++slot) {
            const int id = ids[slot];
            if (id < 0 || id >= boneCount) continue;
            const uintptr_t address = boneData + static_cast<uintptr_t>(id) * off_.boneStride;
            RawTransform bone{};
            Vec3 location{};
            bool ok = false;
            if (compose && off_.boneTranslation == 0x20 && off_.boneStride == 0x60) {
                if (pm_.readT(address, bone)) {
                    location = transformPoint(c2w, bone.tx, bone.ty, bone.tz);
                    ok = plausibleVec(location);
                }
            } else {
                if (pm_.readT(address + off_.boneTranslation, location)) ok = plausibleVec(location);
            }
            if (ok) {
                p.bones[slot] = location;
                p.hasBone[slot] = true;
            }
        }
        if (p.hasBone[kBoneHead]) {
            p.head = p.bones[kBoneHead];
            p.hasHead = true;
        }
    }

    wraith::Process& pm_;
    Offsets off_;
    uintptr_t engine_ = 0;
    uintptr_t viewport_ = 0;
    uintptr_t world_ = 0;
    uintptr_t gameInstance_ = 0;
    uintptr_t localPlayer_ = 0;
    uintptr_t controller_ = 0;
    uintptr_t localPawn_ = 0;
    uintptr_t gameState_ = 0;
    mutable std::unordered_map<uintptr_t, std::string> classNameCache_;
};

} // namespace nf
