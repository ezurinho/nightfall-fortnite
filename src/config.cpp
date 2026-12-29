#include "app.hpp"
#include "selfupdate.hpp"
#include "profile_codec.hpp"
#include <cctype>

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace app {

std::atomic<bool> gStop{ false };
std::atomic<int> gScreenWidth{ 0 };
std::atomic<int> gScreenHeight{ 0 };
std::atomic<bool> gMenuOpen{ false };
std::atomic<bool> gPanic{ false };
std::atomic<unsigned long> gGamePid{ 0 };
std::atomic<uintptr_t> gAimTarget{ 0 };
std::atomic<int> gMenuScale{ 100 }; // 1.21
std::atomic<int> gMenuPageOverride{ -1 };

Settings gSet;
Snapshot gSnapshot;
std::mutex gConfigFileMtx;
std::atomic<double> gPanicFlashAt{ -100.0 }; // 1.24: panic-disable status flash timestamp
std::atomic<int> gHitStreak{ 0 }; // 1.43: chained trigger fires
std::atomic<unsigned> gHitHits{ 0 }; // 1.59: session hit total
std::atomic<int> gHitStreakBest{ 0 }; // 1.60: best chain of the session
std::atomic<long long> gLockStartMs{ 0 }; // 1.47: when the current lock began
std::atomic<long long> gAutoSaveAtMs{ 0 }; // 1.48: last auto-save stamp
std::atomic<unsigned long long> gHitMarkerAtMs{ 0 }; // 1.28: last trigger fire (GetTickCount64 ms)
std::atomic<long long> gSpectatorAlertAtMs{ 0 }; // 1.34: last 0 -> 1+ spectator edge
std::atomic<long long> gLastClickMs{ 0 }; // 1.40: last sent left click (gap bounce)
std::atomic<int> gLastSpectatorCount{ -1 }; // 1.34: previous spectator count for edge detect

namespace {
std::mutex gOffsetsStatusMtx;
std::string gOffsetsStatus = "offsets check pending";
} // namespace

void setOffsetsStatus(const std::string& text)
{
    std::lock_guard<std::mutex> lock(gOffsetsStatusMtx);
    gOffsetsStatus = text;
}

std::string offsetsStatusText()
{
    std::lock_guard<std::mutex> lock(gOffsetsStatusMtx);
    return gOffsetsStatus;
}

std::string offsetsStatusShort()
{
    const std::string full = offsetsStatusText();
    if (full.find("up to date") != std::string::npos) return "offsets current";
    if (full.find("update available") != std::string::npos) return "offsets stale";
    if (full.find("updated to") != std::string::npos) return "offsets refreshed";
    if (full.find("failed") != std::string::npos || full.find("rejected") != std::string::npos)
        return "offsets check failed";
    if (full.find("pending") != std::string::npos) return "checking offsets";
    return "offsets ready";
}

// ---- util ------------------------------------------------------------------

std::string toNarrow(const std::wstring& wide)
{
    if (wide.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
        static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
        out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring widen(const std::string& text)
{
    if (text.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(),
        static_cast<int>(text.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
        out.data(), needed);
    return out;
}

std::string exeDir()
{
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring wide(path);
    const size_t slash = wide.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return ".";
    return toNarrow(wide.substr(0, slash + 1));
}

bool keyDown(int vk)
{
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

namespace {

bool jsonBool(const nlohmann::json& j, const char* key, bool fallback)
{
    return j.contains(key) && j[key].is_boolean() ? j[key].get<bool>() : fallback;
}

float jsonFloat(const nlohmann::json& j, const char* key, float fallback)
{
    return j.contains(key) && j[key].is_number() ? j[key].get<float>() : fallback;
}

int jsonInt(const nlohmann::json& j, const char* key, int fallback)
{
    return j.contains(key) && j[key].is_number() ? j[key].get<int>() : fallback;
}

int clampInt(int value, int lo, int hi)
{
    return value < lo ? lo : (value > hi ? hi : value);
}

float clampFloat(float value, float lo, float hi)
{
    if (!std::isfinite(value)) return lo;
    return value < lo ? lo : (value > hi ? hi : value);
}

} // namespace

// ---- settings --------------------------------------------------------------

void loadSettings(const nlohmann::json& j)
{
    if (j.contains("ui") && j["ui"].is_object()) {
        gSet.advancedView = jsonBool(j["ui"], "advanced", gSet.advancedView.load());
    }
    if (!j.contains("settings")) return;
    const auto& s = j["settings"];
    gSet.menuKey = jsonInt(s, "menu_key", gSet.menuKey.load());
    gSet.aimKey = jsonInt(s, "aim_key", gSet.aimKey.load());
    gSet.aimKey2 = jsonInt(s, "aim_key_2", gSet.aimKey2.load()); // 1.79
    gSet.aimKey2Hitbox = clampInt(jsonInt(s, "aim_key2_hitbox", gSet.aimKey2Hitbox.load()), 0, nf::aimKey2HitboxCount() - 1); // 1.86
    gSet.triggerKey = jsonInt(s, "trigger_key", gSet.triggerKey.load());
    gSet.esp = jsonBool(s, "esp_enabled", gSet.esp.load());
    gSet.box = jsonBool(s, "box", gSet.box.load());
    gSet.boxStyle = clampInt(jsonInt(s, "box_style", gSet.boxStyle.load()), 0, nf::boxShapeStyleCount() - 1); // 1.24: + 3D, 1.84: + shapes
    gSet.badges = jsonBool(s, "badges", gSet.badges.load());
    gSet.visibleOnly = jsonBool(s, "visible_only", gSet.visibleOnly.load());
    gSet.snaplines = jsonBool(s, "snaplines", gSet.snaplines.load());
    gSet.names = jsonBool(s, "names", gSet.names.load());
    gSet.distance = jsonBool(s, "distance", gSet.distance.load());
    gSet.distanceUnit = clampInt(jsonInt(s, "distance_unit", gSet.distanceUnit.load()), 0, nf::distanceUnitCount() - 1); // 1.86
    gSet.skeleton = jsonBool(s, "skeleton", gSet.skeleton.load());
    gSet.teamCheck = jsonBool(s, "team_check", gSet.teamCheck.load());
    gSet.showBots = jsonBool(s, "show_bots", gSet.showBots.load());
    gSet.showDbno = jsonBool(s, "show_dbno", gSet.showDbno.load());
    gSet.aimbot = jsonBool(s, "aimbot", gSet.aimbot.load());
    gSet.triggerbot = jsonBool(s, "triggerbot", gSet.triggerbot.load());
    // 1.66: clamp the slider-backed ranges on load too, so a hand-edited or
    // corrupted profile cannot feed negative/absurd values into the renderer.
    gSet.aimFov = clampFloat(jsonFloat(s, "aim_fov", gSet.aimFov.load()), 10.f, 600.f);
    gSet.aimSmooth = clampFloat(jsonFloat(s, "aim_smooth", gSet.aimSmooth.load()), 1.f, 30.f);
    gSet.maxDistance = clampFloat(jsonFloat(s, "max_distance", gSet.maxDistance.load()), 0.f, 1000.f);
    gSet.triggerRadius = clampFloat(jsonFloat(s, "trigger_radius", gSet.triggerRadius.load()), 1.f, 40.f);
    gSet.triggerDelay = clampInt(jsonInt(s, "trigger_delay_ms", gSet.triggerDelay.load()), 0, 1000);
    gSet.triggerCooldownMs = clampInt(jsonInt(s, "trigger_cooldown_ms", gSet.triggerCooldownMs.load()), 0, 1000); // 1.86
    gSet.triggerBurst = clampInt(jsonInt(s, "trigger_burst", gSet.triggerBurst.load()), 1, 5); // 1.89
    gSet.triggerNoReload = jsonBool(s, "trigger_no_reload", gSet.triggerNoReload.load()); // 1.89
    gSet.radar = jsonBool(s, "radar", gSet.radar.load());
    gSet.radarCone = jsonBool(s, "radar_cone", gSet.radarCone.load());
    gSet.radarConeLength = clampInt(jsonInt(s, "radar_cone_length", gSet.radarConeLength.load()), 25, 100); // 1.86
    gSet.radarRings = jsonBool(s, "radar_rings", gSet.radarRings.load()); // 1.86
    gSet.radarBorderOnly = jsonBool(s, "radar_border_only", gSet.radarBorderOnly.load()); // 1.86
    gSet.smartRadar = jsonBool(s, "smart_radar", gSet.smartRadar.load());
    gSet.radarSize = clampFloat(jsonFloat(s, "radar_size", gSet.radarSize.load()), 80.f, 360.f);
    gSet.radarRange = clampFloat(jsonFloat(s, "radar_range", gSet.radarRange.load()),
        nf::kRadarRangeMin, nf::kRadarRangeMax);
    gSet.fovCircle = jsonBool(s, "fov_circle", gSet.fovCircle.load());
    gSet.fovArrows = jsonBool(s, "fov_arrows", gSet.fovArrows.load());
    gSet.hud = jsonBool(s, "hud", gSet.hud.load());

    gSet.humanize = jsonBool(s, "humanize", gSet.humanize.load());
    gSet.humanizeJitter = clampFloat(jsonFloat(s, "humanize_jitter", gSet.humanizeJitter.load()), 0.f, 3.f);
    gSet.humanizeCurve = clampInt(jsonInt(s, "humanize_curve", gSet.humanizeCurve.load()), 0, 2);
    gSet.aimReactionMs = clampInt(jsonInt(s, "aim_reaction_ms", gSet.aimReactionMs.load()), 0, 600);
    gSet.aimSwitchDelayMs = clampInt(jsonInt(s, "aim_switch_delay_ms", gSet.aimSwitchDelayMs.load()), 0, 1000); // 1.88
    gSet.aimHitbox = clampInt(jsonInt(s, "aim_hitbox", gSet.aimHitbox.load()), 0, nf::aimHitboxCount() - 1); // 1.85: + pelvis, closest bone
    gSet.aimPrediction = jsonBool(s, "aim_prediction", gSet.aimPrediction.load());
    gSet.aimSticky = clampFloat(jsonFloat(s, "aim_sticky", gSet.aimSticky.load()), 0.f, 400.f);
    gSet.aimLeadPct = clampInt(jsonInt(s, "aim_lead_pct", gSet.aimLeadPct.load()), 0, 200); // 1.90
    gSet.aimDeadzone = clampFloat(jsonFloat(s, "aim_deadzone", gSet.aimDeadzone.load()), 0.f, 30.f); // 1.79
    gSet.deadzoneCircle = jsonBool(s, "deadzone_circle", gSet.deadzoneCircle.load());
    gSet.aimMaxSpeed = clampFloat(jsonFloat(s, "aim_max_speed", gSet.aimMaxSpeed.load()), 5.f, 200.f);
    gSet.fovFill = jsonBool(s, "fov_fill", gSet.fovFill.load());
    // 1.78: per-weapon aim profiles and projectile lead.
    gSet.aimWeaponProfiles = jsonBool(s, "aim_weapon_profiles", gSet.aimWeaponProfiles.load());
    gSet.aimProjectile = jsonBool(s, "aim_projectile", gSet.aimProjectile.load());
    for (int i = 0; i < 6; ++i) {
        const std::string p = "aim_profile_" + std::to_string(i) + "_";
        gSet.aimProfiles[i].fov = clampFloat(jsonFloat(s, (p + "fov").c_str(),
            gSet.aimProfiles[i].fov.load()), 10.f, 600.f);
        gSet.aimProfiles[i].smooth = clampFloat(jsonFloat(s, (p + "smooth").c_str(),
            gSet.aimProfiles[i].smooth.load()), 1.f, 30.f);
        gSet.aimProfiles[i].hitbox = clampInt(jsonInt(s, (p + "hitbox").c_str(),
            gSet.aimProfiles[i].hitbox.load()), 0, nf::aimHitboxCount() - 1); // 1.85
    }
    gSet.triggerHumanize = jsonBool(s, "trigger_humanize", gSet.triggerHumanize.load());
    gSet.triggerHoldMs = clampInt(jsonInt(s, "trigger_hold_ms", gSet.triggerHoldMs.load()), 15, 300);
    gSet.panicKey = clampInt(jsonInt(s, "panic_key", gSet.panicKey.load()), 1, 255);
    gSet.panicDisableKey = clampInt(jsonInt(s, "panic_disable_key", gSet.panicDisableKey.load()), 1, 255);
    // 1.24: overlay performance sliders.
    gSet.fpsCap = clampInt(jsonInt(s, "fps_cap", gSet.fpsCap.load()), 30, 240);
    gSet.renderScale = clampInt(jsonInt(s, "render_scale", gSet.renderScale.load()), 50, 150);
    // 1.25: crosshair customization.
    gSet.crosshairOn = jsonBool(s, "crosshair_on", gSet.crosshairOn.load());
    gSet.crosshairCycleKey = clampInt(jsonInt(s, "crosshair_cycle_key", gSet.crosshairCycleKey.load()), 0, 255);
    // 1.27: snapline style + fps graph.
    gSet.snaplineStyle = clampInt(jsonInt(s, "snapline_style", gSet.snaplineStyle.load()), 0, 3); // 1.83: allow Crosshair
    gSet.snaplineEnd = clampInt(jsonInt(s, "snapline_end", gSet.snaplineEnd.load()), 0, 2); // 1.83
    gSet.snaplineVisibleOnly = jsonBool(s, "snapline_visible_only", gSet.snaplineVisibleOnly.load()); // 1.83
    gSet.fpsGraph = jsonBool(s, "fps_graph", gSet.fpsGraph.load());
    // 1.28: hit marker + fov pulse.
    gSet.hitMarker = jsonBool(s, "hit_marker", gSet.hitMarker.load());
    gSet.fovPulse = jsonBool(s, "fov_pulse", gSet.fovPulse.load());
    // 1.29: stream-proof + bind conflict auto-unbind.
    gSet.streamProof = jsonBool(s, "stream_proof", gSet.streamProof.load());
    gSet.autoUnbind = jsonBool(s, "auto_unbind", gSet.autoUnbind.load());
    // 1.30: preset cycle key + config auto-save.
    gSet.presetCycleKey = clampInt(jsonInt(s, "preset_cycle_key", gSet.presetCycleKey.load()), 0, 255);
    gSet.autoSave = jsonBool(s, "auto_save", gSet.autoSave.load());
    // 1.31: aim priority mode.
    gSet.aimPriority = clampInt(jsonInt(s, "aim_priority", gSet.aimPriority.load()), 0, nf::aimPriorityCount() - 1); // 1.85: + low health
    // 1.33: radar zoom cycle key.
    gSet.radarCycleKey = clampInt(jsonInt(s, "radar_cycle_key", gSet.radarCycleKey.load()), 0, 255);
    // 1.34: name truncation + spectator alert.
    gSet.maxNameChars = clampInt(jsonInt(s, "max_name_chars", gSet.maxNameChars.load()), 0, 32);
    gSet.spectatorAlert = jsonBool(s, "spectator_alert", gSet.spectatorAlert.load());
    // 1.35: radar motion trails.
    gSet.radarTrails = jsonBool(s, "radar_trails", gSet.radarTrails.load());
    // 1.36: skeleton width + color mode.
    gSet.skeletonWidthPct = clampInt(jsonInt(s, "skeleton_width_pct", gSet.skeletonWidthPct.load()), 50, 300);
    gSet.skeletonColorMode = clampInt(jsonInt(s, "skeleton_color_mode", gSet.skeletonColorMode.load()), 0, 2);
    gSet.skeletonStyle = clampInt(jsonInt(s, "skeleton_style", gSet.skeletonStyle.load()), 0, nf::skeletonStyleCount() - 1); // 1.85
    gSet.skeletonRange = clampFloat(jsonFloat(s, "skeleton_range", gSet.skeletonRange.load()), 0.f, 500.f); // 1.85
    // 1.37: box fill opacity.
    gSet.boxFillPct = clampInt(jsonInt(s, "box_fill_pct", gSet.boxFillPct.load()), 0, 100);
    // 1.38: box corner radius + FOV circle style.
    gSet.boxRadiusPx = clampInt(jsonInt(s, "box_radius_px", gSet.boxRadiusPx.load()), 0, 16);
    gSet.boxThickness = clampFloat(jsonFloat(s, "box_thickness", gSet.boxThickness.load()), 1.f, 4.f); // 1.82
    gSet.nearEmphasis = jsonBool(s, "near_emphasis", gSet.nearEmphasis.load()); // 1.84
    gSet.nearRange = clampFloat(jsonFloat(s, "near_range", gSet.nearRange.load()), 20.f, 150.f); // 1.84
    gSet.fovCircleStyle = clampInt(jsonInt(s, "fov_circle_style", gSet.fovCircleStyle.load()), 0, nf::fovCircleStyleCount() - 1); // 1.86: + gradient, RGB
    // 1.39: trigger fire mode + tap cadence.
    gSet.triggerFireMode = clampInt(jsonInt(s, "trigger_fire_mode", gSet.triggerFireMode.load()), 0, 1);
    gSet.triggerTapMs = clampInt(jsonInt(s, "trigger_tap_ms", gSet.triggerTapMs.load()), 50, 2000);
    // 1.40: zen HUD.
    gSet.zenHud = jsonBool(s, "zen_hud", gSet.zenHud.load());
    // 1.41: name pills.
    gSet.textPill = jsonBool(s, "text_pill", gSet.textPill.load());
    // 1.42: crosshair hide-while-menu.
    gSet.crosshairHideMenu = jsonBool(s, "crosshair_hide_menu", gSet.crosshairHideMenu.load());
    // 1.43: hit streak.
    gSet.hitStreak = jsonBool(s, "hit_streak", gSet.hitStreak.load());
    // 1.44: knocked tint.
    gSet.knockedTintOn = jsonBool(s, "knocked_tint", gSet.knockedTintOn.load());
    // 1.46: radar threat ring.
    gSet.radarThreatOn = jsonBool(s, "radar_threat", gSet.radarThreatOn.load());
    // 1.49: snapline width.
    gSet.snaplineWidth = clampInt(jsonInt(s, "snapline_width", gSet.snaplineWidth.load()), 1, 4);
    gSet.hitChainMs = clampInt(jsonInt(s, "hit_chain_ms", gSet.hitChainMs.load()), 300, 2000);
    gSet.sessionClock = jsonBool(s, "session_clock", gSet.sessionClock.load());
    gSet.crosshairStyle = clampInt(jsonInt(s, "crosshair_style", gSet.crosshairStyle.load()), 0, 3);
    gSet.crosshairSize = clampFloat(jsonFloat(s, "crosshair_size", gSet.crosshairSize.load()), 2.f, 60.f);
    gSet.crosshairThickness = clampFloat(jsonFloat(s, "crosshair_thickness", gSet.crosshairThickness.load()), 1.f, 8.f);
    gSet.crosshairGap = clampFloat(jsonFloat(s, "crosshair_gap", gSet.crosshairGap.load()), 0.f, 30.f);
    gSet.crosshairColor = clampInt(jsonInt(s, "crosshair_color", gSet.crosshairColor.load()), 0, 3);
    gSet.crosshairDot = jsonBool(s, "crosshair_dot", gSet.crosshairDot.load()); // 1.87
    gSet.crosshairOutline = jsonBool(s, "crosshair_outline", gSet.crosshairOutline.load()); // 1.87
    gSet.hitMarkerStyle = clampInt(jsonInt(s, "hit_marker_style", gSet.hitMarkerStyle.load()), 0, nf::hitMarkerStyleCount() - 1); // 1.87
    gSet.hitMarkerSize = clampFloat(jsonFloat(s, "hit_marker_size", gSet.hitMarkerSize.load()), 4.f, 16.f); // 1.87
    gSet.hitMarkerMs = clampInt(jsonInt(s, "hit_marker_ms", gSet.hitMarkerMs.load()), 80, 500); // 1.89
    // 1.25: aim smoothing percent, sound alerts, HUD strip.
    gSet.aimSmoothPercent = clampInt(jsonInt(s, "aim_smooth_percent", gSet.aimSmoothPercent.load()), 0, 100);
    gSet.soundAlerts = jsonBool(s, "sound_alerts", gSet.soundAlerts.load());
    gSet.soundVolume = clampInt(jsonInt(s, "sound_volume", gSet.soundVolume.load()), 0, 100);
    gSet.hudStrip = jsonBool(s, "hud_strip", gSet.hudStrip.load());
    gSet.selfHud = jsonBool(s, "self_hud", gSet.selfHud.load()); // 1.90
    gSet.aimToggle = jsonBool(s, "aim_toggle", gSet.aimToggle.load());
    gSet.triggerRequireAim = jsonBool(s, "trigger_require_aim", gSet.triggerRequireAim.load());
    gSet.triggerScopedOnly = jsonBool(s, "trigger_scoped_only", gSet.triggerScopedOnly.load()); // 1.78
    gSet.triggerHeadOnly = jsonBool(s, "trigger_head_only", gSet.triggerHeadOnly.load()); // 1.78
    gSet.triggerNeverWhileLmb = jsonBool(s, "trigger_never_lmb", gSet.triggerNeverWhileLmb.load()); // 1.78
    gSet.triggerShotgunOnly = jsonBool(s, "trigger_shotgun_only", gSet.triggerShotgunOnly.load()); // 1.79
    gSet.triggerMaxDistance = clampFloat(jsonFloat(s, "trigger_max_distance", gSet.triggerMaxDistance.load()), 0.f, 500.f);
    gSet.headDot = jsonBool(s, "head_dot", gSet.headDot.load());
    gSet.headShape = clampInt(jsonInt(s, "head_shape", gSet.headShape.load()), 0, nf::headMarkerStyleCount() - 1); // 1.83 / 1.88: all 7 shapes
    gSet.headSize = clampFloat(jsonFloat(s, "head_size", gSet.headSize.load()), 2.f, 8.f); // 1.83
    gSet.espToggleKey = clampInt(jsonInt(s, "esp_toggle_key", gSet.espToggleKey.load()), 1, 255);
    gSet.aimBotToggleKey = clampInt(jsonInt(s, "aim_toggle_key", gSet.aimBotToggleKey.load()), 1, 255);
    gSet.autoUpdateOffsets = jsonBool(s, "auto_update_offsets", gSet.autoUpdateOffsets.load());
    gSet.autoUpdate = jsonBool(s, "auto_update", gSet.autoUpdate.load());
    gSet.spectators = jsonBool(s, "spectators", gSet.spectators.load());
    gSet.lootEsp = jsonBool(s, "loot_esp", gSet.lootEsp.load());
    gSet.minDistance = clampFloat(jsonFloat(s, "min_distance", gSet.minDistance.load()), 0.f, 1000.f);
    gSet.teamColors = jsonBool(s, "team_colors", gSet.teamColors.load());
    gSet.rgbAccent = jsonBool(s, "rgb_accent", gSet.rgbAccent.load());
    gSet.autoPlay = jsonBool(s, "auto_play", gSet.autoPlay.load());
    gSet.targetHud = jsonBool(s, "target_hud", gSet.targetHud.load());
    gSet.zeroDecrypt = jsonBool(s, "zero_decrypt", gSet.zeroDecrypt.load());
    gSet.nullAimFallback = jsonBool(s, "null_aim_fallback", gSet.nullAimFallback.load());
    gSet.themeId = clampInt(static_cast<int>(jsonFloat(s, "theme_id", static_cast<float>(gSet.themeId.load()))), 0, 4);
    gSet.reduceMotion = jsonBool(s, "reduce_motion", gSet.reduceMotion.load());
    gSet.radarPulse = jsonBool(s, "radar_pulse", gSet.radarPulse.load());
    gSet.onboardingDone = jsonBool(s, "onboarding_done", gSet.onboardingDone.load());
    // 1.69: radar compass, north-up mode, loot filters, hidden player tint.
    gSet.radarCompass = jsonBool(s, "radar_compass", gSet.radarCompass.load());
    gSet.radarNorthUp = jsonBool(s, "radar_north_up", gSet.radarNorthUp.load());
    gSet.radarGrid = jsonBool(s, "radar_grid", gSet.radarGrid.load()); // 1.78
    gSet.radarCorner = clampInt(jsonInt(s, "radar_corner", gSet.radarCorner.load()), 0, 3); // 1.78
    gSet.radarShape = clampInt(jsonInt(s, "radar_shape", gSet.radarShape.load()), 0, nf::radarShapeCount() - 1); // 1.89
    gSet.radarDistance = jsonBool(s, "radar_distance", gSet.radarDistance.load()); // 1.82
    gSet.radarBlipPct = clampInt(jsonInt(s, "radar_blip_pct", gSet.radarBlipPct.load()), 50, 200); // 1.82
    gSet.radarOpacity = clampInt(jsonInt(s, "radar_opacity", gSet.radarOpacity.load()), 30, 100); // 1.82
    gSet.radarBearing = jsonBool(s, "radar_bearing", gSet.radarBearing.load()); // 1.83
    gSet.radarBlipOutline = jsonBool(s, "radar_blip_outline", gSet.radarBlipOutline.load()); // 1.83
    gSet.radarBlipStyle = clampInt(jsonInt(s, "radar_blip_style", gSet.radarBlipStyle.load()), 0, nf::radarBlipStyleCount() - 1); // 1.85
    gSet.radarFade = jsonBool(s, "radar_fade", gSet.radarFade.load()); // 1.85
    gSet.battleMode = jsonBool(s, "battle_mode", gSet.battleMode.load()); // 1.79
    gSet.battleModeRange = clampFloat(jsonFloat(s, "battle_mode_range", gSet.battleModeRange.load()), 10.f, 200.f);
    gSet.compassBar = jsonBool(s, "compass_bar", gSet.compassBar.load());
    gSet.lootMinRarity = clampInt(jsonInt(s, "loot_min_rarity", gSet.lootMinRarity.load()), 0, 5);
    gSet.lootMaxDistance = clampFloat(jsonFloat(s, "loot_max_distance", gSet.lootMaxDistance.load()), 20.f, 500.f);
    gSet.lootDistance = jsonBool(s, "loot_distance", gSet.lootDistance.load());
    gSet.dimHidden = jsonBool(s, "dim_hidden", gSet.dimHidden.load());
    // 1.71: health, shield and overshield bars.
    gSet.healthBar = jsonBool(s, "health_bar", gSet.healthBar.load());
    gSet.shieldBar = jsonBool(s, "shield_bar", gSet.shieldBar.load());
    gSet.overshieldBar = jsonBool(s, "overshield_bar", gSet.overshieldBar.load());
    gSet.vitalsSegmented = jsonBool(s, "vitals_segmented", gSet.vitalsSegmented.load()); // 1.83
    gSet.vitalsRight = jsonBool(s, "vitals_right", gSet.vitalsRight.load()); // 1.83
    // 1.73: target info labels, loot category filters, radar loot and visibility gates.
    gSet.showPlatform = jsonBool(s, "show_platform", gSet.showPlatform.load());
    gSet.showKills = jsonBool(s, "show_kills", gSet.showKills.load());
    gSet.showWeapon = jsonBool(s, "show_weapon", gSet.showWeapon.load());
    gSet.aimVisibleOnly = jsonBool(s, "aim_visible_only", gSet.aimVisibleOnly.load());
    gSet.triggerVisibleOnly = jsonBool(s, "trigger_visible_only", gSet.triggerVisibleOnly.load());
    gSet.lootWeapons = jsonBool(s, "loot_weapons", gSet.lootWeapons.load());
    gSet.lootAmmo = jsonBool(s, "loot_ammo", gSet.lootAmmo.load());
    gSet.lootHeals = jsonBool(s, "loot_heals", gSet.lootHeals.load());
    gSet.lootMaterials = jsonBool(s, "loot_materials", gSet.lootMaterials.load());
    gSet.lootOther = jsonBool(s, "loot_other", gSet.lootOther.load());
    // 1.80: loot throwables, consumables, traps, smart heals and hide on ADS.
    gSet.lootThrowables = jsonBool(s, "loot_throwables", gSet.lootThrowables.load());
    gSet.lootConsumables = jsonBool(s, "loot_consumables", gSet.lootConsumables.load());
    gSet.lootTraps = jsonBool(s, "loot_traps", gSet.lootTraps.load());
    gSet.smartHeals = jsonBool(s, "smart_heals", gSet.smartHeals.load());
    gSet.smartHealthThreshold = clampInt(jsonInt(s, "smart_health_threshold", gSet.smartHealthThreshold.load()), 0, 100);
    gSet.smartShieldThreshold = clampInt(jsonInt(s, "smart_shield_threshold", gSet.smartShieldThreshold.load()), 0, 100);
    gSet.lootAdsHide = jsonBool(s, "loot_ads_hide", gSet.lootAdsHide.load());
    // 1.81: loot FOV, dot mode, target line and off-screen arrow tuning.
    gSet.lootFov = jsonBool(s, "loot_fov", gSet.lootFov.load());
    gSet.lootFovRadius = clampFloat(jsonFloat(s, "loot_fov_radius", gSet.lootFovRadius.load()), 60.f, 900.f);
    gSet.lootFovCircle = jsonBool(s, "loot_fov_circle", gSet.lootFovCircle.load());
    gSet.lootDotMode = jsonBool(s, "loot_dot_mode", gSet.lootDotMode.load());
    gSet.lootDotSize = clampFloat(jsonFloat(s, "loot_dot_size", gSet.lootDotSize.load()), 2.f, 8.f);
    gSet.targetLine = jsonBool(s, "target_line", gSet.targetLine.load());
    gSet.fovArrowRadius = clampFloat(jsonFloat(s, "fov_arrow_radius", gSet.fovArrowRadius.load()), 0.f, 600.f);
    gSet.fovArrowSize = clampFloat(jsonFloat(s, "fov_arrow_size", gSet.fovArrowSize.load()), 4.f, 16.f);
    gSet.fovArrowDistance = jsonBool(s, "fov_arrow_distance", gSet.fovArrowDistance.load());
    gSet.fovArrowStyle = clampInt(jsonInt(s, "fov_arrow_style", gSet.fovArrowStyle.load()), 0, nf::fovArrowStyleCount() - 1); // 1.84
    gSet.radarLoot = jsonBool(s, "radar_loot", gSet.radarLoot.load());
    // 1.74: ammo / reload label and storm circle.
    gSet.showAmmo = jsonBool(s, "show_ammo", gSet.showAmmo.load());
    gSet.stormEsp = jsonBool(s, "storm_esp", gSet.stormEsp.load());
    // 1.75: player state flags on the info line.
    gSet.showState = jsonBool(s, "show_state", gSet.showState.load());
    // 1.76: player level and loot weapon type filters.
    gSet.showTeam = jsonBool(s, "show_team", gSet.showTeam.load()); // 1.80: team ID
    gSet.showVitalsText = jsonBool(s, "show_vitals_text", gSet.showVitalsText.load()); // 1.81: health numbers
    gSet.showLevel = jsonBool(s, "show_level", gSet.showLevel.load());
    gSet.lootRifles = jsonBool(s, "loot_rifles", gSet.lootRifles.load());
    gSet.lootShotguns = jsonBool(s, "loot_shotguns", gSet.lootShotguns.load());
    gSet.lootSmgs = jsonBool(s, "loot_smgs", gSet.lootSmgs.load());
    gSet.lootPistols = jsonBool(s, "loot_pistols", gSet.lootPistols.load());
    gSet.lootSnipers = jsonBool(s, "loot_snipers", gSet.lootSnipers.load());
    gSet.lootOtherGuns = jsonBool(s, "loot_other_guns", gSet.lootOtherGuns.load());
    // 1.77: ammo type filters and container ESP.
    gSet.lootAmmoLight = jsonBool(s, "loot_ammo_light", gSet.lootAmmoLight.load());
    gSet.lootAmmoMedium = jsonBool(s, "loot_ammo_medium", gSet.lootAmmoMedium.load());
    gSet.lootAmmoHeavy = jsonBool(s, "loot_ammo_heavy", gSet.lootAmmoHeavy.load());
    gSet.lootAmmoShells = jsonBool(s, "loot_ammo_shells", gSet.lootAmmoShells.load());
    gSet.lootAmmoRockets = jsonBool(s, "loot_ammo_rockets", gSet.lootAmmoRockets.load());
    gSet.lootAmmoOther = jsonBool(s, "loot_ammo_other", gSet.lootAmmoOther.load());
    gSet.containerEsp = jsonBool(s, "container_esp", gSet.containerEsp.load());
    gSet.containerChests = jsonBool(s, "container_chests", gSet.containerChests.load());
    gSet.containerAmmo = jsonBool(s, "container_ammo", gSet.containerAmmo.load());
    gSet.containerLlamas = jsonBool(s, "container_llamas", gSet.containerLlamas.load());
    gSet.containerSupply = jsonBool(s, "container_supply", gSet.containerSupply.load());
    gSet.containerVehicles = jsonBool(s, "container_vehicles", gSet.containerVehicles.load());
    gSet.containerVending = jsonBool(s, "container_vending", gSet.containerVending.load()); // 1.78
    gSet.containerCampfires = jsonBool(s, "container_campfires", gSet.containerCampfires.load()); // 1.78
    gSet.containerBarrels = jsonBool(s, "container_barrels", gSet.containerBarrels.load()); // 1.78
    gSet.containerZiplines = jsonBool(s, "container_ziplines", gSet.containerZiplines.load()); // 1.78
    gSet.containerRange = clampFloat(jsonFloat(s, "container_range", gSet.containerRange.load()), 20.f, 500.f);
    gSet.containerDistance = jsonBool(s, "container_distance", gSet.containerDistance.load());
    gSet.radarContainers = jsonBool(s, "radar_containers", gSet.radarContainers.load());
    app::gMenuScale = clampInt(static_cast<int>(jsonFloat(s, "menu_scale", static_cast<float>(app::gMenuScale.load()))), 80, 140);
    if (s.contains("name_filter") && s["name_filter"].is_string()) {
        const std::string f = s["name_filter"].get<std::string>();
        const size_t n = f.size() < 31 ? f.size() : 31;
        for (size_t i = 0; i < n; ++i) gSet.nameFilter[i].store(f[i]);
        gSet.nameFilter[n].store('\0');
    }
}

void setNameFilter(const std::string& text)
{
    const size_t n = text.size() < 31 ? text.size() : 31;
    for (size_t i = 0; i < n; ++i) gSet.nameFilter[i].store(text[i]);
    gSet.nameFilter[n].store('\0');
}

static std::string nameFilterString()
{
    std::string out;
    for (int i = 0; i < 31; ++i) {
        const char c = gSet.nameFilter[i].load();
        if (c == 0) break;
        out.push_back(c);
    }
    return out;
}

// 1.21: reset every setting to its compiled default (used by "Reset to defaults").
// std::atomic members are not copy-assignable, so each field is assigned directly.
void resetSettingsDefaults()
{
    gSet.menuKey = VK_INSERT; gSet.aimKey = VK_RBUTTON; gSet.aimKey2 = 0; gSet.aimKey2Hitbox = 0; gSet.triggerKey = VK_XBUTTON2; // 1.79 / 1.86
    gSet.esp = true; gSet.box = true; gSet.snaplines = false; gSet.names = true; gSet.distance = true; gSet.distanceUnit = 0; // 1.86
    gSet.skeleton = true; gSet.teamCheck = true; gSet.showBots = false; gSet.showDbno = true;
    gSet.aimbot = false; gSet.triggerbot = false;
    gSet.aimFov = 140.f; gSet.aimSmooth = 8.f; gSet.maxDistance = 400.f; gSet.triggerRadius = 4.f;
    gSet.triggerDelay = 120; gSet.triggerCooldownMs = 60; gSet.triggerBurst = 1; gSet.triggerNoReload = true; gSet.boxStyle = 0; gSet.badges = true; gSet.visibleOnly = false; // 1.86 / 1.89
    gSet.radar = true; gSet.radarCone = true; gSet.radarConeLength = 100; gSet.radarRings = true; gSet.radarBorderOnly = false; gSet.smartRadar = true; // 1.86
    gSet.radarSize = 170.f; gSet.radarRange = 150.f; gSet.fovCircle = true; gSet.fovArrows = true;
    gSet.hud = true; gSet.humanize = true; gSet.humanizeJitter = 0.45f; gSet.humanizeCurve = 1;
    gSet.aimReactionMs = 110; gSet.aimSwitchDelayMs = 0; gSet.aimHitbox = 0; gSet.aimPrediction = true; gSet.aimSticky = 120.f; gSet.aimLeadPct = 100; // 1.88 / 1.90
    gSet.aimDeadzone = 0.f; gSet.deadzoneCircle = false; gSet.aimMaxSpeed = 60.f; gSet.fovFill = false; // 1.79
    gSet.aimWeaponProfiles = false; gSet.aimProjectile = false; // 1.78
    for (int i = 0; i < 6; ++i) {
        gSet.aimProfiles[i].fov = 140.f;
        gSet.aimProfiles[i].smooth = 8.f;
        gSet.aimProfiles[i].hitbox = 0;
    }
    gSet.triggerScopedOnly = false; gSet.triggerHeadOnly = false; gSet.triggerNeverWhileLmb = true; // 1.78
    gSet.triggerShotgunOnly = false; gSet.triggerMaxDistance = 0.f; // 1.79
    gSet.triggerHumanize = true; gSet.triggerHoldMs = 45; gSet.panicKey = VK_END; gSet.aimToggle = false;
    gSet.panicDisableKey = VK_F12; gSet.fpsCap = 60; gSet.renderScale = 100;
    // 1.25: crosshair, smoothing, sound, strip defaults.
    gSet.crosshairOn = false;
    gSet.crosshairCycleKey = 0;
    gSet.crosshairStyle = 0;
    gSet.snaplineStyle = 0; gSet.fpsGraph = false;
    gSet.snaplineEnd = 0; gSet.snaplineVisibleOnly = false; // 1.83
    gSet.hitMarker = false; gSet.fovPulse = false;
    gSet.streamProof = true; gSet.autoUnbind = true;
    gSet.presetCycleKey = 0; gSet.autoSave = true; gSet.sessionClock = true;
    gSet.aimPriority = 0;
    gSet.radarCycleKey = 0;
    gSet.maxNameChars = 0; gSet.spectatorAlert = true;
    gSet.radarTrails = true;
    gSet.skeletonWidthPct = 100; gSet.skeletonColorMode = 0;
    gSet.skeletonStyle = 2; gSet.skeletonRange = 0.f; // 1.85
    gSet.boxFillPct = 30;
    gSet.boxRadiusPx = 0; gSet.fovCircleStyle = 0; gSet.boxThickness = 1.8f;
    gSet.nearEmphasis = false; gSet.nearRange = 75.f; // 1.84
    gSet.triggerFireMode = 0; gSet.triggerTapMs = 250;
    gSet.zenHud = false;
    gSet.textPill = true;
    gSet.crosshairHideMenu = true;
    gSet.hitStreak = true;
    gSet.knockedTintOn = true;
    gSet.radarThreatOn = true;
    gSet.snaplineWidth = 2; gSet.crosshairSize = 7.f; gSet.crosshairThickness = 2.f;
    gSet.hitChainMs = 1000;
    gSet.crosshairGap = 3.f; gSet.crosshairColor = 0;
    gSet.crosshairDot = false; gSet.crosshairOutline = false; gSet.hitMarkerStyle = 0; gSet.hitMarkerSize = 7.f; gSet.hitMarkerMs = 180; // 1.87 / 1.89
    gSet.aimSmoothPercent = 0;
    gSet.soundAlerts = false; gSet.soundVolume = 70;
    gSet.hudStrip = true; gSet.selfHud = false; // 1.90
    gSet.triggerRequireAim = false; gSet.headDot = false; gSet.espToggleKey = VK_INSERT;
    gSet.headShape = 0; gSet.headSize = 3.4f; // 1.83
    gSet.aimBotToggleKey = VK_DELETE;
    gSet.autoUpdateOffsets = true; gSet.autoUpdate = true;
    gSet.spectators = true; gSet.lootEsp = false; gSet.minDistance = 0.f;
    gSet.teamColors = true; gSet.rgbAccent = true; gSet.autoPlay = true; gSet.targetHud = true; gSet.zeroDecrypt = false;
    gSet.themeId = 0; gSet.nullAimFallback = true; gSet.radarPulse = true; gSet.advancedView = false;
    gSet.reduceMotion = false;
    gSet.onboardingDone = false;
    gSet.radarCompass = true; gSet.radarNorthUp = false;
    gSet.radarGrid = false; gSet.radarCorner = 0; gSet.radarShape = 0; // 1.78 / 1.89
    gSet.radarDistance = false; gSet.radarBlipPct = 100; gSet.radarOpacity = 100; // 1.82
    gSet.radarBearing = false; gSet.radarBlipOutline = false; // 1.83
    gSet.radarBlipStyle = 0; gSet.radarFade = false; // 1.85
    gSet.battleMode = false; gSet.battleModeRange = 60.f; gSet.compassBar = false; // 1.79
    gSet.lootMinRarity = 0; gSet.lootMaxDistance = 250.f; gSet.lootDistance = true;
    gSet.dimHidden = true;
    gSet.healthBar = true; gSet.shieldBar = true; gSet.overshieldBar = true;
    gSet.vitalsSegmented = false; gSet.vitalsRight = false; // 1.83
    gSet.showPlatform = true; gSet.showKills = false; gSet.showWeapon = false;
    gSet.aimVisibleOnly = false; gSet.triggerVisibleOnly = false;
    gSet.lootWeapons = true; gSet.lootAmmo = true; gSet.lootHeals = true;
    gSet.lootMaterials = true; gSet.lootOther = true; gSet.radarLoot = false;
    gSet.lootThrowables = true; gSet.lootConsumables = true; gSet.lootTraps = true; // 1.80
    gSet.smartHeals = false; gSet.smartHealthThreshold = 75; gSet.smartShieldThreshold = 75;
    gSet.lootAdsHide = false;
    gSet.lootFov = false; gSet.lootFovRadius = 300.f; gSet.lootFovCircle = true; // 1.81
    gSet.lootDotMode = false; gSet.lootDotSize = 3.f;
    gSet.targetLine = false; gSet.fovArrowRadius = 0.f; gSet.fovArrowSize = 7.f;
    gSet.fovArrowDistance = false;
    gSet.fovArrowStyle = 0; // 1.84
    gSet.showAmmo = false; gSet.stormEsp = true;
    gSet.showState = true;
    gSet.showTeam = false; // 1.80
    gSet.showVitalsText = false; // 1.81
    gSet.showLevel = true;
    gSet.lootRifles = true; gSet.lootShotguns = true; gSet.lootSmgs = true;
    gSet.lootPistols = true; gSet.lootSnipers = true; gSet.lootOtherGuns = true;
    gSet.lootAmmoLight = true; gSet.lootAmmoMedium = true; gSet.lootAmmoHeavy = true;
    gSet.lootAmmoShells = true; gSet.lootAmmoRockets = true; gSet.lootAmmoOther = true;
    gSet.containerEsp = false; gSet.containerChests = true; gSet.containerAmmo = true;
    gSet.containerLlamas = true; gSet.containerSupply = true; gSet.containerVehicles = true;
    gSet.containerVending = true; gSet.containerCampfires = true; gSet.containerBarrels = true;
    gSet.containerZiplines = true; // 1.78
    gSet.containerRange = 200.f; gSet.containerDistance = true; gSet.radarContainers = false;
    app::gMenuScale = 100;
    for (int i = 0; i < 32; ++i) gSet.nameFilter[i].store(0);
}

bool saveSettings(const std::string& path)
{
    std::lock_guard<std::mutex> lock(gConfigFileMtx);
    std::ifstream in(path);
    if (!in) return false;
    nlohmann::json j;
    try {
        in >> j;
    } catch (const std::exception&) {
        return false;
    }
    in.close();

    j["settings"] = {
        { "menu_key", gSet.menuKey.load() },
        { "aim_key", gSet.aimKey.load() },
        { "aim_key_2", gSet.aimKey2.load() }, // 1.79
        { "aim_key2_hitbox", gSet.aimKey2Hitbox.load() }, // 1.86
        { "trigger_key", gSet.triggerKey.load() },
        { "esp_enabled", gSet.esp.load() },
        { "box", gSet.box.load() },
        { "box_style", gSet.boxStyle.load() },
        { "badges", gSet.badges.load() },
        { "visible_only", gSet.visibleOnly.load() },
        { "snaplines", gSet.snaplines.load() },
        { "names", gSet.names.load() },
        { "distance", gSet.distance.load() },
        { "distance_unit", gSet.distanceUnit.load() }, // 1.86
        { "skeleton", gSet.skeleton.load() },
        { "team_check", gSet.teamCheck.load() },
        { "show_bots", gSet.showBots.load() },
        { "show_dbno", gSet.showDbno.load() },
        { "aimbot", gSet.aimbot.load() },
        { "triggerbot", gSet.triggerbot.load() },
        { "aim_fov", gSet.aimFov.load() },
        { "aim_smooth", gSet.aimSmooth.load() },
        { "max_distance", gSet.maxDistance.load() },
        { "trigger_radius", gSet.triggerRadius.load() },
        { "trigger_delay_ms", gSet.triggerDelay.load() },
        { "trigger_cooldown_ms", gSet.triggerCooldownMs.load() }, // 1.86
        { "trigger_burst", gSet.triggerBurst.load() }, // 1.89
        { "trigger_no_reload", gSet.triggerNoReload.load() }, // 1.89
        { "radar", gSet.radar.load() },
        { "radar_cone", gSet.radarCone.load() },
        { "radar_cone_length", gSet.radarConeLength.load() }, // 1.86
        { "radar_rings", gSet.radarRings.load() }, // 1.86
        { "radar_border_only", gSet.radarBorderOnly.load() }, // 1.86
        { "smart_radar", gSet.smartRadar.load() },
        { "radar_size", gSet.radarSize.load() },
        { "radar_range", gSet.radarRange.load() },
        { "fov_circle", gSet.fovCircle.load() },
        { "fov_arrows", gSet.fovArrows.load() },
        { "hud", gSet.hud.load() },
        { "humanize", gSet.humanize.load() },
        { "humanize_jitter", gSet.humanizeJitter.load() },
        { "humanize_curve", gSet.humanizeCurve.load() },
        { "aim_reaction_ms", gSet.aimReactionMs.load() },
        { "aim_switch_delay_ms", gSet.aimSwitchDelayMs.load() }, // 1.88
        { "aim_hitbox", gSet.aimHitbox.load() },
        { "aim_prediction", gSet.aimPrediction.load() },
        { "aim_sticky", gSet.aimSticky.load() },
        { "aim_lead_pct", gSet.aimLeadPct.load() }, // 1.90
        { "aim_deadzone", gSet.aimDeadzone.load() }, // 1.79
        { "deadzone_circle", gSet.deadzoneCircle.load() },
        { "aim_max_speed", gSet.aimMaxSpeed.load() },
        { "fov_fill", gSet.fovFill.load() },
        { "trigger_humanize", gSet.triggerHumanize.load() },
        { "trigger_hold_ms", gSet.triggerHoldMs.load() },
        { "panic_key", gSet.panicKey.load() },
        { "panic_disable_key", gSet.panicDisableKey.load() },
        { "fps_cap", gSet.fpsCap.load() },
        { "render_scale", gSet.renderScale.load() },
        { "crosshair_on", gSet.crosshairOn.load() },
        { "crosshair_cycle_key", gSet.crosshairCycleKey.load() },
        { "snapline_style", gSet.snaplineStyle.load() },
        { "snapline_end", gSet.snaplineEnd.load() }, // 1.83
        { "snapline_visible_only", gSet.snaplineVisibleOnly.load() }, // 1.83
        { "fps_graph", gSet.fpsGraph.load() },
        { "hit_marker", gSet.hitMarker.load() },
        { "fov_pulse", gSet.fovPulse.load() },
        { "stream_proof", gSet.streamProof.load() },
        { "auto_unbind", gSet.autoUnbind.load() },
        { "preset_cycle_key", gSet.presetCycleKey.load() },
        { "auto_save", gSet.autoSave.load() },
        { "aim_priority", gSet.aimPriority.load() },
        { "radar_cycle_key", gSet.radarCycleKey.load() },
        { "max_name_chars", gSet.maxNameChars.load() },
        { "spectator_alert", gSet.spectatorAlert.load() },
        { "radar_trails", gSet.radarTrails.load() },
        { "skeleton_width_pct", gSet.skeletonWidthPct.load() },
        { "skeleton_color_mode", gSet.skeletonColorMode.load() },
        { "skeleton_style", gSet.skeletonStyle.load() }, // 1.85
        { "skeleton_range", gSet.skeletonRange.load() }, // 1.85
        { "box_fill_pct", gSet.boxFillPct.load() },
        { "box_radius_px", gSet.boxRadiusPx.load() },
        { "box_thickness", gSet.boxThickness.load() },
        { "near_emphasis", gSet.nearEmphasis.load() }, // 1.84
        { "near_range", gSet.nearRange.load() }, // 1.84
        { "fov_circle_style", gSet.fovCircleStyle.load() },
        { "trigger_fire_mode", gSet.triggerFireMode.load() },
        { "trigger_tap_ms", gSet.triggerTapMs.load() },
        { "zen_hud", gSet.zenHud.load() },
        { "text_pill", gSet.textPill.load() },
        { "crosshair_hide_menu", gSet.crosshairHideMenu.load() },
        { "hit_streak", gSet.hitStreak.load() },
        { "knocked_tint", gSet.knockedTintOn.load() },
        { "radar_threat", gSet.radarThreatOn.load() },
        { "snapline_width", gSet.snaplineWidth.load() },
        { "hit_chain_ms", gSet.hitChainMs.load() },
        { "session_clock", gSet.sessionClock.load() },
        { "crosshair_style", gSet.crosshairStyle.load() },
        { "crosshair_size", gSet.crosshairSize.load() },
        { "crosshair_thickness", gSet.crosshairThickness.load() },
        { "crosshair_gap", gSet.crosshairGap.load() },
        { "crosshair_color", gSet.crosshairColor.load() },
        { "crosshair_dot", gSet.crosshairDot.load() }, // 1.87
        { "crosshair_outline", gSet.crosshairOutline.load() }, // 1.87
        { "hit_marker_style", gSet.hitMarkerStyle.load() }, // 1.87
        { "hit_marker_size", gSet.hitMarkerSize.load() }, // 1.87
        { "hit_marker_ms", gSet.hitMarkerMs.load() }, // 1.89
        { "aim_smooth_percent", gSet.aimSmoothPercent.load() },
        { "sound_alerts", gSet.soundAlerts.load() },
        { "sound_volume", gSet.soundVolume.load() },
        { "hud_strip", gSet.hudStrip.load() },
        { "self_hud", gSet.selfHud.load() }, // 1.90
        { "aim_toggle", gSet.aimToggle.load() },
        { "trigger_require_aim", gSet.triggerRequireAim.load() },
        { "head_dot", gSet.headDot.load() },
        { "head_shape", gSet.headShape.load() },
        { "head_size", gSet.headSize.load() },
        { "esp_toggle_key", gSet.espToggleKey.load() },
        { "aim_toggle_key", gSet.aimBotToggleKey.load() },
        { "auto_update_offsets", gSet.autoUpdateOffsets.load() },
        { "auto_update", gSet.autoUpdate.load() },
        { "spectators", gSet.spectators.load() },
        { "loot_esp", gSet.lootEsp.load() },
        { "min_distance", gSet.minDistance.load() },
        { "team_colors", gSet.teamColors.load() },
        { "rgb_accent", gSet.rgbAccent.load() }, { "auto_play", gSet.autoPlay.load() }, { "target_hud", gSet.targetHud.load() },
        { "zero_decrypt", gSet.zeroDecrypt.load() },
        { "null_aim_fallback", gSet.nullAimFallback.load() },
        { "theme_id", gSet.themeId.load() },
        { "reduce_motion", gSet.reduceMotion.load() },
        { "radar_pulse", gSet.radarPulse.load() },
        { "onboarding_done", gSet.onboardingDone.load() },
        { "radar_compass", gSet.radarCompass.load() },
        { "radar_north_up", gSet.radarNorthUp.load() },
        { "loot_min_rarity", gSet.lootMinRarity.load() },
        { "loot_max_distance", gSet.lootMaxDistance.load() },
        { "loot_distance", gSet.lootDistance.load() },
        { "dim_hidden", gSet.dimHidden.load() },
        { "health_bar", gSet.healthBar.load() },
        { "shield_bar", gSet.shieldBar.load() },
        { "overshield_bar", gSet.overshieldBar.load() },
        { "vitals_segmented", gSet.vitalsSegmented.load() }, // 1.83
        { "vitals_right", gSet.vitalsRight.load() }, // 1.83
        { "show_platform", gSet.showPlatform.load() },
        { "show_kills", gSet.showKills.load() },
        { "show_weapon", gSet.showWeapon.load() },
        { "aim_visible_only", gSet.aimVisibleOnly.load() },
        { "trigger_visible_only", gSet.triggerVisibleOnly.load() },
        { "loot_weapons", gSet.lootWeapons.load() },
        { "loot_ammo", gSet.lootAmmo.load() },
        { "loot_heals", gSet.lootHeals.load() },
        { "loot_materials", gSet.lootMaterials.load() },
        { "loot_other", gSet.lootOther.load() },
        { "loot_throwables", gSet.lootThrowables.load() }, // 1.80
        { "loot_consumables", gSet.lootConsumables.load() },
        { "loot_traps", gSet.lootTraps.load() },
        { "smart_heals", gSet.smartHeals.load() },
        { "smart_health_threshold", gSet.smartHealthThreshold.load() },
        { "smart_shield_threshold", gSet.smartShieldThreshold.load() },
        { "loot_ads_hide", gSet.lootAdsHide.load() },
        { "loot_fov", gSet.lootFov.load() }, // 1.81
        { "loot_fov_radius", gSet.lootFovRadius.load() },
        { "loot_fov_circle", gSet.lootFovCircle.load() },
        { "loot_dot_mode", gSet.lootDotMode.load() },
        { "loot_dot_size", gSet.lootDotSize.load() },
        { "target_line", gSet.targetLine.load() },
        { "fov_arrow_radius", gSet.fovArrowRadius.load() },
        { "fov_arrow_size", gSet.fovArrowSize.load() },
        { "fov_arrow_distance", gSet.fovArrowDistance.load() },
        { "fov_arrow_style", gSet.fovArrowStyle.load() }, // 1.84
        { "radar_loot", gSet.radarLoot.load() },
        { "show_ammo", gSet.showAmmo.load() },
        { "storm_esp", gSet.stormEsp.load() },
        { "show_state", gSet.showState.load() },
        { "show_team", gSet.showTeam.load() }, // 1.80
        { "show_vitals_text", gSet.showVitalsText.load() }, // 1.81
        { "show_level", gSet.showLevel.load() },
        { "loot_rifles", gSet.lootRifles.load() },
        { "loot_shotguns", gSet.lootShotguns.load() },
        { "loot_smgs", gSet.lootSmgs.load() },
        { "loot_pistols", gSet.lootPistols.load() },
        { "loot_snipers", gSet.lootSnipers.load() },
        { "loot_other_guns", gSet.lootOtherGuns.load() },
        { "loot_ammo_light", gSet.lootAmmoLight.load() },
        { "loot_ammo_medium", gSet.lootAmmoMedium.load() },
        { "loot_ammo_heavy", gSet.lootAmmoHeavy.load() },
        { "loot_ammo_shells", gSet.lootAmmoShells.load() },
        { "loot_ammo_rockets", gSet.lootAmmoRockets.load() },
        { "loot_ammo_other", gSet.lootAmmoOther.load() },
        { "container_esp", gSet.containerEsp.load() },
        { "container_chests", gSet.containerChests.load() },
        { "container_ammo", gSet.containerAmmo.load() },
        { "container_llamas", gSet.containerLlamas.load() },
        { "container_supply", gSet.containerSupply.load() },
        { "container_vehicles", gSet.containerVehicles.load() },
        { "container_range", gSet.containerRange.load() },
        { "container_distance", gSet.containerDistance.load() },
        { "radar_containers", gSet.radarContainers.load() },
        { "menu_scale", app::gMenuScale.load() },
        { "name_filter", std::string(gSet.nameFilter[0].load() == 0 ? "" : nameFilterString()) },
        { "aim_weapon_profiles", gSet.aimWeaponProfiles.load() }, // 1.78
        { "aim_projectile", gSet.aimProjectile.load() },
        { "trigger_scoped_only", gSet.triggerScopedOnly.load() },
        { "trigger_head_only", gSet.triggerHeadOnly.load() },
        { "trigger_never_lmb", gSet.triggerNeverWhileLmb.load() },
        { "trigger_shotgun_only", gSet.triggerShotgunOnly.load() }, // 1.79
        { "trigger_max_distance", gSet.triggerMaxDistance.load() },
        { "container_vending", gSet.containerVending.load() },
        { "container_campfires", gSet.containerCampfires.load() },
        { "container_barrels", gSet.containerBarrels.load() },
        { "container_ziplines", gSet.containerZiplines.load() },
        { "radar_grid", gSet.radarGrid.load() },
        { "radar_corner", gSet.radarCorner.load() },
        { "radar_shape", gSet.radarShape.load() }, // 1.89
        { "radar_distance", gSet.radarDistance.load() },
        { "radar_blip_pct", gSet.radarBlipPct.load() },
        { "radar_opacity", gSet.radarOpacity.load() },
        { "radar_bearing", gSet.radarBearing.load() }, // 1.83
        { "radar_blip_outline", gSet.radarBlipOutline.load() }, // 1.83
        { "radar_blip_style", gSet.radarBlipStyle.load() }, // 1.85
        { "radar_fade", gSet.radarFade.load() }, // 1.85
        { "battle_mode", gSet.battleMode.load() }, // 1.79
        { "battle_mode_range", gSet.battleModeRange.load() },
        { "compass_bar", gSet.compassBar.load() }
    };
    for (int i = 0; i < 6; ++i) {
        const std::string p = "aim_profile_" + std::to_string(i) + "_";
        j["settings"][p + "fov"] = gSet.aimProfiles[i].fov.load();
        j["settings"][p + "smooth"] = gSet.aimProfiles[i].smooth.load();
        j["settings"][p + "hitbox"] = gSet.aimProfiles[i].hitbox.load();
    }

    j["ui"] = { { "advanced", gSet.advancedView.load() } };

    // 1.7: atomic save (temp + MoveFileExW replace) so a crash or a concurrent
    // offsets refresh can never leave a half-written offsets.json.
    const std::string text = j.dump(2) + "\n";
    const std::string temp = path + ".tmp";
    const std::wstring wideTemp = widen(temp);
    HANDLE file = CreateFileW(wideTemp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool wrote = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr)
        && written == text.size();
    if (wrote) FlushFileBuffers(file);
    CloseHandle(file);
    if (!wrote) { DeleteFileW(wideTemp.c_str()); return false; }
    return MoveFileExW(wideTemp.c_str(), widen(path).c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}


std::string stateJson(const State& state, const std::string& offsetsBuild)
{
    nlohmann::json j;
    j["version"] = versionString();
    j["offsets_build"] = offsetsBuild;
    j["list_ok"] = state.listOk;
    j["players"] = nlohmann::json::array();
    for (const auto& p : state.players) {
        nlohmann::json pj;
        pj["name"] = p.name;
        pj["team"] = p.team;
        pj["distance"] = p.distance;
        pj["self"] = p.self;
        pj["bot"] = p.bot;
        pj["dbno"] = p.dbno;
        pj["visible"] = p.visible;
        pj["spectators"] = p.spectators;
        pj["health"] = p.health;
        pj["max_health"] = p.maxHealth;
        pj["shield"] = p.shield;
        pj["max_shield"] = p.maxShield;
        pj["overshield"] = p.overshield;
        pj["max_overshield"] = p.maxOvershield;
        pj["has_health"] = p.hasHealth;
        pj["has_shield"] = p.hasShield;
        pj["has_overshield"] = p.hasOvershield;
        pj["platform"] = p.platform;
        pj["kills"] = p.kills;
        pj["level"] = p.level;
        pj["weapon"] = p.weapon;
        pj["has_platform"] = p.hasPlatform;
        pj["has_kills"] = p.hasKills;
        pj["has_level"] = p.hasLevel;
        pj["has_weapon"] = p.hasWeapon;
        pj["ammo"] = p.ammo;
        pj["has_ammo"] = p.hasAmmo;
        pj["reloading"] = p.reloading;
        pj["crouched"] = p.crouched;
        pj["sliding"] = p.sliding;
        pj["targeting"] = p.targeting;
        pj["skydiving"] = p.skydiving;
        pj["parachute"] = p.parachute;
        pj["driving"] = p.driving;
        pj["in_storm"] = p.inStorm;
        pj["redeploy"] = p.redeploy;
        pj["jetpack"] = p.jetpack;
        pj["talking"] = p.talking; // 1.78
        pj["rebooting"] = p.rebooting;
        pj["projectile_speed"] = p.projectileSpeed;
        pj["projectile_gravity"] = p.projectileGravity;
        pj["has_projectile"] = p.hasProjectile;
        j["players"].push_back(pj);
    }
    j["loot"] = state.loot.size();
    j["containers"] = state.containers.size();
    j["spectators"] = nlohmann::json::array();
    for (const auto& s : state.spectators) {
        nlohmann::json sj;
        sj["name"] = s.name;
        sj["platform"] = s.platform;
        sj["has_platform"] = s.hasPlatform;
        j["spectators"].push_back(sj);
    }
    j["camera_ok"] = state.camera.valid;
    if (state.zone.valid) {
        nlohmann::json zj;
        zj["valid"] = true;
        zj["phase"] = state.zone.currentPhase + 1;
        zj["phase_count"] = state.zone.phaseCount;
        zj["radius_m"] = state.zone.radiusCm * 0.01f;
        zj["next_radius_m"] = state.zone.nextNextRadiusCm * 0.01f;
        zj["center_x"] = state.zone.centerX;
        zj["center_y"] = state.zone.centerY;
        zj["next_center_x"] = state.zone.nextCenterX;
        zj["next_center_y"] = state.zone.nextCenterY;
        zj["start_shrink_time"] = state.zone.startShrinkTime;
        zj["finish_shrink_time"] = state.zone.finishShrinkTime;
        zj["world_time"] = state.zone.worldTime;
        zj["paused"] = state.zone.paused;
        double localX = 0.0, localY = 0.0;
        bool hasLocal = false;
        for (const auto& p : state.players) {
            if (p.self && p.hasRoot) { localX = p.root.x; localY = p.root.y; hasLocal = true; break; }
        }
        if (!hasLocal && state.camera.valid) {
            localX = state.camera.location.x; localY = state.camera.location.y; hasLocal = true;
        }
        const nf::ZoneView zv = nf::zoneView(state.zone, localX, localY, hasLocal);
        zj["distance_m"] = zv.distanceM;
        zj["inside"] = zv.inside;
        zj["next_distance_m"] = zv.nextDistanceM;
        zj["next_inside"] = zv.nextInside;
        j["zone"] = zj;
    } else {
        j["zone"] = { { "valid", false } };
    }
    return j.dump(2) + "\n";
}

std::string exportProfileJson()
{
    nlohmann::json j;
    j["version"] = versionString();
    j["preset"] = presetName(detectPreset());
    j["settings"] = {
        { "menu_key", gSet.menuKey.load() }, { "aim_key", gSet.aimKey.load() }, { "aim_key_2", gSet.aimKey2.load() }, { "trigger_key", gSet.triggerKey.load() },
        { "aim_key2_hitbox", gSet.aimKey2Hitbox.load() }, // 1.86
        { "esp_enabled", gSet.esp.load() }, { "box", gSet.box.load() }, { "box_style", gSet.boxStyle.load() },
        { "badges", gSet.badges.load() }, { "visible_only", gSet.visibleOnly.load() },
        { "snaplines", gSet.snaplines.load() }, { "names", gSet.names.load() },
        { "distance", gSet.distance.load() },
        { "distance_unit", gSet.distanceUnit.load() }, // 1.86
        { "skeleton", gSet.skeleton.load() },
        { "team_check", gSet.teamCheck.load() }, { "show_bots", gSet.showBots.load() },
        { "show_dbno", gSet.showDbno.load() }, { "aimbot", gSet.aimbot.load() },
        { "triggerbot", gSet.triggerbot.load() }, { "aim_fov", gSet.aimFov.load() },
        { "aim_smooth", gSet.aimSmooth.load() }, { "max_distance", gSet.maxDistance.load() },
        { "trigger_radius", gSet.triggerRadius.load() }, { "trigger_delay_ms", gSet.triggerDelay.load() },
        { "trigger_cooldown_ms", gSet.triggerCooldownMs.load() }, // 1.86
        { "trigger_burst", gSet.triggerBurst.load() }, // 1.89
        { "trigger_no_reload", gSet.triggerNoReload.load() }, // 1.89
        { "radar", gSet.radar.load() }, { "radar_cone", gSet.radarCone.load() },
        { "radar_cone_length", gSet.radarConeLength.load() }, // 1.86
        { "radar_rings", gSet.radarRings.load() }, // 1.86
        { "radar_border_only", gSet.radarBorderOnly.load() }, // 1.86
        { "smart_radar", gSet.smartRadar.load() }, { "radar_size", gSet.radarSize.load() },
        { "radar_range", gSet.radarRange.load() }, { "fov_circle", gSet.fovCircle.load() },
        { "fov_arrows", gSet.fovArrows.load() }, { "hud", gSet.hud.load() },
        { "humanize", gSet.humanize.load() }, { "humanize_jitter", gSet.humanizeJitter.load() },
        { "humanize_curve", gSet.humanizeCurve.load() }, { "aim_reaction_ms", gSet.aimReactionMs.load() },
        { "aim_switch_delay_ms", gSet.aimSwitchDelayMs.load() }, // 1.88
        { "aim_hitbox", gSet.aimHitbox.load() }, { "aim_prediction", gSet.aimPrediction.load() },
        { "aim_sticky", gSet.aimSticky.load() }, { "aim_lead_pct", gSet.aimLeadPct.load() }, // 1.90
        { "trigger_humanize", gSet.triggerHumanize.load() },
        { "aim_deadzone", gSet.aimDeadzone.load() }, { "deadzone_circle", gSet.deadzoneCircle.load() }, // 1.79
        { "aim_max_speed", gSet.aimMaxSpeed.load() }, { "fov_fill", gSet.fovFill.load() },
        { "trigger_hold_ms", gSet.triggerHoldMs.load() }, { "panic_key", gSet.panicKey.load() },
        { "panic_disable_key", gSet.panicDisableKey.load() },
        { "fps_cap", gSet.fpsCap.load() }, { "render_scale", gSet.renderScale.load() },
        { "crosshair_on", gSet.crosshairOn.load() },
        { "crosshair_cycle_key", gSet.crosshairCycleKey.load() },
        { "snapline_style", gSet.snaplineStyle.load() },
        { "snapline_end", gSet.snaplineEnd.load() }, // 1.83
        { "snapline_visible_only", gSet.snaplineVisibleOnly.load() }, // 1.83
        { "fps_graph", gSet.fpsGraph.load() },
        { "hit_marker", gSet.hitMarker.load() },
        { "fov_pulse", gSet.fovPulse.load() },
        { "stream_proof", gSet.streamProof.load() },
        { "auto_unbind", gSet.autoUnbind.load() },
        { "preset_cycle_key", gSet.presetCycleKey.load() },
        { "auto_save", gSet.autoSave.load() },
        { "aim_priority", gSet.aimPriority.load() },
        { "radar_cycle_key", gSet.radarCycleKey.load() },
        { "max_name_chars", gSet.maxNameChars.load() },
        { "spectator_alert", gSet.spectatorAlert.load() },
        { "radar_trails", gSet.radarTrails.load() },
        { "skeleton_width_pct", gSet.skeletonWidthPct.load() },
        { "skeleton_color_mode", gSet.skeletonColorMode.load() },
        { "skeleton_style", gSet.skeletonStyle.load() }, // 1.85
        { "skeleton_range", gSet.skeletonRange.load() }, // 1.85
        { "box_fill_pct", gSet.boxFillPct.load() },
        { "box_radius_px", gSet.boxRadiusPx.load() },
        { "box_thickness", gSet.boxThickness.load() },
        { "near_emphasis", gSet.nearEmphasis.load() }, // 1.84
        { "near_range", gSet.nearRange.load() }, // 1.84
        { "fov_circle_style", gSet.fovCircleStyle.load() },
        { "trigger_fire_mode", gSet.triggerFireMode.load() },
        { "trigger_tap_ms", gSet.triggerTapMs.load() },
        { "zen_hud", gSet.zenHud.load() },
        { "text_pill", gSet.textPill.load() },
        { "crosshair_hide_menu", gSet.crosshairHideMenu.load() },
        { "hit_streak", gSet.hitStreak.load() },
        { "knocked_tint", gSet.knockedTintOn.load() },
        { "radar_threat", gSet.radarThreatOn.load() },
        { "snapline_width", gSet.snaplineWidth.load() },
        { "hit_chain_ms", gSet.hitChainMs.load() },
        { "session_clock", gSet.sessionClock.load() },
        { "crosshair_style", gSet.crosshairStyle.load() },
        { "crosshair_size", gSet.crosshairSize.load() },
        { "crosshair_thickness", gSet.crosshairThickness.load() },
        { "crosshair_gap", gSet.crosshairGap.load() },
        { "crosshair_color", gSet.crosshairColor.load() },
        { "crosshair_dot", gSet.crosshairDot.load() }, // 1.87
        { "crosshair_outline", gSet.crosshairOutline.load() }, // 1.87
        { "hit_marker_style", gSet.hitMarkerStyle.load() }, // 1.87
        { "hit_marker_size", gSet.hitMarkerSize.load() }, // 1.87
        { "hit_marker_ms", gSet.hitMarkerMs.load() }, // 1.89
        { "aim_smooth_percent", gSet.aimSmoothPercent.load() },
        { "sound_alerts", gSet.soundAlerts.load() },
        { "sound_volume", gSet.soundVolume.load() },
        { "hud_strip", gSet.hudStrip.load() },
        { "self_hud", gSet.selfHud.load() }, // 1.90
        { "aim_toggle", gSet.aimToggle.load() }, { "trigger_require_aim", gSet.triggerRequireAim.load() },
        { "head_dot", gSet.headDot.load() }, { "head_shape", gSet.headShape.load() }, { "head_size", gSet.headSize.load() },
        { "esp_toggle_key", gSet.espToggleKey.load() },
        { "aim_toggle_key", gSet.aimBotToggleKey.load() }, { "auto_update_offsets", gSet.autoUpdateOffsets.load() },
        { "auto_update", gSet.autoUpdate.load() },
        { "spectators", gSet.spectators.load() }, { "loot_esp", gSet.lootEsp.load() },
        { "min_distance", gSet.minDistance.load() }, { "team_colors", gSet.teamColors.load() },
        { "rgb_accent", gSet.rgbAccent.load() }, { "auto_play", gSet.autoPlay.load() }, { "target_hud", gSet.targetHud.load() },
        { "zero_decrypt", gSet.zeroDecrypt.load() },
        { "null_aim_fallback", gSet.nullAimFallback.load() },
        { "theme_id", gSet.themeId.load() },
        { "reduce_motion", gSet.reduceMotion.load() },
        { "radar_pulse", gSet.radarPulse.load() },
        { "onboarding_done", gSet.onboardingDone.load() },
        { "radar_compass", gSet.radarCompass.load() },
        { "radar_north_up", gSet.radarNorthUp.load() },
        { "loot_min_rarity", gSet.lootMinRarity.load() },
        { "loot_max_distance", gSet.lootMaxDistance.load() },
        { "loot_distance", gSet.lootDistance.load() },
        { "dim_hidden", gSet.dimHidden.load() },
        { "health_bar", gSet.healthBar.load() },
        { "shield_bar", gSet.shieldBar.load() },
        { "overshield_bar", gSet.overshieldBar.load() },
        { "vitals_segmented", gSet.vitalsSegmented.load() }, // 1.83
        { "vitals_right", gSet.vitalsRight.load() }, // 1.83
        { "show_platform", gSet.showPlatform.load() },
        { "show_kills", gSet.showKills.load() },
        { "show_weapon", gSet.showWeapon.load() },
        { "aim_visible_only", gSet.aimVisibleOnly.load() },
        { "trigger_visible_only", gSet.triggerVisibleOnly.load() },
        { "loot_weapons", gSet.lootWeapons.load() },
        { "loot_ammo", gSet.lootAmmo.load() },
        { "loot_heals", gSet.lootHeals.load() },
        { "loot_materials", gSet.lootMaterials.load() },
        { "loot_other", gSet.lootOther.load() },
        { "loot_throwables", gSet.lootThrowables.load() }, // 1.80
        { "loot_consumables", gSet.lootConsumables.load() },
        { "loot_traps", gSet.lootTraps.load() },
        { "smart_heals", gSet.smartHeals.load() },
        { "smart_health_threshold", gSet.smartHealthThreshold.load() },
        { "smart_shield_threshold", gSet.smartShieldThreshold.load() },
        { "loot_ads_hide", gSet.lootAdsHide.load() },
        { "loot_fov", gSet.lootFov.load() }, // 1.81
        { "loot_fov_radius", gSet.lootFovRadius.load() },
        { "loot_fov_circle", gSet.lootFovCircle.load() },
        { "loot_dot_mode", gSet.lootDotMode.load() },
        { "loot_dot_size", gSet.lootDotSize.load() },
        { "target_line", gSet.targetLine.load() },
        { "fov_arrow_radius", gSet.fovArrowRadius.load() },
        { "fov_arrow_size", gSet.fovArrowSize.load() },
        { "fov_arrow_distance", gSet.fovArrowDistance.load() },
        { "fov_arrow_style", gSet.fovArrowStyle.load() }, // 1.84
        { "radar_loot", gSet.radarLoot.load() },
        { "show_ammo", gSet.showAmmo.load() },
        { "storm_esp", gSet.stormEsp.load() },
        { "show_state", gSet.showState.load() },
        { "show_team", gSet.showTeam.load() }, // 1.80
        { "show_vitals_text", gSet.showVitalsText.load() }, // 1.81
        { "show_level", gSet.showLevel.load() },
        { "loot_rifles", gSet.lootRifles.load() },
        { "loot_shotguns", gSet.lootShotguns.load() },
        { "loot_smgs", gSet.lootSmgs.load() },
        { "loot_pistols", gSet.lootPistols.load() },
        { "loot_snipers", gSet.lootSnipers.load() },
        { "loot_other_guns", gSet.lootOtherGuns.load() },
        { "loot_ammo_light", gSet.lootAmmoLight.load() },
        { "loot_ammo_medium", gSet.lootAmmoMedium.load() },
        { "loot_ammo_heavy", gSet.lootAmmoHeavy.load() },
        { "loot_ammo_shells", gSet.lootAmmoShells.load() },
        { "loot_ammo_rockets", gSet.lootAmmoRockets.load() },
        { "loot_ammo_other", gSet.lootAmmoOther.load() },
        { "container_esp", gSet.containerEsp.load() },
        { "container_chests", gSet.containerChests.load() },
        { "container_ammo", gSet.containerAmmo.load() },
        { "container_llamas", gSet.containerLlamas.load() },
        { "container_supply", gSet.containerSupply.load() },
        { "container_vehicles", gSet.containerVehicles.load() },
        { "container_range", gSet.containerRange.load() },
        { "container_distance", gSet.containerDistance.load() },
        { "radar_containers", gSet.radarContainers.load() },
        { "menu_scale", app::gMenuScale.load() },
        { "name_filter", std::string(gSet.nameFilter[0].load() == 0 ? "" : nameFilterString()) },
        { "aim_weapon_profiles", gSet.aimWeaponProfiles.load() }, // 1.78
        { "aim_projectile", gSet.aimProjectile.load() },
        { "trigger_scoped_only", gSet.triggerScopedOnly.load() },
        { "trigger_head_only", gSet.triggerHeadOnly.load() },
        { "trigger_never_lmb", gSet.triggerNeverWhileLmb.load() },
        { "trigger_shotgun_only", gSet.triggerShotgunOnly.load() }, // 1.79
        { "trigger_max_distance", gSet.triggerMaxDistance.load() },
        { "container_vending", gSet.containerVending.load() },
        { "container_campfires", gSet.containerCampfires.load() },
        { "container_barrels", gSet.containerBarrels.load() },
        { "container_ziplines", gSet.containerZiplines.load() },
        { "radar_grid", gSet.radarGrid.load() },
        { "radar_corner", gSet.radarCorner.load() },
        { "radar_shape", gSet.radarShape.load() }, // 1.89
        { "radar_distance", gSet.radarDistance.load() },
        { "radar_blip_pct", gSet.radarBlipPct.load() },
        { "radar_opacity", gSet.radarOpacity.load() },
        { "radar_bearing", gSet.radarBearing.load() }, // 1.83
        { "radar_blip_outline", gSet.radarBlipOutline.load() }, // 1.83
        { "radar_blip_style", gSet.radarBlipStyle.load() }, // 1.85
        { "radar_fade", gSet.radarFade.load() }, // 1.85
        { "battle_mode", gSet.battleMode.load() }, // 1.79
        { "battle_mode_range", gSet.battleModeRange.load() },
        { "compass_bar", gSet.compassBar.load() }
    };
    for (int i = 0; i < 6; ++i) {
        const std::string p = "aim_profile_" + std::to_string(i) + "_";
        j["settings"][p + "fov"] = gSet.aimProfiles[i].fov.load();
        j["settings"][p + "smooth"] = gSet.aimProfiles[i].smooth.load();
        j["settings"][p + "hitbox"] = gSet.aimProfiles[i].hitbox.load();
    }
    return j.dump(2) + "\n";
}

bool importProfileJsonText(const std::string& text, std::string& error)
{
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(text);
    } catch (const std::exception& e) {
        error = std::string("not valid JSON: ") + e.what();
        return false;
    }
    if (!j.is_object()) {
        error = "bundle root must be an object";
        return false;
    }
    if (j.contains("settings") && j["settings"].is_object()) {
        loadSettings(j);
        return true;
    }
    if (j.contains("aim_fov") || j.contains("esp_enabled") || j.contains("menu_key")) {
        // bare settings object
        nlohmann::json wrapped = nlohmann::json::object();
        wrapped["settings"] = j;
        loadSettings(wrapped);
        return true;
    }
    error = "bundle has no settings object";
    return false;
}

// 1.24: shareable profile blob ("NF1:" + base64(gzip)). The gzip wrapper and
// the base64 live in profile_codec.hpp (pure, tested); this only glues the
// settings bundle to it and funnels the result through the same import path
// as --import-profile so validation stays in one place.
std::string exportProfileBlob()
{
    return nf::profile::encodeProfileBlob(exportProfileJson());
}

bool importProfileBlobText(const std::string& text, std::string& error)
{
    std::string json;
    if (!nf::profile::decodeProfileBlob(text, json)) {
        error = "not a nightfall profile blob";
        return false;
    }
    return importProfileJsonText(json, error);
}

// 1.24: clipboard (CF_TEXT) helpers. The app owns no window here, so the
// clipboard is opened against nullptr; a failed open (clipboard locked by
// another process) reports false instead of silently dropping the profile.
bool copyTextToClipboard(const std::string& text)
{
    if (!OpenClipboard(nullptr)) return false;
    if (!EmptyClipboard()) { CloseClipboard(); return false; }
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
    if (!mem) { CloseClipboard(); return false; }
    char* dst = static_cast<char*>(GlobalLock(mem));
    if (!dst) { GlobalFree(mem); CloseClipboard(); return false; }
    std::memcpy(dst, text.c_str(), text.size() + 1);
    GlobalUnlock(mem);
    // On success the system owns the allocation; on failure free it.
    const bool set = SetClipboardData(CF_TEXT, mem) != nullptr;
    if (!set) GlobalFree(mem);
    CloseClipboard();
    return set;
}

std::string clipboardText()
{
    if (!OpenClipboard(nullptr)) return {};
    std::string out;
    HANDLE h = GetClipboardData(CF_TEXT);
    if (h) {
        const char* src = static_cast<const char*>(GlobalLock(h));
        if (src) {
            out = src; // CF_TEXT is NUL-terminated
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}

// 1.24: profile file save/load via std::filesystem. The saved file is the
// readable JSON bundle; loading accepts a JSON bundle or a NF1: blob either
// way, so a file that was pasted around and re-saved still imports.
// 1.64: quick-slot file names. Slot files live next to the exe as
// nightfall-slot-N.txt so they survive folder moves with the install.
std::string profileSlotPath(const std::string& exeDirFile, int slot)
{
    if (slot < 1 || slot > 3) return "";
    const std::string base = exeDirFile.substr(0, exeDirFile.find("nightfall-profile.txt"));
    if (base.size() != exeDirFile.size()) return base + "nightfall-slot-" + std::to_string(slot) + ".txt";
    return "";
}

bool exportProfileFile(const std::string& path)
{
    try {
        const std::filesystem::path fsPath = widen(path);
        std::filesystem::create_directories(fsPath.parent_path());
        std::ofstream out(fsPath, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        const std::string text = exportProfileJson();
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        return out.good();
    } catch (const std::exception&) {
        return false;
    }
}

bool importProfileFile(const std::string& path, std::string& error)
{
    try {
        std::ifstream in(std::filesystem::path(widen(path)), std::ios::binary);
        if (!in) {
            error = "cannot read " + path;
            return false;
        }
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        // 1.66: a JSON bundle starts with '{' (even if a string inside it
        // happens to contain "NF1:"); only non-JSON files go to the blob path.
        size_t first = 0;
        while (first < text.size() && (text[first] == ' ' || text[first] == '\t'
                   || text[first] == '\r' || text[first] == '\n'))
            ++first;
        if (first < text.size() && text[first] == '{') return importProfileJsonText(text, error);
        if (text.find("NF1:") != std::string::npos) return importProfileBlobText(text, error);
        return importProfileJsonText(text, error);
    } catch (const std::exception& e) {
        error = std::string("profile file failed: ") + e.what();
        return false;
    }
}

std::string offsetsAgeText(long long mtimeSeconds, long long nowSeconds, const std::string& build)
{
    std::string label = build.empty() ? "unknown build" : build;
    if (mtimeSeconds <= 0 || nowSeconds <= 0) return "offsets " + label + " · age unknown";
    long long age = nowSeconds - mtimeSeconds;
    if (age < 0) age = 0;
    const long long days = age / 86400;
    if (days <= 0) return "offsets " + label + " · updated today";
    return "offsets " + label + " · updated " + std::to_string(days) + (days == 1 ? " day ago" : " days ago");
}

int nextToggleState(int current)
{
    return current ? 0 : 1;
}

// ---- presets ---------------------------------------------------------------

namespace {

struct PresetValues {
    bool esp, box, skeleton, names, distance, snaplines, teamCheck, showBots, showDbno;
    bool aimbot, fovCircle, fovArrows, triggerbot, radar, radarCone, smartRadar, hud;
    float aimFov, aimSmooth, triggerRadius, maxDistance, radarRange;
    int triggerDelay;
    bool humanize, aimPrediction, triggerHumanize, aimToggle, triggerRequireAim, headDot;
    float humanizeJitter, aimSticky;
    int humanizeCurve, aimReactionMs, aimHitbox, triggerHoldMs;
};

PresetValues presetValues(int preset)
{
    PresetValues v{};
    v.teamCheck = true;
    v.showBots = false;
    v.showDbno = true;
    v.aimbot = true;
    v.aimHitbox = 0;
    v.aimPrediction = true;
    v.triggerHumanize = true;
    v.triggerHoldMs = 45;
    v.humanize = true;
    v.radarCone = true;
    v.smartRadar = true;
    v.fovArrows = true;

    switch (preset) {
    case 0:
        v.esp = false; v.box = false; v.skeleton = false; v.names = false;
        v.distance = false; v.snaplines = false; v.showDbno = false;
        v.aimFov = 45.f; v.aimSmooth = 24.f; v.fovCircle = false;
        v.triggerbot = false; v.triggerDelay = 180; v.triggerRadius = 2.f;
        v.maxDistance = 180.f; v.radar = false; v.radarRange = 50.f; v.hud = false;
        v.humanizeJitter = 0.6f; v.humanizeCurve = 2; v.aimReactionMs = 160; v.aimSticky = 80.f;
        v.aimToggle = true;
        break;
    case 1:
        v.esp = true; v.box = true; v.skeleton = false; v.names = false;
        v.distance = true; v.snaplines = false;
        v.aimFov = 85.f; v.aimSmooth = 16.f; v.fovCircle = false;
        v.triggerbot = false; v.triggerDelay = 140; v.triggerRadius = 3.f;
        v.maxDistance = 250.f; v.radar = true; v.radarRange = 70.f; v.hud = true;
        v.humanizeJitter = 0.45f; v.humanizeCurve = 1; v.aimReactionMs = 110; v.aimSticky = 120.f;
        v.aimToggle = true;
        break;
    case 2:
        v.esp = true; v.box = true; v.skeleton = true; v.names = true;
        v.distance = true; v.snaplines = false;
        v.aimFov = 180.f; v.aimSmooth = 7.f; v.fovCircle = true;
        v.triggerbot = true; v.triggerDelay = 70; v.triggerRadius = 4.f;
        v.maxDistance = 450.f; v.radar = true; v.radarRange = 130.f; v.hud = true;
        v.humanizeJitter = 0.25f; v.humanizeCurve = 1; v.aimReactionMs = 60; v.aimSticky = 120.f;
        break;
    default:
        v.esp = true; v.box = true; v.skeleton = true; v.names = true;
        v.distance = true; v.snaplines = true; v.teamCheck = false; v.showBots = true;
        v.aimFov = 420.f; v.aimSmooth = 1.5f; v.fovCircle = true;
        v.triggerbot = true; v.triggerDelay = 0; v.triggerRadius = 8.f;
        v.maxDistance = 1000.f; v.radar = true; v.radarRange = 200.f; v.hud = true;
        v.humanize = false; v.humanizeJitter = 0.f; v.humanizeCurve = 0;
        v.aimReactionMs = 0; v.aimSticky = 0.f; v.triggerHumanize = false;
        break;
    }
    return v;
}

} // namespace

// 1.66: applyPreset writes the same PresetValues table detectPreset compares
// against, so every preset round-trips through detectPreset (fovArrows was
// missing before and made a preset read as Custom after applying it).
void applyPreset(int preset)
{
    const PresetValues v = presetValues(preset);
    gSet.esp = v.esp;
    gSet.box = v.box;
    gSet.skeleton = v.skeleton;
    gSet.names = v.names;
    gSet.distance = v.distance;
    gSet.snaplines = v.snaplines;
    gSet.teamCheck = v.teamCheck;
    gSet.showBots = v.showBots;
    gSet.showDbno = v.showDbno;
    gSet.aimbot = v.aimbot;
    gSet.fovCircle = v.fovCircle;
    gSet.fovArrows = v.fovArrows;
    gSet.triggerbot = v.triggerbot;
    gSet.radar = v.radar;
    gSet.radarCone = v.radarCone;
    gSet.smartRadar = v.smartRadar;
    gSet.hud = v.hud;
    gSet.aimFov = v.aimFov;
    gSet.aimSmooth = v.aimSmooth;
    gSet.triggerRadius = v.triggerRadius;
    gSet.maxDistance = v.maxDistance;
    gSet.radarRange = v.radarRange;
    gSet.triggerDelay = v.triggerDelay;
    gSet.humanize = v.humanize;
    gSet.aimPrediction = v.aimPrediction;
    gSet.triggerHumanize = v.triggerHumanize;
    gSet.aimToggle = v.aimToggle;
    gSet.triggerRequireAim = v.triggerRequireAim;
    gSet.headDot = v.headDot;
    gSet.humanizeJitter = v.humanizeJitter;
    gSet.aimSticky = v.aimSticky;
    gSet.humanizeCurve = v.humanizeCurve;
    gSet.aimReactionMs = v.aimReactionMs;
    gSet.aimHitbox = v.aimHitbox;
    gSet.triggerHoldMs = v.triggerHoldMs;
    saveSettings(exeDir() + "offsets.json");
}

int detectPreset()
{
    const auto closeTo = [](float a, float b) { return std::fabs(a - b) < 0.01f; };

    for (int preset = 0; preset < 4; ++preset) {
        const PresetValues v = presetValues(preset);
        if (gSet.esp.load() != v.esp || gSet.box.load() != v.box
            || gSet.skeleton.load() != v.skeleton || gSet.names.load() != v.names
            || gSet.distance.load() != v.distance || gSet.snaplines.load() != v.snaplines
            || gSet.teamCheck.load() != v.teamCheck || gSet.showBots.load() != v.showBots
            || gSet.showDbno.load() != v.showDbno || gSet.aimbot.load() != v.aimbot
            || gSet.fovCircle.load() != v.fovCircle || gSet.fovArrows.load() != v.fovArrows
            || gSet.triggerbot.load() != v.triggerbot
            || gSet.radar.load() != v.radar || gSet.radarCone.load() != v.radarCone
            || gSet.smartRadar.load() != v.smartRadar
            || gSet.hud.load() != v.hud)
            continue;
        if (!closeTo(gSet.aimFov.load(), v.aimFov) || !closeTo(gSet.aimSmooth.load(), v.aimSmooth)
            || !closeTo(gSet.triggerRadius.load(), v.triggerRadius)
            || gSet.triggerDelay.load() != v.triggerDelay
            || !closeTo(gSet.maxDistance.load(), v.maxDistance)
            || !closeTo(gSet.radarRange.load(), v.radarRange))
            continue;
        if (gSet.humanize.load() != v.humanize || gSet.aimPrediction.load() != v.aimPrediction
            || gSet.triggerHumanize.load() != v.triggerHumanize
            || !closeTo(gSet.humanizeJitter.load(), v.humanizeJitter)
            || !closeTo(gSet.aimSticky.load(), v.aimSticky)
            || gSet.humanizeCurve.load() != v.humanizeCurve
            || gSet.aimReactionMs.load() != v.aimReactionMs
            || gSet.aimHitbox.load() != v.aimHitbox
            || gSet.triggerHoldMs.load() != v.triggerHoldMs
            || gSet.aimToggle.load() != v.aimToggle
            || gSet.triggerRequireAim.load() != v.triggerRequireAim
            || gSet.headDot.load() != v.headDot)
            continue;
        return preset;
    }
    return -1;
}

int presetByName(const std::string& name)
{
    std::string key;
    for (char c : name) {
        if (c == '-' || c == '_' || c == ' ') continue;
        key += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (key == "legit") return 0;
    if (key == "legit+") return 1;
    if (key == "semirage") return 2;
    if (key == "rage") return 3;
    return -1;
}

const char* presetName(int preset)
{
    switch (preset) {
    case 0: return "Legit";
    case 1: return "Legit+";
    case 2: return "Semi-rage";
    case 3: return "Rage";
    default: return "Custom";
    }
}

} // namespace app
