#pragma once

#include "memory.hpp"
#include "sdk.hpp"

#include <nlohmann/json.hpp>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace app {

extern std::atomic<bool> gStop;
extern std::atomic<int> gScreenWidth;
extern std::atomic<int> gScreenHeight;
extern std::atomic<bool> gMenuOpen;
extern std::atomic<bool> gPanic; // true while the panic key has everything hidden
extern std::atomic<unsigned long> gGamePid; // 1.4: pid of the attached game, for the foreground gate
extern std::atomic<int> gMenuPageOverride; // 1.7: dev/preview page override (-1 = normal nav)

// 1.78: per-weapon aim profile (rifle, shotgun, SMG, pistol, sniper, other).
struct AimProfile {
    std::atomic<float> fov{ 140.f };
    std::atomic<float> smooth{ 8.f };
    std::atomic<int> hitbox{ 0 };
};

struct Settings {
    std::atomic<int> menuKey{ VK_INSERT };
    std::atomic<int> aimKey{ VK_RBUTTON };
    std::atomic<int> aimKey2{ 0 }; // 1.79: secondary aim key (0 = none)
    std::atomic<int> aimKey2Hitbox{ 0 }; // 1.86: 0 same as main, 1..5 hitbox + 1
    std::atomic<int> triggerKey{ VK_XBUTTON2 };
    std::atomic<bool> esp{ true };
    std::atomic<bool> box{ true };
    std::atomic<bool> snaplines{ false };
    std::atomic<bool> names{ true };
    std::atomic<bool> distance{ true };
    std::atomic<int> distanceUnit{ 0 }; // 1.86: 0 metres, 1 feet
    std::atomic<bool> skeleton{ true };
    std::atomic<bool> teamCheck{ true };
    std::atomic<bool> showBots{ false };
    std::atomic<bool> showDbno{ true };
    std::atomic<bool> aimbot{ false };
    std::atomic<bool> triggerbot{ false };
    std::atomic<float> aimFov{ 140.f };
    std::atomic<float> aimSmooth{ 8.f };
    std::atomic<float> maxDistance{ 400.f };
    std::atomic<float> triggerRadius{ 4.f };
    std::atomic<int> triggerDelay{ 120 };
    std::atomic<int> triggerCooldownMs{ 60 }; // 1.86: min ms between trigger shots
    std::atomic<int> triggerBurst{ 1 }; // 1.89: shots per crosshair entry in tap mode (1-5)
    std::atomic<bool> triggerNoReload{ true }; // 1.89: skip firing while the held weapon is reloading
    std::atomic<int> boxStyle{ 0 }; // 1.4: 0 full, 1 corners, 2 filled
    std::atomic<bool> badges{ true }; // 1.4: BOT / KNOCKED badges above the box
    std::atomic<bool> visibleOnly{ false }; // 1.5: only draw/aim at players the visibility heuristic says are on screen
    std::atomic<bool> radar{ true };
    std::atomic<bool> radarCone{ true };
    std::atomic<int> radarConeLength{ 100 }; // 1.86: view cone length percent (25-100)
    std::atomic<bool> radarRings{ true }; // 1.86: inner range rings
    std::atomic<bool> radarBorderOnly{ false }; // 1.86: skip radar backdrop fill
    std::atomic<bool> smartRadar{ true }; // 1.8: dim radar blips for players outside the camera view
    std::atomic<float> radarSize{ 170.f };
    std::atomic<float> radarRange{ 150.f };
    std::atomic<bool> fovCircle{ true };
    std::atomic<bool> fovArrows{ true }; // 1.9: directional arrows on the FOV circle for off-screen players
    std::atomic<bool> hud{ true };
    // humanization / legit
    std::atomic<bool> humanize{ true };          // humanized aim curve + jitter + reaction
    std::atomic<float> humanizeJitter{ 0.45f };  // max random offset per step, pixels
    std::atomic<int> humanizeCurve{ 1 };         // 0 linear, 1 ease-out, 2 ease-in-out
    std::atomic<int> aimReactionMs{ 110 };       // delay before aim starts on a new target
    std::atomic<int> aimSwitchDelayMs{ 0 };      // 1.88: extra pause before aim moves to a different target
    std::atomic<int> aimHitbox{ 0 };             // 0 head, 1 neck, 2 chest, 3 pelvis, 4 closest bone
    std::atomic<bool> aimPrediction{ true };     // lead moving targets
    std::atomic<int> aimLeadPct{ 100 };          // 1.90: prediction and projectile lead strength percent (0-200)
    std::atomic<float> aimSticky{ 120.f };       // px bonus to stay on the current target
    // 1.79: aim deadzone, max step speed and filled FOV circle.
    std::atomic<float> aimDeadzone{ 0.f };       // px around crosshair where aim does not move
    std::atomic<bool> deadzoneCircle{ false };   // draw the deadzone ring
    std::atomic<float> aimMaxSpeed{ 60.f };      // max aim movement per tick in px
    std::atomic<bool> fovFill{ false };          // faint fill inside the FOV circle
    // 1.78: per-weapon aim profiles and projectile lead.
    std::atomic<bool> aimWeaponProfiles{ false };
    std::atomic<bool> aimProjectile{ false };
    AimProfile aimProfiles[6];
    std::atomic<bool> triggerScopedOnly{ false };
    std::atomic<bool> triggerHeadOnly{ false };
    std::atomic<bool> triggerNeverWhileLmb{ true };
    std::atomic<bool> triggerShotgunOnly{ false }; // 1.79: fire only with a shotgun
    std::atomic<float> triggerMaxDistance{ 0.f };  // 1.79: 0 = use aim max distance
    std::atomic<bool> triggerHumanize{ true };   // jitter the click timing
    std::atomic<int> triggerHoldMs{ 45 };        // how long the click is held
    std::atomic<int> panicKey{ VK_END };         // hide overlay + stop aim, press again to restore
    std::atomic<int> panicDisableKey{ VK_F12 };  // 1.24: one press kills aimbot + triggerbot + ESP and flashes the status bar
    std::atomic<bool> aimToggle{ false };        // aim key latches aim on/off instead of holding
    std::atomic<bool> triggerRequireAim{ false }; // triggerbot only fires while aim is active
    std::atomic<bool> headDot{ false };          // small dot on the target head
    std::atomic<int> headShape{ 0 };        // 1.83: 0 dot, 1 circle, 2 cross, 3 box
    std::atomic<float> headSize{ 3.4f };    // 1.83: head marker size px
    std::atomic<int> espToggleKey{ VK_INSERT };  // toggle ESP without opening the menu
    std::atomic<int> aimBotToggleKey{ VK_DELETE }; // toggle aimbot without opening the menu
    // 1.7: check the public offsets dump in the background at startup and pull
    // it automatically when Fortnite patched (never writes when already current).
    std::atomic<bool> autoUpdateOffsets{ true };
    // 1.68: check GitHub for a new nightfall release, download, verify and
    // restart on its own. On by default.
    std::atomic<bool> autoUpdate{ true };
    // 1.11: spectators list, world loot ESP, distance/name filters, team color.
    std::atomic<bool> spectators{ true };
    std::atomic<bool> lootEsp{ false };
    std::atomic<float> minDistance{ 0.f };
    std::atomic<char> nameFilter[32]{};
    std::atomic<bool> teamColors{ true };
    std::atomic<bool> rgbAccent{ true }; // 1.14: accent hue cycles through the menu (1.23: on by default)
    std::atomic<bool> autoPlay{ true }; // 1.23: full auto - re-attach to the game and keep aimbot + triggerbot + ESP on
    std::atomic<bool> targetHud{ true }; // 1.15: locked target name + distance chip
    std::atomic<bool> zeroDecrypt{ false }; // 1.16: neutral placeholder for unresolved (blank) names, no decrypt in render
    std::atomic<int> themeId{ 0 }; // 1.18: UI theme id (0 Aurora, 1 Midnight, 2 Neon, 3 Glass, 4 Ember)
    std::atomic<bool> nullAimFallback{ true }; // 1.16: soft fallback when the aim target is lost
    std::atomic<bool> radarPulse{ true }; // 1.17: pulsing ring around the nearest enemy radar blip
    // 1.10: Simple / Advanced menu. Simple (default) keeps the essential
    // visuals, aim, radar and preset controls; Advanced shows the full set,
    // key binds, offsets editor, runtime info and search box. Persisted in
    // offsets.json as ui.advanced.
    std::atomic<bool> advancedView{ false };
    // 1.20: first-run quick setup wizard. Default false so a fresh config opens
    // the wizard once; persisted in offsets.json as "onboarding_done".
    std::atomic<bool> onboardingDone{ false };
    // 1.24: overlay performance: FPS cap (30..240) and render scale percent
    // (50..150). The cap feeds the overlay frame pacing; the scale sizes the
    // D3D render target (upscaled to the window by the present path) for
    // weaker GPUs.
    std::atomic<int> fpsCap{ 60 };
    std::atomic<int> renderScale{ 100 };
    // 1.25: crosshair customization (dot / cross / T-shape / circle).
    std::atomic<bool> crosshairOn{ false };
    // 1.26: hotkey that cycles crosshair style (0 = none).
    std::atomic<int> crosshairCycleKey{ 0 };
    // 1.27: snapline anchor style + FPS sparkline toggle.
    std::atomic<int> snaplineStyle{ 0 };
    std::atomic<int> snaplineEnd{ 0 }; // 1.83: 0 feet, 1 middle, 2 head
    std::atomic<bool> snaplineVisibleOnly{ false }; // 1.83: skip hidden players
    std::atomic<bool> fpsGraph{ false };
    // 1.28: hit marker on trigger fire + FOV circle pulse when locked.
    std::atomic<bool> hitMarker{ false };
    std::atomic<bool> fovPulse{ false };
    // 1.29: stream-proof toggle (overlay hidden from captures) + bind conflict
    // auto-unbind instead of the conflict warning.
    std::atomic<bool> streamProof{ true };
    std::atomic<bool> autoUnbind{ true };
    // 1.30: hotkey cycling the preset list (0 = none) + config auto-save.
    std::atomic<int> presetCycleKey{ 0 };
    std::atomic<bool> autoSave{ true };
    // 1.31: aim priority mode (0 crosshair, 1 health, 2 visible-first).
    std::atomic<int> aimPriority{ 0 }; // 0 crosshair, 1 physical, 2 visible first, 3 low health
    // 1.33: hotkey cycling the radar zoom presets (0 = none).
    std::atomic<int> radarCycleKey{ 0 };
    // 1.34: ESP name truncation (0 = full) + spectator alert flash.
    std::atomic<int> maxNameChars{ 0 };
    std::atomic<bool> spectatorAlert{ true };
    // 1.35: radar motion trails.
    std::atomic<bool> radarTrails{ true };
    // 1.36: skeleton line width (x0.5 - x3.0 of the 1.3 base) and color mode
    // (0 team color, 1 accent, 2 white).
    std::atomic<int> skeletonWidthPct{ 100 };
    std::atomic<int> skeletonColorMode{ 0 };
    std::atomic<int> skeletonStyle{ 2 }; // 1.85: 0 lines, 1 joints, 2 both
    std::atomic<float> skeletonRange{ 0.f }; // 1.85: 0 = use max distance
    // 1.37: box fill opacity percent (0 = outline only, 100 = solid).
    std::atomic<int> boxFillPct{ 30 };
    // 1.38: box corner radius px (0 = square) + FOV circle style (0 solid,
    // 1 dashed).
    std::atomic<int> boxRadiusPx{ 0 };
    std::atomic<float> boxThickness{ 1.8f }; // 1.82: box line thickness
    std::atomic<bool> nearEmphasis{ false }; // 1.84: heavier boxes and bones near range
    std::atomic<float> nearRange{ 75.f };    // 1.84: near emphasis range m
    std::atomic<int> fovCircleStyle{ 0 }; // 1.86: 0 solid, 1 dashed, 2 gradient, 3 RGB rotating
    // 1.39: trigger fire mode (0 hold, 1 tap) + ms between shots in tap mode.
    std::atomic<int> triggerFireMode{ 0 };
    std::atomic<int> triggerTapMs{ 250 };
    // 1.40: zen HUD (crosshair + hit marker only) and click stamp for the gap
    // bounce.
    std::atomic<bool> zenHud{ false };
    // 1.41: soft background pill behind ESP names.
    std::atomic<bool> textPill{ true };
    // 1.42: hide the crosshair while the menu is open.
    std::atomic<bool> crosshairHideMenu{ true };
    // 1.43: hit-marker streak counter display.
    std::atomic<bool> hitStreak{ true };
    // 1.44: tint boxes of knocked (DBNO) players toward knock orange.
    std::atomic<bool> knockedTintOn{ true };
    // 1.46: radar ring shifts red when an enemy is inside radar range.
    std::atomic<bool> radarThreatOn{ true };
    // 1.49: snapline width, 1..4 px.
    std::atomic<int> snaplineWidth{ 2 };
    std::atomic<int> hitChainMs{ 1000 }; // 1.61: chain window for the streak
    // 1.31: session clock in the footer status bar.
    std::atomic<bool> sessionClock{ true };
    std::atomic<int> crosshairStyle{ 0 };
    std::atomic<float> crosshairSize{ 7.f };
    std::atomic<float> crosshairThickness{ 2.f };
    std::atomic<float> crosshairGap{ 3.f };
    std::atomic<int> crosshairColor{ 0 }; // 0 red, 1 cyan, 2 green, 3 yellow
    // 1.87: crosshair dot and outline, hit marker style and size.
    std::atomic<bool> crosshairDot{ false };
    std::atomic<bool> crosshairOutline{ false };
    std::atomic<int> hitMarkerStyle{ 0 };
    std::atomic<float> hitMarkerSize{ 7.f };
    std::atomic<int> hitMarkerMs{ 180 }; // 1.89: hit marker visibility window (80-500 ms)
    // 1.25: extra aim smoothing (0-100 %) on top of the smoothing slider.
    std::atomic<int> aimSmoothPercent{ 0 };
    // 1.25: sound alerts (enable + volume percent).
    std::atomic<bool> soundAlerts{ false };
    std::atomic<int> soundVolume{ 70 };
    // 1.25: dismissible HUD stats strip.
    std::atomic<bool> hudStrip{ true };
    std::atomic<bool> selfHud{ false }; // 1.90: local player health, shield and ammo HUD
    // 1.67: reduced motion: snap UI animations, still radar sweep, no drifting
    // background blobs. Persisted as "reduce_motion".
    std::atomic<bool> reduceMotion{ false };
    // 1.69: radar compass ring, north-up radar, loot filters and hidden tint.
    std::atomic<bool> radarCompass{ true };
    std::atomic<bool> radarNorthUp{ false };
    std::atomic<bool> radarGrid{ false }; // 1.78: radar grid lines
    std::atomic<int> radarCorner{ 0 };   // 1.78: 0 bottom-left, 1 bottom-right, 2 top-left, 3 top-right
    std::atomic<int> radarShape{ 0 };    // 1.89: 0 circle, 1 square
    std::atomic<bool> radarDistance{ false }; // 1.82: distance labels on radar blips
    std::atomic<int> radarBlipPct{ 100 };   // 1.82: radar blip size percent
    std::atomic<int> radarOpacity{ 100 };   // 1.82: radar background opacity percent
    std::atomic<bool> radarBearing{ false }; // 1.83: lines from radar center to blips
    std::atomic<bool> radarBlipOutline{ false }; // 1.83: bright ring around blips
    std::atomic<int> radarBlipStyle{ 0 }; // 1.85: 0 dots, 1 arrows, 2 both
    std::atomic<bool> radarFade{ false }; // 1.85: fade blips with distance
    // 1.79: battle mode hides loot and container extras during fights.
    std::atomic<bool> battleMode{ false };
    std::atomic<float> battleModeRange{ 60.f };
    std::atomic<bool> compassBar{ false }; // 1.79: top-centre compass strip
    std::atomic<int> lootMinRarity{ 0 };
    std::atomic<float> lootMaxDistance{ 250.f };
    std::atomic<bool> lootDistance{ true };
    std::atomic<bool> dimHidden{ true };
    // 1.71: health, shield and overshield bars on ESP (optional player.* offsets).
    std::atomic<bool> healthBar{ true };
    std::atomic<bool> shieldBar{ true };
    std::atomic<bool> overshieldBar{ true };
    std::atomic<bool> vitalsSegmented{ false }; // 1.83: split bars into four parts
    std::atomic<bool> vitalsRight{ false };     // 1.83: bars on the right side of the box
    // 1.73: target info labels, loot category filters, radar loot and
    // per-feature visibility gates.
    std::atomic<bool> showPlatform{ true };
    std::atomic<bool> showKills{ false };
    std::atomic<bool> showWeapon{ false };
    std::atomic<bool> showAmmo{ false }; // 1.74: ammo count / reload on the info line
    std::atomic<bool> showState{ true }; // 1.75: crouch / slide / ADS / skydive / glide flags
    std::atomic<bool> showTeam{ false }; // 1.80: team ID on the info line
    std::atomic<bool> showVitalsText{ false }; // 1.81: health numbers on the info line
    std::atomic<bool> showLevel{ true }; // 1.76: season level on the info line
    std::atomic<bool> aimVisibleOnly{ false };
    std::atomic<bool> triggerVisibleOnly{ false };
    std::atomic<bool> lootWeapons{ true };
    std::atomic<bool> lootAmmo{ true };
    std::atomic<bool> lootHeals{ true };
    std::atomic<bool> lootMaterials{ true };
    std::atomic<bool> lootOther{ true };
    // 1.80: loot throwables, consumables, traps, smart heals and hide on ADS.
    std::atomic<bool> lootThrowables{ true };
    std::atomic<bool> lootConsumables{ true };
    std::atomic<bool> lootTraps{ true };
    std::atomic<bool> smartHeals{ false };
    std::atomic<int> smartHealthThreshold{ 75 };
    std::atomic<int> smartShieldThreshold{ 75 };
    std::atomic<bool> lootAdsHide{ false };
    // 1.81: loot FOV, dot mode, target line and off-screen arrow tuning.
    std::atomic<bool> lootFov{ false };
    std::atomic<float> lootFovRadius{ 300.f };
    std::atomic<bool> lootFovCircle{ true };
    std::atomic<bool> lootDotMode{ false };
    std::atomic<float> lootDotSize{ 3.f };
    std::atomic<bool> targetLine{ false };
    std::atomic<float> fovArrowRadius{ 0.f };
    std::atomic<float> fovArrowSize{ 7.f };
    std::atomic<bool> fovArrowDistance{ false };
    std::atomic<int> fovArrowStyle{ 0 }; // 1.84: 0 triangle, 1 chevron, 2 outline
    // 1.76: weapon type filters for loot ESP and radar loot blips.
    std::atomic<bool> lootRifles{ true };
    std::atomic<bool> lootShotguns{ true };
    std::atomic<bool> lootSmgs{ true };
    std::atomic<bool> lootPistols{ true };
    std::atomic<bool> lootSnipers{ true };
    std::atomic<bool> lootOtherGuns{ true };
    // 1.77: ammo type filters for loot ESP and radar loot blips.
    std::atomic<bool> lootAmmoLight{ true };
    std::atomic<bool> lootAmmoMedium{ true };
    std::atomic<bool> lootAmmoHeavy{ true };
    std::atomic<bool> lootAmmoShells{ true };
    std::atomic<bool> lootAmmoRockets{ true };
    std::atomic<bool> lootAmmoOther{ true };
    // 1.77: container ESP (chests, ammo boxes, llamas, supply drops, vehicles).
    std::atomic<bool> containerEsp{ false };
    std::atomic<bool> containerChests{ true };
    std::atomic<bool> containerAmmo{ true };
    std::atomic<bool> containerLlamas{ true };
    std::atomic<bool> containerSupply{ true };
    std::atomic<bool> containerVehicles{ true };
    std::atomic<bool> containerVending{ true }; // 1.78: vending machines
    std::atomic<bool> containerCampfires{ true }; // 1.78: campfires
    std::atomic<bool> containerBarrels{ true }; // 1.78: nitro barrels
    std::atomic<bool> containerZiplines{ true }; // 1.78: ascender ziplines
    std::atomic<float> containerRange{ 200.f };
    std::atomic<bool> containerDistance{ true };
    std::atomic<bool> radarContainers{ false };
    std::atomic<bool> radarLoot{ false };
    std::atomic<bool> stormEsp{ true }; // 1.74: storm circle on radar + zone HUD chip
};

