#pragma once
// 1.70: process fixture for the integration test.
//
// The test copies nightfall-tests.exe to a temp folder as nightfall-fixture.exe
// and starts it with:
//   nightfall-fixture.exe --fixture <info-file> <stop-file>
// The fixture builds a small fake UE5 object graph in its own memory, writes
// the addresses to the info file and waits for the stop file. The test then
// attaches to the real process and reads the graph with the normal reader.
// No game, no overlay and no network are needed.

#include "sdk.hpp"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace fixture {

// ---- fake graph layout ------------------------------------------------------

constexpr uintptr_t kRegionSize = 1u << 20;

// Objects inside the region (all 0x1000 apart so every pointer is aligned).
constexpr uintptr_t kEngine = 0x01000;
constexpr uintptr_t kViewport = 0x02000;
constexpr uintptr_t kWorld = 0x03000;
constexpr uintptr_t kGameInstance = 0x04000;
constexpr uintptr_t kGameState = 0x05000;
constexpr uintptr_t kLocalPlayer = 0x06000;
constexpr uintptr_t kController = 0x07000;
constexpr uintptr_t kLocalPawn = 0x08000;
constexpr uintptr_t kLocalState = 0x09000;
constexpr uintptr_t kEnemyState = 0x0A000;
constexpr uintptr_t kEnemyPawn = 0x0B000;
constexpr uintptr_t kEnemyMesh = 0x0C000;
constexpr uintptr_t kEnemyRoot = 0x0D000;
constexpr uintptr_t kAltState = 0x0E000;
constexpr uintptr_t kAltPawn = 0x0F000;
constexpr uintptr_t kAltMesh = 0x10000;
constexpr uintptr_t kAltRoot = 0x11000;
constexpr uintptr_t kSelfMesh = 0x12000;
constexpr uintptr_t kSelfRoot = 0x13000;
constexpr uintptr_t kLevel = 0x14000;
constexpr uintptr_t kLootActor = 0x15000;
constexpr uintptr_t kLootActorDefault = 0x16000;
constexpr uintptr_t kLootActorBad = 0x17000;
constexpr uintptr_t kLootDef = 0x18000;
constexpr uintptr_t kLootDefDefault = 0x19000;
constexpr uintptr_t kLootFStringData = 0x1A000;
constexpr uintptr_t kLootFStringDataDefault = 0x1A100;
constexpr uintptr_t kLootFString = 0x1B000;
constexpr uintptr_t kLootFStringDefault = 0x1B100;
constexpr uintptr_t kLootText = 0x1C000;
constexpr uintptr_t kLootTextDefault = 0x1C100;
constexpr uintptr_t kLocalPlayersArray = 0x1D000;
constexpr uintptr_t kPlayerArray = 0x1E000;
constexpr uintptr_t kActorsArray = 0x1F000;
constexpr uintptr_t kSpectatorList = 0x20000;
constexpr uintptr_t kCameraLoc = 0x21000;
constexpr uintptr_t kCameraRot = 0x22000;
constexpr uintptr_t kSelfName = 0x23000;
constexpr uintptr_t kSelfNameText = 0x23100;
constexpr uintptr_t kEnemyName = 0x23200;
constexpr uintptr_t kEnemyNameText = 0x23300;
constexpr uintptr_t kAltName = 0x23400;
constexpr uintptr_t kAltNameText = 0x23500;
constexpr uintptr_t kSelfBones = 0x24000;
constexpr uintptr_t kEnemyBones = 0x28000;
constexpr uintptr_t kScratch = 0x2C000;
constexpr uintptr_t kMagic = 0x2D000;
// 1.73: platform text, kill score and held weapon chain.
constexpr uintptr_t kSelfPlatformText = 0x2E000;
constexpr uintptr_t kEnemyPlatformText = 0x2E100;
constexpr uintptr_t kWeapon = 0x2F000;
constexpr uintptr_t kWeaponData = 0x30000;
constexpr uintptr_t kWeaponTextData = 0x31000;
constexpr uintptr_t kWeaponText = 0x32000;
constexpr uintptr_t kEnemyWeapon = 0x33000;
constexpr uintptr_t kEnemyWeaponData = 0x34000;
constexpr uintptr_t kEnemyWeaponTextData = 0x35000;
constexpr uintptr_t kEnemyWeaponText = 0x36000;
// 1.74: game state component with a safe zone indicator.
constexpr uintptr_t kZoneComp = 0x37000;
constexpr uintptr_t kZoneIndicator = 0x38000;
constexpr uintptr_t kGameStateComponents = 0x39000;
// 1.76: vehicle actor for the driving flag.
constexpr uintptr_t kEnemyVehicle = 0x3A000;
// 1.77: FName pool, class objects, containers and spectator items.
constexpr uintptr_t kFNameBlock = 0x3C000;
constexpr uintptr_t kClassPickup = 0x3D000;
constexpr uintptr_t kClassPickupAthena = 0x3D100;
constexpr uintptr_t kClassChest = 0x3D200;
constexpr uintptr_t kClassAmmo = 0x3D300;
constexpr uintptr_t kClassContainer = 0x3D400;
constexpr uintptr_t kClassSupply = 0x3D500;
constexpr uintptr_t kClassVehicle = 0x3D600;
constexpr uintptr_t kClassPickupEffect = 0x3D700;
constexpr uintptr_t kClassChestNumbered = 0x3D800;
constexpr uintptr_t kChestActor = 0x3E000;
constexpr uintptr_t kChestSearchedActor = 0x3E100;
constexpr uintptr_t kAmmoActor = 0x3E200;
constexpr uintptr_t kSupplyActor = 0x3E300;
constexpr uintptr_t kVehicleActor = 0x3E400;
constexpr uintptr_t kChestNumberedActor = 0x3E500;
constexpr uintptr_t kPickupEffectActor = 0x3E600;
constexpr uintptr_t kChestTextData = 0x3E700;
constexpr uintptr_t kChestText = 0x3E800;
constexpr uintptr_t kAmmoTextData = 0x3E900;
constexpr uintptr_t kAmmoText = 0x3EA00;
constexpr uintptr_t kSpectatorItems = 0x3F000;
// 1.78: vending machine, campfire, nitro barrel and zipline actors.
constexpr uintptr_t kClassVending = 0x3D900;
constexpr uintptr_t kClassCampfire = 0x3DA00;
constexpr uintptr_t kClassNitro = 0x3DB00;
constexpr uintptr_t kClassZipline = 0x3DC00;
constexpr uintptr_t kVendingActor = 0x3F100;
constexpr uintptr_t kCampfireActor = 0x3F200;
constexpr uintptr_t kNitroActor = 0x3F300;
constexpr uintptr_t kZiplineActor = 0x3F400;

