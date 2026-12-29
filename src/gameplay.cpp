#include "app.hpp"
#include "espmodel.hpp"
#include "humanize.hpp"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace app {

State readState(nf::Game& game, bool fullInfo)
{
    State st;
    if (!game.refresh()) return st;

    st.world = game.world();
    st.localPawn = game.localPawn();
    st.gameState = game.gameState();
    st.camera = game.readCamera();
    // 1.75: the Advanced Info page nearby list always shows weapon and ammo,
    // so read the weapon chain there too (not only when the ESP toggles are on).
    const bool readWeapon = fullInfo || gSet.showWeapon.load() || gSet.showAmmo.load()
        || gSet.advancedView.load() || gSet.aimWeaponProfiles.load() || gSet.aimProjectile.load()
        || gSet.triggerScopedOnly.load() || gSet.triggerShotgunOnly.load()
        || gSet.selfHud.load() // 1.90: own weapon and ammo
        || (gSet.triggerbot.load() && gSet.triggerNoReload.load()); // 1.89: reload safety
    st.listOk = game.readPlayers(st.players, st.camera, readWeapon);
    st.listCount = static_cast<int>(st.players.size());
    if (gSet.lootEsp.load() || gSet.radarLoot.load() || gSet.containerEsp.load() || gSet.radarContainers.load())
        game.readWorld(st.loot, st.containers, st.camera); // 1.77: loot + containers in one walk
    if (gSet.spectators.load() || fullInfo) game.readSpectators(st.spectators); // 1.77: spectator names
    if (fullInfo || gSet.stormEsp.load()) game.readZone(st.zone); // 1.74: storm circle
    return st;
}

namespace {

nf::PixelAccumulator& mouseAccumulator()
{
    static nf::PixelAccumulator acc;
    return acc;
}

void moveMouse(float dx, float dy)
{
    // 1.4: keep the fractional part between ticks instead of rounding it away.
    nf::PixelAccumulator& acc = mouseAccumulator();
    acc.add(dx, dy);
    int ix = 0, iy = 0;
    acc.take(ix, iy);
    if (ix == 0 && iy == 0) return;
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dx = ix;
    input.mi.dy = iy;
    input.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &input, sizeof(input));
}

// 1.4: aim and trigger only act while the game window is in the foreground, so
// clicks and mouse movement never leak into another app (research item 4).
bool gameForeground()
{
    const HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid != 0 && pid == gGamePid.load();
}

void sendLeftButton(bool down)
{
    if (down) gLastClickMs = static_cast<long long>(GetTickCount64()); // 1.40: gap bounce
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &input, sizeof(input));
}

