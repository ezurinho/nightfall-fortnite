# nightfall

External ESP / aim tooling for **Fortnite** (Unreal Engine 5, `FortniteClient-Win64-Shipping.exe`).
No injection, no DLL, no hooks, no writes to the game process: it opens a **read-only** handle,
follows the public pointer chain, and draws in its own layered overlay window.

```
Game                    Fortnite, UE5
Read path               OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE)
Overlay                 D3D11 -> DIB -> UpdateLayeredWindow, WS_EX_LAYERED | WS_EX_TRANSPARENT
                        random class name + title per run, SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)
Offsets                 offsets.json, hot-editable, one-command update from a public dump
```

[![Download nightfall.exe](https://img.shields.io/badge/Download-v1.61-2f855a?style=for-the-badge&logo=github)](https://github.com/ezurinho/nightfall-fortnite/releases/latest)

## Hit chain window setting (1.61)

How long hits keep chaining into the streak is now a setting: a `Hit chain window`
slider (300-2000 ms, default 1000) next to the snapline options, persisted as
`hit_chain_ms` and wired through snapshot load, defaults, profile export and the
undo list (`hitChainMsClamp` in `src/espmodel.hpp`). Evidence:
`nightfall.exe --version` -> `nightfall 1.61`. (5144 checks.)

## Best chain of the session in the HUD stats strip (1.60)

The chain counter now keeps a session best: once a chain of 2+ lands, the strip
appends ` | best x12` (`bestStreakText` in `src/humanize.hpp`, tracker
`gHitStreakBest` raised lock-free from the hit-marker path). A single hit never
names itself. Evidence: `nightfall.exe --version` -> `nightfall 1.60`. (5140 checks.)

## Session hit counter in the HUD stats strip (1.59)

Every hit-marker fire bumps a session total and the strip names it once the
first hit lands: ` | hits 27` (`hitsText` in `src/humanize.hpp`, counter
`gHitHits`). Zero hits stay silent. Evidence: `nightfall.exe --version` ->
`nightfall 1.59`. (5136 checks.)

## Frame time in the HUD stats strip (1.58)

The strip names the average frame time right after the avg/low fps pair:
` | 5.6ms` (one decimal, `1000/avg` rounded down). A non-finite or non-positive
average stays silent, and a 100 ms+ slideshow is not named (`frameMsText` in
`src/hudlayout.hpp`). Evidence: `nightfall.exe --version` -> `nightfall 1.58`.
(5133 checks.)

## Local clock in the HUD stats strip (1.57)

The top-centre HUD stats strip closes with the local time in 24-hour form,
` | 14:05` (`hudClockText` in `src/hudlayout.hpp`). A failed local time read or
an out-of-range hour/minute renders nothing instead of a fake clock. Evidence:
`nightfall.exe --version` -> `nightfall 1.57`. (5127 checks.)

## Session uptime in the HUD stats strip (1.56)

The top-centre HUD stats strip now names how long the overlay has been up:
`... 60 fps | up 12m` after the first minute, then ` | up 2h05m` past an hour.
The first minute stays silent so a fresh start adds nothing (`hudUptimeText` in
`src/hudlayout.hpp`, fed in `drawHudStripImpl`). Evidence:
`nightfall.exe --version` -> `nightfall 1.56`. (5121 checks.)

## Average fps and 1% low in the HUD stats strip (1.55)

The top-centre HUD stats strip now keeps a rolling window of the last 120
frames and names the average and the 1% low when the frame rate really dips:
`... 60 fps | avg 60 | low 48`. A steady frame rate stays silent, and zero or
bad samples never enter the window (`FpsWindow` and `fpsLowText` in
`src/hudlayout.hpp`). The update pill shows only when a newer release exists and
the download checks SHA-256 before applying. Evidence:
`nightfall.exe --version` -> `nightfall 1.55`. (5112 checks.)

## Peak fps in the HUD stats strip (1.54)

The dismissible top-centre HUD stats strip names the session peak:
`... 60 fps | peak 144` when the peak is clearly above the current rate.
`hudStripText` optional peak in `src/espmodel.hpp`. (5091 checks.)

## Narrow HUD keeps the peak fps (1.53)

Narrow displays (under 480 px, like 390x844) now show the session peak too:
when the peak is clearly above the current rate the compact line appends
`  pk 144` (`world ok  p 7  42 m  cam ok  60 fps  pk 144`, 43 chars, still
inside 370 px). Same 10 % and 1 fps gap as the wide `(peak 144)` suffix
(`hudNarrowText` in `src/hudlayout.hpp`). Renders:
`docs/renders/menu-preview-1920x1080.png`, `-1440x900.png`, `-390x844.png`.
Evidence: `nightfall.exe --version` -> `nightfall 1.53`. (5083 checks.)

## Session peak fps in the HUD strip (1.52)

The wide HUD status strip now shows the session peak frame rate next to the
current rate when the peak is clearly above it (`60 fps  (peak 144)`), so a
spike or a stutter is visible at a glance (`hudPeakFps` / `hudShowPeak` in
`src/hudlayout.hpp`). Renders: `docs/renders/menu-preview-1920x1080.png`,
`-1440x900.png`, `-390x844.png`. Evidence: `nightfall.exe --version` ->
`nightfall 1.52`. (5074 checks.)

## Clean scroll edge, preset sidebar, low-FPS warning (1.51)

The sidebar preset block no longer overlaps the shortcut hint line: the PRESET
label and the four pills are anchored above the hint (`presetBlockLayout` in
`src/menulayout.hpp`). A row cut by the footer edge (the half visible "FOV
pulse" line at 1920) now fades out under a soft 22 px gradient instead of
reading as a ghost line. On wide displays, after the overlay runs under 45 fps
for 2 seconds, an amber chip at the bottom right shows `low fps 24  (3s)` so a
slow PC gets a visible reason for sluggish aim (`lowFpsWarning` in
`src/hudlayout.hpp`). Renders: `docs/renders/menu-preview-1920x1080.png`,
`-1440x900.png`, `-390x844.png`. Evidence: `nightfall.exe --version` ->
`nightfall 1.51`.

## Narrow HUD and preview version pill (1.50)

On narrow displays (under 480 px wide, like 390x844) the overlay HUD now
switches to a compact layout: the status line reads
`world ok  p 7  42 m  cam ok  60 fps` at 15 px, hints have a short form
(`launch Fortnite, then --update-offsets`, `in lobby? waiting for match`), and
the bottom hotkey strip keeps only the pairs that fit inside the screen width
(`menu INS  panic F8  esp F2  aim F4  aim key F6` when they fit). At 1920 and
1440 the HUD is unchanged. The preview fixture now takes its version from
`versionString()` and is marked up to date, so previews never show a stale
`update 1.49` pill; the header pill still appears when a newer release exists.
Pure helpers live in `src/hudlayout.hpp` (5047 checks, 0 failures).
Renders: `docs/renders/menu-preview-{1920x1080,1440x900,390x844}.png`.
Evidence: `nightfall.exe --version` -> `nightfall 1.50`.

## What 1.24 changes

- **Profile share, clipboard + file (Config → Profile share)**: "Copy profile" puts the
  whole setup on the clipboard as `NF1:` + base64(gzip); "Paste profile" validates and
  applies it. "Save to file" / "Load from file" round-trip a readable JSON bundle
  through `nightfall-profile.txt` next to the exe (`std::filesystem`). The gzip codec
  (`src/profile_codec.hpp`) is self-contained: stored-block DEFLATE out, full inflate
  (fixed/dynamic Huffman) + CRC32/ISIZE verify in, so blobs from real gzip tools
  decode too.
- **Panic disable key** (`panic_disable_key`, default **F12**, rebindable): one press
  instantly turns aimbot, triggerbot and ESP off and flashes the status bar (menu
  outline) and the HUD banner for 1.5 s (`nf::panicDisableApply`,
  `nf::panicFlashAlpha` — pure and tested). The old panic key (END, hides the
  overlay) is unchanged.
- **FPS cap and render scale** (`fps_cap` 30–240, `render_scale` 50–150 %): sliders in
  Config → Settings (Simple and Advanced). The cap paces the overlay loop (replacing
  the hard-coded 66 fps wait); the scale sizes the D3D render target and the present
  path stretches it back onto the full-size DIB. Both clamp on load and persist.
- **ESP box style "3D box"**: the combo gains a fourth style that projects the eight
  world corners (`nf::box3DCorners`, 35 cm half-width, 8 % head margin) and draws the
  12-edge cage when every corner projects; a mini preview next to the combo shows the
  selected style (`menu-preview-visuals-1920x1080.png`).
- Tests: **4713 checks, 0 failures** (`tests.bat`), including base64 RFC 4648 vectors,
  gzip round trip + corruption rejection, blob round trip, panic-disable handler,
  clamp/persistence checks and the 3D box geometry. Renders regenerated at
  1920x1080, 1440x900 and 390x844.
- Evidence: `nightfall.exe --version` → `nightfall 1.24`.

## Session clock (1.32)

The footer status bar on every page shows how long the overlay has been open:
`session 00:00 · nightfall 1.32 · read-only`, as `mm:ss` under an hour and
`h:mm:ss` after. Turn it off in Config (Simple or Advanced) → **Session clock**;
the choice is saved in `offsets.json` (`session_clock`) and travels in profile
bundles (`sessionClock`). Pure helpers live in `src/session_clock.hpp`
(`sessionClockText`, `footerRightText`), covered by 11 checks in `tests.bat`
(4923 checks, 0 failures). Renders: `docs/renders/menu-preview-{1920x1080,1440x900,390x844}.png`.
Evidence: `nightfall.exe --version` → `nightfall 1.32`.

## Auto-update every 10 minutes, update pill, full auto (1.23)

- **Periodic auto-update** (`pollUpdateCheck` in `src/selfupdate.cpp`, pure schedule helpers in `src/update_schedule.hpp`): the overlay checks at launch, **every 10 minutes**, and when the game window gets focus back (at most once a minute). The lookup runs in a background thread and never blocks the render loop.
- **Update pill** in the header (`update 1.23`) appears only when a newer release with a `nightfall.exe` asset exists. The Updates card (Simple About and Advanced) shows the latest tag, a short changelog (up to 3 lines from the release body) and the **Update now** button.
- **Download, verify, apply, relaunch**: `winHttpDownload()` retries up to 3 times and resumes with `Range: bytes=<have>-` (HTTP 206 appends, 200 restarts). The exe is checked against `SHA256SUMS.txt` (SHA-256), swapped in place (`nightfall.exe.old` kept), `offsets.json` is refreshed only when it verifies, and the new exe starts again with the same arguments. Settings stay in `offsets.json`.
- **Full auto** (`auto_play`, on by default; `--auto` forces it for one run): nightfall waits for `FortniteClient-Win64-Shipping.exe` and attaches alone, keeps aimbot + triggerbot + ESP on for the whole session, and when the game closes it waits for the next session and attaches again with the three restored. An `auto` chip in the header shows the mode.
- **RGB accent cycling on by default** (`rgb_accent` default true; toggle in Config -> Settings, Simple and Advanced).
- **Renders**: `docs/renders/menu-preview-1920x1080.png`, `menu-preview-1440x900.png`, `menu-preview-visuals-1920x1080.png`, `menu-preview-390x844.png` (HUD), plus the RGB cycle frames `menu-preview-rgb-{0,1,2}.png`.
- Tests: **4371 checks, 0 failures** (`tests.bat`), including the schedule helpers, short changelog, auto-play policy, `auto_play` + `rgb_accent` profile round-trip and the `updateCheckView` hook.
- Evidence: `nightfall.exe --version` -> `nightfall 1.23`; `--update-check` -> `current 1.23, latest release 1.22, already up to date`; `--verify-update` -> `verified 1.22 (1188352 bytes, sha256 9e0c7ed722c3...)`; `--auto` with no game -> `[auto] full auto on - waiting for FortniteClient-Win64-Shipping.exe (retry every 2 s)`.

## Setup wizard, UX polish, presets, scale (1.20-1.22)

- **First-run setup wizard** (`onboarding_done`, default false so a fresh config opens it once):
  centered 3-step card over the dimmed menu (InvisibleButton blanket so the page underneath
  ignores clicks), 3-dot progress indicator, Back / Next and Esc to finish.
  1. **Pick a playstyle** - Legit / Legit+ / Semi-rage / Rage preset buttons (`applyPreset()`,
     active preset highlighted via `detectPreset()`), one-line description.
  2. **Choose what to see** - ESP overlay, Boxes, Names, Skeleton, Radar, Team filter.
  3. **Offsets & safety** - itsunderscores public dump note, Auto-update offsets toggle,
     **Open Config** / **Finish**.
  **Replay setup** button on the Info page. Pure helpers `nf::wizardNextStep` /
  `nf::wizardStepTitle`. `onboarding_done` round-trips through profile export/import and undo.
- **Keyboard shortcuts**: `Ctrl+1..5` page switch, `Ctrl+Tab` next page, `Ctrl+Z` undo,
  `Ctrl+Y` / `Ctrl+Shift+Z` redo. Ignored while a text input or key-bind capture is active;
  held `Ctrl+Tab` / `Ctrl+<digit>` is swallowed. Helper `nf::pageForShortcut`.
- **Footer status bar**: left = active page + preset (`Visuals  Legit+`); right = fresh status
  message that stays opaque 2.0 s then fades linearly to 0 at 3.0 s (`nf::statusFadeAlpha`)
  before falling back to `nightfall 1.22 · read-only`.
- **Sidebar**: muted shortcut hint (`Ctrl+Z undo · Ctrl+Y redo · Ctrl+1..5 pages`) and hover
  tooltips (`nf::pageTooltip`).
- **Reset defaults** button in Config -> Settings (Simple + Advanced): `app::resetSettingsDefaults`
  restores every field to its compiled default and saves.
- **Key bind presets**: "Insert preset" (Insert / RMB / X5 / End / Delete / Home) and
  "F-keys preset" (F8 / F4 / F9 / F12 / F7 / F6) in Key binds (Advanced); helper
  `nf::keyBindPreset`.
- **Menu scale** combo (80%..140%, persisted as `menu_scale`, `FontGlobalScale` + window size);
  helper `nf::menuScaleStep`.
- **Radar pulse + distance blips (1.17)**: pulsing ring on the nearest enemy blip, blip radius
  scaled by distance, toggle in Radar Advanced, `radar_pulse` persisted.
- Version string `1.22` (`src/selfupdate.cpp`, profile `version`). `preview.bat` reviewed at
  1080x760 (Simple and Advanced, all pages, `NF_PREVIEW_WIZARD=1` wizard frame): no clipping or
  overlaps.
- Tests: **4346 checks, 0 failures**.

## Animated glass sheen (1.19)

- The menu surface now draws two soft accent light blobs that drift slowly with
  `ImGui::GetTime()` behind the content (alpha 5-6%, 6 stacked rings each), so the
  surface feels alive without hurting readability; colors follow the active theme and
  the RGB accent cycle. Drawn first so every card, toggle and label sits above it.
- Reviewed at 1080x760 in the preview frames (Visuals, Simple): tabs, cards and footer
  stay legible and nothing clips.

## UI themes (1.18)

- New **Theme** selector (Config -> Settings, Simple and Advanced, persisted as `theme_id`):
  **Aurora** (default purple kit), **Midnight** (deep blue, cool accent), **Neon**
  (magenta/pink accent), **Glass** (cyan accent, lighter cards). Palettes follow the
  structure of the free `Patitotective/ImThemes` feed; the active palette swaps accent,
  text and window/sidebar/header colors, while the RGB cycle still layers on top.
- Pure helpers `nf::parseThemeId`, `nf::themeName`, `nf::themePalette` covered by tests;
  `theme_id` round-trips through the profile bundle and the undo stack.
- `preview.bat` with `NF_PREVIEW_THEME=1` renders `menu-preview-theme-0..3.bmp` (one per
  theme); reviewed Midnight/Neon: accent and surfaces change without clipping.
- Tests: 3989 checks, 0 failures.
## Radar pulse + distance blips (1.17)

- Pure helpers in `src/espmodel.hpp`: `nf::radarBlipSize(distance, range, base=3)` maps
  distance (0..range) to a blip radius between 5 px (point blank) and 2 px (at/beyond range),
  clamped, falling back to `base` for an invalid range; `nf::radarPulseActive(t, periodMs=1200)`
  is true during the first 35% of each period for the nearest-enemy pulse ring.
- `drawRadar` now sizes blips with `nf::radarBlipSize` (slightly larger when closer) and,
  when **Nearest enemy pulse** is on, draws a subtle pulsing ring around the nearest drawn
  enemy blip using `nf::radarPulseActive(ImGui::GetTime())`. Visual only: no extra memory reads.
- New **Nearest enemy pulse** toggle (Radar page, Advanced only, persisted as `radar_pulse`,
  default on) added to the undo stack (`kUndoFields` / snapshotState / applySnapshotState) and
  round-tripped through the profile bundle.
- Tests: 4000 checks, 0 failures.

## Zero-decrypt names + null bullet fallback (1.16)

- Player names are resolved once on the read worker (`readName` / `decryptName` in
  `src/sdk.hpp`); the ESP renderer only reads `Player::name` and never calls decrypt itself.
- New **Zero-decrypt names** toggle (Config -> Settings, Simple and Advanced, persisted as
  `zero_decrypt`, default off): when a player's name is blank (decryption unavailable), the ESP
  draws a neutral placeholder `player #<index>` (or `player` when the index is unknown) instead
  of drawing nothing. Existing non-empty names are unchanged; with the toggle off a blank name
  still draws nothing.
- Pure helper `nf::namePlaceholder` covered by tests (named passthrough, blank + zeroDecrypt
  placeholder with index / unknown index, blank without the option stays empty) and
  `zero_decrypt` round-trips through the profile bundle (`--export-profile` / `--import-profile`).
- Tests: 3963 checks, 0 failures.
- Null bullet fallback: new toggle (Config -> Settings, Simple and Advanced, persisted as `null_aim_fallback`, default on). When the aim target is lost, a soft lock is held up to 0.5 s with zero mouse movement (no snap) so the same pawn can be reacquired; off restores immediate clearing. Pure helper `nf::nullFallback` covered by tests.

- New **Null bullet fallback** toggle (Config -> Settings, Simple and Advanced, persisted as
  `null_aim_fallback`, default on): when the locked aim target is lost, the lock is held
  softly for up to 0.5 s (same pawn sticky aim and reaction deadline preserved, no mouse
  movement issued instead of snapping or dropping immediately). Off restores the old
  immediate clear; no new memory reads are added.
- Pure helper `nf::nullFallback` covered by tests (locked, fresh unlocked fallback weight 0.35,
  0.5 s boundary, expired, not allowed) and `null_aim_fallback` round-trips through the profile
  bundle.
- Tests: 3972 checks, 0 failures.
- Tests: 3972 checks, 0 failures.

## Target HUD (1.15)

- New **Target HUD** toggle (Aimbot -> Aimbot, Simple and Advanced, persisted as
  `target_hud`, default on): while the aimbot is locked on a player, a chip under the
  status line shows `locked  <name>  <distance> m` using the active accent color, stacked
  below the spectator badge instead of overlapping it.
- Pure helper `nf::targetBadge` covered by tests (empty when unlocked, blank name fallback,
  negative distance clamp, long-name ellipsis) and `target_hud` round-trips through the
  profile bundle.
- `preview.bat` with `NF_PREVIEW_HUD=1` renders `menu-preview-hud.bmp` with a fake locked
  target and spectator count to verify the chip layout.
- Tests: 3953 checks, 0 failures.

## RGB accent cycle (1.14)

- New **RGB accent cycle** toggle (Config -> Settings, Simple and Advanced, persisted as
  `rgb_accent`): the menu accent hue advances continuously through the HSV hue wheel
  (`nf::hueRgb` + `theme::accent()/accentBright()/accentDim()/accentLine()`), including
  sidebar highlight, active tab, toggles, sliders, buttons and the ImGui style entries
  resynced each frame. Off by default (fixed purple kit accent).
- Pure helper `nf::hueRgb` covered by tests (wrap, negative phase, zero saturation,
  hue ordering) and the setting round-trips through the profile bundle.
- `preview.bat` with `NF_PREVIEW_RGB=1` renders `menu-preview-rgb-0..2.bmp` at three
  cycle phases to verify the hue actually changes.
- Tests: 3945 checks, 0 failures.

## Profile import + in-menu update check (1.13)

- `nightfall --import-profile FILE`: load a bundle written by `--export-profile` (or a bare
  settings object), validate it, apply and save to `offsets.json`. Missing keys keep current values.
  Pure helper `importProfileJsonText` covered by tests (full bundle, bare object, bad JSON rejects).
- **Update card in the menu** (Info page, Simple and Advanced): one background check at launch
  (`startUpdateCheck`, detached thread, no UI blocking). When a newer release exists the Info page
  shows `nightfall X is available`, a one-line changelog and an **Update now** button; the button
  only appears when an update is actually available and runs the checksum-verified swap.
- Tests: 3945 checks, 0 failures.

## Portable profiles, state JSON, verified updates (1.12)

- `nightfall --export-profile FILE`: writes a portable JSON bundle (`version`,
  `preset`, full `settings` object) for sharing or backup.
- `nightfall --info`: same read/capture pipeline as `--verify`, printed as JSON
  (`version`, `offsets_build`, `list_ok`, `players[]` with name/team/distance/flags/spectators,
  `loot`, `camera_ok`) - no pointers, safe for scripts.
- `nightfall --verify-update`: runs the update path (check + download + SHA256 verify)
  and writes nothing. The GitHub asset parser now skips nested `uploader` objects, so
  `--update-check` / `--update` / `--verify-update` actually see `nightfall.exe`,
  `offsets.json` and `SHA256SUMS.txt` (same fix as spectre 1.15).
- Tests: 3945 checks, 0 failures.

## Loot ESP, spectators, filters (1.11)

- **Loot ESP** (`loot_esp`, Visuals -> Loot ESP, off by default): walks the world
  actor list (`PersistentLevel -> Actors`, actor location at `ActorLocation` 0x138 /
  `RootComponent+0x138`) and draws non-player loot actors with a short name and
  rarity color (grey/green/blue/purple/gold/mythic). Offsets `loot.PickupItemDef`
  (0x380) and `pickup.RarityIndex` (0xD30) added to `offsets.json` (sihost 44.10 dump).
- **Spectators badge** (`spectators`, on by default): reads the local pawn's
  spectator count (`player.Spectators` 0xB48 -> `SpectatorArray` +0x48) and shows a
  red `SPECTATORS N` chip in the menu header and a badge in the HUD, plus an Info row.
- **Min distance** slider (`min_distance`, 0-300 m, 0 = no limit) and an Advanced-only
  **Name filter** box (`name_filter`): players outside the range or not matching the
  text are neither drawn nor aimed at.
- **Team colors** toggle (`team_colors`, on by default): same team = cyan, enemies = red
  instead of the per-team palette.
- All helpers are pure (`passesDistanceFilter`, `passesNameFilter`, `rarityColor`,
  `lootShortName`, `teamColorRgb`, `spectatorBadge` in `src/espmodel.hpp`) and covered by
  tests: 3945 checks, 0 failures.

## Simple / Advanced view (1.10)

The menu header now has a visible **Simple / Advanced** pill (next to the logo):

- **Simple** is the default: Visuals (ESP + team filter + max distance), Aimbot
  (master switch, FOV circle/arrows, FOV, smoothing, hitbox), Radar (radar + size/range),
  Config (Save settings) and Info (version/offsets + Quit). No key binds, no offsets
  editor, no runtime hex dump, no search box.
- **Advanced** shows everything: visible-only heuristic, bots/knocked toggles, the Match
  card, aim latch, prediction, sticky, humanization card, triggerbot card, view cone,
  smart radar, the key bind + offsets + settings cards with Reset keys, the runtime card
  with raw addresses, and the Ctrl+F search box.
- The choice is saved in `offsets.json` (`ui.advanced`) and restored on the next launch.
- Both views are rendered by `preview.bat` (`build\menu-preview-0..4.bmp` for Simple,
  `build\menu-preview-adv-0..4.bmp` for Advanced).
- Tests: 3870 checks, 0 failures.

## Features

- **ESP** — boxes, skeleton (16 bones, 15 links), names (decrypted from `PlayerState`), distance,
  snaplines, per-team colours, knocked / bot filters, distance cutoff.
- **Radar** — 2D blip map with view cone, rotated by the local camera yaw.
- **Humanized aimbot** — hold the aim key to steer towards a target with an ease-out or
  ease-in-out smoothing curve, small per-step jitter, a reaction delay before locking a new
  target, a sticky bonus that keeps the current target, hitbox choice (head / neck / chest) and
  velocity prediction for moving targets. Moves the mouse with relative `SendInput`.
- **Humanized triggerbot** — non-blocking click with a randomized delay and hold time, inside a
  pixel radius around the crosshair. The worker loop never sleeps through a click.
- **Aim options** — aim toggle (press the aim key to latch aim on/off instead of holding), head
  dot marker on the head bone, and triggerbot only while aim is active (`aim_toggle`, `head_dot`,
  `trigger_require_aim` in `offsets.json`, Aimbot tab).
- **Presets** — Legit, Legit+, Semi-rage, Rage, saved straight into `offsets.json`.
- **Preset from the command line (1.1)** — `nightfall --preset semi-rage` applies the preset,
  saves it to `offsets.json` and exits with `[preset] Semi-rage applied and saved to offsets.json`
  (no Fortnite process needed). Names are case-insensitive and ignore `-`, `_` and spaces
  (`legit`, `legit+`, `semi-rage`/`semi_rage`/`semirage`, `rage`); an unknown name prints the
  valid list and exits 1. This makes switching presets scriptable and testable without the game.
- **Panic key** — `END` by default: hides the overlay and stops aim and trigger immediately;
  press it again to restore. Rebindable in the Config tab.
- **Panic disable key (1.24)** — a second panic bind (`panic_disable_key`, default F12, rebindable in Key binds) that instantly turns aimbot, triggerbot and ESP off and flashes the status bar / HUD banner for 1.5 s; holding it does not re-trigger.
- **Profile share (1.24)** — copy the whole setup to the clipboard as `NF1:` + base64(gzip) or save/load it as a file (`nightfall-profile.txt`) from Config → Profile share; same bundle as `--export-profile` / `--import-profile`.
- **Quick toggle keys (1.2)** - `INSERT` toggles ESP and `DELETE` toggles the aimbot without opening the menu; both keys appear in the Aimbot tab and can be rebound from the Config tab like the menu, aim, trigger and panic keys. `INSERT` is also the default menu key, so out of the box one press opens the menu and toggles ESP together; rebind one of them to keep the ESP toggle menu-free. New `esp_toggle_key` / `aim_toggle_key` settings are saved and loaded with the rest.
- **Offsets age line (1.2)** — the Config tab shows `offsets <build> · updated N days ago` (or `updated today` / `age unknown`) read from the loaded offsets.json mtime and build string, so it is obvious when Fortnite patched and `--update-offsets` should be run.
- **Offsets updater** — `nightfall --update-offsets` downloads the current public
  `itsunderscores/Fortnite-Offsets` dump and merges the engine / player / aim keys.
- **Config tab caching + reset keys (1.6)** — the offsets age line no longer re-opens and parses
  `offsets.json` every frame (cached by mtime, refreshed at most once a second), and a **Reset keys**
  button restores the default binds (INSERT menu/ESP, MOUSE2 aim, MOUSE5 trigger, END panic, F12 panic disable, DELETE aimbot).
- **Visible only heuristic (1.5)** — optional render-time visibility check (public 44.x method:
  `lastRender + 0.06 >= lastSubmit` on the mesh, `renderVisible` in `src/espmodel.hpp`). Off until
  `player.MeshLastSubmit` / `player.MeshLastRender` are set in `offsets.json` (both default `0x0` in
  this build, since the values were not confirmed against a live client); the **Visible only
  (heuristic)** checkbox in Visuals then filters ESP and aim. It is a heuristic, not a raycast.
- **Keybind conflict warning (1.5)** — the Config tab counts shared key bindings across the six
  actions (`keyConflictCount`) and shows `key conflict: N shared binding(s)` in amber.
- **HUD hint strip (1.5)** — a bottom-left strip in the overlay shows the live binds for menu,
  panic, ESP toggle, aimbot toggle and aim key; the Info tab prints `nightfall <version>`.
- **Version flag (1.5)** — `nightfall --version` prints the built-in version and exits.
- **FOV arrows + nearest chip (1.9)** — `fov_arrows` (Aimbot tab, on by default) draws a small
  direction triangle on the FOV circle for every enemy that is off screen or behind the camera,
  pointing at their bearing (`fovArrow` in `src/espmodel.hpp`, pure + tested). The overlay HUD
  now also shows the nearest enemy distance (`nearestDistance`): `nightfall  world ok  players 7
  nearest 42 m  camera ok  60 fps`.
- **Smart radar + page fade (1.8)** — the Radar page gains **Smart radar** (`smart_radar` in
  `offsets.json`, toggle on the Radar tab): a blip is classified as on-screen, far (rim, via the
  circular clamp) or **off-camera** (`smartRadarView`: |screen x| < 0.9, screen y < 0.9) and off-camera
  players are drawn as a small dim marker so "far away" and "behind you" no longer look the same.
  `radarBearing` gives the rim compass angle. Page switching now has a short content micro-fade
  (`pageFadeAlpha`, ~120 ms). All helpers are pure (`src/espmodel.hpp`) and unit tested.
- **Current offsets 44.10 (1.7)** — `offsets.json` now carries the `Fortnite+Release-44.10-CL-61568780`
  consensus values gathered from public dumps (`itsunderscores/Fortnite-Offsets`, the underscores.dev
  SDK viewer, sihost): `gEngine 0x1C755308`, `PlayerArray 0x290`, `GameInstance 0x250`, `GameState 0x1D8`,
  `Levels 0x1F0`, `Seconds 0x198`, `PlayerName 0xA70`, `KillScore 0x1018`, `bIsCrouched 0x440`,
  `bIsABot` bitfield byte at `0x282` with mask `0x08`, `TargetedFortPawn 0x17C8`, `LocationUnderReticle 0x21A0`,
  weapon / loot / pickup sections, and `RotationLayout "spread"` (a @ 0, b @ +0x20, c @ +0x1D0). The static
  `UWORLD` is encrypted in 44.x and is no longer read; the world always comes from the `gEngine` chain.
  Sources and conflicts are written down in `docs/OFFSETS-CURRENT.md`.
- **Dual LastRenderTime + visibility (1.7)** — public dumps disagree on the mesh timestamp offset
  (`0x328` in the live viewer, `0x32C` upstream). `offsets.json` keeps both (`core.LastRenderTime`,
  `core.LastRenderTimeAlt`); the reader reads both and picks the plausible one (finite, within a second
  of `UWorld.Seconds`, newest wins). The `Visible only` heuristic now uses `Seconds - LastRenderTime > 0.06`
  (plus the old mesh fields when set) and `--verify` prints both raw values and the visibility result.
- **Bones composed with ComponentToWorld (1.7)** — when the mesh transform at `0x1E0` is a valid
  `FTransform` (stride 96, translation 32), each bone is composed through `ToMatrixWithScale` + matrix
  multiply instead of being read as a raw world translation; otherwise the raw path still works.
- **Validated offsets refresh (1.7)** — `--update-offsets` no longer replaces `offsets.json` with
  whatever the URL returns. It fetches the upstream README to read the current build string, skips when
  the local build is already current, otherwise fetches the dump (raw.githubusercontent with a
  jsDelivr fallback), parses the JSON, merges the mapped engine / player / aim keys (loot / pickup
  copied whole) and validates the required keys before writing anything. Writes are atomic
  (temp file + `MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH)`) and the previous file is kept as
  `offsets.json.bak`. If the upstream file only lists the known `LastRenderTimeAlt` value, the local
  primary stays; when a new primary arrives the old primary is demoted to `LastRenderTimeAlt`.
  `--check-offsets` performs the read-only check: exit `0` current, `2` update available, `1` failed.
- **Offsets auto refresh at startup (1.7)** — when `settings.auto_update_offsets` is on (default) the
  overlay starts a background check right after launching: current offsets show `offsets current`
  (green chip in the header), a newer build is downloaded, validated, written atomically and the header
  shows `offsets refreshed - restart to apply`. The Config tab shows the live status, the age line and
  `Update offsets now`; file access is serialized with the settings save (`gConfigFileMtx`).
- **Menu redesign on the kit (1.7)** — the ImGui menu was rebuilt on the vendored LianFlow kit instead
  of stock widgets: custom header with a draggable title bar, logo, version chip and live chips
  (players / offsets freshness / fps); 188 px sidebar with geometry-drawn icons, a sliding selection pill,
  hover nudge and always-visible preset pills; card sections drawn with `ImDrawListSplitter`; animated
  toggle switches, custom sliders with value pills, combo rows, pill buttons, a search box that filters
  every row (`N matches`, empty state, `Ctrl+F` to focus, `Esc` to clear) and a 4 s fading status strip in the footer. Typography is Poppins
  14 / 17 / 21 from the embedded font. Pages: Visuals, Aimbot (with a live Match card), Radar, Config
  (key binds, offsets freshness, settings) and Info. `preview.bat` renders all five pages offscreen
  (D3D11 + ImGui, 780x680) to `build\menu-preview-*.bmp` for visual review without the game.
- **Undo / redo (1.7)** — `Ctrl+Z` and `Ctrl+Y` in the menu walk a 64-step snapshot stack of every
  setting (toggles, sliders, key binds, presets, offsets auto-update); the footer briefly shows `undo` /
  `redo`. The pure stack lives in `src/undostack.hpp` and is unit tested.
- **Aim/trigger hardening (1.4)** — aim and trigger only act while the Fortnite window is in the
  foreground (window focus never leaks clicks or mouse movement into another app), slow aim steps
  keep their fractional pixel remainder between ticks (`PixelAccumulator`), and the worker loop
  backs off to 200 ms while the panic key is held, 40 ms when unfocused or with every feature off,
  and 6 ms (+-1 ms jitter) when active. The panic key now stops reading game memory altogether.
- **ESP parity (1.4)** — boxes are built from the feet bones when they are readable (head -> feet,
  widening a little for a crouch), with three styles (Full / Corners / Filled) and BOT / KNOCKED
  badges above the box; configurable in the Visuals tab (`box_style`, `badges` in `offsets.json`).
- **Radar 2.0 (1.4)** — blips use a circular clamp (`radarBlip`): targets beyond range sit on the rim
  instead of being culled on a square, so the dot can never leave the radar circle.
- **Camera rotation layout (1.4)** — `offsets.json` `core.RotationLayout` selects `contiguous`
  (old default) or `spread` (public 44.x dumps: a @ +0x00, b @ +0x20, c @ +0x1D0 via `core.RotationB` /
  `core.RotationC`).
- **Auto update (1.3)** — `nightfall --update-check` queries
  `https://api.github.com/repos/ezurinho/nightfall-fortnite/releases/latest` over HTTPS (WinHTTP) and
  prints `current <x>, latest release <y>` with the short release notes; `nightfall --update` downloads
  the `nightfall.exe` asset and `SHA256SUMS.txt`, verifies the SHA-256 (BCrypt), swaps the exe in place
  (the running file becomes `nightfall.exe.old`) and, when the release ships a checksum-verified
  `offsets.json`, refreshes it next to the exe as well. Offline or rate-limited the check fails cleanly
  and changes nothing.
- **Diagnostics** — `--verify`, `--dump`, HUD line ("world ok", "player list unreadable", ...).
- **Stealth options** — `--no-console` hides the console window (and `run.bat` passes it by
  default); the overlay window gets a fresh random lowercase class name and title each run
  (registered and unregistered with the process), is a tool window with no taskbar button, and
  stays excluded from screen captures (`WDA_EXCLUDEFROMCAPTURE`). The process handle uses only
  `PROCESS_VM_READ | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE`; no debug privilege is
  requested.

## Legit presets

| Setting | Legit | Legit+ |
|---|---|---|
| ESP | off | box + distance + radar |
| Aimbot | on | on |
| FOV (px) | 45 | 85 |
| Smoothing | 24 | 16 |
| Curve | ease-in-out | ease-out |
| Jitter | 0.6 px | 0.45 px |
| Reaction | 160 ms | 110 ms |
| Triggerbot | off | off |
| Radar | off | on |
| Humanize | on | on |

Semi-rage and Rage raise FOV, lower smoothing and enable the triggerbot; Rage turns humanization
off. Exact values live in `applyPreset` in `src/config.cpp` and are saved to `offsets.json`.

Humanization only makes aim movement look less mechanical. It does not defeat server-side
statistics, replay review or an anti-cheat that compares input statistics.

## Quick start

```bat
build.bat
```

Start Fortnite, be in a match, then:

```bat
run.bat
```

`INSERT` opens the menu (the overlay becomes interactive while it is open) and `END` is the panic
key (hides the overlay and stops aim). `F12` is the panic disable key: one press turns aimbot,
triggerbot and ESP off and flashes the status bar and HUD banner for 1.5 s. Both are rebindable
under Key binds. Aim and trigger only fire while the menu is closed. The
`run.bat` launcher passes `--no-console` so no console window shows; run `build\nightfall.exe`
directly when you want the log output. Settings are saved to `offsets.json` on exit and from the
Config tab.

After a Fortnite update, refresh the offsets:

```bat
build\nightfall.exe --update-offsets
build\nightfall.exe --verify
```

`--verify` prints the resolved world / local pawn / game state pointer, the camera, and every
player in `PlayerArray`. If the world does not resolve, the offsets are stale — update them first.

## Layout

```
src/memory.hpp    process attach by module, RPM, chunked image read (read-only, minimal handle rights)
src/sdk.hpp       UE5 reader: Offsets, camera, PlayerArray walk, bone TArray, name decrypt,
                  rotation matrix and world-to-screen (header-only, pure math testable)
src/overlay.hpp   layered click-through window with a random class/title per run, D3D11 offscreen
                  target, UpdateLayeredWindow
src/theme.hpp     palette, rounding and fonts from the LianFlow ImGui kit (14/17/21 Poppins)
src/widgets.hpp   animated kit widgets: card, toggle, slider, combo, pill/action button, chip, icons, search
src/fonts_poppins.*  Poppins 14/17/21 embedded (SIL OFL 1.1)
src/offsetsfeed.hpp  pure offsets feed parsing / validated merge / build compare (header-only, testable)
src/preview.cpp + preview.bat  dev tool: offscreen D3D11 render of the menu pages to BMP
src/main.cpp      entry: flags, attach, bootstrap, overlay loop
src/config.cpp    settings, 4 presets, save/load
src/humanize.hpp  humanized aim curve, jitter, reaction/click timing (header-only, testable)
src/gameplay.cpp  state reader, humanized aimbot + prediction, triggerbot, worker thread
src/render.cpp    ESP, radar, menu, HUD
src/modes.cpp     --verify / --dump / --update-offsets / --update-check / --update
src/selfupdate.hpp/.cpp  auto update: GitHub release feed, SHA-256 verify, exe swap
src/espmodel.hpp  pure ESP/radar helpers (feet box, circular radar clamp, visibility filter)
src/app.hpp       shared settings defaults (hotkeys, Config state) and runtime state
src/hudlayout.hpp    pure narrow-HUD helpers: compact status line, HUD stats strip text, low-fps chip
src/menulayout.hpp   pure sidebar layout for the preset block above the shortcut hint
src/session_clock.hpp pure footer session clock formatting (mm:ss under an hour, h:mm:ss after)
src/undostack.hpp    pure undo/redo stack for menu settings edits (Ctrl+Z / Ctrl+Y)
src/update_schedule.hpp  pure timing helpers for the periodic update check
src/profile_codec.hpp  pure gzip (RFC 1952) + base64 codec for the profile share blob (1.24)
offsets.json      every version-dependent number
third_party/      ImGui 1.90 WIP (LianFlow kit), nlohmann/json v3.11.3 (vendored, offline build)
```

## Pointer chain

```
base + gEngine                     UEngine
  + GameViewport (0xB70)           UGameViewportClient
    + 0x78                         UWorld
      + GameInstance (0x250)       UGameInstance -> LocalPlayers[0] -> PlayerController
      |                              + LocalPawn (0x320)            local pawn
      |                              + FOV (0x37C) * 90             camera fov
      + GameState (0x1D8)          AGameState -> PlayerArray (0x290)
      |                              AFortPlayerStateAthena*: PawnPrivate, TeamIndex,
      |                              PlayerName, bIsDying, bIsDBNO, bIsABot
      + LocationPointer (0x178)    Vec3 camera location
      + RotationPointer (0x188)    RotationData {A @ 0, B @ +0x20, C @ +0x1D0} (spread, 44.x):
      |                              pitch = asin(C), yaw = atan2(-A, B)
      + GameState / PersistentLevel / Levels (kept in offsets.json)

pawn + Mesh (0x2F8) -> BoneArray (0x660, TArray<FTransform>)
  FTransform = 0x60 bytes: FQuat at 0x00, translation at 0x20 (stride 96, translation 32)
  head = 68, neck = 67, spine = 5, pelvis = 2, arms 9/10/11 + 38/39/40, legs 71/72/75 + 78/79/82
```

`UWORLD` is encrypted in current builds, so the world always comes from the `gEngine` chain. The
static `UWORLD` value in `offsets.json` is documentation only and is never dereferenced.

Name decryption (`PlayerState + 0xA70` -> pointer -> data at `+0x8`, length at `+0x10`) reproduces
the public dump's routine: every UTF-16 unit except the last has a repeating `(i & 7)` offset added.

## Modes

| Mode | What it does |
|---|---|
| *(none)* | overlay + menu, `INSERT` toggles mouse capture, `END` panic |
| `--verify` / `--dump` | print chain, camera, players once |
| `--update-offsets` | fetch the public dump, validate and merge keys into `offsets.json` atomically (keeps `.bak`) |
| `--check-offsets` | read-only freshness check: exit `0` current, `2` update available, `1` failed (1.7) |
| `--version` | print the version and exit (1.5) |
| `--update-check` | ask GitHub for the latest release and compare versions (read-only, 1.3) |
| `--update` | download, verify SHA-256 and replace `nightfall.exe` (+ release `offsets.json`, 1.3) |
| `--menu` | start with the menu open |
| `--no-console` | hide the console window |
| `--capturable` | keep the overlay in screen captures (diagnostics only) |
| `--solid` | fill the overlay (diagnostics only) |
| `--preset NAME` | apply a preset (`legit`, `legit+`, `semi-rage`, `rage`), save it and exit (1.1) |
| `--export-profile FILE` | write the settings bundle to a file and exit (1.12) |
| `--import-profile FILE` | load a profile bundle into `offsets.json` and exit (1.12) |
| `--verify-update` | check, download and SHA-256 verify the latest exe without writing (1.3) |
| `--info` | print the live state as JSON (read-only, for scripts) |
| `--auto` | full auto for this run: wait for Fortnite, attach, show the overlay (1.23) |

## Build and tests

```bat
build.bat          :: MSVC C++20, src\ at /W4 /permissive-, vendored ImGui at /W0
tests.bat          :: projection, name decrypt, JSON hex, offsets loading, humanize helpers
```

`cmake -B build -A x64 && cmake --build build --config Release` works too.

Version **1.61**: `build\nightfall-tests.exe` prints `5144 checks, 0 failures`; `--preset` from the command line, the quick toggle keys / offsets age line (1.2), the auto-update helpers (1.7), undo/redo and the Simple/Advanced detector (1.10) keep their coverage. Settings round-trip through `offsets.json` and `--export-profile` / `--import-profile` (including `theme_id`, `onboarding_done`, `radar_pulse`, `menu_scale`, `auto_play`, `rgb_accent`, `fps_cap`, `render_scale`, `panic_disable_key`).

## Detection notes

- **EAC emulation is not a path for live Fortnite (2026-12).** Public EAC emulator projects on
  GitHub are stub-DLL / Linux-proxy / in-process experiments for other titles or private
  servers; current Fortnite verifies a cryptographic attestation from EAC's kernel stack, and
  the EAC/EOS signature chain (launcher token, driver SELF_CHECK, agent RSA identity, backend
  ECDH) cannot be forged client-side. See `spectre-hwid/docs/EAC-RESEARCH.md` for the sources
  and the EAC trace surface. nightfall stays a read-only external overlay: no injection, no
  DLL stub, no driver, no emulator.

**Detection hygiene already in the build** (what an external overlay can honestly do):

- Minimal process access: `OpenProcess` with `PROCESS_QUERY_LIMITED_INFORMATION |
  PROCESS_VM_READ | SYNCHRONIZE` only. `enableWrite()` and `WriteProcessMemory` exist in
  `src/memory.hpp` for future tooling, but no code path in this build calls them, so the
  live path never holds a writable handle. No debug privilege is requested.
- Per-run randomized overlay window class and title (no fixed "nightfall" window name
  in the window census), `WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE`, and
  `SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)` so the overlay stays out of screen
  captures (`--capturable` turns it off for diagnostics).
- Read-only memory access, no `WriteProcessMemory` on the live game path, no
  `CreateRemoteThread`, no DLL injection, no hook, no driver.
- No EAC emulator/stub: it does not work on live Fortnite and touches the signed EAC
  stack, which is a much stronger signal than user-mode reads.

What this design avoids: no module inside the game, no thread in the game, no renderer hook, no
writes to game memory, overlay excluded from captures, random window class/title and hidden
console by default. What it does not avoid: a layered topmost window owned by an unsigned process
is still visible to the anti-cheat's window census (random names only remove fixed strings, the
panic key only hides it while active), `OpenProcess` on the game is visible to kernel callbacks /
ETW, and the read pattern is visible to a kernel driver. Humanized aim and trigger timing only
change how the input looks in a capture or a replay; they do not remove the reads and do not
defeat server-side statistics or a kernel anti-cheat. No external tool can honestly promise
"undetected"; treat that as a moving target and do not use this on an account you care about.

## Status

- Compiles with `/W4 /permissive- /std:c++20` on MSVC 14.51 (remaining warnings: C4456 in
  `src/sdk.hpp` and two C4244 float/int conversions in `src/render.cpp`).
- `tests.bat` runs the pure-helper checks (projection, name decrypt, JSON hex, offsets loading,
  humanize helpers); see its output for the current count.
- `--update-offsets` validated live against `itsunderscores/Fortnite-Offsets` (build
  `Fortnite+Release-44.10-CL-61568780`, README freshness check + validated merge).
- `preview.bat` renders the five menu pages offscreen and they were reviewed for clipped or
  overlapping text at 780x680.
- **Not verified against a running Fortnite client**: the game was not available in the build
  environment, so the chain, camera rotation layout, `LastRenderTime` candidate and bone ids come
  from the public 44.10 dumps (cross-checked across three sources) and are untested here. Run
  `--verify` in a match: it prints the resolved chain, camera, and per-mesh `render 0x... / 0x...`
  candidates; if boxes are in the wrong place, adjust `bones.*`, `core.Rotation*` or
  `core.LastRenderTime*` in `offsets.json`.