// Offsets used by the fake graph. They are small and spaced so no two fields
// of the same object overlap.
constexpr uintptr_t oGameViewport = 0x4C0;
constexpr uintptr_t oViewportWorld = 0x4C8;
constexpr uintptr_t oGameInstance = 0x4D0;
constexpr uintptr_t oGameState = 0x4D8;
constexpr uintptr_t oLocalPlayers = 0x4E0;
constexpr uintptr_t oPlayerController = 0x4F0;
constexpr uintptr_t oLocalPawn = 0x4F8;
constexpr uintptr_t oPlayerState = 0x500;
constexpr uintptr_t oPawnPrivate = 0x4B0;
constexpr uintptr_t oMesh = 0x488;
constexpr uintptr_t oTeamIndex = 0x490;
constexpr uintptr_t oPlayerName = 0x498;
constexpr uintptr_t oIsDying = 0x4A0;
constexpr uintptr_t oIsDBNO = 0x4A1;
constexpr uintptr_t oIsABot = 0x4A2;
constexpr uintptr_t oRootComponent = 0x480;
constexpr uintptr_t oComponentToWorld = 0x200;
constexpr uintptr_t oBoneArray = 0x300;
constexpr uintptr_t oLocationPointer = 0x400;
constexpr uintptr_t oRotationPointer = 0x408;
constexpr uintptr_t oFov = 0x410;
constexpr uintptr_t oSeconds = 0x418;
constexpr uintptr_t oLastRenderTime = 0x380;
constexpr uintptr_t oLastRenderTimeAlt = 0x384;
constexpr uintptr_t oPlayerArray = 0x420;
constexpr uintptr_t oPersistentLevel = 0x430;
constexpr uintptr_t oActors = 0x438;
constexpr uintptr_t oActorLocation = 0x450;
constexpr uintptr_t oLootPickupDef = 0x468;
constexpr uintptr_t oRarityIndex = 0x470;
constexpr uintptr_t oSpectators = 0x468;
constexpr uintptr_t oSpectatorArray = 0x48;
constexpr uintptr_t oHealth = 0x510;
constexpr uintptr_t oMaxHealth = 0x514;
constexpr uintptr_t oShield = 0x518;
constexpr uintptr_t oMaxShield = 0x51C;
constexpr uintptr_t oOvershield = 0x520;
constexpr uintptr_t oMaxOvershield = 0x524;
constexpr uintptr_t oPlatform = 0x528;
constexpr uintptr_t oKillScore = 0x538;
constexpr uintptr_t oSeasonLevel = 0x53C;
constexpr uintptr_t oWeaponCurrent = 0x540;
constexpr uintptr_t oWeaponData = 0x548;
constexpr uintptr_t oWeaponItemName = 0x550;
constexpr uintptr_t oWeaponAmmo = 0x558;
constexpr uintptr_t oWeaponReloading = 0x560;
constexpr uintptr_t oIsCrouched = 0x568;
constexpr uintptr_t oIsSliding = 0x570;
constexpr uintptr_t oIsSkydiving = 0x578;
constexpr uintptr_t oIsParachuteOpen = 0x579;
constexpr uintptr_t oIsTargeting = 0x580;
constexpr uintptr_t oIsInAnyStorm = 0x588;
constexpr uintptr_t oCurrentVehicle = 0x590;
constexpr uintptr_t oIsRedeploy = 0x598;
constexpr uintptr_t oIsJetpack = 0x599;
constexpr uintptr_t oLootSearchedFlags = 0x5A0;
constexpr uintptr_t oLootSearchText = 0x5B0;
constexpr uintptr_t oLootHighestRarity = 0x5C0;
constexpr uintptr_t oVehicleFlags = 0x5D0;
constexpr uintptr_t oWeaponProjectileSpeed = 0x5D8;
constexpr uintptr_t oWeaponProjectileGravity = 0x5DC;
constexpr uintptr_t oIsTalking = 0x5E0;
constexpr uintptr_t oIsRebooting = 0x5E1;
constexpr uintptr_t oUObjectClass = 0x20;
constexpr uintptr_t oUObjectName = 0x18;
constexpr uintptr_t oSpectatorItemSize = 0x18;
constexpr uintptr_t oSpectatorItemState = 0x10;
constexpr uintptr_t oZoneComponents = 0x258;
constexpr uintptr_t oZoneComponentsAlt = 0x268;
constexpr uintptr_t oZoneIndicator = 0x358;
constexpr uintptr_t oZoneRadius = 0x558;
constexpr uintptr_t oZoneNextRadius = 0x284;
constexpr uintptr_t oZoneNextNextRadius = 0x288;
constexpr uintptr_t oZoneNextCenter = 0x2A8;
constexpr uintptr_t oZoneNextNextCenter = 0x2C0;
constexpr uintptr_t oZoneCurrentPhase = 0x540;
constexpr uintptr_t oZonePhaseCount = 0x54C;
constexpr uintptr_t oZoneStartShrinkTime = 0x550;
constexpr uintptr_t oZoneFinishShrinkTime = 0x554;
constexpr uintptr_t oZonePaused = 0x2F6;
constexpr uintptr_t oZoneTimeRemainingPaused = 0x63C;
constexpr uintptr_t oRotationB = 0x20;
constexpr uintptr_t oRotationC = 0x1D0;

