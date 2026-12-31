#include "agent.hpp"
#include "app.hpp"
#include "offsetsfeed.hpp"
#include "overlay.hpp"
#include "selfupdate.hpp"
#include "update_schedule.hpp"

#include <imgui.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <thread>

namespace {

struct Flags {
    bool verify = false;
    bool dump = false;
    bool updateOffsets = false;
    bool checkOffsets = false;
    bool updateCheck = false;
    bool update = false;
    bool version = false;
    bool openMenu = false;
    bool autoMode = false; // 1.23: --auto forces full auto for this run
    bool capturable = false;
    bool solid = false;
    bool noConsole = false;
    bool info = false;
    bool verifyUpdate = false;
    bool agentRun = false;
    bool agentStatus = false;
    bool agentJson = false;
    bool agentDryRun = false;
    bool agentReset = false;
    std::string agentRoot;
    std::string exportProfile;
    std::string importProfile;
    std::string preset; // --preset NAME: apply, save to offsets.json and exit
};

bool parseFlags(int argc, char** argv, Flags& flags)
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--verify") == 0) flags.verify = true;
        else if (std::strcmp(argv[i], "--dump") == 0) flags.dump = true;
        else if (std::strcmp(argv[i], "--update-offsets") == 0) flags.updateOffsets = true;
        else if (std::strcmp(argv[i], "--check-offsets") == 0) flags.checkOffsets = true;
        else if (std::strcmp(argv[i], "--update-check") == 0) flags.updateCheck = true;
        else if (std::strcmp(argv[i], "--update") == 0) flags.update = true;
        else if (std::strcmp(argv[i], "--version") == 0) flags.version = true;
        else if (std::strcmp(argv[i], "--menu") == 0) flags.openMenu = true;
        else if (std::strcmp(argv[i], "--auto") == 0) flags.autoMode = true;
        else if (std::strcmp(argv[i], "--capturable") == 0) flags.capturable = true;
        else if (std::strcmp(argv[i], "--solid") == 0) flags.solid = true;
        else if (std::strcmp(argv[i], "--no-console") == 0) flags.noConsole = true;
        else if (std::strcmp(argv[i], "--info") == 0) flags.info = true;
        else if (std::strcmp(argv[i], "--verify-update") == 0) flags.verifyUpdate = true;
        else if (std::strcmp(argv[i], "--agent-run") == 0) flags.agentRun = true;
        else if (std::strcmp(argv[i], "--agent-status") == 0) flags.agentStatus = true;
        else if (std::strcmp(argv[i], "--agent-json") == 0) flags.agentJson = true;
        else if (std::strcmp(argv[i], "--agent-dry-run") == 0) flags.agentDryRun = true;
        else if (std::strcmp(argv[i], "--agent-reset") == 0) flags.agentReset = true;
        else if (std::strcmp(argv[i], "--agent-root") == 0) {
            if (i + 1 >= argc) { std::printf("[flags] --agent-root needs a folder path\n"); return false; }
            flags.agentRoot = argv[++i];
        }
        else if (std::strcmp(argv[i], "--export-profile") == 0) {
            if (i + 1 >= argc) { std::printf("[flags] --export-profile needs a file path\n"); return false; }
            flags.exportProfile = argv[++i];
        }
        else if (std::strcmp(argv[i], "--import-profile") == 0) {
            if (i + 1 >= argc) { std::printf("[flags] --import-profile needs a file path\n"); return false; }
            flags.importProfile = argv[++i];
        }
        else if (std::strcmp(argv[i], "--preset") == 0) {
            if (i + 1 >= argc) { std::printf("[flags] --preset needs a name (legit, legit+, semi-rage, rage)\n"); return false; }
            flags.preset = argv[++i];
        }
        else if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) { app::printUsage(); std::exit(0); }
        else {
            std::printf("[flags] unknown argument: %s\n", argv[i]);
            return false;
        }
    }
    return true;
}