// 1.7: serializes read-modify-write access to offsets.json between the overlay
// main thread (saveSettings / Update offsets button) and the startup refresh.
extern std::mutex gConfigFileMtx;
void setOffsetsStatus(const std::string& text);
std::string offsetsStatusText();
std::string offsetsStatusShort();

extern Settings gSet;
extern std::atomic<double> gPanicFlashAt; // 1.24: last panic-disable press, for the status flash
extern std::atomic<int> gHitStreak; // 1.43: chained trigger fires
extern std::atomic<unsigned> gHitHits; // 1.59: session hit total
extern std::atomic<int> gHitStreakBest; // 1.60: best chain of the session
extern std::atomic<long long> gLockStartMs; // 1.47: when the current lock began
extern std::atomic<long long> gAutoSaveAtMs; // 1.48: last auto-save stamp
extern std::atomic<unsigned long long> gHitMarkerAtMs; // 1.28: last trigger fire (GetTickCount64 ms)
extern std::atomic<long long> gSpectatorAlertAtMs; // 1.34: last 0 -> 1+ spectator edge
extern std::atomic<long long> gLastClickMs; // 1.40: last sent left click (gap bounce)
extern std::atomic<int> gLastSpectatorCount; // 1.34: previous spectator count for edge detect

// 1.11: NUL-terminated view of the std::atomic<char> name filter.
inline const char* nameFilterPtr()
{
    return reinterpret_cast<const char*>(&gSet.nameFilter[0]);
}