constexpr int kBoneStride = 0x60;
constexpr int kBoneCount = 135;
constexpr int kBoneTranslation = 0x20;

constexpr uint64_t kMagicValue = 0x4E4947485446414Cull; // "NIGHTFAL"

// The pattern lives in the fixture image and is found by findPattern().
inline const unsigned char g_pattern[16] = {
    0xDE, 0xAD, 0xBE, 0xEF, 0x13, 0x37, 0xC0, 0xDE,
    0x42, 0x5A, 0x99, 0x01, 0x7F, 0x3C, 0xA5, 0x5E
};
inline const char* const kPatternText = "DE AD BE EF 13 37 C0 DE 42 5A 99 01 7F 3C A5 5E";

// The fixture writes the fake UEngine pointer here. The test uses its RVA as
// core.gEngine, so the normal reader finds the graph from the module base.
inline uintptr_t g_engineSlot = 0;
inline alignas(16) uint8_t g_fnamePool[0x100]{};

// ---- helpers ----------------------------------------------------------------

inline std::vector<uint16_t> encryptName(const std::string& text)
{
    const int length = static_cast<int>(text.size());
    const int limit = length - 1;
    const int base = limit & 3;
    std::vector<uint16_t> out;
    out.reserve(text.size());
    for (int k = 0; k < length; ++k) {
        uint16_t c = static_cast<uint16_t>(static_cast<unsigned char>(text[static_cast<size_t>(k)]));
        if (k < limit) {
            const int i = base + 3 * (k + 1);
            c = static_cast<uint16_t>(c - (i & 7));
        }
        out.push_back(c);
    }
    return out;
}

inline void putU8(uint8_t* r, uintptr_t at, uint8_t v) { std::memcpy(r + at, &v, sizeof(v)); }
inline void putI32(uint8_t* r, uintptr_t at, int32_t v) { std::memcpy(r + at, &v, sizeof(v)); }
inline void putU64(uint8_t* r, uintptr_t at, uint64_t v) { std::memcpy(r + at, &v, sizeof(v)); }
inline void putF32(uint8_t* r, uintptr_t at, float v) { std::memcpy(r + at, &v, sizeof(v)); }
inline void putF64(uint8_t* r, uintptr_t at, double v) { std::memcpy(r + at, &v, sizeof(v)); }
inline void putPtr(uint8_t* r, uintptr_t at, uintptr_t v) { std::memcpy(r + at, &v, sizeof(v)); }
inline void putU16(uint8_t* r, uintptr_t at, uint16_t v) { std::memcpy(r + at, &v, sizeof(v)); }
inline void putU32(uint8_t* r, uintptr_t at, uint32_t v) { std::memcpy(r + at, &v, sizeof(v)); }

inline void putVec3(uint8_t* r, uintptr_t at, const nf::Vec3& v)
{
    putF64(r, at + 0, v.x);
    putF64(r, at + 8, v.y);
    putF64(r, at + 16, v.z);
}

inline void putTransform(uint8_t* r, uintptr_t at, double tx, double ty, double tz)
{
    nf::RawTransform t{};
    t.q[3] = 1.0;
    t.tx = tx;
    t.ty = ty;
    t.tz = tz;
    t.sx = t.sy = t.sz = 1.0;
    std::memcpy(r + at, &t, sizeof(t));
}

// 1.73: inline FString field (data pointer at +0, count at +8) with UTF-16 text.
inline void putInlineFString(uint8_t* r, uintptr_t base, uintptr_t field, uintptr_t text, const std::string& value)
{
    putPtr(r, field + 0, base + text);
    putI32(r, field + 8, static_cast<int32_t>(value.size()));
    for (size_t i = 0; i < value.size(); ++i)
        putU16(r, text + static_cast<uintptr_t>(i) * 2, static_cast<uint16_t>(value[i]));
}

inline void putFString(uint8_t* r, uintptr_t base, uintptr_t holder, uintptr_t text, const std::string& value)
{
    putPtr(r, holder + 0x8, base + text);
    putI32(r, holder + 0x10, static_cast<int32_t>(value.size()));
    for (size_t i = 0; i < value.size(); ++i)
        putU16(r, text + static_cast<uintptr_t>(i) * 2, static_cast<uint16_t>(value[i]));
}

