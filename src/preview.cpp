// Dev tool (preview.bat): renders the nightfall menu offscreen with D3D11 and
// writes one BMP per page, so the UI can be reviewed at real pixel sizes
// without Fortnite running. Not part of nightfall.exe.
#include "app.hpp"
#include "selfupdate.hpp"
#include "theme.hpp"

#include <imgui.h>
#include <imgui_impl_dx11.h>

#include <d3d11.h>
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

bool writeBmp(const std::string& path, const std::vector<uint8_t>& bgra, int width, int height)
{
    if (width <= 0 || height <= 0) return false;
    const uint32_t rowBytes = static_cast<uint32_t>(width) * 4u;
    const uint32_t imageBytes = rowBytes * static_cast<uint32_t>(height);
    BITMAPFILEHEADER file{};
    file.bfType = 0x4D42;
    file.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    file.bfSize = file.bfOffBits + imageBytes;
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(BITMAPINFOHEADER);
    info.biWidth = width;
    info.biHeight = height; // bottom-up: rows are written from the last scanline
    info.biPlanes = 1;
    info.biBitCount = 32;
    info.biCompression = BI_RGB;
    info.biSizeImage = imageBytes;

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(&file), sizeof(file));
    out.write(reinterpret_cast<const char*>(&info), sizeof(info));
    if (bgra.size() < static_cast<size_t>(imageBytes)) return false;
    for (int y = height - 1; y >= 0; --y)
        out.write(reinterpret_cast<const char*>(bgra.data() + static_cast<size_t>(y) * rowBytes), rowBytes);
    return out.good();
}

} // namespace