// Current aim target pawn, 0 when nothing is locked. Read by the renderer.
extern std::atomic<uintptr_t> gAimTarget;

struct State {
    std::vector<nf::Player> players;
    std::vector<nf::LootItem> loot; // 1.11: world loot actors
    std::vector<nf::ContainerItem> containers; // 1.77: chests, ammo boxes, supply drops, vehicles
    std::vector<nf::Spectator> spectators; // 1.77: local pawn spectator list
    nf::SafeZone zone{}; // 1.74: safe zone / storm circle
    nf::Camera camera{};
    uintptr_t world = 0;
    uintptr_t localPawn = 0;
    uintptr_t gameState = 0;
    bool listOk = false;
    int listCount = -1;
};

struct Snapshot {
    std::mutex mtx;
    State state;
    bool ready = false;
};

extern Snapshot gSnapshot;

// ---- util ------------------------------------------------------------------

std::string toNarrow(const std::wstring& wide);
std::wstring widen(const std::string& text);
std::string exeDir();
bool keyDown(int vk);

// ---- config ----------------------------------------------------------------

void loadSettings(const nlohmann::json& j);
bool saveSettings(const std::string& path);
void resetSettingsDefaults(); // 1.21: back to compiled defaults
extern std::atomic<int> gMenuScale; // 1.21: menu scale percent (80..140)
// 1.12: portable settings bundle (JSON): version, preset name, every setting.
std::string exportProfileJson();
// 1.24: the same bundle as a shareable "NF1:" + base64(gzip) text for the
// clipboard; decodeProfileBlob validates and applies it.
std::string exportProfileBlob();
bool importProfileBlobText(const std::string& text, std::string& error);
// 1.24: clipboard round-trip for the profile blob (CF_TEXT, no UI thread needs).
bool copyTextToClipboard(const std::string& text);
std::string clipboardText();
// 1.24: profile file save/load via std::filesystem (JSON text; a blob is also
// accepted on load). Missing/bad files report through the bool + error text.
std::string profileSlotPath(const std::string& exeDirFile, int slot); // 1.64
bool exportProfileFile(const std::string& path);
bool importProfileFile(const std::string& path, std::string& error);
// 1.13: import a bundle written by exportProfileJson (or just a {"settings":...}
// object). Missing keys keep current values; returns false on bad JSON.
bool importProfileJsonText(const std::string& text, std::string& error);
// 1.13: background update check for the menu. startUpdateCheck() returns at once
// (spawns a detached worker once); updateCheckState() is safe from the render thread.
struct UpdateCheckView {
    bool checked = false;    // lookup finished
    bool available = false;  // newer release with a nightfall.exe asset
    bool restarting = false; // 1.68: update installed, waiting for the restart
    std::string latest;
    std::string current;
    std::string changelog;   // first non-empty line of the release body, trimmed
    std::string error;
    std::string message;     // 1.68: last update result or failure text
};
void startUpdateCheck();
bool forceUpdateCheck(); // 1.67: manual check from the Info page
UpdateCheckView updateCheckView();
// Runs applyUpdate on the last checked info; returns the outcome message.
std::string applyAvailableUpdate();
void setNameFilter(const std::string& text); // 1.11
void applyPreset(int preset);
int detectPreset();
// Names accepted by --preset; -1 when the name is unknown. Case-insensitive,
// dashes and underscores are ignored ("semi-rage", "semi_rage", "semi rage").
int presetByName(const std::string& name);
const char* presetName(int preset);