inline void putEncryptedName(uint8_t* r, uintptr_t base, uintptr_t holder, uintptr_t text, const std::string& value)
{
    const std::vector<uint16_t> enc = encryptName(value);
    putPtr(r, holder + 0x8, base + text);
    putI32(r, holder + 0x10, static_cast<int32_t>(enc.size()));
    for (size_t i = 0; i < enc.size(); ++i)
        putU16(r, text + static_cast<uintptr_t>(i) * 2, enc[i]);
}

// 1.77: inverse of the FName transforms, for fixture entries.
inline uint32_t fnameEncodeIndex(uint32_t index)
{
    uint32_t v = index;
    v -= 1u;
    v *= 0x0078452Fu;
    v ^= 0xA3D73374u;
    v = nf::ror8(v);
    v ^= 0x8C1E2Du;
    v += 1u;
    return v;
}

inline uint32_t fnameEncodeNumber(uint32_t number)
{
    uint32_t v = number;
    v -= 1u;
    v *= 0x0078452Fu;
    v ^= 0x63FF6FCAu;
    v = nf::ror8(v);
    v ^= 0x8C1E2Du;
    v += 1u;
    return v;
}

inline std::vector<uint8_t> fnameEncodeChars(const std::string& text, bool wide = false)
{
    const uint32_t len = static_cast<uint32_t>(text.size());
    std::vector<uint8_t> raw;
    raw.reserve(wide ? len * 2 : len);
    for (char ch : text) {
        const uint8_t c = static_cast<uint8_t>(ch);
        raw.push_back(c);
        if (wide) raw.push_back(0);
    }
    const uint32_t n = static_cast<uint32_t>(raw.size());
    const uint32_t t0 = (len * 0x2164u) + 0x15AB9Du;
    uint32_t s = (t0 >> 13) ^ t0;
    uint8_t prev = static_cast<uint8_t>(s * 0xB7E15163u);
    std::vector<uint8_t> out(n);
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t t2 = (s * 0x2164u) + 0x15AB9Du;
        const uint32_t sNext = t2 ^ (t2 >> 13);
        const uint8_t x = static_cast<uint8_t>(raw[i] * 0x7Fu);
        const uint8_t rot = static_cast<uint8_t>(x ^ static_cast<uint8_t>(s));
        const uint8_t t1 = static_cast<uint8_t>((rot << 4) | (rot >> 4));
        const uint8_t c = static_cast<uint8_t>(prev + (t1 ^ 0x4Au));
        out[i] = c;
        prev = c;
        s = sNext;
    }
    return out;
}

inline void putFNameEntry(uint8_t* r, uintptr_t base, uint32_t index, const std::string& text, bool wide = false)
{
    (void)base;
    const uintptr_t at = kFNameBlock + static_cast<uintptr_t>(index) * 2;
    const uint32_t len = static_cast<uint32_t>(text.size());
    const uint32_t hdr = (((len ^ 0x5Fu) & 0x3FFu) << 0) | ((wide ? 1u : 0u) << 15);
    putU16(r, at, static_cast<uint16_t>(hdr));
    const std::vector<uint8_t> chars = fnameEncodeChars(text, wide);
    std::memcpy(r + at + 2, chars.data(), chars.size());
}

inline void putFNameNumberedEntry(uint8_t* r, uintptr_t base, uint32_t index, uint32_t baseId, uint32_t number)
{
    (void)base;
    const uintptr_t at = kFNameBlock + static_cast<uintptr_t>(index) * 2;
    const uint32_t hdr = (0x5Fu & 0x3FFu) << 0;
    putU16(r, at, static_cast<uint16_t>(hdr));
    putU32(r, at + 2, baseId);
    putU32(r, at + 6, fnameEncodeNumber(number));
}

inline void putBones(uint8_t* r, uintptr_t base)
{
    struct BoneDef { int id; double x, y, z; };
    const BoneDef defs[] = {
        { 68, 0.0, 0.0, 180.0 },   // head
        { 67, 0.0, 0.0, 160.0 },   // neck
        { 5, 0.0, 0.0, 120.0 },    // spine
        { 2, 0.0, 0.0, 0.0 },      // pelvis
        { 9, 20.0, 0.0, 140.0 },   // upperarm_l
        { 10, 35.0, 0.0, 115.0 },  // lowerarm_l
        { 11, 45.0, 0.0, 95.0 },   // hand_l
        { 38, -20.0, 0.0, 140.0 }, // upperarm_r
        { 39, -35.0, 0.0, 115.0 }, // lowerarm_r
        { 40, -45.0, 0.0, 95.0 },  // hand_r
        { 71, 12.0, 0.0, 0.0 },    // thigh_l
        { 72, 12.0, 0.0, -45.0 },  // calf_l
        { 75, 12.0, 0.0, -85.0 },  // foot_l
        { 78, -12.0, 0.0, 0.0 },   // thigh_r
        { 79, -12.0, 0.0, -45.0 }, // calf_r
        { 82, -12.0, 0.0, -85.0 }, // foot_r
    };
    for (const BoneDef& d : defs)
        putTransform(r, base + static_cast<uintptr_t>(d.id) * kBoneStride, d.x, d.y, d.z);
}