int main(int argc, char** argv)
{
    SetProcessDPIAware();
    const std::string prefix = argc > 1 ? argv[1] : "menu";
    const int canvasW = 1080, canvasH = 800;

    wraith::Process process;
    nf::Offsets offsets;
    std::string error;
    if (!offsets.load("offsets.json", error)) {
        std::printf("[preview] offsets.json: %s\n", error.c_str());
        return 1;
    }
    nlohmann::json cfg;
    {
        std::ifstream in("offsets.json");
        try { in >> cfg; } catch (const std::exception&) {}
    }
    app::loadSettings(cfg);
    app::gSet.rgbAccent = false; // 1.67: keep the theme accent steady in screenshots
    app::gSet.onboardingDone = true; // 1.20: wizard is opt-in for previews (NF_PREVIEW_WIZARD)
    app::gSet.showKills = true; app::gSet.showWeapon = true; // 1.73: show the full info line in previews
    app::gSet.showAmmo = true; // 1.74: show ammo on the info line in previews
    app::gSet.showState = true; // 1.75: show state flags in previews
    app::gSet.showLevel = true; // 1.76: show player level in previews
    app::gSet.showTeam = true; // 1.80: show team ID in previews
    app::gSet.showVitalsText = true; // 1.81: show health numbers in previews
    app::gSet.radarDistance = true; // 1.82: show radar distance labels in previews
    app::gSet.headShape = 1; // 1.83: show the circle head marker in previews
    app::gSet.vitalsSegmented = true; // 1.83: show segmented vitals bars in previews
    app::gSet.radarBearing = true; // 1.83: show radar bearing lines in previews
    app::gSet.radarBlipOutline = true; // 1.83: show radar blip outlines in previews
    app::gSet.boxStyle = 4; // 1.84: show the circle box style in previews
    app::gSet.nearEmphasis = true; app::gSet.nearRange = 20.f; // 1.84: show near emphasis in previews
    app::gSet.fovArrowStyle = 1; // 1.84: show chevron off-screen arrows in previews
    app::gSet.headShape = 4; // 1.85: show the diamond head marker in previews
    app::gSet.skeletonStyle = 2; // 1.85: show skeleton lines + joints
    app::gSet.skeletonRange = 60.f; // 1.85: show separate skeleton range
    app::gSet.radarBlipStyle = 2; // 1.85: show radar dots + arrows
    app::gSet.radarFade = true; // 1.85: show radar distance fade
    app::gSet.aimHitbox = 4; // 1.85: show closest bone hitbox
    app::gSet.aimPriority = 3; // 1.85: show low health priority
    app::gSet.distanceUnit = 1; // 1.86: show feet labels in previews
    app::gSet.fovCircleStyle = 2; // 1.86: show the gradient FOV circle
    app::gSet.radarConeLength = 75; // 1.86: show a shorter radar view cone
    app::gSet.radarRings = true; // 1.86: show radar range rings
    app::gSet.aimKey2Hitbox = 1; // 1.86: show the key 2 hitbox control
    app::gSet.triggerCooldownMs = 120; // 1.86: show the trigger cooldown control
    app::gSet.aimSwitchDelayMs = 250; // 1.88: show the target switch delay control
    app::gSet.triggerFireMode = 1; app::gSet.triggerBurst = 3; // 1.89: show the tap burst controls
    app::gSet.hitMarkerMs = 240; // 1.89: show the hit marker duration control
    app::gSet.radarShape = 1; // 1.89: show the square radar layout
    app::gSet.selfHud = true; // 1.90: show the self HUD in previews
    app::gSet.aimLeadPct = 125; // 1.90: show the lead strength slider
    app::gSet.radarLoot = true; // 1.73: show loot blips in the radar preview
    app::setOffsetsStatus("offsets up to date (" + offsets.build + ")");
    app::gMenuPageOverride = -1;

    // Fake runtime snapshot so the header chips, Aimbot and Info pages show live data.
    app::gGamePid = 4820;
    app::gAimTarget = 0x7FF6D4E5FB00ull;
    {
        std::lock_guard<std::mutex> lock(app::gSnapshot.mtx);
        app::gSnapshot.ready = true;
        app::gSnapshot.state.world = 0x7FF6A1B2C3D0ull;
        app::gSnapshot.state.localPawn = 0x7FF6D4E5F600ull;
        app::gSnapshot.state.gameState = 0x7FF6D4E5F900ull;
        app::gSnapshot.state.listOk = true;
        app::gSnapshot.state.camera.valid = true;
        app::gSnapshot.state.players.clear();
        {
            nf::Player previewSelf;
            previewSelf.self = true; previewSelf.name = "you"; previewSelf.team = 0;
            previewSelf.hasRoot = true; previewSelf.root = { 0.0, 0.0, -90.0 };
            previewSelf.spectators = 1;
            previewSelf.hasHealth = true; previewSelf.health = 82.f; previewSelf.maxHealth = 100.f; // 1.90: self HUD sample
            previewSelf.hasShield = true; previewSelf.shield = 50.f; previewSelf.maxShield = 100.f;
            previewSelf.hasOvershield = true; previewSelf.overshield = 25.f; previewSelf.maxOvershield = 50.f;
            previewSelf.hasWeapon = true; previewSelf.weapon = "Assault_Rifle";
            previewSelf.hasAmmo = true; previewSelf.ammo = 24; previewSelf.reloading = false;
            app::gSnapshot.state.players.push_back(previewSelf);
        }
        struct PreviewPlayer { const char* name; int team; double dist; const char* platform; int kills; const char* weapon; int ammo; bool reloading; bool visible; bool bot; bool dbno; bool crouched; bool sliding; bool targeting; bool skydiving; bool parachute; int level; bool driving; bool inStorm; };
        const PreviewPlayer previewPlayers[] = {
            { "Ttv_SweatyBuilder", 1, 6.4, "Windows", 7, "Assault_Rifle", 24, false, true, false, false, true, false, true, false, false, 42, false, false },
            { "RampKing99", 1, 7.8, "Switch", 2, "SMG", 18, true, true, false, false, false, true, false, false, false, 18, false, false },
            { "xX_Sniper_Xx", 1, 10.2, "PS5", 3, "Sniper_Rifle", 5, false, true, false, false, false, false, true, false, false, 27, false, false },
            { "Bot_42", 1, 15.6, "XboxSeriesX", 0, "Pump_Shotgun", 5, false, false, true, false, true, false, false, false, false, 5, false, false },
            { "LootGoblin", 1, 22.0, "Windows", 1, "Ranger_AR", 30, false, true, false, false, false, false, false, false, false, 12, false, false },
            { "StormChaser", 1, 34.5, "Android", 4, "Gold_Scar", 12, true, false, false, true, false, false, false, true, true, 31, true, true },
            { "player", 1, 42.0, "Windows", 0, "", 0, false, true, false, false, false, false, false, false, false, 1, false, false },
        };
        for (const auto& pp : previewPlayers) {
            nf::Player p;
            p.name = pp.name; p.team = pp.team; p.distance = pp.dist;
            p.hasPlatform = true; p.platform = pp.platform;
            p.hasKills = true; p.kills = pp.kills;
            p.hasLevel = pp.level > 0; p.level = pp.level; // 1.76
            p.hasWeapon = pp.weapon[0] != 0; p.weapon = pp.weapon;
            p.hasAmmo = pp.ammo > 0; p.ammo = pp.ammo; p.reloading = pp.reloading;
            p.visible = pp.visible; p.bot = pp.bot; p.dbno = pp.dbno;
            p.crouched = pp.crouched; p.sliding = pp.sliding; p.targeting = pp.targeting; // 1.75
            p.skydiving = pp.skydiving; p.parachute = pp.parachute;
            p.driving = pp.driving; p.inStorm = pp.inStorm; // 1.76
            p.talking = std::strcmp(pp.name, "Ttv_SweatyBuilder") == 0; // 1.78
            p.rebooting = std::strcmp(pp.name, "RampKing99") == 0;
            app::gSnapshot.state.players.push_back(p);
        }
        app::gSnapshot.state.zone.valid = true; // 1.74: sample storm for the Info page
        app::gSnapshot.state.zone.radiusCm = 2500.f;
        app::gSnapshot.state.zone.nextRadiusCm = 1200.f;
        app::gSnapshot.state.zone.nextNextRadiusCm = 1200.f;
        app::gSnapshot.state.zone.centerX = 1200.0;
        app::gSnapshot.state.zone.centerY = 800.0;
        app::gSnapshot.state.zone.nextCenterX = 1800.0;
        app::gSnapshot.state.zone.nextCenterY = 1400.0;
        app::gSnapshot.state.zone.currentPhase = 2;
        app::gSnapshot.state.zone.phaseCount = 12;
        app::gSnapshot.state.zone.startShrinkTime = 100.f;
        app::gSnapshot.state.zone.finishShrinkTime = 160.f;
        app::gSnapshot.state.zone.worldTime = 120.f;
        app::gSnapshot.state.zone.hasNext = true;
        app::gSnapshot.state.spectators = {
            { "Ttv_SweatyBuilder", "Windows", true },
            { "RampKing99", "Switch", true },
        };
        app::gSnapshot.state.containers = {
            { 0x3001, nf::ContainerKind::Chest, "Chest", { 600.0, 120.0, -80.0 }, 6.2, 4 },
            { 0x3002, nf::ContainerKind::AmmoBox, "Ammo Box", { 760.0, -220.0, -80.0 }, 8.0, 0 },
            { 0x3003, nf::ContainerKind::SupplyDrop, "Supply Drop", { 1200.0, 260.0, -80.0 }, 12.4, 5 },
            { 0x3004, nf::ContainerKind::Vehicle, "Car", { 900.0, -360.0, -80.0 }, 9.8, 0, true },
            { 0x3005, nf::ContainerKind::Vending, "Vending", { 1000.0, 100.0, -80.0 }, 10.2, 0 },
            { 0x3006, nf::ContainerKind::Campfire, "Campfire", { 700.0, 300.0, -80.0 }, 7.4, 0 },
            { 0x3007, nf::ContainerKind::NitroBarrel, "Nitro Barrel", { 550.0, -300.0, -80.0 }, 6.0, 0 },
            { 0x3008, nf::ContainerKind::Zipline, "Zipline", { 1400.0, -200.0, -80.0 }, 14.5, 0 },
        };
    }

    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1 };
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2, D3D11_SDK_VERSION, &device, nullptr, &context);
    if (FAILED(hr)) {
        std::printf("[preview] D3D11CreateDevice failed 0x%08lX\n", static_cast<unsigned long>(hr));
        return 1;
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = canvasW;
    desc.Height = canvasH;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D* target = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, &target))
        || FAILED(device->CreateRenderTargetView(target, nullptr, &rtv))) {
        std::printf("[preview] render target failed\n");
        return 1;
    }
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* staging = nullptr;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, &staging))) {
        std::printf("[preview] staging texture failed\n");
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    theme::applyStyle();
    theme::loadFonts();
    ImGui_ImplDX11_Init(device, context);

    nf::Game game(process, offsets);
    std::vector<uint8_t> pixels(static_cast<size_t>(canvasW) * canvasH * 4u);

    for (int page = 0; page < 5; ++page) {
        for (int frame = 0; frame < 3; ++frame) {
            app::gMenuPageOverride = page; // 1.22: re-apply every frame (drawMenu resets it)
            ImGui_ImplDX11_NewFrame();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(static_cast<float>(canvasW), static_cast<float>(canvasH));
            io.DeltaTime = 1.f / 60.f;
            io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
            ImGui::NewFrame();
            // Place the window inside the canvas.
            ImGui::SetNextWindowPos(ImVec2(130.f, 50.f), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(820.f, 700.f), ImGuiCond_Always);
            bool quit = false;
            app::drawMenu(game, "offsets.json", true, quit);
            ImGui::Render();

            context->OMSetRenderTargets(1, &rtv, nullptr);
            const float clear[4] = { 0.062f, 0.068f, 0.078f, 1.f };
            context->ClearRenderTargetView(rtv, clear);
            D3D11_VIEWPORT vp{};
            vp.Width = static_cast<float>(canvasW);
            vp.Height = static_cast<float>(canvasH);
            vp.MaxDepth = 1.f;
            context->RSSetViewports(1, &vp);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }

        context->CopyResource(staging, target);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
            const size_t rowBytes = static_cast<size_t>(canvasW) * 4u;
            for (int y = 0; y < canvasH; ++y) {
                std::memcpy(pixels.data() + static_cast<size_t>(y) * rowBytes,
                    static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                    rowBytes);
            }
            context->Unmap(staging, 0);
        }
        const std::string path = prefix + "-" + std::to_string(page) + ".bmp";
        std::printf("[preview] %s %s\n", path.c_str(), writeBmp(path, pixels, canvasW, canvasH) ? "ok" : "failed");
    }
    // 1.10: Advanced view previews (all advanced-only rows visible).
    for (int page = 0; page < 5; ++page) {
        app::gSet.advancedView = true;
        for (int frame = 0; frame < 3; ++frame) {
            app::gMenuPageOverride = page; // 1.22: re-apply every frame
            ImGui_ImplDX11_NewFrame();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(static_cast<float>(canvasW), static_cast<float>(canvasH));
            io.DeltaTime = 1.f / 60.f;
            io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(130.f, 50.f), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(820.f, 700.f), ImGuiCond_Always);
            bool quit = false;
            app::drawMenu(game, "offsets.json", true, quit);
            ImGui::Render();
            context->OMSetRenderTargets(1, &rtv, nullptr);
            const float clear[4] = { 0.062f, 0.068f, 0.078f, 1.f };
            context->ClearRenderTargetView(rtv, clear);
            D3D11_VIEWPORT vp{};
            vp.Width = static_cast<float>(canvasW);
            vp.Height = static_cast<float>(canvasH);
            vp.MaxDepth = 1.f;
            context->RSSetViewports(1, &vp);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }
        context->CopyResource(staging, target);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
            const size_t rowBytes = static_cast<size_t>(canvasW) * 4u;
            for (int y = 0; y < canvasH; ++y) {
                std::memcpy(pixels.data() + static_cast<size_t>(y) * rowBytes,
                    static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                    rowBytes);
            }
            context->Unmap(staging, 0);
        }
        const std::string path = prefix + "-adv-" + std::to_string(page) + ".bmp";
        std::printf("[preview] %s %s\n", path.c_str(), writeBmp(path, pixels, canvasW, canvasH) ? "ok" : "failed");
    }
    app::gSet.advancedView = false;

    // 1.14: optional RGB accent frames (NF_PREVIEW_RGB=1): three captures of the
    // Visuals page at t=0s, 2s and 4s with the hue cycle on, to eyeball the cycle.
    if (std::getenv("NF_PREVIEW_RGB")) {
        app::gSet.rgbAccent = true;
        app::gMenuPageOverride = 3; // Config: the toggle row is visible
        for (int phase = 0; phase < 3; ++phase) {
            const int warm = phase * 120; // +2s per phase at 60 fps
            for (int frame = 0; frame < 3 + (phase == 0 ? 0 : warm); ++frame) {
                ImGui_ImplDX11_NewFrame();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = ImVec2(static_cast<float>(canvasW), static_cast<float>(canvasH));
                io.DeltaTime = 1.f / 60.f;
                io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(130.f, 50.f), ImGuiCond_Always);
                ImGui::SetNextWindowSize(ImVec2(820.f, 700.f), ImGuiCond_Always);
                bool quit = false;
                app::drawMenu(game, "offsets.json", true, quit);
                ImGui::Render();
                context->OMSetRenderTargets(1, &rtv, nullptr);
                const float clear[4] = { 0.062f, 0.068f, 0.078f, 1.f };
                context->ClearRenderTargetView(rtv, clear);
                D3D11_VIEWPORT vp{};
                vp.Width = static_cast<float>(canvasW);
                vp.Height = static_cast<float>(canvasH);
                vp.MaxDepth = 1.f;
                context->RSSetViewports(1, &vp);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            }
            context->CopyResource(staging, target);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
                const size_t rowBytes = static_cast<size_t>(canvasW) * 4u;
                for (int y = 0; y < canvasH; ++y) {
                    std::memcpy(pixels.data() + static_cast<size_t>(y) * rowBytes,
                        static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                        rowBytes);
                }
                context->Unmap(staging, 0);
            }
            const std::string path = prefix + "-rgb-" + std::to_string(phase) + ".bmp";
            std::printf("[preview] %s %s\n", path.c_str(), writeBmp(path, pixels, canvasW, canvasH) ? "ok" : "failed");
        }
        app::gSet.rgbAccent = false;
    }

    // 1.15: optional HUD frame (NF_PREVIEW_HUD=1) showing the spectator and locked
    // target chips with a fake locked target.
    if (std::getenv("NF_PREVIEW_HUD")) {
        {
            std::lock_guard<std::mutex> lock(app::gSnapshot.mtx);
            app::gSnapshot.state.players.resize(7);
            for (auto& p : app::gSnapshot.state.players) { p.name = "player"; p.team = 1; p.distance = 42.0; }
            app::gSnapshot.state.players[0].self = false; // 1.90: keep the locked target separate from the self HUD
            app::gSnapshot.state.players[0].pawn = app::gAimTarget.load();
            app::gSnapshot.state.players[0].name = "Ttv_SweatyBuilder";
            app::gSnapshot.state.players[0].distance = 27.4;
            app::gSnapshot.state.players[1].self = true;
            app::gSnapshot.state.players[1].spectators = 2;
            app::gSnapshot.state.players[1].hasHealth = true; app::gSnapshot.state.players[1].health = 64.f; app::gSnapshot.state.players[1].maxHealth = 100.f; // 1.90: self HUD sample
            app::gSnapshot.state.players[1].hasShield = true; app::gSnapshot.state.players[1].shield = 50.f; app::gSnapshot.state.players[1].maxShield = 100.f;
            app::gSnapshot.state.players[1].hasOvershield = true; app::gSnapshot.state.players[1].overshield = 25.f; app::gSnapshot.state.players[1].maxOvershield = 50.f;
            app::gSnapshot.state.players[1].hasWeapon = true; app::gSnapshot.state.players[1].weapon = "Assault_Rifle";
            app::gSnapshot.state.players[1].hasAmmo = true; app::gSnapshot.state.players[1].ammo = 24;
            app::gSnapshot.state.spectators = {
                { "Ttv_SweatyBuilder", "Windows", true },
                { "RampKing99", "Switch", true },
            };
        }
        for (int frame = 0; frame < 3; ++frame) {
            ImGui_ImplDX11_NewFrame();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(static_cast<float>(canvasW), static_cast<float>(canvasH));
            io.DeltaTime = 1.f / 60.f;
            io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
            ImGui::NewFrame();
            app::drawHud(app::gSnapshot.state);
            ImGui::Render();
            context->OMSetRenderTargets(1, &rtv, nullptr);
            const float clear[4] = { 0.062f, 0.068f, 0.078f, 1.f };
            context->ClearRenderTargetView(rtv, clear);
            D3D11_VIEWPORT vp{};
            vp.Width = static_cast<float>(canvasW);
            vp.Height = static_cast<float>(canvasH);
            vp.MaxDepth = 1.f;
            context->RSSetViewports(1, &vp);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }
        context->CopyResource(staging, target);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
            const size_t rowBytes = static_cast<size_t>(canvasW) * 4u;
            for (int y = 0; y < canvasH; ++y) {
                std::memcpy(pixels.data() + static_cast<size_t>(y) * rowBytes,
                    static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                    rowBytes);
            }
            context->Unmap(staging, 0);
        }
        const std::string path = prefix + "-hud.bmp";
        std::printf("[preview] %s %s\n", path.c_str(), writeBmp(path, pixels, canvasW, canvasH) ? "ok" : "failed");
        // 1.67: clear the fake spectator count so the menu shots stay clean.
        std::lock_guard<std::mutex> lock(app::gSnapshot.mtx);
        for (auto& p : app::gSnapshot.state.players) p.spectators = -1;
    }

    // 1.18: optional theme preview (NF_PREVIEW_THEME=1): Config page in each theme.
    if (std::getenv("NF_PREVIEW_THEME")) {
        app::gSet.advancedView = false;
        app::gMenuPageOverride = 3;
        const int savedTheme = app::gSet.themeId.load();
        for (int themeId = 0; themeId < 5; ++themeId) {
            app::gSet.themeId = themeId;
            for (int frame = 0; frame < 3; ++frame) {
                ImGui_ImplDX11_NewFrame();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = ImVec2(static_cast<float>(canvasW), static_cast<float>(canvasH));
                io.DeltaTime = 1.f / 60.f;
                io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(130.f, 50.f), ImGuiCond_Always);
                ImGui::SetNextWindowSize(ImVec2(820.f, 700.f), ImGuiCond_Always);
                bool quit = false;
                app::drawMenu(game, "offsets.json", true, quit);
                ImGui::Render();
                context->OMSetRenderTargets(1, &rtv, nullptr);
                const float clear[4] = { 0.062f, 0.068f, 0.078f, 1.f };
                context->ClearRenderTargetView(rtv, clear);
                D3D11_VIEWPORT vp{};
                vp.Width = static_cast<float>(canvasW);
                vp.Height = static_cast<float>(canvasH);
                vp.MaxDepth = 1.f;
                context->RSSetViewports(1, &vp);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            }
            context->CopyResource(staging, target);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
                const size_t rowBytes = static_cast<size_t>(canvasW) * 4u;
                for (int y = 0; y < canvasH; ++y) {
                    std::memcpy(pixels.data() + static_cast<size_t>(y) * rowBytes,
                        static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                        rowBytes);
                }
                context->Unmap(staging, 0);
            }
            const std::string path = prefix + "-theme-" + std::to_string(themeId) + ".bmp";
            std::printf("[preview] %s %s\n", path.c_str(), writeBmp(path, pixels, canvasW, canvasH) ? "ok" : "failed");
        }
        app::gSet.themeId = savedTheme;
    }

    // 1.20: optional setup wizard frame (NF_PREVIEW_WIZARD=1): Visuals page with
    // the first-run wizard overlay on top (onboardingDone=false).
    if (std::getenv("NF_PREVIEW_WIZARD")) {
        app::gSet.onboardingDone = false;
        app::gMenuPageOverride = 0;
        for (int frame = 0; frame < 3; ++frame) {
            ImGui_ImplDX11_NewFrame();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(static_cast<float>(canvasW), static_cast<float>(canvasH));
            io.DeltaTime = 1.f / 60.f;
            io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(130.f, 50.f), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(820.f, 700.f), ImGuiCond_Always);
            bool quit = false;
            app::drawMenu(game, "offsets.json", true, quit);
            ImGui::Render();
            context->OMSetRenderTargets(1, &rtv, nullptr);
            const float clear[4] = { 0.062f, 0.068f, 0.078f, 1.f };
            context->ClearRenderTargetView(rtv, clear);
            D3D11_VIEWPORT vp{};
            vp.Width = static_cast<float>(canvasW);
            vp.Height = static_cast<float>(canvasH);
            vp.MaxDepth = 1.f;
            context->RSSetViewports(1, &vp);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }
        context->CopyResource(staging, target);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
            const size_t rowBytes = static_cast<size_t>(canvasW) * 4u;
            for (int y = 0; y < canvasH; ++y) {
                std::memcpy(pixels.data() + static_cast<size_t>(y) * rowBytes,
                    static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                    rowBytes);
            }
            context->Unmap(staging, 0);
        }
        const std::string path = prefix + "-wizard.bmp";
        std::printf("[preview] %s %s\n", path.c_str(), writeBmp(path, pixels, canvasW, canvasH) ? "ok" : "failed");
        app::gSet.onboardingDone = true;
        app::gMenuPageOverride = -1;
    }

    // 1.23: real canvas sizes (NF_PREVIEW_SIZES=1): 1920x1080 and 1440x900
    // menu frames, and a 390x844 portrait HUD frame. 1.49: the fixture is
    // derived from versionString() and marked up to date, so the preview never
    // shows a stale "update X" pill; the real update pill is covered by tests.
    if (std::getenv("NF_PREVIEW_SIZES")) {
        app::UpdateInfo ui;
        ui.current = app::versionString();
        ui.latest = app::versionString();
        ui.tag = std::string("v") + app::versionString();
        ui.exeUrl = "https://example.test/nightfall.exe";
        ui.checked = true;
        ui.available = false;
        ui.notes = "Auto-update checks every 10 minutes and on focus\nUpdate pill in the header only when newer\nFull auto attach loop";
        app::setUpdateInfoForTest(ui);
        app::gSet.onboardingDone = true;
        app::gSet.advancedView = false;
        auto renderMenu = [&](const std::string& tag, int cw, int ch, int page, float wx, float wy) {
            D3D11_TEXTURE2D_DESC d = desc;
            d.Width = static_cast<UINT>(cw);
            d.Height = static_cast<UINT>(ch);
            d.Usage = D3D11_USAGE_DEFAULT;
            d.BindFlags = D3D11_BIND_RENDER_TARGET;
            d.CPUAccessFlags = 0;
            ID3D11Texture2D* t2 = nullptr;
            ID3D11RenderTargetView* r2 = nullptr;
            if (FAILED(device->CreateTexture2D(&d, nullptr, &t2)) || FAILED(device->CreateRenderTargetView(t2, nullptr, &r2))) {
                std::printf("[preview] %s target failed\n", tag.c_str());
                if (t2) t2->Release();
                return;
            }
            d.Usage = D3D11_USAGE_STAGING;
            d.BindFlags = 0;
            d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            ID3D11Texture2D* s2 = nullptr;
            if (FAILED(device->CreateTexture2D(&d, nullptr, &s2))) {
                r2->Release(); t2->Release();
                return;
            }
            for (int frame = 0; frame < 4; ++frame) {
                app::gMenuPageOverride = page;
                ImGui_ImplDX11_NewFrame();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = ImVec2(static_cast<float>(cw), static_cast<float>(ch));
                io.DeltaTime = 1.f / 60.f;
                io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
                ImGui::NewFrame();
                ImGui::SetWindowPos("##nightfall", ImVec2(wx, wy), ImGuiCond_Always);
                ImGui::SetNextWindowPos(ImVec2(wx, wy), ImGuiCond_Always);
                ImGui::SetNextWindowSize(ImVec2(820.f, 700.f), ImGuiCond_Always);
                bool quit = false;
                app::drawMenu(game, "offsets.json", true, quit);
                ImGui::Render();
                context->OMSetRenderTargets(1, &r2, nullptr);
                const float clear[4] = { 0.062f, 0.068f, 0.078f, 1.f };
                context->ClearRenderTargetView(r2, clear);
                D3D11_VIEWPORT vp{};
                vp.Width = static_cast<float>(cw);
                vp.Height = static_cast<float>(ch);
                vp.MaxDepth = 1.f;
                context->RSSetViewports(1, &vp);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            }
            context->CopyResource(s2, t2);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            std::vector<uint8_t> px(static_cast<size_t>(cw) * ch * 4u);
            if (SUCCEEDED(context->Map(s2, 0, D3D11_MAP_READ, 0, &mapped))) {
                const size_t rowBytes = static_cast<size_t>(cw) * 4u;
                for (int y = 0; y < ch; ++y) {
                    std::memcpy(px.data() + static_cast<size_t>(y) * rowBytes,
                        static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch, rowBytes);
                }
                context->Unmap(s2, 0);
            }
            const std::string path = prefix + "-" + tag + ".bmp";
            std::printf("[preview] %s %s\n", path.c_str(), writeBmp(path, px, cw, ch) ? "ok" : "failed");
            s2->Release(); r2->Release(); t2->Release();
            app::gMenuPageOverride = -1;
        };
        renderMenu("1920x1080", 1920, 1080, 3, 550.f, 190.f);
        renderMenu("1440x900", 1440, 900, 3, 310.f, 100.f);
        renderMenu("visuals-1920x1080", 1920, 1080, 0, 550.f, 190.f);
        // 1.72: compact layout at 80% menu scale on a small screen.
        app::gMenuScale = 80;
        renderMenu("compact-1024x720", 1024, 720, 0, 184.f, 80.f);
        app::gMenuScale = 100;

        // 390x844 portrait: the HUD overlay (menu is desktop-sized).
        {
            const int cw = 390, ch = 844;
            D3D11_TEXTURE2D_DESC d = desc;
            d.Width = cw; d.Height = ch; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET; d.CPUAccessFlags = 0;
            ID3D11Texture2D* t2 = nullptr; ID3D11RenderTargetView* r2 = nullptr;
            if (SUCCEEDED(device->CreateTexture2D(&d, nullptr, &t2)) && SUCCEEDED(device->CreateRenderTargetView(t2, nullptr, &r2))) {
                d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                D3D11_TEXTURE2D_DESC ds = desc; ds.Width = cw; ds.Height = ch;
                ID3D11Texture2D* s2 = nullptr;
                if (SUCCEEDED(device->CreateTexture2D(&ds, nullptr, &s2))) {
                    for (int frame = 0; frame < 4; ++frame) {
                        ImGui_ImplDX11_NewFrame();
                        ImGuiIO& io = ImGui::GetIO();
                        io.DisplaySize = ImVec2(static_cast<float>(cw), static_cast<float>(ch));
                        io.DeltaTime = 1.f / 60.f;
                        io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
                        ImGui::NewFrame();
                        ImGui::SetNextWindowPos(ImVec2(0.f, 0.f), ImGuiCond_Always);
                        ImGui::SetNextWindowSize(ImVec2(static_cast<float>(cw), static_cast<float>(ch)), ImGuiCond_Always);
                        app::drawHud(app::gSnapshot.state);
                        ImGui::Render();
                        context->OMSetRenderTargets(1, &r2, nullptr);
                        const float clear[4] = { 0.062f, 0.068f, 0.078f, 1.f };
                        context->ClearRenderTargetView(r2, clear);
                        D3D11_VIEWPORT vp{}; vp.Width = static_cast<float>(cw); vp.Height = static_cast<float>(ch); vp.MaxDepth = 1.f;
                        context->RSSetViewports(1, &vp);
                        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
                    }
                    context->CopyResource(s2, t2);
                    D3D11_MAPPED_SUBRESOURCE mapped{};
                    std::vector<uint8_t> px(static_cast<size_t>(cw) * ch * 4u);
                    if (SUCCEEDED(context->Map(s2, 0, D3D11_MAP_READ, 0, &mapped))) {
                        const size_t rowBytes = static_cast<size_t>(cw) * 4u;
                        for (int y = 0; y < ch; ++y)
                            std::memcpy(px.data() + static_cast<size_t>(y) * rowBytes,
                                static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch, rowBytes);
                        context->Unmap(s2, 0);
                    }
                    const std::string path = prefix + "-390x844.bmp";
                    std::printf("[preview] %s %s\n", path.c_str(), writeBmp(path, px, cw, ch) ? "ok" : "failed");
                    s2->Release();
                }
                if (r2) r2->Release();
                if (t2) t2->Release();
            }
        }
    }


    // 1.67: optional ESP scene (NF_PREVIEW_ESP=1): a 1920x1080 fake match
    // frame with the overlay (HUD, ESP, loot, radar, crosshair, strip) on top.
    if (std::getenv("NF_PREVIEW_ESP")) {
        app::gSet.esp = true; app::gSet.box = true; app::gSet.names = true; app::gSet.distance = true;
        app::gSet.skeleton = true; app::gSet.headDot = true; app::gSet.snaplines = true;
        app::gSet.radar = true; app::gSet.radarCone = true; app::gSet.radarTrails = true;
        app::gSet.radarThreatOn = true; app::gSet.lootEsp = true; app::gSet.hud = true;
        app::gSet.hudStrip = true; app::gSet.fpsGraph = true; app::gSet.crosshairOn = true;
        app::gSet.aimbot = true; app::gSet.fovCircle = true; app::gSet.fovArrows = true;
        app::gSet.fovFill = true; app::gSet.deadzoneCircle = true; app::gSet.aimDeadzone = 14.f; // 1.79
        app::gSet.compassBar = true; // 1.79: top-centre compass strip
        app::gSet.targetLine = true; // 1.81: line to the locked target
        app::gSet.lootFov = true; app::gSet.lootFovRadius = 380.f; app::gSet.lootFovCircle = true; // 1.81
        app::gSet.teamCheck = true; app::gSet.showBots = true; app::gSet.showDbno = true;
        app::gSet.advancedView = false; app::gSet.onboardingDone = true;
        app::gSet.zenHud = false;
        app::gSet.showPlatform = true; app::gSet.showKills = true; app::gSet.showWeapon = true; // 1.73
        app::gSet.showAmmo = true; app::gSet.stormEsp = true; // 1.74
        app::gSet.radarLoot = true;
        app::gSet.containerEsp = true; // 1.77: show containers in the ESP scene
        app::gSet.radarContainers = true;
        app::gSet.containerRange = 40.f;
        app::gSet.radarRange = 30.f; // 1.73: tighter radar so blips and loot dots spread out
        {
            std::lock_guard<std::mutex> lock(app::gSnapshot.mtx);
            auto& st = app::gSnapshot.state;
            st.camera.valid = true;
            st.camera.location = { 0.0, 0.0, 0.0 };
            st.camera.angles = { 0.0, 0.0, 0.0 };
            st.camera.fov = 90.f;
            st.players.clear();
            nf::Player self;
            self.self = true; self.pawn = 1; self.team = 0; self.hasRoot = true; self.hasHead = true;
            self.root = { 0.0, 0.0, -90.0 }; self.head = { 0.0, 0.0, 80.0 };
            self.name = "you"; self.spectators = 1;
            self.hasHealth = true; self.health = 82.f; self.maxHealth = 100.f; // 1.90: self HUD sample
            self.hasShield = true; self.shield = 50.f; self.maxShield = 100.f;
            self.hasOvershield = true; self.overshield = 25.f; self.maxOvershield = 50.f;
            self.hasWeapon = true; self.weapon = "Assault_Rifle";
            self.hasAmmo = true; self.ammo = 24; self.reloading = false;
            st.players.push_back(self);
            struct Fake { double depth, lateral; const char* name; int team; double dist; bool locked; float hp, sh, os;
                const char* platform; int kills; const char* weapon; int ammo; bool reloading;
                bool crouched, sliding, targeting, skydiving, parachute; int level; bool driving, inStorm; };
            const Fake fakes[] = {
                { 620.0, -130.0, "Ttv_SweatyBuilder", 1, 6.4, true, 100.f, 50.f, 25.f, "Windows", 7, "Assault_Rifle", 24, false, true, false, true, false, false, 42, false, false },
                { 980.0, 210.0, "xX_Sniper_Xx", 1, 10.2, false, 35.f, 0.f, 0.f, "PS5", 3, "Sniper_Rifle", 5, false, false, false, true, false, false, 27, false, false },
                { 1500.0, -520.0, "Bot_42", 1, 15.6, false, 75.f, 25.f, 0.f, "XboxSeriesX", 0, "Pump_Shotgun", 5, false, false, true, false, false, false, 5, false, false },
                { 760.0, 60.0, "RampKing99", 1, 7.8, false, 20.f, 100.f, 0.f, "Switch", 2, "SMG", 18, true, false, false, false, true, false, 18, false, false },
            };
            uintptr_t pawnId = 0x1000;
            for (const auto& f : fakes) {
                nf::Player p;
                p.pawn = pawnId; p.team = f.team; p.name = f.name; p.distance = f.dist;
                p.hasHead = true; p.hasRoot = true;
                p.hasHealth = true; p.health = f.hp; p.maxHealth = 100.f;
                p.hasShield = true; p.shield = f.sh; p.maxShield = 100.f;
                p.hasOvershield = true; p.overshield = f.os; p.maxOvershield = 50.f;
                p.hasPlatform = true; p.platform = f.platform; // 1.73
                p.hasKills = true; p.kills = f.kills;
                p.hasLevel = f.level > 0; p.level = f.level; // 1.76
                p.hasWeapon = true; p.weapon = f.weapon;
                p.hasAmmo = true; p.ammo = f.ammo; p.reloading = f.reloading; // 1.74
                p.crouched = f.crouched; p.sliding = f.sliding; p.targeting = f.targeting; // 1.75
                p.skydiving = f.skydiving; p.parachute = f.parachute;
                p.driving = f.driving; p.inStorm = f.inStorm; // 1.76
                p.talking = std::strcmp(f.name, "Ttv_SweatyBuilder") == 0; // 1.78
                p.rebooting = std::strcmp(f.name, "RampKing99") == 0;
                p.dbno = std::strcmp(f.name, "Bot_42") == 0; // 1.90: knocked tint on ESP and radar
                p.root = { f.depth, f.lateral, -90.0 };
                p.head = { f.depth, f.lateral, 80.0 };
                auto bone = [&](int slot, double dz, double dl) {
                    p.bones[slot] = { f.depth, f.lateral + dl, dz };
                    p.hasBone[slot] = true;
                };
                bone(nf::kBoneHead, 80.0, 0.0);
                bone(nf::kBoneNeck, 62.0, 0.0);
                bone(nf::kBoneSpine, 30.0, 0.0);
                bone(nf::kBonePelvis, 0.0, 0.0);
                bone(nf::kBoneUpperArmL, 58.0, -22.0);
                bone(nf::kBoneLowerArmL, 34.0, -30.0);
                bone(nf::kBoneHandL, 12.0, -32.0);
                bone(nf::kBoneUpperArmR, 58.0, 22.0);
                bone(nf::kBoneLowerArmR, 34.0, 30.0);
                bone(nf::kBoneHandR, 12.0, 32.0);
                bone(nf::kBoneThighL, -4.0, -12.0);
                bone(nf::kBoneCalfL, -48.0, -14.0);
                bone(nf::kBoneFootL, -90.0, -14.0);
                bone(nf::kBoneThighR, -4.0, 12.0);
                bone(nf::kBoneCalfR, -48.0, 14.0);
                bone(nf::kBoneFootR, -90.0, 14.0);
                if (f.locked) app::gAimTarget = p.pawn;
                st.players.push_back(p);
                pawnId += 0x100;
            }
            st.loot.clear();
            const nf::LootItem items[] = {
                { 0x2001, "Assault Rifle", { 520.0, 140.0, -80.0 }, 5.4, 3 },
                { 0x2002, "Shield Potion", { 700.0, -220.0, -80.0 }, 7.4, 2 },
                { 0x2003, "Gold Scar", { 1150.0, 60.0, -80.0 }, 11.5, 4 },
                { 0x2004, "Ammo: Shells", { 420.0, -90.0, -80.0 }, 4.3, 1 },
                { 0x2005, "Wood", { 860.0, 300.0, -80.0 }, 9.1, 0 },
                { 0x2006, "Pump Shotgun", { 640.0, -40.0, -80.0 }, 6.4, 2 },
                { 0x2007, "Sniper Rifle", { 1300.0, -120.0, -80.0 }, 13.0, 4 },
            };
            for (const auto& it : items) st.loot.push_back(it);
            st.containers.clear();
            const nf::ContainerItem boxes[] = {
                { 0x3001, nf::ContainerKind::Chest, "Chest", { 500.0, -260.0, -80.0 }, 5.7, 4 },
                { 0x3002, nf::ContainerKind::AmmoBox, "Ammo Box", { 700.0, 320.0, -80.0 }, 7.8, 0 },
                { 0x3003, nf::ContainerKind::SupplyDrop, "Supply Drop", { 1300.0, -420.0, -80.0 }, 13.7, 5 },
                { 0x3004, nf::ContainerKind::Vehicle, "Car", { 1000.0, 420.0, -80.0 }, 10.9, 0, true },
                { 0x3005, nf::ContainerKind::Vending, "Vending", { 900.0, -120.0, -80.0 }, 9.1, 0 },
                { 0x3006, nf::ContainerKind::Campfire, "Campfire", { 620.0, 180.0, -80.0 }, 6.5, 0 },
                { 0x3007, nf::ContainerKind::NitroBarrel, "Nitro Barrel", { 460.0, 60.0, -80.0 }, 4.7, 0 },
                { 0x3008, nf::ContainerKind::Zipline, "Zipline", { 1500.0, 260.0, -80.0 }, 15.3, 0 },
            };
            for (const auto& b : boxes) st.containers.push_back(b);
            st.spectators = {
                { "Ttv_SweatyBuilder", "Windows", true },
                { "RampKing99", "Switch", true },
            };
            // 1.74: sample storm circle for the HUD chip and radar rings.
            st.zone.valid = true;
            st.zone.radiusCm = 2500.f;
            st.zone.nextRadiusCm = 1200.f;
            st.zone.nextNextRadiusCm = 1200.f;
            st.zone.centerX = 1200.0;
            st.zone.centerY = 800.0;
            st.zone.nextCenterX = 1800.0;
            st.zone.nextCenterY = 1400.0;
            st.zone.currentPhase = 2;
            st.zone.phaseCount = 12;
            st.zone.startShrinkTime = 100.f;
            st.zone.finishShrinkTime = 160.f;
            st.zone.worldTime = 120.f;
            st.zone.hasNext = true;
        }
        const int cw = 1920, ch = 1080;
        D3D11_TEXTURE2D_DESC d = desc;
        d.Width = cw; d.Height = ch; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET; d.CPUAccessFlags = 0;
        ID3D11Texture2D* t2 = nullptr; ID3D11RenderTargetView* r2 = nullptr;
        if (SUCCEEDED(device->CreateTexture2D(&d, nullptr, &t2)) && SUCCEEDED(device->CreateRenderTargetView(t2, nullptr, &r2))) {
            d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            ID3D11Texture2D* s2 = nullptr;
            if (SUCCEEDED(device->CreateTexture2D(&d, nullptr, &s2))) {
                for (int frame = 0; frame < 4; ++frame) {
                    ImGui_ImplDX11_NewFrame();
                    ImGuiIO& io = ImGui::GetIO();
                    io.DisplaySize = ImVec2(static_cast<float>(cw), static_cast<float>(ch));
                    io.DeltaTime = 1.f / 60.f;
                    io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
                    ImGui::NewFrame();
                    ImDrawList* bg = ImGui::GetBackgroundDrawList();
                    bg->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(cw, ch * 0.55f),
                        IM_COL32(38, 58, 92, 255), IM_COL32(52, 78, 118, 255), IM_COL32(24, 34, 52, 255), IM_COL32(20, 28, 44, 255));
                    bg->AddRectFilledMultiColor(ImVec2(0, ch * 0.55f), ImVec2(cw, ch),
                        IM_COL32(28, 40, 34, 255), IM_COL32(24, 34, 30, 255), IM_COL32(12, 16, 16, 255), IM_COL32(10, 14, 14, 255));
                    bg->AddLine(ImVec2(0, ch * 0.55f), ImVec2(cw, ch * 0.55f), IM_COL32(120, 150, 170, 60), 2.f);
                    app::drawHud(app::gSnapshot.state);
                    app::drawEsp();
                    app::drawLoot();
                    app::drawRadar();
                    app::drawCrosshairOverlay();
                    app::drawHudStrip(app::gSnapshot.state);
                    ImGui::Render();
                    context->OMSetRenderTargets(1, &r2, nullptr);
                    const float clear[4] = { 0.062f, 0.068f, 0.078f, 1.f };
                    context->ClearRenderTargetView(r2, clear);
                    D3D11_VIEWPORT vp{}; vp.Width = static_cast<float>(cw); vp.Height = static_cast<float>(ch); vp.MaxDepth = 1.f;
                    context->RSSetViewports(1, &vp);
                    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
                }
                context->CopyResource(s2, t2);
                D3D11_MAPPED_SUBRESOURCE mapped{};
                std::vector<uint8_t> px(static_cast<size_t>(cw) * ch * 4u);
                if (SUCCEEDED(context->Map(s2, 0, D3D11_MAP_READ, 0, &mapped))) {
                    const size_t rowBytes = static_cast<size_t>(cw) * 4u;
                    for (int y = 0; y < ch; ++y)
                        std::memcpy(px.data() + static_cast<size_t>(y) * rowBytes,
                            static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch, rowBytes);
                    context->Unmap(s2, 0);
                }
                const std::string path = prefix + "-esp.bmp";
                std::printf("[preview] %s %s\n", path.c_str(), writeBmp(path, px, cw, ch) ? "ok" : "failed");
                if (std::getenv("NF_PREVIEW_CONTAINERS")) {
                    app::gSet.box = false; app::gSet.skeleton = false; app::gSet.names = false;
                    app::gSet.distance = false; app::gSet.snaplines = false; app::gSet.headDot = false;
                    app::gSet.lootEsp = false; app::gSet.radarLoot = false; app::gSet.containerEsp = true;
                    app::gSet.lootFov = false; // 1.81: show all containers in this scene
                    app::gSet.radarContainers = true; app::gSet.crosshairOn = false;
                    app::gSet.radarGrid = true; // 1.78: show the new radar grid in the container scene
                    app::gSet.aimbot = false; app::gSet.fovCircle = false; app::gSet.fovArrows = false;
                    app::gSet.targetHud = false; app::gAimTarget = 0;
                    for (int frame = 0; frame < 4; ++frame) {
                        ImGui_ImplDX11_NewFrame();
                        ImGuiIO& io = ImGui::GetIO();
                        io.DisplaySize = ImVec2(static_cast<float>(cw), static_cast<float>(ch));
                        io.DeltaTime = 1.f / 60.f;
                        io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
                        ImGui::NewFrame();
                        ImDrawList* bg = ImGui::GetBackgroundDrawList();
                        bg->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(cw, ch * 0.55f),
                            IM_COL32(38, 58, 92, 255), IM_COL32(52, 78, 118, 255), IM_COL32(24, 34, 52, 255), IM_COL32(20, 28, 44, 255));
                        bg->AddRectFilledMultiColor(ImVec2(0, ch * 0.55f), ImVec2(cw, ch),
                            IM_COL32(28, 40, 34, 255), IM_COL32(24, 34, 30, 255), IM_COL32(12, 16, 16, 255), IM_COL32(10, 14, 14, 255));
                        bg->AddLine(ImVec2(0, ch * 0.55f), ImVec2(cw, ch * 0.55f), IM_COL32(120, 150, 170, 60), 2.f);
                        app::drawHud(app::gSnapshot.state);
                        app::drawLoot();
                        app::drawRadar();
                        app::drawHudStrip(app::gSnapshot.state);
                        ImGui::Render();
                        context->OMSetRenderTargets(1, &r2, nullptr);
                        const float clear[4] = { 0.062f, 0.068f, 0.078f, 1.f };
                        context->ClearRenderTargetView(r2, clear);
                        D3D11_VIEWPORT vp{}; vp.Width = static_cast<float>(cw); vp.Height = static_cast<float>(ch); vp.MaxDepth = 1.f;
                        context->RSSetViewports(1, &vp);
                        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
                    }
                    context->CopyResource(s2, t2);
                    D3D11_MAPPED_SUBRESOURCE mapped2{};
                    if (SUCCEEDED(context->Map(s2, 0, D3D11_MAP_READ, 0, &mapped2))) {
                        const size_t rowBytes = static_cast<size_t>(cw) * 4u;
                        for (int y = 0; y < ch; ++y)
                            std::memcpy(px.data() + static_cast<size_t>(y) * rowBytes,
                                static_cast<const uint8_t*>(mapped2.pData) + static_cast<size_t>(y) * mapped2.RowPitch, rowBytes);
                        context->Unmap(s2, 0);
                    }
                    const std::string cpath = prefix + "-containers.bmp";
                    std::printf("[preview] %s %s\n", cpath.c_str(), writeBmp(cpath, px, cw, ch) ? "ok" : "failed");
                    if (std::getenv("NF_PREVIEW_BATTLE")) {
                        app::gSet.battleMode = true; app::gSet.battleModeRange = 60.f; // 1.79
                        for (int frame = 0; frame < 4; ++frame) {
                            ImGui_ImplDX11_NewFrame();
                            ImGuiIO& io = ImGui::GetIO();
                            io.DisplaySize = ImVec2(static_cast<float>(cw), static_cast<float>(ch));
                            io.DeltaTime = 1.f / 60.f;
                            io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
                            ImGui::NewFrame();
                            ImDrawList* bg = ImGui::GetBackgroundDrawList();
                            bg->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(cw, ch * 0.55f),
                                IM_COL32(38, 58, 92, 255), IM_COL32(52, 78, 118, 255), IM_COL32(24, 34, 52, 255), IM_COL32(20, 28, 44, 255));
                            bg->AddRectFilledMultiColor(ImVec2(0, ch * 0.55f), ImVec2(cw, ch),
                                IM_COL32(28, 40, 34, 255), IM_COL32(24, 34, 30, 255), IM_COL32(12, 16, 16, 255), IM_COL32(10, 14, 14, 255));
                            bg->AddLine(ImVec2(0, ch * 0.55f), ImVec2(cw, ch * 0.55f), IM_COL32(120, 150, 170, 60), 2.f);
                            app::drawHud(app::gSnapshot.state);
                            app::drawLoot();
                            app::drawRadar();
                            app::drawHudStrip(app::gSnapshot.state);
                            ImGui::Render();
                            context->OMSetRenderTargets(1, &r2, nullptr);
                            const float clear[4] = { 0.062f, 0.068f, 0.078f, 1.f };
                            context->ClearRenderTargetView(r2, clear);
                            D3D11_VIEWPORT vp{}; vp.Width = static_cast<float>(cw); vp.Height = static_cast<float>(ch); vp.MaxDepth = 1.f;
                            context->RSSetViewports(1, &vp);
                            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
                        }
                        context->CopyResource(s2, t2);
                        D3D11_MAPPED_SUBRESOURCE mapped3{};
                        if (SUCCEEDED(context->Map(s2, 0, D3D11_MAP_READ, 0, &mapped3))) {
                            const size_t rowBytes = static_cast<size_t>(cw) * 4u;
                            for (int y = 0; y < ch; ++y)
                                std::memcpy(px.data() + static_cast<size_t>(y) * rowBytes,
                                    static_cast<const uint8_t*>(mapped3.pData) + static_cast<size_t>(y) * mapped3.RowPitch, rowBytes);
                            context->Unmap(s2, 0);
                        }
                        const std::string bpath = prefix + "-battle.bmp";
                        std::printf("[preview] %s %s\n", bpath.c_str(), writeBmp(bpath, px, cw, ch) ? "ok" : "failed");
                        app::gSet.battleMode = false;
                    }
                }
                s2->Release();
            }
            if (r2) r2->Release();
            if (t2) t2->Release();
        }
    }

    ImGui_ImplDX11_Shutdown();
    ImGui::DestroyContext();
    if (staging) staging->Release();
    if (rtv) rtv->Release();
    if (target) target->Release();
    if (context) context->Release();
    if (device) device->Release();
    return 0;
}