// 1.2: one-line status for the Config page: how old the loaded offsets file is,
// shown as "offsets build <build> · updated <N> days ago" so the user knows
// whether Fortnite patched and --update-offsets is needed. Pure helper.
std::string offsetsAgeText(long long mtimeSeconds, long long nowSeconds, const std::string& build);

// 1.2: quick toggle keys (ESP, aimbot) and their printable names.
int nextToggleState(int current);

// ---- gameplay --------------------------------------------------------------

State readState(nf::Game& game, bool fullInfo = false);
void cheatLoop(nf::Game& game);
void aimStep(nf::Game& game, const nf::Camera& cam, uintptr_t mePawn,
    const std::vector<nf::Player>& players);
void triggerStep(const nf::Camera& cam, uintptr_t mePawn,
    const std::vector<nf::Player>& players);
// True while aim is effectively active this tick (aimbot on, key held or latched).
bool aimIsActive();

// ---- render ----------------------------------------------------------------

void drawHud(const State& state);
void drawEsp();
void drawRadar();
void drawLoot(); // 1.11: world loot ESP
void drawMenu(const nf::Game& game, const std::string& configPath, bool menuOpen, bool& quit);
void drawCrosshairOverlay(); // 1.25: crosshair on the overlay centre
void drawHudStrip(const State& state); // 1.25: dismissible stats strip

// ---- modes -----------------------------------------------------------------

void printState(const State& state);
std::string stateJson(const State& state, const std::string& offsetsBuild);
bool updateOffsets(const std::string& configPath);
int checkOffsets(const std::string& configPath); // 0 current, 2 update available, 1 failed
bool autoRefreshOffsets(std::string configPath); // 1.70: returns true when offsets.json changed
void printUsage();

// ---- self update (1.3) -----------------------------------------------------

bool runUpdateCheck();
bool runUpdate();

} // namespace app