// Builds the fake UE5 graph in the region. Pointers are absolute addresses in
// the fixture process.
inline void buildGraph(uint8_t* r)
{
    const uintptr_t b = reinterpret_cast<uintptr_t>(r);

    // UEngine -> GameViewport -> UWorld
    putPtr(r, kEngine + oGameViewport, b + kViewport);
    putPtr(r, kViewport + oViewportWorld, b + kWorld);

    // UWorld -> GameInstance, GameState, camera, clock, level
    putPtr(r, kWorld + oGameInstance, b + kGameInstance);
    putPtr(r, kWorld + oGameState, b + kGameState);
    putPtr(r, kWorld + oLocationPointer, b + kCameraLoc);
    putPtr(r, kWorld + oRotationPointer, b + kCameraRot);
    putF64(r, kWorld + oSeconds, 10.0);
    putPtr(r, kWorld + oPersistentLevel, b + kLevel);

    // Camera: location (1000, 2000, 400), pitch 10, yaw 30, fov raw 1.0 -> 90.
    putVec3(r, kCameraLoc, { 1000.0, 2000.0, 400.0 });
    const double pitch = 10.0 * nf::kPi / 180.0;
    const double yaw = 30.0 * nf::kPi / 180.0;
    putF64(r, kCameraRot + 0x00, -std::sin(yaw) * std::cos(pitch));
    putF64(r, kCameraRot + oRotationB, std::cos(yaw) * std::cos(pitch));
    putF64(r, kCameraRot + oRotationC, std::sin(pitch));

    // GameInstance -> LocalPlayers[0] -> PlayerController -> LocalPawn
    putPtr(r, kGameInstance + oLocalPlayers, b + kLocalPlayersArray);
    putI32(r, kGameInstance + oLocalPlayers + 8, 1);
    putPtr(r, kLocalPlayersArray, b + kLocalPlayer);
    putPtr(r, kLocalPlayer + oPlayerController, b + kController);
    putPtr(r, kController + oLocalPawn, b + kLocalPawn);
    putPtr(r, kController + oPlayerState, b + kLocalState);
    putF32(r, kController + oFov, 1.0f);

    // GameState -> PlayerArray with 3 players.
    putPtr(r, kGameState + oPlayerArray, b + kPlayerArray);
    putI32(r, kGameState + oPlayerArray + 8, 3);
    putPtr(r, kPlayerArray + 0, b + kLocalState);
    putPtr(r, kPlayerArray + 8, b + kEnemyState);
    putPtr(r, kPlayerArray + 16, b + kAltState);

    // Local pawn spectator list: 2 spectators.
    putPtr(r, kLocalPawn + oSpectators, b + kSpectatorList);
    putI32(r, kLocalPawn + oSpectators + 8, 1);
    putPtr(r, kSpectatorList + oSpectatorArray, b + kSpectatorItems);
    putI32(r, kSpectatorList + oSpectatorArray + 8, 2);
    putPtr(r, kSpectatorItems + 0 * oSpectatorItemSize + oSpectatorItemState, b + kEnemyState);
    putPtr(r, kSpectatorItems + 1 * oSpectatorItemSize + oSpectatorItemState, b + kAltState);

    // Self player: team 1, name "Me", visible, bones at (1000, 2000, 300).
    putPtr(r, kLocalState + oPawnPrivate, b + kLocalPawn);
    putI32(r, kLocalState + oTeamIndex, 1);
    putPtr(r, kLocalState + oPlayerName, b + kSelfName);
    putEncryptedName(r, b, kSelfName, kSelfNameText, "Me");
    putF32(r, kLocalState + oHealth, 100.f);
    putF32(r, kLocalState + oMaxHealth, 100.f);
    putF32(r, kLocalState + oShield, 50.f);
    putF32(r, kLocalState + oMaxShield, 100.f);
    putF32(r, kLocalState + oOvershield, 25.f);
    putF32(r, kLocalState + oMaxOvershield, 50.f);
    // 1.73: platform, kill score and held weapon on the self player.
    putInlineFString(r, b, kLocalState + oPlatform, kSelfPlatformText, "Windows");
    putI32(r, kLocalState + oKillScore, 7);
    putI32(r, kLocalState + oSeasonLevel, 42); // 1.76: season level
    putPtr(r, kLocalPawn + oWeaponCurrent, b + kWeapon);
    putPtr(r, kWeapon + oWeaponData, b + kWeaponData);
    putPtr(r, kWeaponData + oWeaponItemName, b + kWeaponTextData);
    putInlineFString(r, b, kWeaponTextData + 0x8, kWeaponText, "Assault_Rifle");
    putI32(r, kWeapon + oWeaponAmmo, 24);
    putU8(r, kWeapon + oWeaponReloading, 0);
    putF32(r, kWeapon + oWeaponProjectileSpeed, 60000.f); // 1.78: projectile lead
    putF32(r, kWeapon + oWeaponProjectileGravity, 3.5f);
    putPtr(r, kLocalPawn + oMesh, b + kSelfMesh);
    putPtr(r, kLocalPawn + oRootComponent, b + kSelfRoot);
    putTransform(r, kSelfMesh + oComponentToWorld, 1000.0, 2000.0, 300.0);
    putPtr(r, kSelfMesh + oBoneArray, b + kSelfBones);
    putI32(r, kSelfMesh + oBoneArray + 8, kBoneCount);
    putF32(r, kSelfMesh + oLastRenderTime, 9.98f);
    putBones(r, kSelfBones);

    // Enemy player: team 2, bot, knocked, hidden, bones at (1500, 2000, 300).
    putPtr(r, kEnemyState + oPawnPrivate, b + kEnemyPawn);
    putI32(r, kEnemyState + oTeamIndex, 2);
    putU8(r, kEnemyState + oIsDBNO, 1);
    putU8(r, kEnemyState + oIsABot, 0x08);
    putPtr(r, kEnemyState + oPlayerName, b + kEnemyName);
    putEncryptedName(r, b, kEnemyName, kEnemyNameText, "Enemy 42");
    putF32(r, kEnemyState + oHealth, 35.f);
    putF32(r, kEnemyState + oMaxHealth, 100.f);
    putF32(r, kEnemyState + oShield, 0.f);
    putF32(r, kEnemyState + oMaxShield, 100.f);
    putF32(r, kEnemyState + oOvershield, 0.f);
    putF32(r, kEnemyState + oMaxOvershield, 50.f);
    // 1.73: platform, kill score and held weapon on the enemy player.
    putInlineFString(r, b, kEnemyState + oPlatform, kEnemyPlatformText, "PS5");
    putI32(r, kEnemyState + oKillScore, 3);
    putI32(r, kEnemyState + oSeasonLevel, 7); // 1.76: season level
    putPtr(r, kEnemyPawn + oWeaponCurrent, b + kEnemyWeapon);
    putPtr(r, kEnemyWeapon + oWeaponData, b + kEnemyWeaponData);
    putPtr(r, kEnemyWeaponData + oWeaponItemName, b + kEnemyWeaponTextData);
    putInlineFString(r, b, kEnemyWeaponTextData + 0x8, kEnemyWeaponText, "Pump_Shotgun");
    putI32(r, kEnemyWeapon + oWeaponAmmo, 5);
    putU8(r, kEnemyWeapon + oWeaponReloading, 1);
    // 1.75: state flags on the enemy pawn and weapon.
    putU8(r, kEnemyPawn + oIsCrouched, 0x02);
    putU8(r, kEnemyPawn + oIsSliding, 0x40);
    putU8(r, kEnemyPawn + oIsSkydiving, 1);
    putU8(r, kEnemyPawn + oIsParachuteOpen, 1);
    putU8(r, kEnemyWeapon + oIsTargeting, 0x40);
    // 1.76: driving and storm flags on the enemy pawn.
    putU8(r, kEnemyPawn + oIsInAnyStorm, 0x01);
    putPtr(r, kEnemyPawn + oCurrentVehicle, b + kEnemyVehicle);
    // 1.77: redeploy and jetpack flags.
    putU8(r, kEnemyPawn + oIsRedeploy, 0x04);
    putU8(r, kEnemyPawn + oIsJetpack, 0x40);
    putU8(r, kEnemyState + oIsTalking, 1); // 1.78: talking flag
    putPtr(r, kEnemyPawn + oMesh, b + kEnemyMesh);
    putPtr(r, kEnemyPawn + oRootComponent, b + kEnemyRoot);
    putTransform(r, kEnemyMesh + oComponentToWorld, 1500.0, 2000.0, 300.0);
    putPtr(r, kEnemyMesh + oBoneArray, b + kEnemyBones);
    putI32(r, kEnemyMesh + oBoneArray + 8, kBoneCount);
    putF32(r, kEnemyMesh + oLastRenderTime, 8.0f);
    putBones(r, kEnemyBones);

    // Alt player: dying, no bones, root component fallback, visible through
    // the alternate render time offset.
    putPtr(r, kAltState + oPawnPrivate, b + kAltPawn);
    putI32(r, kAltState + oTeamIndex, 2);
    putU8(r, kAltState + oIsDying, 1);
    putPtr(r, kAltState + oPlayerName, b + kAltName);
    putEncryptedName(r, b, kAltName, kAltNameText, "Alt");
    putF32(r, kAltState + oHealth, 75.f);
    putF32(r, kAltState + oMaxHealth, 100.f);
    putF32(r, kAltState + oShield, 25.f);
    putF32(r, kAltState + oMaxShield, 50.f);
    // 1.73: invalid kill score and no weapon on the alt player.
    putI32(r, kAltState + oKillScore, -1);
    putI32(r, kAltState + oSeasonLevel, -5); // 1.76: invalid level is ignored
    putU8(r, kAltState + oIsRebooting, 1); // 1.78: reboot flag
    putPtr(r, kAltPawn + oMesh, b + kAltMesh);
    putPtr(r, kAltPawn + oRootComponent, b + kAltRoot);
    putTransform(r, kAltMesh + oComponentToWorld, 1000.0, 2400.0, 300.0);
    putTransform(r, kAltRoot + oComponentToWorld, 1000.0, 2400.0, 300.0);
    putF32(r, kAltMesh + oLastRenderTime, 0.0f);
    putF32(r, kAltMesh + oLastRenderTimeAlt, 9.99f);

    // 1.77: FName pool entries and class objects.
    putFNameEntry(r, b, 0x100, "FortPickup");
    putFNameEntry(r, b, 0x120, "FortPickupAthena");
    putFNameEntry(r, b, 0x140, "Tiered_Chest");
    putFNameEntry(r, b, 0x160, "Tiered_Ammo");
    putFNameEntry(r, b, 0x180, "BuildingContainer");
    putFNameEntry(r, b, 0x1A0, "FortAthenaSupplyDrop", true);
    putFNameEntry(r, b, 0x1C0, "Valet_BasicCar_C");
    putFNameEntry(r, b, 0x1E0, "FortPickupEffect");
    putFNameEntry(r, b, 0x200, "FortPlayerPawnAthena");
    putFNameNumberedEntry(r, b, 0x220, 0x140, 2);
    putFNameEntry(r, b, 0x240, "VendingMachine"); // 1.78
    putFNameEntry(r, b, 0x260, "CampFire");
    putFNameEntry(r, b, 0x280, "NitroBarrel");
    putFNameEntry(r, b, 0x2A0, "AscenderZipline");
    putU32(r, kClassPickup + oUObjectName, fnameEncodeIndex(0x100));
    putU32(r, kClassPickupAthena + oUObjectName, fnameEncodeIndex(0x120));
    putU32(r, kClassChest + oUObjectName, fnameEncodeIndex(0x140));
    putU32(r, kClassAmmo + oUObjectName, fnameEncodeIndex(0x160));
    putU32(r, kClassContainer + oUObjectName, fnameEncodeIndex(0x180));
    putU32(r, kClassSupply + oUObjectName, fnameEncodeIndex(0x1A0));
    putU32(r, kClassVehicle + oUObjectName, fnameEncodeIndex(0x1C0));
    putU32(r, kClassPickupEffect + oUObjectName, fnameEncodeIndex(0x1E0));
    putU32(r, kClassChestNumbered + oUObjectName, fnameEncodeIndex(0x220));
    putU32(r, kClassVending + oUObjectName, fnameEncodeIndex(0x240)); // 1.78
    putU32(r, kClassCampfire + oUObjectName, fnameEncodeIndex(0x260));
    putU32(r, kClassNitro + oUObjectName, fnameEncodeIndex(0x280));
    putU32(r, kClassZipline + oUObjectName, fnameEncodeIndex(0x2A0));

    // Loot: one real item, one Default__ item and one actor with no location.
    putPtr(r, kLevel + oActors, b + kActorsArray);
    putI32(r, kLevel + oActors + 8, 14);
    putPtr(r, kActorsArray + 0, b + kLootActor);
    putPtr(r, kActorsArray + 8, b + kLootActorDefault);
    putPtr(r, kActorsArray + 16, b + kLootActorBad);
    putPtr(r, kActorsArray + 24, b + kChestActor);
    putPtr(r, kActorsArray + 32, b + kChestSearchedActor);
    putPtr(r, kActorsArray + 40, b + kAmmoActor);
    putPtr(r, kActorsArray + 48, b + kSupplyActor);
    putPtr(r, kActorsArray + 56, b + kVehicleActor);
    putPtr(r, kActorsArray + 64, b + kChestNumberedActor);
    putPtr(r, kActorsArray + 72, b + kPickupEffectActor);
    putPtr(r, kActorsArray + 80, b + kVendingActor); // 1.78
    putPtr(r, kActorsArray + 88, b + kCampfireActor);
    putPtr(r, kActorsArray + 96, b + kNitroActor);
    putPtr(r, kActorsArray + 104, b + kZiplineActor);
    putVec3(r, kLootActor + oActorLocation, { 1200.0, 2100.0, 320.0 });
    putPtr(r, kLootActor + oUObjectClass, b + kClassPickupAthena);
    putPtr(r, kLootActor + oLootPickupDef, b + kLootDef);
    putI32(r, kLootActor + oRarityIndex, 4);
    putPtr(r, kLootDef, b + kLootFStringData);
    putI32(r, kLootDef + 8, 1);
    putPtr(r, kLootFStringData, b + kLootFString);
    putFString(r, b, kLootFString, kLootText, "Rifle");
    putVec3(r, kLootActorDefault + oActorLocation, { 1300.0, 2100.0, 320.0 });
    putPtr(r, kLootActorDefault + oUObjectClass, b + kClassPickup);
    putPtr(r, kLootActorDefault + oLootPickupDef, b + kLootDefDefault);
    putPtr(r, kLootDefDefault, b + kLootFStringDataDefault);
    putI32(r, kLootDefDefault + 8, 1);
    putPtr(r, kLootFStringDataDefault, b + kLootFStringDefault);
    putFString(r, b, kLootFStringDefault, kLootTextDefault, "Default__Pickup");
    putPtr(r, kLootActorBad + oUObjectClass, b + kClassPickup);

    // 1.77: containers, supply drop, vehicle and a searched chest.
    putVec3(r, kChestActor + oActorLocation, { 1400.0, 2100.0, 320.0 });
    putPtr(r, kChestActor + oUObjectClass, b + kClassChest);
    putU8(r, kChestActor + oLootSearchedFlags, 0);
    putPtr(r, kChestActor + oLootSearchText, b + kChestTextData);
    putI32(r, kChestActor + oLootHighestRarity, 4);
    putInlineFString(r, b, kChestTextData + 0x20, kChestText, "Chest");
    putVec3(r, kChestSearchedActor + oActorLocation, { 1500.0, 2100.0, 320.0 });
    putPtr(r, kChestSearchedActor + oUObjectClass, b + kClassChest);
    putU8(r, kChestSearchedActor + oLootSearchedFlags, 0x10);
    putPtr(r, kChestSearchedActor + oLootSearchText, b + kChestTextData);
    putVec3(r, kAmmoActor + oActorLocation, { 1600.0, 2100.0, 320.0 });
    putPtr(r, kAmmoActor + oUObjectClass, b + kClassAmmo);
    putU8(r, kAmmoActor + oLootSearchedFlags, 0);
    putPtr(r, kAmmoActor + oLootSearchText, b + kAmmoTextData);
    putInlineFString(r, b, kAmmoTextData + 0x20, kAmmoText, "Ammo Box");
    putVec3(r, kSupplyActor + oActorLocation, { 1700.0, 2100.0, 320.0 });
    putPtr(r, kSupplyActor + oUObjectClass, b + kClassSupply);
    putVec3(r, kVehicleActor + oActorLocation, { 1800.0, 2100.0, 320.0 });
    putPtr(r, kVehicleActor + oUObjectClass, b + kClassVehicle);
    putU8(r, kVehicleActor + oVehicleFlags, 0x40); // 1.78: driver inside
    putVec3(r, kVendingActor + oActorLocation, { 2100.0, 2100.0, 320.0 });
    putPtr(r, kVendingActor + oUObjectClass, b + kClassVending);
    putVec3(r, kCampfireActor + oActorLocation, { 2200.0, 2100.0, 320.0 });
    putPtr(r, kCampfireActor + oUObjectClass, b + kClassCampfire);
    putVec3(r, kNitroActor + oActorLocation, { 2300.0, 2100.0, 320.0 });
    putPtr(r, kNitroActor + oUObjectClass, b + kClassNitro);
    putVec3(r, kZiplineActor + oActorLocation, { 2400.0, 2100.0, 320.0 });
    putPtr(r, kZiplineActor + oUObjectClass, b + kClassZipline);
    putVec3(r, kChestNumberedActor + oActorLocation, { 1900.0, 2100.0, 320.0 });
    putPtr(r, kChestNumberedActor + oUObjectClass, b + kClassChestNumbered);
    putU8(r, kChestNumberedActor + oLootSearchedFlags, 0);
    putI32(r, kChestNumberedActor + oLootHighestRarity, 2);
    putVec3(r, kPickupEffectActor + oActorLocation, { 2000.0, 2100.0, 320.0 });
    putPtr(r, kPickupEffectActor + oUObjectClass, b + kClassPickupEffect);

    // 1.74: game state component array with a safe zone indicator.
    putPtr(r, kGameState + oZoneComponents, b + kGameStateComponents);
    putI32(r, kGameState + oZoneComponents + 8, 1);
    putPtr(r, kGameStateComponents, b + kZoneComp);
    putPtr(r, kZoneComp + oZoneIndicator, b + kZoneIndicator);
    putF32(r, kZoneIndicator + oZoneRadius, 6000.f);
    putF32(r, kZoneIndicator + oZoneNextRadius, 3000.f);
    putF32(r, kZoneIndicator + oZoneNextNextRadius, 3000.f);
    putVec3(r, kZoneIndicator + oZoneNextCenter, { 2000.0, 1000.0, 0.0 });
    putVec3(r, kZoneIndicator + oZoneNextNextCenter, { 3000.0, 1500.0, 0.0 });
    putI32(r, kZoneIndicator + oZoneCurrentPhase, 2);
    putI32(r, kZoneIndicator + oZonePhaseCount, 12);
    putF32(r, kZoneIndicator + oZoneStartShrinkTime, 100.f);
    putF32(r, kZoneIndicator + oZoneFinishShrinkTime, 160.f);
    putU8(r, kZoneIndicator + oZonePaused, 0);
    putF32(r, kZoneIndicator + oZoneTimeRemainingPaused, 0.f);

    putU64(r, kMagic, kMagicValue);
}

