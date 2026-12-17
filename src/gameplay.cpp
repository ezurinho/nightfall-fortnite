#include "app.hpp"

#include <windows.h>

#include <cmath>

namespace app {

State readState(nf::Game& game)
{
    State st;
    if (!game.refresh()) return st;

    st.world = game.world();
    st.localPawn = game.localPawn();
    st.gameState = game.gameState();
    st.camera = game.readCamera();
    st.listOk = game.readPlayers(st.players, st.camera);
    st.listCount = static_cast<int>(st.players.size());
    return st;
}

namespace {

void moveMouse(float dx, float dy)
{
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dx = static_cast<LONG>(std::lround(dx));
    input.mi.dy = static_cast<LONG>(std::lround(dy));
    input.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &input, sizeof(input));
}

void sendLeftButton(bool down)
{
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &input, sizeof(input));
}

int localTeam(const std::vector<nf::Player>& players)
{
    for (const auto& p : players)
        if (p.self) return p.team;
    return -1;
}

bool aimCandidate(const nf::Player& p, int myTeam)
{
    if (p.self || p.dying || p.dbno || !p.hasHead) return false;
    if (!gSet.showBots.load() && p.bot) return false;
    if (gSet.teamCheck.load() && myTeam >= 0 && p.team == myTeam) return false;
    if (gSet.maxDistance.load() > 0.f && p.distance > gSet.maxDistance.load()) return false;
    return true;
}

} // namespace

void aimStep(nf::Game& game, const nf::Camera& cam, uintptr_t mePawn,
    const std::vector<nf::Player>& players)
{
    (void)game;
    (void)mePawn;
    gAimTarget = 0;
    if (!gSet.aimbot.load() || gMenuOpen.load() || !cam.valid) return;
    if (!keyDown(gSet.aimKey.load())) return;

    const int width = gScreenWidth.load();
    const int height = gScreenHeight.load();
    if (width < 2 || height < 2) return;

    const float cx = width * 0.5f;
    const float cy = height * 0.5f;
    const float fovPx = gSet.aimFov.load();
    const int myTeam = localTeam(players);

    const nf::Player* best = nullptr;
    float bestDist = fovPx;
    float bestX = 0.f, bestY = 0.f;

    for (const auto& p : players) {
        if (!aimCandidate(p, myTeam)) continue;
        float sx = 0.f, sy = 0.f;
        if (!nf::worldToScreen(cam, p.head, width, height, sx, sy)) continue;
        if (sx < 0.f || sy < 0.f || sx > width || sy > height) continue;
        const float dx = sx - cx;
        const float dy = sy - cy;
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist < bestDist) {
            bestDist = dist;
            best = &p;
            bestX = sx;
            bestY = sy;
        }
    }
    if (!best) return;

    gAimTarget = best->pawn;

    const float smooth = gSet.aimSmooth.load() < 1.f ? 1.f : gSet.aimSmooth.load();
    float dx = (bestX - cx) / smooth;
    float dy = (bestY - cy) / smooth;
    const float maxStep = 60.f;
    if (dx > maxStep) dx = maxStep;
    if (dx < -maxStep) dx = -maxStep;
    if (dy > maxStep) dy = maxStep;
    if (dy < -maxStep) dy = -maxStep;
    if (std::fabs(dx) >= 0.5f || std::fabs(dy) >= 0.5f) moveMouse(dx, dy);
}

void triggerStep(const nf::Camera& cam, uintptr_t mePawn,
    const std::vector<nf::Player>& players)
{
    (void)mePawn;
    if (!gSet.triggerbot.load() || gMenuOpen.load() || !cam.valid) return;
    if (!keyDown(gSet.triggerKey.load())) return;

    static ULONGLONG lastShot = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - lastShot < 60) return;

    const int width = gScreenWidth.load();
    const int height = gScreenHeight.load();
    if (width < 2 || height < 2) return;

    const float cx = width * 0.5f;
    const float cy = height * 0.5f;
    const float radius = gSet.triggerRadius.load();
    const int myTeam = localTeam(players);

    for (const auto& p : players) {
        if (!aimCandidate(p, myTeam) || p.dbno) continue;
        float sx = 0.f, sy = 0.f;
        if (!nf::worldToScreen(cam, p.head, width, height, sx, sy)) continue;
        const float dx = sx - cx;
        const float dy = sy - cy;
        if (dx * dx + dy * dy > radius * radius) continue;

        lastShot = now;
        sendLeftButton(true);
        Sleep(static_cast<DWORD>(gSet.triggerDelay.load()));
        sendLeftButton(false);
        return;
    }
}

void cheatLoop(nf::Game& game)
{
    while (!gStop.load()) {
        State st = readState(game);
        aimStep(game, st.camera, st.localPawn, st.players);
        triggerStep(st.camera, st.localPawn, st.players);

        {
            std::lock_guard<std::mutex> lock(gSnapshot.mtx);
            gSnapshot.state = std::move(st);
            gSnapshot.ready = true;
        }
        Sleep(4);
    }
}

} // namespace app