// 1.91: repo agent CLI. Same commands as every ezurinho repo:
//   --agent-run, --agent-dry-run, --agent-status, --agent-json, --agent-reset.
// 1.92: status shows per-kind confidence, streaks and the last observation.
// 1.93: blocked lines show the current cooldown (6h, 12h, 24h, 48h).
// 1.94: per-kind lines add the recent time-weighted rate.
int runAgentCli(const Flags& flags)
{
    agent::Options opts;
    opts.root = flags.agentRoot;
    const std::string root = agent::findRoot(opts.root);
    if (root.empty()) {
        if (flags.agentJson) {
            nlohmann::json j;
            j["error"] = "no repo found";
            j["report_line"] = "agent: not in repo \u00b7 hit rate 0% (0/0) \u00b7 0 blocked";
            std::printf("%s\n", j.dump(2).c_str());
        } else {
            std::printf("agent: no repo found (run from the repo root or pass --agent-root DIR)\n");
        }
        return 1;
    }
    opts.root = root;
    if (flags.agentReset) {
        const std::string archived = agent::resetMemory(opts);
        if (flags.agentJson) {
            nlohmann::json j;
            j["archived"] = archived;
            j["line"] = agent::status(opts).line;
            std::printf("%s\n", j.dump(2).c_str());
        } else {
            std::printf("agent: memory reset%s%s\n", archived.empty() ? "" : ", archive: ", archived.c_str());
        }
        if (!flags.agentRun && !flags.agentDryRun && !flags.agentStatus) return 0;
    }
    if (flags.agentRun || flags.agentDryRun) {
        opts.dryRun = flags.agentDryRun;
        const agent::CycleReport report = agent::run_cycle(opts);
        if (flags.agentJson) {
            std::printf("%s\n", agent::reportJson(report).dump(2).c_str());
        } else {
            std::printf("%s\n", report.report_line.c_str());
            for (const auto& check : report.observation.checks)
                std::printf("  [%s] %s: %s\n", check.ok ? "ok" : "FAIL", check.name.c_str(), check.detail.c_str());
            if (report.hasChosen) {
                std::printf("  action %s: %s%s - %s\n", report.chosen.kind.c_str(),
                    report.result.ok ? "ok" : "failed", report.result.changed ? " (changed)" : "",
                    report.result.detail.c_str());
            }
            if (report.explored) std::printf("  explored: a higher ranked action is blocked, ran the next one\n");
            if (report.retried) std::printf("  retried: blocked action past its cooldown window\n");
            if (report.blockedSkipped > 0) std::printf("  skipped %d blocked action(s)\n", report.blockedSkipped);
            if (report.dryRun) std::printf("  dry run: no files or memory changed\n");
        }
        if (flags.agentDryRun) return 0;
        return (!report.hasChosen || report.result.ok) ? 0 : 1;
    }
    const agent::MemorySummary summary = agent::status(opts);
    if (flags.agentJson) {
        std::printf("%s\n", agent::statusJson(summary).dump(2).c_str());
        return 0;
    }
    std::printf("%s\n", summary.line.c_str());
    std::printf("  wins %d, tries %d, blocked %d\n", summary.wins, summary.tries, summary.blocked);
    for (const auto& kv : summary.per_kind) {
        const double rate = agent::laplaceRate(kv.second.wins, kv.second.losses);
        const double confidence = agent::confidenceFor(kv.second);
        const auto recentIt = summary.recent.find(kv.first);
        const double recent = recentIt == summary.recent.end() ? 0.5 : recentIt->second;
        std::printf("  %-26s wins %d losses %d tries %d rate %d%% recent %d%% confidence %d%% streak %d\n",
            kv.first.c_str(), kv.second.wins, kv.second.losses, kv.second.tries,
            static_cast<int>(std::lround(rate * 100.0)),
            static_cast<int>(std::lround(recent * 100.0)),
            static_cast<int>(std::lround(confidence * 100.0)), kv.second.streak);
    }
    for (const auto& b : summary.blocked_list) {
        std::printf("  blocked: %s (%s) failures %d since %s, cooldown %lldh\n", b.kind.c_str(), b.context.c_str(),
            b.failures, b.since.c_str(), agent::blockCooldownFor(b.failures) / 3600);
    }
    if (summary.has_last) {
        std::printf("  last: %s %s (%s) score %.3f%s - %s\n", summary.last.ts.c_str(),
            summary.last.kind.c_str(), summary.last.ok ? "ok" : "failed", summary.last.score,
            summary.last.explored ? " explored" : "", summary.last.detail.c_str());
    } else {
        std::printf("  last: none\n");
    }
    if (summary.hasObservation) {
        const agent::ObservationSnapshot& o = summary.lastObservation;
        std::printf("  observation: %s version %s checks %d/%d tests %d (%d failed) chosen %s\n",
            o.ts.c_str(), o.version.c_str(), o.checksOk, o.checksTotal, o.testsTotal,
            o.testsFailed, o.chosen.c_str());
    } else {
        std::printf("  observation: none\n");
    }
    return 0;
}