inline std::wstring wide(const std::string& text)
{
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if (n <= 1) return {};
    std::vector<wchar_t> buf(static_cast<size_t>(n));
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, buf.data(), n);
    return std::wstring(buf.data());
}

// Fixture process entry point. Returns 0 after the stop file appears.
inline int runFixture(const char* infoPath, const char* stopPath)
{
    const std::wstring infoW = wide(infoPath);
    const std::wstring stopW = wide(stopPath);
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    uint8_t* region = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, kRegionSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!region) return 1;

    buildGraph(region);
    g_engineSlot = reinterpret_cast<uintptr_t>(region + kEngine);
    putPtr(g_fnamePool, 0x10, reinterpret_cast<uintptr_t>(region + kFNameBlock));
    const uintptr_t engineRva = reinterpret_cast<uintptr_t>(&g_engineSlot) - base;
    const uintptr_t fnameRva = reinterpret_cast<uintptr_t>(g_fnamePool) - base;
    const uintptr_t patternRva = reinterpret_cast<uintptr_t>(g_pattern) - base;
    unsigned patternSum = 0;
    for (unsigned char c : g_pattern) patternSum += c;

    char text[512]{};
    std::snprintf(text, sizeof(text),
        "pid=%lu\nbase=0x%llX\nregion=0x%llX\nengine_rva=0x%llX\nfname_rva=0x%llX\npattern_rva=0x%llX\npattern_sum=%u\n",
        static_cast<unsigned long>(GetCurrentProcessId()),
        static_cast<unsigned long long>(base),
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(region)),
        static_cast<unsigned long long>(engineRva),
        static_cast<unsigned long long>(fnameRva),
        static_cast<unsigned long long>(patternRva),
        patternSum);

    const std::wstring tmp = infoW + L".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
    }
    MoveFileExW(tmp.c_str(), infoW.c_str(), MOVEFILE_REPLACE_EXISTING);

    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 60000) {
        if (GetFileAttributesW(stopW.c_str()) != INVALID_FILE_ATTRIBUTES) break;
        Sleep(20);
    }

    uint64_t scratch = 0;
    std::memcpy(&scratch, region + kScratch, sizeof(scratch));
    char result[64]{};
    std::snprintf(result, sizeof(result), "scratch=%016llX\n", static_cast<unsigned long long>(scratch));
    {
        std::ofstream out(infoW + L".result", std::ios::binary | std::ios::trunc);
        out << result;
    }

    VirtualFree(region, 0, MEM_RELEASE);
    return 0;
}

} // namespace fixture
