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
    putI32(r, kSpectatorList + oSpectatorArray + 8, 2);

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
    putPtr(r, kAltPawn + oMesh, b + kAltMesh);
    putPtr(r, kAltPawn + oRootComponent, b + kAltRoot);
    putTransform(r, kAltMesh + oComponentToWorld, 1000.0, 2400.0, 300.0);
    putTransform(r, kAltRoot + oComponentToWorld, 1000.0, 2400.0, 300.0);
    putF32(r, kAltMesh + oLastRenderTime, 0.0f);
    putF32(r, kAltMesh + oLastRenderTimeAlt, 9.99f);

    // Loot: one real item, one Default__ item and one actor with no location.
    putPtr(r, kLevel + oActors, b + kActorsArray);
    putI32(r, kLevel + oActors + 8, 3);
    putPtr(r, kActorsArray + 0, b + kLootActor);
    putPtr(r, kActorsArray + 8, b + kLootActorDefault);
    putPtr(r, kActorsArray + 16, b + kLootActorBad);
    putVec3(r, kLootActor + oActorLocation, { 1200.0, 2100.0, 320.0 });
    putPtr(r, kLootActor + oLootPickupDef, b + kLootDef);
    putI32(r, kLootActor + oRarityIndex, 4);
    putPtr(r, kLootDef, b + kLootFStringData);
    putI32(r, kLootDef + 8, 1);
    putPtr(r, kLootFStringData, b + kLootFString);
    putFString(r, b, kLootFString, kLootText, "Rifle");
    putVec3(r, kLootActorDefault + oActorLocation, { 1300.0, 2100.0, 320.0 });
    putPtr(r, kLootActorDefault + oLootPickupDef, b + kLootDefDefault);
    putPtr(r, kLootDefDefault, b + kLootFStringDataDefault);
    putI32(r, kLootDefDefault + 8, 1);
    putPtr(r, kLootFStringDataDefault, b + kLootFStringDefault);
    putFString(r, b, kLootFStringDefault, kLootTextDefault, "Default__Pickup");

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
    const uintptr_t engineRva = reinterpret_cast<uintptr_t>(&g_engineSlot) - base;
    const uintptr_t patternRva = reinterpret_cast<uintptr_t>(g_pattern) - base;
    unsigned patternSum = 0;
    for (unsigned char c : g_pattern) patternSum += c;

    char text[512]{};
    std::snprintf(text, sizeof(text),
        "pid=%lu\nbase=0x%llX\nregion=0x%llX\nengine_rva=0x%llX\npattern_rva=0x%llX\npattern_sum=%u\n",
        static_cast<unsigned long>(GetCurrentProcessId()),
        static_cast<unsigned long long>(base),
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(region)),
        static_cast<unsigned long long>(engineRva),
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