bool loadConfig(const std::string& path, nlohmann::json& out)
{
    std::ifstream in(path);
    if (!in) return false;
    try {
        in >> out;
    } catch (const std::exception& e) {
        std::printf("[config] %s\n", e.what());
        return false;
    }
    return true;
}

int runOverlay(wraith::Process& process, nf::Game& game, const std::string& configPath,
    bool startWithMenu, bool capturable, bool solid)
{
    wraith::Overlay overlay;
    if (!overlay.init(process.pid(), capturable, solid)) {
        std::printf("[overlay] init failed\n");
        return 1;
    }
    std::printf("[overlay] window 0x%llX attached to pid %lu\n",
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(overlay.hwnd())),
        static_cast<unsigned long>(process.pid()));

    std::thread worker(app::cheatLoop, std::ref(game));
    app::startUpdateCheck(); // 1.13/1.23: lookup at launch, then every 10 min and on focus
    // 1.7: background offsets freshness check. Only writes when Fortnite
    // patched since the last public dump; never blocks the overlay.
    // 1.70: a change made while the overlay runs needs a restart to apply.
    std::thread offsetsWorker;
    if (app::gSet.autoUpdateOffsets.load())
        offsetsWorker = std::thread([configPath]() {
            if (app::autoRefreshOffsets(configPath))
                app::setOffsetsStatus(app::offsetsStatusText() + " - restart to apply");
        });

    bool menuOpen = startWithMenu;
    bool quit = false;
    bool menuWasDown = false;
    bool xhCycleWasDown = false; // 1.26
    bool presetCycleWasDown = false; // 1.30
    bool radarCycleWasDown = false; // 1.33
    long long lastAutoSaveTick = 0; // 1.30
    bool panicWasDown = false;
    bool panicDisableWasDown = false; // 1.24: panic disable key edge
    bool espToggleWasDown = false;
    bool aimToggleWasDown = false;
    overlay.setInteractive(menuOpen);

    HWND lastForeground = GetForegroundWindow();
    while (!quit && !app::gStop.load() && overlay.running()) {
        if (!overlay.beginFrame()) break;

        // 1.23: full auto keeps the core features on for the whole session, and
        // a game relaunch restores them without a click.
        {
            const nf::AutoPlayState ap = nf::autoPlayApply(app::gSet.autoPlay.load(), app::gSet.aimbot.load(),
                app::gSet.triggerbot.load(), app::gSet.esp.load());
            if (ap.changed) {
                app::gSet.aimbot = ap.aimbot;
                app::gSet.triggerbot = ap.triggerbot;
                app::gSet.esp = ap.esp;
            }
        }
        // 1.23: periodic update check. pollUpdateCheck() decides when a lookup
        // is due (launch, every 10 min, focus regained at most once a minute).
        {
            const HWND fg = GetForegroundWindow();
            const bool focusRegained = fg != nullptr && fg != lastForeground;
            lastForeground = fg;
            app::pollUpdateCheck(focusRegained, 0);
        }

        const bool panicDown = app::keyDown(app::gSet.panicKey.load());
        if (panicDown && !panicWasDown) app::gPanic = !app::gPanic.load();
        panicWasDown = panicDown;
        // 1.24: panic disable key (default F12): one edge kills aimbot,
        // triggerbot and ESP and flashes the status bar / HUD banner. Holding
        // the key must not re-flash every frame (panicDisableApply handles the
        // edge + flags, pure so tests cover it without a window proc).
        {
            const bool pdDown = app::keyDown(app::gSet.panicDisableKey.load());
            if (pdDown && !panicDisableWasDown) {
                const nf::PanicDisableResult pd = nf::panicDisableApply(true,
                    app::gSet.aimbot.load(), app::gSet.triggerbot.load(), app::gSet.esp.load());
                app::gSet.aimbot = pd.aimbot;
                app::gSet.triggerbot = pd.triggerbot;
                app::gSet.esp = pd.esp;
                app::gAimTarget = 0;
                if (pd.flash) app::gPanicFlashAt = ImGui::GetTime();
            }
            panicDisableWasDown = pdDown;
        }
        const bool espToggleDown = app::keyDown(app::gSet.espToggleKey.load());
        if (espToggleDown && !espToggleWasDown) app::gSet.esp = app::nextToggleState(app::gSet.esp.load());
        espToggleWasDown = espToggleDown;
        // 1.30: preset cycle hotkey — steps Legit -> Legit+ -> Semi-rage -> Rage
        // and saves, exactly like clicking the sidebar pill.
        {
            const bool pcDown = app::keyDown(app::gSet.presetCycleKey.load());
            if (pcDown && !presetCycleWasDown && app::gSet.presetCycleKey.load() != 0) {
                const int next = nf::presetCycleNext(app::detectPreset());
                app::applyPreset(next);
                app::saveSettings(configPath);
            }
            presetCycleWasDown = pcDown;
        }
        // 1.33: radar zoom cycle hotkey — steps 100/200/400/800 m presets.
        {
            const bool rcDown = app::keyDown(app::gSet.radarCycleKey.load());
            if (rcDown && !radarCycleWasDown && app::gSet.radarCycleKey.load() != 0) {
                app::gSet.radarRange = nf::radarRangeNext(app::gSet.radarRange.load());
                app::saveSettings(configPath);
            }
            radarCycleWasDown = rcDown;
        }
        // 1.26: crosshair cycle hotkey — steps dot -> cross -> T-shape -> circle
        // without opening the menu. Edge-detected like the other toggles.
        {
            const bool cycDown = app::keyDown(app::gSet.crosshairCycleKey.load());
            if (cycDown && !xhCycleWasDown && app::gSet.crosshairCycleKey.load() != 0)
                app::gSet.crosshairStyle = nf::crosshairStyleNext(app::gSet.crosshairStyle.load());
            xhCycleWasDown = cycDown;
        }
        const bool aimToggleDown = app::keyDown(app::gSet.aimBotToggleKey.load());
        if (aimToggleDown && !aimToggleWasDown) {
            app::gSet.aimbot = app::nextToggleState(app::gSet.aimbot.load());
            if (!app::gSet.aimbot.load()) app::gAimTarget = 0;
        }
        aimToggleWasDown = aimToggleDown;

        const bool menuDown = app::keyDown(app::gSet.menuKey.load());
        if (menuDown && !menuWasDown) {
            menuOpen = !menuOpen;
            overlay.setInteractive(menuOpen);
        }
        menuWasDown = menuDown;

        ImGui::GetIO().MouseDrawCursor = menuOpen;
        app::gMenuOpen = menuOpen; // 1.42: crosshair hide gate

        // 1.24: FPS cap and render scale are read from settings every frame so
        // a slider change lands without a restart.
        overlay.setFrameLimit(static_cast<float>(app::gSet.fpsCap.load()));
        overlay.setRenderScale(app::gSet.renderScale.load() / 100.f);
        // 1.29: stream-proof toggle lands live, like the sliders above.
        overlay.setCapturable(!app::gSet.streamProof.load());
        // 1.30: auto-save every 30 s when enabled. Cheap: settings are a small
        // JSON; the worker thread never touches this path.
        if (app::gSet.autoSave.load()) {
            const long long nowTick = static_cast<long long>(GetTickCount64());
            if (lastAutoSaveTick == 0) lastAutoSaveTick = nowTick;
            if (nowTick - lastAutoSaveTick >= 30000) {
                lastAutoSaveTick = nowTick;
                app::saveSettings(configPath);
                app::gAutoSaveAtMs = nowTick; // 1.48: "saved" pill
            }
        }

        const ImVec2 display = ImGui::GetIO().DisplaySize;
        app::gScreenWidth = static_cast<int>(display.x);
        app::gScreenHeight = static_cast<int>(display.y);

        app::State state;
        {
            std::lock_guard<std::mutex> lock(app::gSnapshot.mtx);
            state = app::gSnapshot.state;
        }

        app::drawHud(state);
        app::drawEsp();
        app::drawLoot();
        app::drawRadar();
        app::drawCrosshairOverlay(); // 1.25
        app::drawHudStrip(state); // 1.25
        app::drawMenu(game, configPath, menuOpen, quit);
        if (app::updateRestartRequested()) quit = true;

        overlay.endFrame();
    }

    app::gStop = true;
    if (worker.joinable()) worker.join();
    if (offsetsWorker.joinable()) offsetsWorker.join();
    app::saveSettings(configPath);
    overlay.shutdown();
    std::printf("[exit] clean\n");
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    app::recoverInterruptedUpdate(); // 1.63: heal an interrupted update swap
    SetProcessDPIAware();
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    Flags flags;
    if (!parseFlags(argc, argv, flags)) {
        app::printUsage();
        return 1;
    }
    if (flags.noConsole && GetConsoleWindow()) ShowWindow(GetConsoleWindow(), SW_HIDE);

    const std::string configPath = app::exeDir() + "offsets.json";

    if (flags.version) { std::printf("nightfall %s\n", app::versionString()); return 0; }
    if (flags.agentRun || flags.agentStatus || flags.agentJson || flags.agentDryRun || flags.agentReset)
        return runAgentCli(flags);
    if (flags.updateOffsets) return app::updateOffsets(configPath) ? 0 : 1;
    if (flags.checkOffsets) return app::checkOffsets(configPath);
    if (flags.updateCheck) return app::runUpdateCheck() ? 0 : 1;
    if (flags.update) return app::runUpdate() ? 0 : 1;
    if (flags.verifyUpdate) {
        const app::UpdateInfo info = app::checkForUpdate();
        std::string message;
        const bool ok = app::verifyUpdate(info, message);
        std::printf("[verify-update] %s\n", message.c_str());
        return ok ? 0 : 1;
    }
    if (!flags.importProfile.empty()) {
        nlohmann::json cfg;
        if (loadConfig(configPath, cfg)) app::loadSettings(cfg);
        std::string error;
        // 1.66: importProfileFile accepts both a JSON bundle and an NF1: blob
        // (the old inline JSON-only path rejected blob files).
        if (!app::importProfileFile(flags.importProfile, error)) {
            std::printf("[profile] %s\n", error.c_str());
            return 1;
        }
        if (!app::saveSettings(configPath)) {
            std::printf("[profile] could not save %s\n", configPath.c_str());
            return 1;
        }
        std::printf("[profile] imported from %s and saved to offsets.json (detected: %s)\n",
            flags.importProfile.c_str(), app::presetName(app::detectPreset()));
        return 0;
    }
    if (!flags.exportProfile.empty()) {
        nlohmann::json cfg;
        if (loadConfig(configPath, cfg)) app::loadSettings(cfg);
        const std::wstring wideExport = app::widen(flags.exportProfile);
        HANDLE file = CreateFileW(wideExport.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            std::printf("[profile] cannot write %s\n", flags.exportProfile.c_str());
            return 1;
        }
        const std::string text = app::exportProfileJson();
        DWORD written = 0;
        const BOOL wrote = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
        CloseHandle(file);
        if (!wrote || written != text.size()) {
            DeleteFileW(wideExport.c_str());
            std::printf("[profile] write failed\n");
            return 1;
        }
        std::printf("[profile] exported to %s\n", flags.exportProfile.c_str());
        return 0;
    }

    nf::Offsets offsets;
    std::string error;
    if (!offsets.load(configPath, error)) {
        std::printf("[config] %s\n", error.c_str());
        return 1;
    }
    std::printf("[config] %s (%s)\n", offsets.build.empty() ? "unknown build" : offsets.build.c_str(),
        offsets.module.c_str());

    nlohmann::json config;
    if (!loadConfig(configPath, config)) return 1;
    app::loadSettings(config);
    if (!flags.preset.empty()) {
        const int preset = app::presetByName(flags.preset);
        if (preset < 0) {
            std::printf("[preset] unknown preset: %s (legit, legit+, semi-rage, rage)\n", flags.preset.c_str());
            return 1;
        }
        app::applyPreset(preset);
        if (!app::saveSettings(configPath)) {
            std::printf("[preset] could not write %s\n", configPath.c_str());
            return 1;
        }
        std::printf("[preset] %s applied and saved to offsets.json (detected: %s)\n",
            app::presetName(preset), app::presetName(app::detectPreset()));
        return 0;
    }

    if (flags.autoMode) app::gSet.autoPlay = true;

    // 1.68: auto-update also runs while the app waits for Fortnite.
    auto restartIfRequested = [&]() -> bool {
        if (!app::updateRestartRequested()) return false;
        const std::string applied = app::updateAppliedMessage();
        std::string restartError;
        if (app::relaunchSelf(restartError))
            std::printf("[update] %s - new exe started\n", applied.c_str());
        else
            std::printf("[update] %s - restart failed: %s\n", applied.c_str(), restartError.c_str());
        app::clearUpdateRestart();
        return true;
    };
    if (!flags.verify && !flags.dump && !flags.info) app::startUpdateCheck();

    // 1.23: full auto. With autoPlay on the attach is retried until Fortnite is
    // running, and when the game closes the overlay waits for the next session
    // and attaches again with aimbot + triggerbot + ESP restored. No click.
    wraith::Process process;
    bool announcedWait = false;
    for (;;) {
        if (process.attach(app::widen(offsets.module).c_str())) break;
        if (restartIfRequested()) return 0;
        if (!app::gSet.autoPlay.load()) {
            std::printf("[attach] no process with %s loaded - start Fortnite first\n", offsets.module.c_str());
            return 1;
        }
        if (!announcedWait) {
            std::printf("[auto] full auto on - waiting for %s (retry every 2 s)\n", offsets.module.c_str());
            announcedWait = true;
        }
        app::pollUpdateCheck(false, 0);
        Sleep(2000);
    }
    if (app::gSet.autoPlay.load()) {
        app::gSet.aimbot = true;
        app::gSet.triggerbot = true;
        app::gSet.esp = true;
        std::printf("[auto] attached pid %lu - aimbot, triggerbot and ESP on\n", static_cast<unsigned long>(process.pid()));
    }
    app::gGamePid = process.pid();
    std::printf("[attach] pid %lu base 0x%llX size 0x%zX (read-only handle)\n",
        static_cast<unsigned long>(process.pid()),
        static_cast<unsigned long long>(process.base()), process.size());

    nf::Game game(process, offsets);
    // 1.70: refresh offsets when bootstrap fails. The old startup refresh only
    // ran after a good bootstrap, so a game patch that broke the chain made
    // the app exit before it could refresh. Try once right away, then every
    // 15 failed tries in full auto.
    auto refreshOffsetsNow = [&]() -> bool {
        if (!app::autoRefreshOffsets(configPath)) return false;
        nf::Offsets fresh;
        std::string loadError;
        if (!fresh.load(configPath, loadError)) return false;
        offsets = fresh;
        game.setOffsets(offsets);
        return true;
    };
    int bootstrapFailures = 0;
    while (!game.bootstrap()) {
        if (restartIfRequested()) return 0;
        if (nf::offsetsRefreshDue(bootstrapFailures, app::gSet.autoUpdateOffsets.load()) && refreshOffsetsNow()) {
            bootstrapFailures = 1;
            std::printf("[offsets] refreshed - retrying bootstrap\n");
            continue;
        }
        ++bootstrapFailures;
        if (!app::gSet.autoPlay.load()) {
            std::printf("[bootstrap] GEngine -> GameViewport -> UWorld not resolved - run --update-offsets\n");
            return 2;
        }
        if (bootstrapFailures == 1) std::printf("[auto] bootstrap failed - retrying every 2 s\n");
        app::pollUpdateCheck(false, 0);
        Sleep(2000);
    }
    std::printf("[bootstrap] world 0x%llX local pawn 0x%llX\n",
        static_cast<unsigned long long>(game.world()),
        static_cast<unsigned long long>(game.localPawn()));

    if (flags.verify || flags.dump || flags.info) {
        app::gScreenWidth = 1920;
        app::gScreenHeight = 1080;
        const app::State state = app::readState(game, true);
        if (flags.info) std::printf("%s", app::stateJson(state, offsets.build).c_str());
        else app::printState(state);
        return state.listOk && !state.players.empty() ? 0 : 3;
    }

    for (;;) {
        const int rc = runOverlay(process, game, configPath, flags.openMenu, flags.capturable, flags.solid);
        if (restartIfRequested()) return 0;
        if (rc != 0 || !app::gSet.autoPlay.load()) return rc;
        // 1.23: the game closed. Wait for the next session and attach again.
        std::printf("[auto] game closed - waiting for the next session\n");
        app::gStop = false;
        app::gGamePid = 0;
        Sleep(2000);
        // 1.70: pick up offsets refreshed during the last session, and check
        // the public dump again in case the game patched before this relaunch.
        if (app::gSet.autoUpdateOffsets.load()) app::autoRefreshOffsets(configPath);
        {
            nf::Offsets fresh;
            std::string loadError;
            if (fresh.load(configPath, loadError)) {
                offsets = fresh;
                game.setOffsets(offsets);
            }
        }
        for (;;) {
            if (process.attach(app::widen(offsets.module).c_str())) break;
            if (restartIfRequested()) return 0;
            app::pollUpdateCheck(false, 0);
            Sleep(2000);
        }
        app::gSet.aimbot = true;
        app::gSet.triggerbot = true;
        app::gSet.esp = true;
        // 1.66: retry bootstrap in place (the old `continue` jumped back to
        // runOverlay with an unbootstrapped game instead of retrying).
        // 1.70: refresh offsets on the first failure and every 15 tries.
        int reattachFailures = 0;
        while (!game.bootstrap()) {
            if (restartIfRequested()) return 0;
            if (nf::offsetsRefreshDue(reattachFailures, app::gSet.autoUpdateOffsets.load()) && refreshOffsetsNow()) {
                reattachFailures = 1;
                std::printf("[offsets] refreshed - retrying bootstrap\n");
                continue;
            }
            ++reattachFailures;
            std::printf("[auto] bootstrap failed after re-attach - retrying\n");
            app::pollUpdateCheck(false, 0);
            Sleep(2000);
            if (!process.alive()) {
                for (;;) {
                    if (process.attach(app::widen(offsets.module).c_str())) break;
                    if (restartIfRequested()) return 0;
                    app::pollUpdateCheck(false, 0);
                    Sleep(2000);
                }
            }
        }
        app::gGamePid = process.pid();
        std::printf("[auto] re-attached pid %lu - aimbot, triggerbot and ESP on\n", static_cast<unsigned long>(process.pid()));
    }
}
