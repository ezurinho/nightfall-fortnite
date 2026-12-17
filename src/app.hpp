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

struct Settings {
    std::atomic<int> menuKey{ VK_INSERT };
    std::atomic<int> aimKey{ VK_RBUTTON };
    std::atomic<int> triggerKey{ VK_XBUTTON2 };
    std::atomic<bool> esp{ true };
    std::atomic<bool> box{ true };
    std::atomic<bool> snaplines{ false };
    std::atomic<bool> names{ true };
    std::atomic<bool> distance{ true };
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
    std::atomic<bool> radar{ true };
    std::atomic<bool> radarCone{ true };
    std::atomic<float> radarSize{ 170.f };
    std::atomic<float> radarRange{ 150.f };
    std::atomic<bool> fovCircle{ true };
    std::atomic<bool> hud{ true };
};

extern Settings gSet;

// Current aim target pawn, 0 when nothing is locked. Read by the renderer.
extern std::atomic<uintptr_t> gAimTarget;

struct State {
    std::vector<nf::Player> players;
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
void applyPreset(int preset);
int detectPreset();

// ---- gameplay --------------------------------------------------------------

State readState(nf::Game& game);
void cheatLoop(nf::Game& game);
void aimStep(nf::Game& game, const nf::Camera& cam, uintptr_t mePawn,
    const std::vector<nf::Player>& players);
void triggerStep(const nf::Camera& cam, uintptr_t mePawn,
    const std::vector<nf::Player>& players);

// ---- render ----------------------------------------------------------------

void drawHud(const State& state);
void drawEsp();
void drawRadar();
void drawMenu(const nf::Game& game, const std::string& configPath, bool menuOpen, bool& quit);

// ---- modes -----------------------------------------------------------------

void printState(const State& state);
bool updateOffsets(const std::string& configPath);
void printUsage();

} // namespace app