// 1.71: play the trigger beep at the configured volume. A short in-memory
// WAV goes through PlaySound so the volume slider really changes loudness.
void playAlertBeep()
{
    const int volume = gSet.soundVolume.load();
    if (volume <= 0) return;
    static std::vector<uint8_t> wav;
    PlaySoundA(nullptr, nullptr, 0); // stop the old beep before replacing the buffer
    wav = nf::buildBeepWav(880, 40, volume);
    if (!wav.empty())
        PlaySoundA(reinterpret_cast<LPCSTR>(wav.data()), nullptr,
            SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

int localTeam(const std::vector<nf::Player>& players)
{
    for (const auto& p : players)
        if (p.self) return p.team;
    return -1;
}

const nf::Player* selfPlayer(const std::vector<nf::Player>& players)
{
    for (const auto& p : players)
        if (p.self) return &p;
    return nullptr;
}

// 1.78: resolve the aim tuning for the local player's held weapon.
nf::AimTuning currentAimTuning(const std::vector<nf::Player>& players)
{
    const nf::Player* self = selfPlayer(players);
    const int idx = self && self->hasWeapon ? nf::aimProfileIndex(self->weapon) : 5;
    const auto& prof = gSet.aimProfiles[idx < 0 || idx > 5 ? 5 : idx];
    return nf::resolveAimTuning(gSet.aimWeaponProfiles.load(), idx,
        gSet.aimFov.load(), gSet.aimSmooth.load(), gSet.aimHitbox.load(),
        gSet.aimPrediction.load(), prof.fov.load(), prof.smooth.load(), prof.hitbox.load());
}

bool aimCandidate(const nf::Player& p, int myTeam, bool featureVisibleOnly, float maxDistance)
{
    if (p.self || p.dying || p.dbno) return false;
    if (!gSet.showBots.load() && p.bot) return false;
    if (!nf::passesVisibilityGate(p.visible, gSet.visibleOnly.load(), featureVisibleOnly)) return false;
    if (gSet.teamCheck.load() && myTeam >= 0 && p.team == myTeam) return false;
    if (maxDistance > 0.f && p.distance > maxDistance) return false;
    if (!nf::passesDistanceFilter(p.distance, gSet.minDistance.load())) return false;
    if (!nf::passesNameFilter(p.name, nameFilterPtr())) return false;
    return true;
}

// Picks the bone the aimbot points at: 0 head, 1 neck, 2 chest (spine),
// 3 pelvis. Hitbox 4 (closest bone) is picked in aimStep after projection.
// Falls back to the head when the chosen bone was not readable.
bool aimPoint(const nf::Player& p, int hitbox, nf::Vec3& out)
{
    auto bone = [&](int slot) -> bool {
        if (slot < 0 || slot >= nf::kBoneSlots || !p.hasBone[slot]) return false;
        out = p.bones[slot];
        return true;
    };
    if (hitbox == 1 && bone(nf::kBoneNeck)) return true;
    if (hitbox == 2 && bone(nf::kBoneSpine)) return true;
    if (hitbox == 3 && bone(nf::kBonePelvis)) return true;
    if (!p.hasHead) return false;
    out = p.head;
    return true;
}

// One shared humanizing random source; aimStep and triggerStep both run on the
// single cheatLoop thread, so no locking is needed.
nf::HumanRng& rng()
{
    static nf::HumanRng instance(GetTickCount64()
        ^ (static_cast<uint64_t>(GetCurrentProcessId()) << 16)
        ^ static_cast<uint64_t>(GetCurrentThreadId()));
    return instance;
}

struct VelSample {
    nf::Vec3 pos{};
    nf::Vec3 vel{};
    ULONGLONG time = 0;
    bool valid = false;
};

// Per-pawn head velocity, smoothed, used to lead moving targets.
struct VelTable {
    std::unordered_map<uintptr_t, VelSample> map;

    nf::Vec3 track(uintptr_t pawn, const nf::Vec3& pos, ULONGLONG now)
    {
        if (map.size() > 128) map.clear();
        VelSample& s = map[pawn];
        if (!s.valid) {
            s.pos = pos;
            s.time = now;
            s.valid = true;
            return s.vel;
        }
        if (now > s.time) {
            const double dt = static_cast<double>(now - s.time) / 1000.0;
            const nf::Vec3 delta = pos - s.pos;
            if (dt >= 0.002 && dt <= 0.5) {
                const double inv = 1.0 / dt;
                nf::Vec3 inst{ delta.x * inv, delta.y * inv, delta.z * inv };
                const double speed = std::sqrt(nf::dot(inst, inst));
                if (speed > 900.0 && speed > 1e-6) {
                    const double k = 900.0 / speed;
                    inst = { inst.x * k, inst.y * k, inst.z * k };
                }
                if (nf::finite(inst)) {
                    s.vel = { s.vel.x * 0.7 + inst.x * 0.3,
                              s.vel.y * 0.7 + inst.y * 0.3,
                              s.vel.z * 0.7 + inst.z * 0.3 };
                }
            }
            s.pos = pos;
            s.time = now;
        }
        return s.vel;
    }
};

// Leads a moving target by a small human-scale time that grows with distance.
// 1.90: leadScale multiplies the lead time (0 = off, 1 = default, 2 = double).
nf::Vec3 applyLead(const nf::Vec3& point, const nf::Vec3& velocity, double distanceM, bool prediction,
    float leadScale = 1.f)
{
    if (!prediction) return point;
    if (!std::isfinite(leadScale) || leadScale < 0.f) leadScale = 0.f;
    if (leadScale > 2.f) leadScale = 2.f;
    const double t = std::clamp(distanceM / 60.0, 0.0, 1.0);
    const double lead = 0.09 * (0.5 + 0.5 * t) * static_cast<double>(leadScale);
    nf::Vec3 out{ point.x + velocity.x * lead, point.y + velocity.y * lead,
                  point.z + velocity.z * lead };
    const nf::Vec3 delta = out - point;
    const double mag = std::sqrt(nf::dot(delta, delta));
    if (!nf::finite(out)) return point;
    if (mag > 80.0 && mag > 1e-6) {
        const double k = 80.0 / mag;
        out = { point.x + delta.x * k, point.y + delta.y * k, point.z + delta.z * k };
    }
    return out;
}

constexpr float kStopErrorPx = 1.2f;    // close enough, stop moving (natural stop)

// Latch state for the toggle-style aim key, shared with triggerStep through aimIsActive().
struct AimLatch {
    bool latched = false;
    bool prevKey = false;
};

AimLatch& aimLatch()
{
    static AimLatch instance;
    return instance;
}

std::atomic<bool> gAimActiveFlag{ false };

} // namespace

bool aimIsActive()
{
    return gAimActiveFlag.load();
}

void aimStep(nf::Game& game, const nf::Camera& cam, uintptr_t mePawn,
    const std::vector<nf::Player>& players)
{
    (void)game;
    (void)mePawn;

    struct AimState {
        uintptr_t pawn = 0;
        ULONGLONG readyAt = 0; // reaction-time deadline for the current lock
        ULONGLONG lastLockTime = 0; // 1.16: last tick the aim target was locked
        VelTable vel;
    };
    static AimState state;

    // Aim key: hold by default, or latch on/off when aim_toggle is on.
    // 1.66: foreground is part of usability so a toggle click in another app
    // can neither arm nor keep the latch while the game is unfocused.
    AimLatch& latch = aimLatch();
    const bool usable = gSet.aimbot.load() && !gMenuOpen.load() && !gPanic.load() && gameForeground();
    const bool key1Down = keyDown(gSet.aimKey.load());
    const bool key2Down = gSet.aimKey2.load() != 0 && keyDown(gSet.aimKey2.load()); // 1.79: secondary aim key
    const bool down = key1Down || key2Down;
    if (gSet.aimToggle.load()) {
        if (!usable) latch.latched = false;
        else if (down && !latch.prevKey) latch.latched = !latch.latched;
        latch.prevKey = down;
    } else {
        latch.latched = false;
        latch.prevKey = down;
    }
    const bool keyActive = gSet.aimToggle.load() ? latch.latched : down;

    const bool active = usable && keyActive && cam.valid
        && gScreenWidth.load() >= 2 && gScreenHeight.load() >= 2;
    gAimActiveFlag = active;
    if (!active) {
        state.pawn = 0;
        state.lastLockTime = 0;
        gAimTarget = 0;
        mouseAccumulator().reset();
        return;
    }

    const int width = gScreenWidth.load();
    const int height = gScreenHeight.load();
    const float cx = width * 0.5f;
    const float cy = height * 0.5f;
    const int myTeam = localTeam(players);
    const nf::AimTuning tuning = currentAimTuning(players);
    const nf::Player* self = selfPlayer(players);
    const bool useProjectile = gSet.aimProjectile.load() && self && self->hasProjectile
        && self->projectileSpeed > 0.f;
    int hitbox = tuning.hitbox;
    const int key2Hitbox = gSet.aimKey2Hitbox.load(); // 1.86: secondary aim key hitbox
    if (key2Down && key2Hitbox > 0 && key2Hitbox <= nf::aimHitboxCount()) hitbox = key2Hitbox - 1;
    const float fovPx = tuning.fov;
    const float sticky = gSet.aimSticky.load();
    const float leadScale = nf::aimLeadScale(gSet.aimLeadPct.load()); // 1.90: lead strength
    const ULONGLONG now = GetTickCount64();

    const nf::Player* best = nullptr;
    float bestScore = 1.0e9f;
    float bestX = 0.f, bestY = 0.f;

    for (const auto& p : players) {
        if (!aimCandidate(p, myTeam, gSet.aimVisibleOnly.load(), gSet.maxDistance.load())) continue;
        nf::Vec3 point{};
        if (hitbox == 4) {
            // 1.85: closest bone — choose the readable bone closest to the
            // crosshair on screen before any lead or prediction.
            static const int kClosestBones[] = { nf::kBoneHead, nf::kBoneNeck, nf::kBoneSpine, nf::kBonePelvis };
            float bestD2 = 1.0e18f;
            bool found = false;
            for (int slot : kClosestBones) {
                nf::Vec3 bonePoint{};
                if (slot == nf::kBoneHead) {
                    if (!p.hasHead) continue;
                    bonePoint = p.head;
                } else {
                    if (!p.hasBone[slot]) continue;
                    bonePoint = p.bones[slot];
                }
                float bx = 0.f, by = 0.f;
                if (!nf::worldToScreen(cam, bonePoint, width, height, bx, by)) continue;
                const float bdx = bx - cx;
                const float bdy = by - cy;
                const float d2 = bdx * bdx + bdy * bdy;
                if (d2 >= bestD2) continue;
                bestD2 = d2;
                point = bonePoint;
                found = true;
            }
            if (!found) continue;
        } else {
            if (!aimPoint(p, hitbox, point)) continue;
        }

        // Velocity is tracked on the head bone for every candidate so switching
        // targets still has a valid lead on the first tick. 1.66: when the head
        // was not read, track the aimed bone instead of the zero-initialized head.
        const nf::Vec3 velocity = state.vel.track(p.pawn, nf::aimTrackPoint(p.hasHead, p.head, point), now);
        const nf::Vec3 aimed = useProjectile
            ? nf::projectileLead(point, tuning.prediction ? velocity : nf::Vec3{},
                p.distance, self->projectileSpeed, self->projectileGravity, leadScale)
            : applyLead(point, velocity, p.distance, tuning.prediction, leadScale);

        float sx = 0.f, sy = 0.f;
        if (!nf::worldToScreen(cam, aimed, width, height, sx, sy)) continue;
        if (sx < 0.f || sy < 0.f || sx > width || sy > height) continue;
        const float dx = sx - cx;
        const float dy = sy - cy;

        const bool locked = p.pawn != 0 && p.pawn == state.pawn;
        if (!locked && fovPx <= 0.f) continue;
        float score = std::sqrt(dx * dx + dy * dy);
        if (!locked && score > fovPx) continue;
        if (locked) score = std::max(0.f, score - sticky);
        // 1.31: priority re-ranking inside the FOV.
        const float healthFrac = (p.hasHealth && p.maxHealth > 0.f) ? p.health / p.maxHealth : 1.f;
        score = nf::aimPriorityScore(score, static_cast<float>(p.distance), p.visible,
            static_cast<nf::AimPriority>(gSet.aimPriority.load()), healthFrac);

        if (score < bestScore) {
            bestScore = score;
            best = &p;
            bestX = sx;
            bestY = sy;
        }
    }

    if (!best) {
        // 1.16: null bullet fallback. If a target was locked very recently and
        // the option is on, hold the last lock for up to 0.5 s instead of
        // dropping it: the lock state (gAimTarget / state.pawn) is preserved so
        // reacquiring the same pawn keeps sticky aim and the reaction deadline,
        // and no mouse movement is issued (soft hold, never a snap). With the
        // option off this is the old immediate clear. No new memory reads.
        const float age = state.lastLockTime
            ? static_cast<float>(now - state.lastLockTime) / 1000.f
            : 1.0f;
        const nf::NullFallbackDecision fb =
            nf::nullFallback(false, gSet.nullAimFallback.load() && state.pawn != 0, age);
        if (fb.useFallback && gAimTarget.load() == state.pawn) {
            mouseAccumulator().reset(); // soft fallback: zero movement this tick
            return;
        }
        state.pawn = 0;
        state.lastLockTime = 0;
        gAimTarget = 0;
        return;
    }

    if (best->pawn != state.pawn) {
        const bool switched = state.pawn != 0; // 1.88: switching from an old target
        state.pawn = best->pawn;
        // 1.25: the smoothing curve adds its own settle delay on top of the
        // configured reaction, so a high curve never snaps on a fresh target.
        // 1.88: a target switch adds the switch delay on top.
        int delay = nf::aimSwitchDelayTotalMs(gSet.aimReactionMs.load(),
            static_cast<float>(gSet.aimSmoothPercent.load()),
            gSet.aimSwitchDelayMs.load(), switched);
        if (gSet.humanize.load()) delay = nf::humanReactionMs(delay, rng());
        if (delay < 0) delay = 0;
        state.readyAt = now + static_cast<ULONGLONG>(delay);
    }
    gAimTarget = state.pawn;
    state.lastLockTime = now;

    if (now < state.readyAt) return;

    const float errX = bestX - cx;
    const float errY = bestY - cy;
    if (nf::aimDeadzoneBlock(errX, errY, gSet.aimDeadzone.load())) return; // 1.79
    if (std::sqrt(errX * errX + errY * errY) < kStopErrorPx) return;

    // 1.25: the smoothing percent scales the effective smoothing constant and
    // the error itself decays with an eased tail so the last pixels settle.
    float smooth = std::max(1.f, tuning.smooth);
    const float curveF = nf::aimSmoothFactor(static_cast<float>(gSet.aimSmoothPercent.load()));
    smooth *= (1.f + curveF);
    float easedX = errX, easedY = errY;
    if (curveF > 0.f) {
        // Ease-out tail: shrink the remaining error by (1 - curveF*0.5) once it
        // is under 15 px so the approach slows instead of overshooting.
        const float d = std::sqrt(errX * errX + errY * errY);
        if (d < 15.f) {
            const float tail = 1.f - curveF * 0.5f * (1.f - d / 15.f);
            easedX *= tail;
            easedY *= tail;
        }
    }
    float dx = 0.f, dy = 0.f;
    if (gSet.humanize.load()) {
        nf::humanAimStep(easedX, easedY, smooth, gSet.humanizeCurve.load(),
            gSet.humanizeJitter.load(), rng(), dx, dy);
    } else {
        dx = easedX / smooth;
        dy = easedY / smooth;
    }
    nf::clampAimStep(dx, dy, gSet.aimMaxSpeed.load()); // 1.79: max speed slider
    if (std::fabs(dx) >= 0.5f || std::fabs(dy) >= 0.5f) moveMouse(dx, dy);
}

void triggerStep(const nf::Camera& cam, uintptr_t mePawn,
    const std::vector<nf::Player>& players)
{
    (void)mePawn;

    // Non-blocking: a click is armed for nextClickAt, held until upAt, then
    // released on a later tick. The worker loop never sleeps on the trigger.
    struct TriggerState {
        bool pending = false; // armed, waiting for the humanized reaction delay
        bool holding = false; // left button is down
        uintptr_t target = 0; // pawn the pending click is for
        ULONGLONG nextClickAt = 0;
        ULONGLONG upAt = 0;
        ULONGLONG lastShot = 0;
        ULONGLONG lastBeep = 0; // 1.25: sound alert cadence
        // 1.39: tap mode — one shot per crosshair entry, min cadence.
        // 1.89: burst shots per crosshair entry; reset when the crosshair
        // leaves the target or the trigger key is released.
        int burstShots = 0;
        ULONGLONG tapReadyAt = 0;
    };
    static TriggerState trig;

    const ULONGLONG now = GetTickCount64();

    if (trig.holding && now >= trig.upAt) {
        sendLeftButton(false);
        trig.holding = false;
        trig.lastShot = now;
    }

    const nf::Player* self = selfPlayer(players);
    const bool scopedOk = !gSet.triggerScopedOnly.load() || (self && self->targeting);
    const bool shotgunOk = !gSet.triggerShotgunOnly.load()
        || (self && self->hasWeapon && nf::triggerWeaponAllowed(true, self->weapon)); // 1.79
    const bool active = gSet.triggerbot.load() && !gMenuOpen.load() && !gPanic.load() && cam.valid
        && gameForeground()
        && keyDown(gSet.triggerKey.load())
        && scopedOk && shotgunOk
        && !nf::triggerReloadBlocked(gSet.triggerNoReload.load(), self && self->reloading) // 1.89
        && (!gSet.triggerRequireAim.load() || aimIsActive());
    if (!active) {
        trig.pending = false;
        trig.target = 0;
        trig.burstShots = 0; // 1.89: releasing the trigger re-arms tap and burst
        if (trig.holding) {
            sendLeftButton(false);
            trig.holding = false;
            trig.lastShot = now;
        }
        return;
    }
    if (trig.holding) return;
    if (gSet.triggerNeverWhileLmb.load() && gSet.triggerKey.load() != VK_LBUTTON && keyDown(VK_LBUTTON)) {
        trig.pending = false;
        trig.target = 0;
        trig.burstShots = 0; // 1.89
        return;
    }
    const int cooldownMs = nf::triggerCooldownClamp(gSet.triggerCooldownMs.load()); // 1.86
    if (cooldownMs > 0 && !(now - trig.lastShot >= static_cast<ULONGLONG>(cooldownMs))) return;
    // 1.39: tap mode — after a shot the trigger re-arms only once the
    // crosshair leaves a target, and not before the tap cadence elapses.
    if (gSet.triggerFireMode.load() == 1) {
        if (now < trig.tapReadyAt) return;
    } else {
        trig.burstShots = 0; // 1.89: hold mode ignores the burst counter
    }

    const int width = gScreenWidth.load();
    const int height = gScreenHeight.load();
    if (width < 2 || height < 2) return;
    const float cx = width * 0.5f;
    const float cy = height * 0.5f;
    const float radius = gSet.triggerRadius.load();
    const int myTeam = localTeam(players);
    const nf::AimTuning tuning = currentAimTuning(players);
    const float triggerMax = nf::effectiveTriggerMaxDistance(
        gSet.triggerMaxDistance.load(), gSet.maxDistance.load()); // 1.79

    const nf::Player* hit = nullptr;
    float bestD2 = radius * radius;
    int slots[4] = { 0, 0, 0, 0 };
    int slotCount = 0;
    if (gSet.triggerHeadOnly.load()) {
        slots[0] = nf::kBoneHead;
        slotCount = 1;
    } else {
        slotCount = nf::triggerBoneSlots(tuning.hitbox, slots);
    }
    for (const auto& p : players) {
        if (!aimCandidate(p, myTeam, gSet.triggerVisibleOnly.load(), triggerMax)) continue;
        // 1.73: test several bones so a shot fires when any of them is on the
        // crosshair, not only the single aim bone.
        for (int i = 0; i < slotCount; ++i) {
            const int slot = slots[i];
            nf::Vec3 point{};
            if (slot >= 0 && slot < nf::kBoneSlots && p.hasBone[slot]) {
                point = p.bones[slot];
            } else if (slot == nf::kBoneHead && p.hasHead) {
                point = p.head;
            } else {
                continue;
            }
            float sx = 0.f, sy = 0.f;
            if (!nf::worldToScreen(cam, point, width, height, sx, sy)) continue;
            const float dx = sx - cx;
            const float dy = sy - cy;
            const float d2 = dx * dx + dy * dy;
            if (d2 <= bestD2) {
                bestD2 = d2;
                hit = &p;
            }
        }
    }

    if (!hit) {
        trig.pending = false;
        trig.target = 0;
        trig.burstShots = 0; // 1.39 / 1.89: crosshair left -> re-arm tap and burst
        return;
    }

    // 1.39 / 1.89: tap mode refuses more shots on the same crosshair entry
    // once the burst is complete.
    if (gSet.triggerFireMode.load() == 1 && nf::triggerBurstComplete(trig.burstShots, gSet.triggerBurst.load())) return;
    if (!trig.pending || trig.target != hit->pawn) {
        trig.pending = true;
        trig.target = hit->pawn;
        int delay = gSet.triggerDelay.load();
        if (gSet.triggerHumanize.load()) delay = nf::humanClickDelay(delay, rng());
        if (delay < 0) delay = 0;
        trig.nextClickAt = now + static_cast<ULONGLONG>(delay);
        return;
    }
    if (now < trig.nextClickAt) return;

    int hold = gSet.triggerHoldMs.load();
    if (gSet.triggerHumanize.load()) hold = nf::humanHoldMs(hold, rng());
    if (hold < 15) hold = 15;
    sendLeftButton(true);
    trig.holding = true;
    trig.pending = false;
    trig.target = 0;
    trig.upAt = now + static_cast<ULONGLONG>(hold);
    if (gSet.triggerFireMode.load() == 1) { // 1.39 / 1.89
        trig.burstShots += 1;
        trig.tapReadyAt = now + static_cast<ULONGLONG>(gSet.triggerTapMs.load());
    }
    // 1.25: optional beep on fire, capped cadence so bursts do not drone.
    // 1.71: the beep uses the configured volume (0 = silent).
    if (gSet.soundAlerts.load()) {
        if (nf::soundBeepAllowed(now, trig.lastBeep)) {
            playAlertBeep();
            trig.lastBeep = now;
        }
    }
    // 1.28: hit-marker window (render reads the clock; seconds here via QPC-free tick math).
    // 1.66: the session stats (hits, best chain, peak hits/min) count every
    // trigger fire even when the hit-marker visual is off (it defaults to off).
    {
        const unsigned long long nowMs = static_cast<unsigned long long>(GetTickCount64());
        // 1.43: chain streaks off the previous fire stamp.
        gHitStreak = nf::hitStreakNext(gHitStreak.load(), nowMs, gHitMarkerAtMs.load(),
                                      static_cast<unsigned>(nf::hitChainMsClamp(gSet.hitChainMs.load())));
        gHitMarkerAtMs = nowMs;
        gHitHits.fetch_add(1u, std::memory_order_relaxed); // 1.59: session total
        { // 1.60: best-of-session follows the chaining streak upward
            const int nowStreak = gHitStreak.load();
            int best = gHitStreakBest.load();
            while (best < nowStreak && !gHitStreakBest.compare_exchange_weak(best, nowStreak)) {}
        }
    }
}

void cheatLoop(nf::Game& game)
{
    while (!gStop.load()) {
        // 1.4: idle / panic backoff. While the panic key is active the worker
        // stops reading game memory altogether (research item 1).
        const bool panic = gPanic.load();
        bool foreground = false;
        if (!panic) {
            foreground = gameForeground();
            State st = readState(game);
            // 1.66: aimStep/triggerStep gate themselves on the foreground
            // window; calling them every tick clears the aim latch and
            // releases a held trigger click instead of leaving the left
            // mouse button down after an alt-tab.
            aimStep(game, st.camera, st.localPawn, st.players);
            triggerStep(st.camera, st.localPawn, st.players);
            {
                std::lock_guard<std::mutex> lock(gSnapshot.mtx);
                gSnapshot.state = std::move(st);
                gSnapshot.ready = true;
            }
        } else {
            // Panic: no game memory reads, but still clear the aim state and
            // release a held trigger click.
            aimStep(game, nf::Camera{}, 0, {});
            triggerStep(nf::Camera{}, 0, {});
        }
        const bool anyFeature = gSet.esp.load() || gSet.aimbot.load() || gSet.triggerbot.load();
        const int interval = nf::workerIntervalMs(panic, false, foreground, anyFeature);
        // 1.4: jitter +-1-2 ms so the read cadence is not a perfect clock.
        Sleep(static_cast<DWORD>(nf::jitteredIntervalMs(interval, rng())));
    }
}

} // namespace app
