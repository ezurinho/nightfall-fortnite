# nightfall

Read-only external overlay for **Fortnite** (Unreal Engine 5,
`FortniteClient-Win64-Shipping.exe`). It opens the game process with read-only
rights, follows a public pointer chain, and draws in its own layered window.
No DLL injection, no hooks, no writes to the game process.

[![Download nightfall.exe](https://img.shields.io/badge/Download-v1.94-2f855a?style=for-the-badge&logo=github)](https://github.com/ezurinho/nightfall-fortnite/releases/latest)

## What it does

- **ESP**: full, corner, filled, 3D, circle, diamond, capsule and hexagon
  boxes with a 1-4 px thickness slider and near emphasis (heavier boxes and
  bones inside 20-150 m), 16-bone skeleton with lines / joints / both styles
  and its own 0-500 m range (0 = max distance),
  names, distance (metres or feet), snaplines with four anchors (bottom, corner, top,
  crosshair), three endpoints (feet, middle, head) and a visible-only filter,
  head marker shapes (dot, circle, cross, box, diamond, triangle, X) with a
  2-8 px size slider,
  knocked and bot filters, optional visible-only heuristic and a dim tint for
  players the visibility check marks as hidden. Optional health, shield and
  overshield bars sit beside the box (left or right, solid or four segments)
  when the `player.Health` / `player.Shield` offsets are in `offsets.json`
  (they ship in the default file). Optional info line
  with season level, platform, kills, team ID, health numbers, held weapon,
  ammo / reload state and player state flags (crouch, slide, ADS, skydive,
  glide, driving, storm, redeploy, jetpack, talking, reboot).
- **Loot ESP**: names, rarity colors and optional distance labels, with a
  minimum rarity filter, its own loot range, category filters (weapons, ammo,
  heals, throwables, consumables, traps / utility, materials, other), weapon
  type filters (rifles, shotguns, SMGs, pistols, snipers, other guns) and ammo
  type filters (light, medium, heavy, shells, rockets, other). Optional Loot
  FOV limits loot and containers to a circle around the crosshair (60-900 px),
  with an optional screen circle and a dot mode with adjustable dot size.
  Optional smart heals show health items only when your health is low and
  shield items only when your shield is low, using two 0-100 sliders. Optional
  hide loot on ADS clears loot and container ESP plus radar loot / container
  blips while you aim down sights.
- **Container ESP**: chests, ammo boxes, supply llamas, supply drops,
  vehicles, vending machines, campfires, nitro barrels and ziplines. Reads
  actor class names from the FName pool, skips searched containers and draws a
  small marker with a label and optional distance. Vehicles show `(occupied)`
  when a driver or passenger is inside. Kind toggles, a 20-500 m range slider
  and a distance label toggle are in Advanced > Visuals > CONTAINERS. Off by
  default; old offsets.json files without `core.GNames` keep the pickup-only
  loot walk.
- **Radar**: 2D blip map with view cone, compass ring (N / E / S / W), north-up
  mode, smart off-camera markers, FOV arrows, optional loot blips, optional
  container blips, an optional grid, four corner positions, storm circles
  (current safe zone and next circle) and a nearest-enemy distance chip.
  A new `Radar shape` dropdown switches between a Circle and a Square map;
  the square map uses the full square for blips, rings, grid, compass and
  storm circles.
  Optional distance labels show metres or feet next to player blips, a blip
  size slider scales them from 50% to 200%, and a background slider sets radar
  backdrop opacity from 30% to 100%. Range rings can be turned off, the view
  cone length slider sets how far the cone reaches (25-100%), and Border only
  skips the backdrop fill. Optional bearing lines draw from the
  radar center to each player blip, and blip outlines add a bright ring. Blips
  can draw as dots, outward arrows or both, and an optional fade dims far
  blips. Knocked players use the same orange tint as the ESP boxes on radar
  blips, off-camera markers, bearing lines and FOV arrows. A HUD
  chip shows the storm phase, timer,
  distance and inside / outside status. When you are outside the next circle,
  the chip adds the distance to it and turns yellow, and the radar draws an
  arrow to the next circle center.
- **Aimbot**: humanized aiming with ease curves, jitter, reaction delay, target
  stickiness, hitbox choice (head, neck, chest, pelvis or closest bone),
  velocity prediction and its own visible-only filter. Priority can rank by
  crosshair, physical distance, visible first or low health. Optional
  per-weapon profiles (rifle, shotgun, SMG, pistol, sniper,
  other) set FOV, smooth and hitbox for each weapon class. Optional projectile
  lead predicts travel time and bullet drop from the weapon projectile speed
  and gravity. A new `Lead strength` slider (0-200%, default 100) scales
  prediction and projectile lead; 0% turns lead off and 200% doubles it. New
  deadzone slider leaves the mouse alone inside a small ring,
  new max speed slider caps the aim step, and a second aim key can be bound
  with its own hitbox choice. A new switch delay slider (0-1000 ms) adds a
  pause before aim moves to a different target. Per-weapon profiles now keep
  the Pelvis and Closest bone hitboxes. The FOV circle and FOV arrows now follow the
  weapon profile FOV. FOV circle styles are Solid, Dashed, Gradient and RGB
  rotating. Optional filled FOV circle and deadzone ring help tuning. Optional target line draws
  a line from the crosshair to the locked target. FOV arrows can use a custom
  radius (0 = aim FOV), size, triangle / chevron / outline style and optional
  distance labels. Moves the mouse with relative `SendInput`.
- **Crosshair and hit marker**: crosshair styles Dot, Cross, T-shape and
  Circle with size, thickness, gap and four colors. New Centre dot toggle adds
  a dot on top of the Cross, T-shape and Circle styles, and a new Outline
  toggle draws a dark outline behind the crosshair so it stays readable on
  bright scenes. The hit marker has four styles (X, Cross, Circle, Diamond),
  a 4-16 px size slider and an 80-500 ms duration slider.
- **Triggerbot**: delayed, randomized click inside a pixel radius with an
  adjustable cooldown (0-1000 ms, default 60). Tests the
  chosen hitbox plus head, neck, spine and pelvis, and has its own visible-only
  filter. Safety toggles: scoped only, head only, never while holding LMB,
  never while reloading and shotgun only. Tap mode has a burst size (1-5
  shots per crosshair entry) and re-arms when the trigger key is released.
  A separate trigger max distance slider can override the aim max distance.
- **Menu**: Simple and Advanced views, five themes (Aurora, Midnight, Neon,
  Glass, Ember) with live window previews, RGB accent option, Reduce motion
  toggle, undo/redo, Legit / Legit+ / Semi-rage / Rage presets, profile share,
  keybind conflict marks, live ESP and radar previews, and status banners on
  the Info page. The menu has section labels, a live status chip, a compact
  layout, a menu scale from 80% to 140%, and a working search box. Simple view
  shows only the basic options; Advanced has all fine settings, key binds,
  offsets, profiles and runtime info. The switch is in the header and the
  choice is saved. Closing the menu clears the search box, so old search text
  never stays on screen.
- **HUD stats strip**: fps, 1% low, peak fps, average frame time, local clock,
  uptime, session hits, best chain, peak hits per minute and a `LOW` fps warning.
  Optional top-centre compass bar with N / E / S / W, 15-degree ticks and the
  current heading.
- **Self HUD**: optional card near the bottom centre shows your own health,
  shield and overshield bars plus your held weapon, ammo count and reload
  state. Narrow screens fold it into one compact line. Off by default; the
  toggle is in Config > Sound & HUD. Setting: `self_hud`.
- **Battle mode**: when an enemy is close or aim is locked, the overlay hides
  loot and container ESP and radar loot / container blips. A `BATTLE MODE` chip
  shows when it is active. The range is adjustable (10-200 m).
- **Info page**: Advanced view has a nearby player list sorted by distance
  (name, distance, level, state flags, platform, kills, weapon / ammo, team,
  knocked / bot / hidden) and a Spectators card with watcher names and
  platforms. Long names and details are clipped with `...`. The runtime card
  has a storm row and falls back to the camera position when the local root is
  missing. The HUD adds a "watching: ..." line under the spectator badge.
- **Current settings**: hit chain window slider (300-2000 ms), three profile
  quick slots, aim toggle, aim hitbox and priority, key 2 hitbox, head marker
  shape and size, crosshair dot and outline, hit marker style, size and
  duration, trigger burst shots, never while reloading, radar shape,
  self HUD, lead strength, box style shapes, near emphasis and range, skeleton style
  and range, distance units (metres or feet), trigger-requires-aim, per-weapon aim
  profiles, projectile lead, deadzone, max speed, switch delay, FOV circle style, filled FOV,
  deadzone circle, second aim key, trigger cooldown, trigger scoped / head /
  LMB / shotgun safety, trigger max distance, battle mode and range, compass
  bar, loot rarity,
  range, category, throwables / consumables / traps, smart heals with health
  and shield thresholds, hide loot on ADS, loot FOV with radius, circle, dot
  mode and dot size, target line, FOV arrow radius / size / style / distance, weapon
  type and ammo type filters, container ESP with kind toggles and range, radar
  compass, north-up mode, grid, corner position, distance labels, blip size,
  background opacity, range rings, view cone length, border only, bearing
  lines, blip outlines, blip style, distance fade,
  snapline anchor, end and
  visible-only mode, box thickness, loot blips and container
  blips, dim hidden players, health / shield / overshield bars (solid or
  segmented, left or right side), player info
  line (level, platform, kills, team ID, health numbers, weapon, ammo / reload,
  state flags), storm circle and zone chip with
  next circle warning, separate aim / trigger visible-only filters, beep
  volume, menu scale, custom binds and two panic keys (`END` hide, `F12`
  disable aim/trigger/ESP).
- **Auto-update**: at launch and every 10 minutes the app checks GitHub for a
  new release, downloads it, checks the signature, checksum, GitHub digest and
  size, swaps the exe and restarts itself. Missing or bad checks fail closed.
  Rollback protection keeps the highest verified version. `--update-check`,
  `--update` and the Info page buttons are still there as manual fallback.
- **Repo agent**: a small self-learning agent that checks the repo on its own
  (no LLM, no chat service). Each cycle observes the version, the last test
  result, offsets.json, the settings, the README truth and layout, the
  CHANGELOG test count, the agent docs, the docs notes, the English check, the
  workflow pins, the release workflow, the .gitignore patterns and the agent
  memory; ranks safe fixes with rules and the learned success rate of each
  action; applies the best action that is not blocked; and saves every outcome
  in `agent-memory.json`. Rates blend context-aware and recency-weighted data
  by confidence, old outcomes fade over 7 days, a failure streak lowers the
  score, a blocked action is skipped for the next one and retried after a 6
  hour cooldown that doubles after each failed retry, and status shows
  per-kind confidence and the recent rate. The Info page shows one line:
  `agent: <last decision> \u00b7 hit rate NN% (wins/tries) \u00b7 N blocked`.
- **Offsets**: `offsets.json` is hot-reloaded; `--update-offsets` merges a public
  dump and keeps a `.bak`. With auto-refresh on, the app pulls new offsets when
  bootstrap fails after a game patch and again when the game relaunches in full
  auto, so a patch does not need a manual restart. A daily GitHub Action runs
  `--check-offsets` and fails when the public dump has a newer build.

## Requirements

Windows 10/11 x64. To build: Visual Studio 2022/2026 C++ tools and CMake 3.20+.
The release exe is unsigned.

## Quick start

```bat
build.bat        :: build nightfall.exe
tests.bat        :: headless checks (8490 checks, 0 failures at 1.94)
```

Start Fortnite, get in a match, then run `run.bat` (`--no-console`).
`INSERT` opens the menu, `END` is the panic key, `F12` disables aim, trigger
and ESP. Rebinds are in the Config tab. Settings save to `offsets.json`.

After a game update:

```bat
build\nightfall.exe --update-offsets
build\nightfall.exe --verify
```

## Common flags

| Flag | What it does |
|---|---|
| `--version` | print the version and exit |
| `--verify` / `--dump` | print the chain, camera and players once |
| `--preset NAME` | apply `legit`, `legit+`, `semi-rage` or `rage` and exit |
| `--export-profile FILE` / `--import-profile FILE` | save or load a profile bundle (JSON or `NF1:` blob) |
| `--update-offsets` / `--check-offsets` | merge or check public offsets |
| `--update-check` / `--update` / `--verify-update` | check, download and SHA-256 verify releases |
| `--info` | print the live state as JSON |
| `--agent-run` / `--agent-dry-run` | run one repo agent cycle, or observe and decide only |
| `--agent-status` / `--agent-json` | agent memory summary and hit rate, or JSON output |
| `--agent-reset` / `--agent-root DIR` | archive the agent memory, or point the agent at another checkout |
| `--auto` | wait for Fortnite, attach and show the overlay |
| `--no-console`, `--menu`, `--capturable`, `--solid` | window and diagnostics options |

See `CHANGELOG.md` for the full change list.

## Repo agent

nightfall has a small self-learning agent that checks the repo on its own.
It has no LLM and never talks to a chat service. Each cycle runs four steps:

1. OBSERVE: reads the version, the last test result, offsets.json, the settings, the README, the CHANGELOG count, the README layout, the agent docs, the docs notes, the English check, the workflow pins, the release workflow, the .gitignore patterns and the agent memory. Offsets and docs are read once per cycle.
2. DECIDE: ranks safe fixes with rules and the learned success rate of each action.
3. ACT: applies the best action that is not blocked (dry-run only reports). When the top action is blocked, the next ranked action runs.
4. LEARN: saves every outcome in `agent-memory.json`. Rates blend a context-aware Laplace prior with a recency-weighted window by confidence, old outcomes fade with a 7 day half-life, and a failure streak lowers the score. An action that fails twice in the same place waits out a 6 hour cooldown, and the wait doubles after each failed retry (up to 48 hours).

Commands:

```bat
build\nightfall.exe --agent-run              :: run one cycle
build\nightfall.exe --agent-dry-run          :: observe and decide, change nothing
build\nightfall.exe --agent-status           :: memory summary, confidence, recent rate and hit rate
build\nightfall.exe --agent-run --agent-json :: machine-readable report
build\nightfall.exe --agent-reset            :: archive memory and start fresh
build\nightfall.exe --agent-root DIR         :: point the agent at another checkout
```

Memory file: `agent-memory.json` at the repo root. It stores per-kind stats
with a failure streak, per-context stats, blocked actions with their cooldown
start, the last 200 history entries and the last observation snapshot.

One-line report example:

```text
agent: Fix README claims \u00b7 hit rate 67% (4/6) \u00b7 1 blocked
```

The Info page shows the same line in Simple and Advanced views. Advanced adds
a Repo agent card with the per-kind confidence line, Run cycle and Dry run.
The agent checks version consistency, README truth, the CHANGELOG test count,
README layout, agent docs, offsets.json, settings ranges, English text, docs
freshness, agent memory, the saved test result, CI workflows, workflow action
pins, the release workflow truth, vendored deps and .gitignore patterns. Its
safe actions are `bump_version_consistency`, `fix_readme_truth`,
`fix_changelog_count`, `fix_gitignore`, `fix_readme_layout`,
`fix_agent_docs`, `fix_docs_freshness`, `fix_offsets_file`,
`fix_settings_defaults`, `fix_english_text`, `fix_failing_tests`,
`fix_agent_memory` and `memory_health`. `tests.bat` saves the last result to
`build/last-test-result.json` so a cycle never runs a native build.

## Layout

```
src/memory.hpp       read-only process handle and chunked reads
src/sdk.hpp          UE5 reader, bones, name decrypt, world-to-screen
src/fname.hpp        FName pool decode helpers (44.10)
src/gameplay.cpp     aimbot, triggerbot, worker thread
src/render.cpp       overlay, menu, ESP, radar, HUD
src/config.cpp       settings, presets, save/load
src/selfupdate.cpp   GitHub feed, SHA-256 verify, exe swap and recovery
src/agent.hpp        repo agent: observe, decide, act, learn, memory
src/hudlayout.hpp    pure HUD strip helpers
offsets.json         version-dependent numbers
agent-memory.json    repo agent memory (stats, blocked actions, history)
third_party/         ImGui 1.90 WIP and nlohmann/json 3.11.3 (vendored)
docs/                offsets notes, render previews, research notes
```

## Tested and not tested

- Tested headless: `tests.bat` prints **8490 checks, 0 failures** at 1.94.
  The checks cover projection, name decrypt, JSON, offsets loading, humanize
  helpers, FName decode, radar basis and compass angles, loot filters,
  categories, throwables / consumables / traps, smart heals thresholds, hide
  loot on ADS, team ID, loot FOV circle, dot mode, target line, health numbers,
  FOV arrow radius, radar distance labels, blip size, background opacity, box
  thickness, crosshair snapline, crosshair dot and outline, hit marker styles
  and size, hit marker duration, self HUD model and text, lead strength scale,
  projectile lead scale, knocked tint color helper, radar shape note,
  repo agent observe, decide, act, learn, blocked rule, cooldown retry and
  backoff, exploration of the next action, failure streak and streak penalty,
  confidence-weighted rates, time-aware recent rates, recency-weighted and
  context-aware rates, per-kind confidence and recent rate, release workflow
  truth, docs freshness fix, README layout, agent docs, docs freshness,
  CHANGELOG test count, workflow action pins, .gitignore patterns, dry run,
  memory round-trip, reset archive, JSON output and the real repo cycle,
  trigger burst, reload safety, radar shape
  and square blips, rim points, profile hitbox 3-4 fix, tap re-arm fix,
  head marker shapes and size, target switch delay, head marker
  shape 4-6 load fix, segmented and
  right-side bars, snapline end and visible-only mode, radar bearing lines and
  blip outlines, snapline style 3 save/load fix, box shape points, near
  emphasis, arrow styles, aim hitboxes and low-health priority, skeleton
  style and range, radar blip style and fade, distance units and feet labels,
  FOV circle styles, key 2 hitbox, trigger cooldown, radar range rings, view
  cone length and border only, weapon types and ammo types,
  container filters and class names,
  aim profiles, projectile lead, aim deadzone, max speed, trigger distance,
  shotgun-only trigger, battle mode, compass bar, radar grid and corners,
  talking / reboot flags, spectator text, hidden tint, vitals bars, player
  info labels, level text,
  ammo / reload text, storm zone math, next zone arrow and radar mapping,
  nearby player rows, trigger bone order, visibility gates, beep WAV builder,
  HUD/layout helpers, menu geometry and compact layout, config round-trips,
  presets and the full auto-update path with a fake HTTP layer (signature,
  digest, checksum, API fallback, swap, rollback protection and recovery).
- Tested with a real process fixture: the test starts a child process with a
  fake UE5 object graph and reads it with the normal reader. It covers attach
  by module name and pid, the world chain, camera, players, bones, names,
  visibility, loot, containers (chests, ammo boxes, supply drops, vehicles,
  vending machines, campfires, nitro barrels, ziplines, occupied vehicles,
  searched skip, numbered FName entries), spectator names and platforms,
  health/shield/overshield, platform/kills/level/weapon, ammo / reload,
  driving / storm / redeploy / jetpack / talking / reboot flags, projectile
  speed and gravity, safe zone, image scan, write path and handle cleanup.
- Tested against public data: `--update-offsets` was validated against a public
  44.10 offset dump; offsets are documented in `docs/OFFSETS-CURRENT.md`.
- **Not verified against a live Fortnite client.** The game was not run in this
  build environment. The pointer chain, bone ids and the optional health /
  shield, platform, kill score, season level, weapon, ammo, driving / storm /
  redeploy / jetpack / talking / reboot flags, projectile speed and gravity,
  vehicle occupancy, safe zone, container and spectator offsets come from
  public 44.10 dumps, the 44.10 SDK and the public Vespra SDK API and need
  `--verify` in a match. The FName decoder, container class names, the
  weapon FText layout, the vehicle pointer and the safe zone component scan
  may differ in live builds; the reader falls back to empty text, hides the
  field or keeps the pickup-only loot walk. 1.94 adds no new memory offsets;
  the repo agent only reads local repo files, runs no native build and writes
  `agent-memory.json`. The Info page agent line and Repo agent card reuse the
  existing widgets and theme.
- **The packaged exe was not launched on the user's PC** in this round. The
  build and tests ran headless.
- A read-only external overlay still has a visible process handle and window to
  anti-cheat; no external tool can promise "undetected". Check
  `docs/RESEARCH-NOTES.md` and `docs/UI-REFERENCES.md` before use.
