# nightfall changelog

## 1.94 - smarter repo agent, time-aware recency, release workflow check, docs sync

- Repo agent learning: the recency-weighted rate now fades old outcomes by
  age with a 7 day half-life when the cycle time is known. Fresh wins and
  losses lead the recent rate, and a 60 day old outcome almost disappears.
- Repo agent status: per-kind lines and JSON add the recent rate
  (`recent NN%` and `recent_rate`).
- New check: `release_workflow_truth` (check only). The release workflow must
  run tests.bat and build.bat, check the exe version, sign the checksums, build
  notes from CHANGELOG and publish the 5 assets, and both tools scripts must
  exist. 16 checks total.
- New action: `fix_docs_freshness`. It appends a short version notes section to
  the docs that lack the current version marker, append only and idempotent.
  13 actions total.
- Docs: README, CHANGELOG, SECURITY, offsets notes and research notes updated.
- Preview renders refreshed at 1.94.
- Version 1.94 everywhere; 8490 checks.

## 1.93 - smarter repo agent, confidence blend, cooldown backoff, hygiene checks

- Repo agent learning: the effective rate now blends the context-aware Laplace
  rate and the recency-weighted rate by confidence. A context with few tries
  leans on fresh outcomes; with many tries it leans on its own rate.
- Repo agent learning: a failure streak cuts the action score by 8% per
  recent failure (up to 16%) even before the action is blocked, so a clean
  lower-base action can win.
- Repo agent learning: the cooldown for a blocked action doubles after each
  failed retry: 6 hours, 12 hours, 24 hours, then 48 hours (cap).
- New checks: `changelog_truth` (the top CHANGELOG entry states the saved test
  count), `workflow_pins` (every workflow `uses:` line is pinned to a 40-char
  commit SHA) and `gitignore_hygiene` (build output and checksum patterns are
  ignored). 15 checks total.
- New actions: `fix_changelog_count` (updates the test count in the top
  CHANGELOG entry) and `fix_gitignore` (adds missing ignore patterns). 12
  actions total.
- Status: blocked lines show the current cooldown, JSON blocked entries add
  `cooldown_seconds`, and the Advanced Repo agent card note mentions the
  backoff.
- Docs: README, CHANGELOG, SECURITY, offsets notes and research notes updated.
- Preview renders refreshed at 1.93.
- Version 1.93 everywhere; 8404 checks.

## 1.92 - smarter repo agent, cooldown retry, confidence, docs checks

- Repo agent learning: context-aware success rates (`kind + context` stats)
  and a recency-weighted rate over the last 10 outcomes (newest weight 1,
  each older one times 0.75). The ranking score uses half context rate and
  half recency rate, so a fresh failure drops the score faster.
- Repo agent learning: per-kind and per-context failure streak that resets on
  success, plus a 6 hour cooldown before a blocked action is retried once.
  A failed retry restarts the cooldown; a success clears the block.
- Repo agent rules: when the top ranked action is blocked, the agent runs the
  next ranked action and marks it as explored. History and JSON reports record
  `explored`, `retried` and `blocked_skipped`. Idle cycles keep the observation
  snapshot in memory.
- Repo agent status: per-kind confidence `tries / (tries + 2)` in
  `--agent-status` and JSON, context stats in the summary, and the last
  observation snapshot. The Advanced Repo agent card adds a Confidence row.
- New checks: `readme_layout` (Layout paths exist and key files are listed),
  `agent_docs` (Repo agent section lists the CLI, memory file and report
  format) and `docs_freshness` (offsets and research notes mention the current
  version). `tests_result` now flags a saved test result from an older version.
- New actions: `fix_readme_layout` (drops stale Layout lines and adds missing
  key files) and `fix_agent_docs` (rewrites the README Repo agent section).
- Observation is faster: offsets.json is parsed once per cycle and the English
  scan lists and reads its files once. Observation JSON adds `checks_ok` and
  `observe_ms`.
- Memory schema stays version 1 and stays compatible with 1.91 files (new
  fields are optional on load).
- Preview renders refreshed at 1.92.
- Version 1.92 everywhere; 8279 checks.

## 1.91 - repo agent, self-learning checks, UI line

- Repo agent: new `src/agent.hpp` module with `observe`, `decide`, `act`,
  `learn`, `run_cycle` and `status`. No LLM and no network. Memory:
  `agent-memory.json` at the repo root.
- Checks: version consistency (README badge, CHANGELOG, SECURITY and test
  lines), README truth (test counts vs the saved test result and the Repo
  agent section), offsets.json, settings ranges, English text, agent memory,
  tests result, CI workflows and vendored deps.
- Actions: `bump_version_consistency`, `fix_readme_truth`,
  `fix_offsets_file`, `fix_settings_defaults`, `fix_english_text`,
  `fix_failing_tests`, `fix_agent_memory` and `memory_health`. Dry run never
  writes files or memory.
- Learning: `rate(kind) = (wins + 1) / (wins + losses + 2)` and
  `score = base * (0.25 + 0.75 * rate(kind))`. Two failures of the same kind
  and context block the action; a later success clears the block. History
  keeps the 200 newest entries.
- CLI: `--agent-run`, `--agent-dry-run`, `--agent-status`, `--agent-json`,
  `--agent-reset` and `--agent-root DIR`.
- Menu: the Info page shows the one-line report (`agent: <last decision> ·
  hit rate NN% (wins/tries) · N blocked`) in Simple and Advanced views.
  Advanced adds a Repo agent card with Run cycle and Dry run.
- `tests.bat` now saves `build/last-test-result.json` so the agent reads the
  last test count without running a native build inside a cycle.
- Preview renders refreshed at 1.91.
- Version 1.91 everywhere; 8089 checks.

## 1.90 - self HUD, lead strength, radar tint, text fixes

- Self HUD: new optional card near the bottom centre shows your own health,
  shield and overshield bars, held weapon, ammo count and reload state. Narrow
  screens fold it into one compact line. Setting: `self_hud` (off by default).
  Toggle in Config > Sound & HUD (Simple and Advanced).
- Aimbot: new `Lead strength` slider (0-200%, default 100) scales prediction
  and projectile lead. 0% turns lead off and 200% doubles it. Setting:
  `aim_lead_pct`.
- Radar: knocked players now lean orange on radar blips, off-camera markers,
  bearing lines and FOV arrows, matching the ESP box tint. The `Knocked tint`
  toggle controls all of them.
- Fix: the radar page note now says square clamp when the square radar is
  selected instead of always saying circular clamp.
- Fix: trigger fire mode label now says `Tap (burst)` instead of
  `Tap (one shot)` so it matches the burst shots slider.
- UI: the radar description no longer says bottom-left when another corner is
  chosen, and the hit marker descriptions no longer say only X.
- Preview renders refreshed at 1.90: the ESP scene, HUD and narrow HUD show
  the self HUD, the square radar and the orange knocked blip (28 images in
  `docs/renders`).
- No new memory offsets: 1.90 reuses the existing vitals, weapon, ammo and
  reload offsets and the existing aim and render paths.
- Version 1.90 everywhere; 7753 checks.

## 1.89 - trigger burst, reload safety, radar shape

- Triggerbot: new `Burst shots` slider (1-5, default 1) in tap mode fires a
  short burst on each crosshair entry, then waits for the crosshair to leave
  the target or the trigger key to be released. Setting: `trigger_burst`.
- Triggerbot: new `Never while reloading` toggle (on by default) skips shots
  while your held weapon is reloading. Setting: `trigger_no_reload`.
- Fix: releasing the trigger key in tap mode did not re-arm the trigger, so
  pressing it again on the same target did nothing. It now re-arms cleanly.
- Fix: per-weapon aim profiles ignored Pelvis (3) and Closest bone (4) as the
  profile hitbox and fell back to the global hitbox.
- Radar: new `Radar shape` dropdown chooses Circle or Square. The square map
  uses the full square for blips, rings, grid, compass and storm circles.
  Setting: `radar_shape` 0 Circle, 1 Square.
- Crosshair: new `Marker duration` slider (80-500 ms, default 180) sets how
  long the hit marker stays on screen. Setting: `hit_marker_ms`.
- UI: the Triggerbot card gets the burst slider and reload toggle, the Radar
  card gets the shape dropdown, and the hit marker section gets the duration
  slider. The preview tool shows the new controls.
- Preview renders refreshed at 1.89: the ESP scene, Radar page and HUD show
  the square radar and the new version chip (28 images in `docs/renders`).
- No new memory offsets: 1.89 uses local settings and the existing weapon
  reload flag and radar draw path.
- Version 1.89 everywhere; 7663 checks.

## 1.88 - target switch delay, head marker fix

- Aimbot: new `Switch delay` slider (0-1000 ms, default 0) adds a pause
  before aim moves to a different target. It stacks on top of the reaction
  delay and the smoothing curve delay. Setting: `aim_switch_delay_ms`.
- Fix: head marker shapes Diamond (4), Triangle (5) and X (6) were clamped
  to Box (3) when settings loaded, so they reset after a restart or profile
  import. All seven shapes now load, save and round-trip.
- UI: the Humanization card gets the `Switch delay` slider. The head marker
  shape dropdown already lists all seven shapes.
- No new memory offsets: 1.88 uses local settings and existing aim and render
  paths.
- Version 1.88 everywhere; 7536 checks.

## 1.87 - crosshair dot, outline, hit marker styles

- Crosshair: new `Centre dot` toggle adds a small dot in the middle on top of
  the Cross, T-shape and Circle styles (the Dot style already has one).
  Setting: `crosshair_dot`.
- Crosshair: new `Outline` toggle draws a dark outline behind the crosshair
  so it stays readable on bright scenes. Setting: `crosshair_outline`.
- Hit marker: new `Marker style` dropdown chooses X, Cross, Circle or Diamond
  (four styles). Setting: `hit_marker_style` values 0-3.
- Hit marker: new `Marker size` slider (4-16 px, default 7) replaces the fixed
  7 px radius. Setting: `hit_marker_size`.
- UI: the crosshair card has a new HIT MARKER section and the live preview
  shows the dot, outline, marker style and size.
- No new memory offsets: 1.87 uses local settings and existing render paths.
- Version 1.87 everywhere; 7499 checks.

## 1.86 - distance units, FOV styles, radar display

- Distance units: new `Distance units` dropdown chooses Metres or Feet.
  All distance labels (ESP, loot, containers, radar, HUD, arrows, preview and
  nearby list) use the chosen unit. Setting: `distance_unit` 0 Metres, 1 Feet.
- FOV circle: `FOV circle style` now has Gradient and RGB rotating in
  addition to Solid and Dashed (four styles). RGB rotating stops with Reduce
  motion. Setting: `fov_circle_style` values 2-3.
- Radar display: new `Range rings` toggle, `View cone length` slider
  (25-100%) and `Border only` toggle. Settings: `radar_rings`,
  `radar_cone_length`, `radar_border_only`.
- Aimbot: new `Key 2 hitbox` dropdown picks a separate hitbox while the second
  aim key is held (Same as main, Head, Neck, Chest, Pelvis, Closest bone).
  Setting: `aim_key2_hitbox` values 0-5.
- Triggerbot: new `Cooldown ms` slider (0-1000, default 60) replaces the fixed
  60 ms wait. Setting: `trigger_cooldown_ms`.
- UI: distance descriptions no longer say metres when Feet is selected.
- No new memory offsets: 1.86 uses local settings and existing render paths.
- Preview tool: the ESP scene shows feet labels, gradient FOV circle and radar
  rings / cone; the Radar page shows the view cone length slider.
- Version 1.86 everywhere; 7439 checks.

## 1.85 - aim hitboxes, skeleton style, radar blips

- Aim hitboxes: `Hitbox` now has Pelvis and Closest bone in addition to Head,
  Neck and Chest. Closest bone picks the readable bone nearest the crosshair.
  Setting: `aim_hitbox` values 3-4.
- Aim priority: new `Low health` option ranks targets by health fraction.
  Setting: `aim_priority` value 3.
- Skeleton style: new `Skeleton style` dropdown chooses Lines, Joints or Both.
  New `Skeleton range` slider (0-500 m, 0 = max distance) limits bones
  separately from boxes. Settings: `skeleton_style`, `skeleton_range`.
- Head markers: three new shapes: Diamond, Triangle and X (seven total).
  Setting: `head_shape` values 4-6.
- Radar blips: new `Blip style` dropdown chooses Dots, Arrows or Both. New
  `Fade with distance` toggle dims far blips. Settings: `radar_blip_style`,
  `radar_fade`.
- Fix: trigger multi-bone list no longer writes past the array when the
  chosen hitbox is Pelvis.
- No new memory offsets: 1.85 uses local settings and existing render paths.
- Preview tool: the ESP scene shows diamond head markers, skeleton joints and
  radar arrows; the Visuals preview panel shows the diamond head marker.
- Version 1.85 everywhere; 7361 checks.

## 1.84 - box shapes, near emphasis, arrow styles

- Box shapes: `Box style` now has Circle, Diamond, Capsule and Hexagon in
  addition to Full, Corners, Filled and 3D. Locked targets get a gold outline
  in the same shape. Setting: `box_style` values 4-7.
- Near emphasis: new `Near emphasis` toggle and `Near range` slider (20-150 m,
  default 75) draw boxes and bones heavier inside the range. Settings:
  `near_emphasis`, `near_range`.
- Off-screen arrows: new `Arrow style` dropdown chooses Triangle, Chevron or
  Outline. Setting: `fov_arrow_style`.
- No new memory offsets: 1.84 uses local settings and existing render paths.
- Preview tool: the ESP scene shows circle boxes, near emphasis and chevron
  arrows; the Visuals preview panel shows the circle box.
- Version 1.84 everywhere; 7278 checks.

## 1.83 - ESP readability pack, radar lines, snapline fix

- Head marker: `Head dot` is now `Head marker` with four shapes: Dot, Circle,
  Cross and Box. New `Head marker size` slider (2-8 px). Settings: `head_shape`
  and `head_size`; the old `head_dot` toggle stays the master switch.
- Vitals bars: new `Segmented bars` toggle splits health, shield and
  overshield bars into four parts. New `Bars on right` toggle moves them to
  the right side of the box. Settings: `vitals_segmented`, `vitals_right`.
- Snaplines: new `Snapline end` dropdown chooses Feet, Middle or Head. New
  `Snaplines visible only` toggle hides snaplines for players the visibility
  check marks as hidden. Settings: `snapline_end`, `snapline_visible_only`.
- Radar: new `Bearing lines` toggle draws thin lines from the radar center to
  player blips. New `Blip outlines` toggle adds a bright ring around player
  blips. Settings: `radar_bearing`, `radar_blip_outline`.
- Fix: `snapline_style` value 3 (Crosshair) was clamped to 2 when settings
  loaded. It now loads as 3 and survives save/load and profile import/export.
- No new memory offsets: 1.83 uses local settings and existing render paths.
- Preview tool: the ESP scene shows circle head markers, segmented bars, radar
  bearing lines and blip outlines.
- Version 1.83 everywhere; 7023 checks.

## 1.82 - radar pack, crosshair snaplines, box thickness

- Radar distance labels: new `Distance labels` toggle shows metres next to
  each player blip. Labels avoid each other and stay inside the radar disc.
  Setting: `radar_distance`.
- Radar blip size: new `Blip size` slider (50-200%) scales player blips, the
  locked diamond, the pulse ring and off-camera markers. Setting:
  `radar_blip_pct`.
- Radar background opacity: new `Background` slider (30-100%) scales the
  radar backdrop alpha. Setting: `radar_opacity`.
- Crosshair snapline anchor: new `Crosshair` option in `Snapline anchor`
  starts every snapline at the screen centre. Setting: `snapline_style` value 3.
- Box thickness: new `Box thickness` slider (1-4 px) sets ESP and preview box
  line width. Setting: `box_thickness`.
- No new memory offsets: 1.82 uses local settings and existing render paths.
- Preview tool: the ESP scene shows radar distance labels; the radar page
  preview shows the new controls.
- Version 1.82 everywhere; 6968 checks.

## 1.81 - loot FOV, dot mode, target line, health numbers, arrow tuning

- Loot FOV: new `Loot FOV` toggle limits loot and containers to a circle
  around the crosshair. New `Loot FOV radius` slider (60-900 px) and `Loot FOV
  circle` toggle draw the guide on screen. Settings: `loot_fov`,
  `loot_fov_radius`, `loot_fov_circle`.
- Loot dot mode: new `Loot dot mode` toggle hides loot labels and draws dots
  only. New `Loot dot size` slider (2-8 px). Settings: `loot_dot_mode`,
  `loot_dot_size`.
- Target line: new `Target line` toggle in Aimbot draws a line from the
  crosshair to the locked target head. Setting: `target_line`.
- FOV arrow tuning: new `Arrow radius` slider (0 = aim FOV, up to 600 px),
  `Arrow size` slider (4-16 px) and `Arrow distance` toggle for metres next to
  each off-screen arrow. Settings: `fov_arrow_radius`, `fov_arrow_size`,
  `fov_arrow_distance`.
- Health numbers: new `Health numbers` toggle in Advanced > Visuals > PLAYER
  INFO adds health and shield numbers to the info line in ESP, HUD target chip
  and preview panel. Setting: `show_vitals_text`.
- Menu fix: closing the menu now clears the search text, so old search text
  never stays on screen when the menu opens again.
- No new memory offsets: 1.81 uses local settings and existing render paths.
- Preview tool: the ESP scene shows the target line, loot FOV circle and
  health numbers; the Visuals preview panel shows health numbers.
- Version 1.81 everywhere; 6927 checks.

## 1.80 - loot buckets, smart heals, hide loot on ADS, team ID

- Loot categories split: new `Throwables`, `Consumables` and `Traps / utility`
  toggles in Advanced > Visuals > LOOT CATEGORIES. "Grenade" is now a
  throwable, "Grenade Launcher" stays a weapon and "Ammo: Grenades" stays ammo.
  Settings: `loot_throwables`, `loot_consumables`, `loot_traps`.
- Smart heals: new `Smart heals` toggle plus `Health below` and `Shield below`
  sliders (0-100). Health items show when health is below the health
  threshold, shield items show when shield is below the shield threshold, and
  items that heal both show when either stat is low. Local vitals only; when
  no vitals are read, all heals show. Settings: `smart_heals`,
  `smart_health_threshold`, `smart_shield_threshold`. Applied to loot ESP and
  radar loot.
- Hide loot on ADS: new `Hide loot on ADS` toggle hides loot and container ESP
  and radar loot / container blips while the local player aims down sights.
  Setting: `loot_ads_hide`.
- Team ID: new `Team ID` toggle in Advanced > Visuals > PLAYER INFO adds
  `Team N` to the info line in ESP, HUD target chip and preview panel. Setting:
  `show_team`.
- No new memory offsets: 1.80 uses local settings and existing player fields.
- Version 1.80 everywhere; 6872 checks.

## 1.79 - aim feel, trigger distance, battle mode, compass bar

- Aim feel: new `Deadzone px` slider (0-30) leaves the mouse alone inside a
  small ring around the crosshair. Optional `Deadzone circle` draws the ring.
  New `Max speed` slider (5-200 px) caps the aim step per tick. Settings:
  `aim_deadzone`, `deadzone_circle`, `aim_max_speed`.
- Second aim key: bind a second key to aim (`aim_key_2`). The Config page has
  a new `Aim key 2` row. Both keys work in hold and latch mode.
- Filled FOV: new `Filled FOV` toggle adds a faint tint inside the FOV circle
  (`fov_fill`). The FOV circle and FOV arrows now use the per-weapon profile
  FOV when weapon profiles are on.
- Triggerbot: new `Trigger distance` slider (0-500 m, 0 = use aim max
  distance) and new `Shotgun only` toggle. Settings: `trigger_max_distance`,
  `trigger_shotgun_only`.
- Battle mode: new `Battle mode` toggle and `Battle range` slider (10-200 m).
  When aim is locked or an enemy is inside the range, the overlay hides loot
  and container ESP and radar loot / container blips, and shows a `BATTLE MODE`
  chip. Settings: `battle_mode`, `battle_mode_range`.
- Compass bar: new `Compass bar` toggle draws a top-centre strip with
  N / E / S / W, 15-degree ticks and the current heading. Setting:
  `compass_bar`.
- Preview tool: the ESP scene shows the compass bar, filled FOV circle and
  deadzone ring. New battle scene (`NF_PREVIEW_BATTLE=1`) shows battle mode
  hiding the extras.
- Version 1.79 everywhere; 6786 checks.

## 1.78 - aim profiles, projectile lead, world radar, trigger safety

- Aim profiles: new "Weapon profiles" toggle in Aimbot. Six weapon classes
  (rifle, shotgun, SMG, pistol, sniper, other) each have their own FOV, smooth
  and hitbox. Pick a class in the combo box and tune it; the aimbot uses the
  profile for the held weapon. Settings keys: `aim_weapon_profiles` and
  `aim_profile_N_fov` / `_smooth` / `_hitbox` for N = 0..5.
- Projectile lead: new "Projectile lead" toggle in Aimbot. Reads the held
  weapon `ProjectileSpeed` (0x2608) and `ProjectileGravity` (0x260C), predicts
  travel time and bullet drop, and adds the lead to the aim point. Falls back
  to the plain point when the weapon has no projectile data. Setting:
  `aim_projectile`.
- Container ESP: new kinds for vending machines, campfires, nitro barrels and
  ziplines. New toggles in Advanced > Visuals > CONTAINERS (on by default when
  Container ESP is on). Vehicles show `(occupied)` when a driver or passenger
  is inside, read from `vehicle.HasDriver` / `HasPassengers` (0x88A, masks
  0x40 / 0x80). Settings: `container_vending`, `container_campfires`,
  `container_barrels`, `container_ziplines`.
- Radar: optional grid lines and four corner positions (bottom-left default,
  bottom-right, top-left, top-right). Settings: `radar_grid`, `radar_corner`.
- Triggerbot safety: new "Scoped only", "Head only" and "Never while holding
  LMB" toggles. "Never while holding LMB" is on by default. Settings:
  `trigger_scoped_only`, `trigger_head_only`, `trigger_never_lmb`.
- State flags: new `talking` and `reboot` flags from
  `player.bIsTalking` (0x11F8) and `player.bActiveBeingRebooted` (0x14D0).
  Shown on the info line, nearby list, `--verify` and `--info`.
- `--info` adds `talking`, `rebooting`, `has_projectile`, `projectile_speed`
  and `projectile_gravity`.
- Preview tool: the container scene shows the new kinds, an occupied vehicle
  and the radar grid; the ESP, HUD and Info previews show talking / reboot.
- Version 1.78 everywhere; 6723 checks.

## 1.77 - container ESP, spectator names, ammo type filters, redeploy / jetpack flags

- Container ESP: chests, ammo boxes, supply llamas, supply drops and vehicles.
  The reader walks the level actors once, reads each actor class name from the
  FName pool and draws a small marker with a label and optional distance. New
  "Container ESP" toggle in Visuals > EXTRAS (off by default) with kind toggles,
  a 20-500 m range slider and a distance label toggle in Advanced. The radar
  can also draw container blips ("Container blips" in Radar > Advanced).
- FName reader: new `src/fname.hpp` decodes the 44.10 FName pool (narrow, wide
  and numbered entries) with the public Vespra constants. New `core.GNames`,
  `core.UObjectClass`, `core.UObjectName` and `fname.*` keys in `offsets.json`.
  Old offsets.json files without `core.GNames` keep the old pickup-only loot
  walk and skip containers.
- Container offsets: `loot.SearchedFlags` 0xD32 bit 4 (mask 0x10),
  `loot.SearchText` 0xD90 (FText, string at +0x20), `loot.HighestRarity` 0xD30.
  Searched containers are skipped. Class names: `Tiered_Chest`, `Tiered_Ammo`,
  `BuildingContainer`, `Llama`, `FortAthenaSupplyDrop`, `Valet_*`,
  `FortAthenaVehicle`, `FortPickup` / `FortPickupAthena`.
- Spectator list: the local pawn spectator array now reads each item's
  PlayerState (`SpectatorItemSize` 0x18, `SpectatorItemState` 0x10) and shows
  the watcher names and platforms. The HUD adds a "watching: ..." line under
  the spectator badge, the Info page has a new Spectators card, `--verify`
  prints the list and `--info` adds a `spectators` array.
- Ammo type filters: ammo pickups can be filtered by light, medium, heavy,
  shells, rockets and other ammo. New "AMMO TYPES" toggles in Advanced >
  Visuals > LOOT CATEGORIES (shown when Ammo is on). The same filter drives the
  loot ESP and the radar loot blips.
- State flags: new `redeploy` and `jetpack` flags from
  `player.bInGliderRedeploy` (0x243E bit 2, mask 0x04) and
  `player.bIsUsingJetpack` (0x243F bit 6, mask 0x40). Both are optional keys;
  old offsets.json files do no extra reads and the flags stay off.
- `--verify` and `--info` read full info: `--verify` prints the spectator list
  and the new flags; `--info` adds `redeploy`, `jetpack`, `containers` and
  `spectators`.
- Preview tool: the ESP scene shows chests, ammo boxes, supply drops, vehicles
  and container radar blips; the HUD and Info page show spectator names.
- Version 1.77 everywhere; 6614 checks.

## 1.76 - player level, driving / storm flags, weapon type filters, next zone arrow

- Player level: the info line, target HUD chip, Visuals preview and nearby list
  show "Lv N" from `AFortPlayerStateAthena::SeasonLevelUIDisplay` (int32 at
  `0x101c`). New "Level" toggle in Advanced > Visuals > PLAYER INFO (on by
  default). `--verify` prints the level and `--info` adds `level` and
  `has_level`.
- State flags: new `driving` and `storm` flags. `driving` reads
  `player.CurrentVehicle` (`0x2dd0`, pointer check) and `storm` reads
  `player.bIsInAnyStorm` (`0x2860` bit 0, mask `0x01`). Both are optional
  keys; old offsets.json files do no extra reads and the flags stay off.
- Loot weapon type filters: weapons can be filtered by rifles, shotguns, SMGs,
  pistols, snipers and other guns. New "WEAPON TYPES" toggles in Advanced >
  Visuals > LOOT CATEGORIES (shown when Weapons is on). The same filter drives
  the loot ESP and the radar loot blips.
- Radar next zone arrow: when you are outside the next circle, the radar draws
  an arrow from the player to the next circle center. The tip clamps to the
  radar rim when the center is out of range.
- `--verify` and `--info` read full info: `--verify` prints the level and the
  new flags; `--info` adds `level`, `has_level`, `driving` and `in_storm`.
- Preview tool: the ESP scene shows levels, the new loot items and the next
  zone arrow; the Visuals preview shows the level line.
- Version 1.76 everywhere; 6431 checks.

## 1.75 - player state flags, next zone warning, nearby list fixes

- Player state flags: each player can show crouch, slide, ADS, skydive and
  glide on the info line. New "State flags" toggle in Advanced > Visuals >
  PLAYER INFO (on by default). Also shown in the target HUD chip, the Visuals
  preview and the Advanced Info page nearby list.
- State flag offsets: `player.bIsCrouched` 0x440 bit 1 (mask 0x02),
  `player.bIsSliding` 0x768 bit 6 (mask 0x40),
  `player.bIsSkydiving` 0x243b, `player.bIsParachuteOpen` 0x243c and
  `weapon.bIsTargeting` 0x1298 bit 6 (mask 0x40). Masks are optional keys
  (`bIsCrouchedMask`, `bIsSlidingMask`, `bIsTargetingMask`). Old
  offsets.json files without these keys do no extra reads and the flags stay
  off.
- Next zone warning: the zone chip now adds "next N m" when you are outside
  the next circle, and the chip turns yellow while you need to rotate. The
  Info page Storm row falls back to the camera position when the local root is
  missing.
- Nearby list fixes: the Advanced Info page now reads the held weapon and ammo
  even when the ESP info toggles are off. Long names and details are clipped
  with "..." so they never overlap the label.
- `--verify` and `--info` read full info: `--verify` prints a zone line,
  state flags and weapon / ammo per player. `--info` adds `crouched`,
  `sliding`, `targeting`, `skydiving`, `parachute` and computed zone
  fields (`distance_m`, `inside`, `next_distance_m`, `next_inside`).
- Preview tool: the ESP scene and Info page show state flags and the next zone
  warning.
- Version 1.75 everywhere; 6315 checks.

## 1.74 - storm circle, ammo / reload, nearby players

- Storm / safe zone ESP: the radar draws the current safe zone circle and the
  next circle (dashed), clipped to the radar disc, plus a dot for the next
  center. A HUD chip shows the phase, timer, distance and inside / outside
  status. The Info page Runtime card shows the same zone line. Toggle in the
  Radar page (Simple and Advanced).
- Safe zone offsets: read from the game state component
  `UFortGameStateComponent_BattleRoyaleGamePhaseLogic` (`SafeZoneIndicator`
  at 0x358) and `AFortSafeZoneIndicator`: `Radius` 0x558, `NextRadius`
  0x284, `NextNextRadius` 0x288, `NextCenter` 0x2A8, `NextNextCenter`
  0x2C0, `CurrentPhase` 0x540, `PhaseCount` 0x54C,
  `SafeZoneStartShrinkTime` 0x550, `SafeZoneFinishShrinkTime` 0x554,
  `bPaused` 0x2F6 and `TimeRemainingWhenPhasePaused` 0x63C. The component is
  found by scanning `AActor::InstanceComponents` (0x258) and
  `BlueprintCreatedComponents` (0x268) on the GameState. Old offsets.json
  files without the `zone` keys do no extra reads and the storm stays hidden.
- Weapon ammo and reload: reads `weapon.AmmoCount` (0x1388) and
  `weapon.bIsReloadingWeapon` (0x3B9). New "Ammo / reload" toggle in Advanced
  > Visuals > PLAYER INFO. The info line shows "Assault Rifle 24" or
  "Assault Rifle (reload)". Also shown in the target HUD chip and the Visuals
  preview.
- Nearby players: new card on the Advanced Info page. Closest 8 players sorted
  by distance with name, distance, platform, kills, weapon / ammo, team and
  knocked / bot / hidden flags.
- `--info` adds `ammo`, `has_ammo`, `reloading` per player and a `zone`
  object with phase, radii, centers, shrink times and paused state.
- Preview tool: the ESP scene shows the storm chip, storm circles on the radar
  and ammo on the info lines. The Info page preview shows the nearby list.
- Version 1.74 everywhere; 6252 checks.

## 1.73 - player info, loot filters, radar loot and visibility gates

- ESP info line: each player can show platform (PC / PS / XB / SW / MOB / MAC),
  kills and the held weapon name. One compact line above the name, also shown
  in the target HUD chip and in the Visuals live preview. Three toggles in
  Advanced > Visuals > PLAYER INFO. Platform is on by default; kills and weapon
  are off by default.
- Player info offsets: `player.Platform` (FString at 0x408),
  `player.KillScore` (int32 at 0x1018) and the weapon chain
  `weapon.CurrentWeapon` 0x9F8 -> `weapon.WeaponData` 0x6C0 ->
  `weapon.ItemName` 0x38 (FText). The FText reader tries the FString at +0x8,
  +0x28 and +0x30 and keeps the first clean text. Old offsets.json files without
  these keys do no extra reads and the info line stays hidden.
- Loot category filters: weapons, ammo, heals, materials and other. Five toggles
  in Advanced > Visuals > LOOT CATEGORIES, applied to loot ESP and radar loot.
- Radar loot blips: small rarity-colored diamonds for nearby loot on the radar.
  Toggle in Advanced > Radar > Loot blips. Loot is read when loot ESP or radar
  loot is on.
- Separate visible-only gates: aim and trigger each have their own visible-only
  toggle in Advanced > Aimbot. The global Visible only filter still applies to
  both.
- Triggerbot multi-point: the trigger now tests the chosen hitbox plus head,
  neck, spine and pelvis and fires when any of them is on the crosshair.
- `--info` adds `platform`, `kills`, `weapon` and `has_platform`,
  `has_kills`, `has_weapon` per player.
- Preview tool: the ESP scene shows the info line, extra loot types and a
  tighter radar with loot blips.
- Version 1.73 everywhere; 6105 checks.

## 1.72 - menu polish, menu scale, search box fix

- Menu look: deeper theme surfaces, new 12 / 18 / 24 px fonts, softer
  rounding, a window border with a top highlight, an accent gradient in the
  header and a centered Simple / Advanced switch.
- Simple / Advanced: the switch is in the header and the choice is saved in
  offsets.json. Simple shows only the basic options (ESP, aim, triggerbot,
  radar, crosshair, theme, sound, HUD strip, auto-save). Advanced shows every
  fine setting, key binds, offsets, profiles, performance and runtime info.
- Sidebar: "MENU" label, icon tiles for each page, a "PRESETS" divider with
  quick preset dots and a hint divider at the bottom.
- Page header: 24 px title and a live status chip in Simple view (ESP, Aimbot,
  Radar, Auto-save and the version).
- Section labels on the Visuals, Aimbot, Radar, Config and Info pages.
- Cards: 32 px icon tile, 18 px title, gradient divider and a top strip.
- Rows: toggle rows show a hover accent bar and a 42x24 track; sliders show
  tick marks, a hover pill and a handle shadow; combos use a 32 px button, a
  chevron circle and a styled popup with a check mark.
- Buttons: icon, danger and loading states, a spinner and a press offset.
  Primary buttons get a soft glow.
- Search box: focus ring, Ctrl F keycap and a clear button. Empty search shows
  a "no results" card with a Clear search button.
- Theme page: each swatch is a small window preview with the active check.
- Setup wizard: progress labels, preset cards, a Skip button and an offsets
  chip.
- Info page: status banners with a spinner, check or error icon, and icons on
  the action buttons.
- Footer: status toast pill.
- Menu scale (80-140%) now really changes the window size. The window is
  centered and clamped to the screen. Narrow windows use a compact layout:
  164 px sidebar, no subtitle and 16 px content padding.
- Fixed: the search box was clipped off-screen in Advanced view. The vendored
  ImGui InputTextEx used the content width and a wrong frame size for the
  frame and total size. It now uses the item width and the real frame size.
- Preview tool: new compact 1024x720 render at 80% scale.
- Version 1.72 everywhere; 5966 checks.

- ESP vitals bars: health, shield and overshield bars draw left of the box.
  Health is green above 60%, yellow above 30% and red below. Shield is blue
  and overshield is purple. Each bar has its own toggle on the Visuals page
  and shows in the live preview.
- Vitals offsets are optional: `player.Health`, `player.MaxHealth`,
  `player.Shield`, `player.MaxShield`, `player.Overshield` and
  `player.MaxOvershield` (44.10 SDK values, on the PlayerState). The default
  `offsets.json` ships them. An old file without them does no extra reads and
  the bars stay hidden.
- `--verify` prints `hp`, `sh` and `os` for each player. `--info` adds
  `health`, `max_health`, `shield`, `max_shield`, `overshield`,
  `max_overshield` and `has_*` fields.
- Sound alerts: the beep now plays a short in-memory WAV through PlaySound, so
  the Beep volume slider really changes loudness. Volume 0 is silent. The
  volume slider is also in the Advanced view now.
- Fixed: the Auto-update nightfall toggle was not written by `saveSettings`,
  so it came back on after a restart. It now saves to `offsets.json`.
- Fixed: the radar range slider stopped at 400 m while the zoom hotkey and
  load clamp allow 800 m. The slider now goes to 800 m.
- Fixed: the auto-save "saved" pill overlapped the FPS sparkline at the top
  right. It drops below the graph when the sparkline is on.
- Fixed: the Radar page preview shared its trail map with the overlay radar,
  so opening the preview cleared the overlay trails every frame.
- Fixed: "Copy profile" leaked the clipboard buffer when `SetClipboardData`
  failed. The name filter box now syncs after a profile load or reset.
- Version 1.71 everywhere; 5916 checks.

## 1.70 - process fixture test and offsets refresh on patch

- New integration test with a real process fixture. The test starts a child
  process with a fake UE5 object graph and reads it with the normal reader.
  It covers attach by module name and pid, the world chain, camera, players,
  bones, names, visibility, loot, image scan, write path and handle cleanup.
- Loot names: fixed the string read in `readFStringName`. It read the text
  from the string object instead of the text pointer at +0x8, so loot names
  came out as garbage. The fixture test covers the real layout.
- Offsets auto-refresh now works when the game patched. If bootstrap fails,
  the app refreshes the public offsets once and retries. In full auto it
  keeps retrying and refreshes every 30 s.
- Full auto reloads offsets.json after the game closes, so a refresh from the
  last session or a new patch is applied on the next attach without a restart.
- New daily `offsets-check` workflow: builds the app, runs `--check-offsets`
  and fails when the public dump has a newer build.
- Version 1.70 everywhere; 5798 checks.

## 1.69 - radar compass, north-up mode, loot filters and hidden player tint

- Radar: fixed the blip rotation. Blips and the off-screen FOV arrows now match
  the camera: forward is up and right is right. Before, the map was turned 90
  degrees and mirrored against the ESP.
- Radar compass ring: N / E / S / W labels and 45-degree ticks around the map.
  N is world +X. The ring turns with the camera; toggle it on the Radar page.
- Radar north-up mode: keep the map fixed north-up. The player arrow and the
  view cone turn with the camera yaw and the compass stays still.
- Loot ESP filters: minimum rarity (All to Mythic), loot distance (20-500 m)
  and a distance label toggle. Loot now uses its own range instead of the
  player max distance.
- Dim hidden players: players the visibility check marks as hidden (not
  rendered recently) draw at 45% alpha. The locked target stays at full alpha.
  Toggle on the Visuals page.
- New settings save, load, clamp and travel in profiles and undo/redo.
- Version 1.69 everywhere; 5677 checks, renders regenerated.

## 1.68 - auto-update: signed checksums, digest, fallback and auto-install

- The app updates itself now. It checks GitHub at launch and every 10 minutes,
  downloads the new nightfall.exe, verifies it, swaps the exe and starts the new
  version. The old process stops after the swap. No click is needed.
- New Auto-update nightfall toggle in Config (on by default). It is saved in
  offsets.json and in profiles. The manual Check for updates, Update now and
  --update paths still work.
- Update checks use the GitHub API first. When the API fails (rate limit or
  offline), the app follows the public releases/latest redirect and builds the
  asset links from the tag.
- Signed checksums: every release ships SHA256SUMS.txt and
  SHA256SUMS.txt.sig (ECDSA P-256). The app checks the signature with the
  public key built in before it reads the checksum lines. A missing or bad
  signature stops the update.
- The app checks the GitHub asset digest (sha256:...), the asset size, the
  SHA-256 line, the MZ header and a re-hash of the staged .new file twice
  before the swap. A missing checksum, digest, signature or size fails closed.
- HTTPS and GitHub hosts only. Redirects are followed by hand (max 5) and each
  hop is checked. WinHTTP redirects are disabled.
- Rollback protection: the highest verified version is saved next to the exe as
  nightfall.exe.state. Older or equal releases are never installed, even if an
  older exe is started.
- Pre-releases, drafts and malformed tags are rejected. Version tags must be
  plain dotted numbers such as v1.68.
- Startup cleanup: stale .new, .old and .tmp files are removed. Recovery checks
  that a staged .new is a real exe before restoring it.
- Release workflow: pushing a v* tag runs the tests, builds the exe, checks the
  exe version against the tag, writes and signs SHA256SUMS.txt and creates the
  GitHub release with nightfall.exe, offsets.json, README.md, SHA256SUMS.txt
  and SHA256SUMS.txt.sig.
- Offline update tests use a fake HTTP layer and cover check, API fallback,
  signature, digest, checksum, size, MZ header, swap, offsets refresh,
  downgrade refusal, state file and recovery. 5538 checks, 0 failures.
- Version 1.68 everywhere; renders regenerated.

## 1.67 — UI/UX pass: themes, previews, HUD, ESP and radar

- New Ember theme (warm amber) next to Aurora, Midnight, Neon and Glass. The
  Config page shows five clickable theme swatches with color dots.
- New Reduce motion setting: animations snap, the menu blobs stop, the radar
  sweep sits still and the FOV pulse stops. Saved in offsets.json and in
  profiles.
- Fixed team colors: the local team was never cached, so every player drew in
  the neutral color. Team colors now work in the overlay, radar and preview.
- ESP: dark underlay behind boxes, skeletons and text so they read on bright
  sky. Locked target gets gold corner brackets and a pulse. Names 14 px,
  distance 12 px with a pill, head dot and snapline underlay.
- Radar: rings, ticks, sweep wedge, range label, blip outlines, gold diamond
  for the locked target, threat ring and fading trails. New Radar page preview
  card. Threat ring and trails toggles moved to the Radar page.
- HUD: top-left status card with a status dot, brand and label/value pairs;
  top-centre strip with a status dot; hint pill; keycap hotkey strip moved
  clear of the radar; panic banner; saved pill; low-fps pill.
- Menu: 820x700 window, open fade, page header with icon tile and divider,
  card icons, scroll chevron, footer with accent dot and status dot, live ESP
  preview on the Visuals page, restyled crosshair preview, keybind conflict
  dot, Info page status chips and a Check for updates button.
- Key labels: unbound keys read "Unbound" instead of "VK 0x00".
- Version 1.67 everywhere; 5355 checks, renders regenerated.

## 1.66 — audit fixes: handle leak, UTF-8 offsets refresh, aim lead, profile/undo gaps

- Re-attaching closes the previous process handle (`memory.hpp open()`), so the
  full-auto re-attach loop no longer leaks a handle per game relaunch.
- Self-update refreshes `offsets.json` through the wide API (UTF-8 exe folders
  work), writes atomically and reports a failed refresh instead of dropping it.
- Aim velocity tracking uses the aimed bone when the head bone was not read
  (`aimTrackPoint`), instead of the zero-initialized head.
- Full-auto re-attach retries `bootstrap()` in place instead of jumping back to
  the overlay with an unbootstrapped game.
- `applyPreset` writes the same table `detectPreset` compares, so presets
  round-trip even when FOV arrows were off.
- Profile export/import carries the 7 settings that were missing
  (`text_pill`, `crosshair_hide_menu`, `hit_streak`, `knocked_tint`,
  `radar_threat`, `snapline_width`, `hit_chain_ms`); `--import-profile` accepts
  `NF1:` blobs; "Load from file" saves the imported profile.
- Undo/redo covers `aimSticky`, `autoPlay`, `radarCycleKey`, `sessionClock` and
  restores `snaplineWidth`/`hitChainMs` (they were snapshotted but not applied).
- Trigger stats (hits, best chain, peak hits/min) count every fire even with the
  hit-marker visual off; the worker releases a held click and clears the aim
  state when the game loses focus or panic toggles. The toggle-aim latch also
  resets while the game is unfocused, so a click in another app cannot arm it.
- Config load clamps the slider-backed ranges (radar range keeps the 800 m
  hotkey preset); `Offsets::load` tolerates a null `meta`; quick-slot buttons
  sit 3 per row; tests resolve `offsets.json` next to the exe and count the
  undo-stack checks.
- Update feed parsing: `\uXXXX` escapes no longer eat the next character and a
  `null` body no longer reads the next key as the changelog; WinHTTP treats a
  failed `WinHttpQueryDataAvailable` as a dropped connection (Range resume runs)
  and honours the URL scheme.
- Version 1.66 everywhere; 5239 checks, renders regenerated.

## 1.65 — session peak hits/min in the HUD strip

- The stats strip gains ` | peak N`: hits per minute over the whole
  session, named after two minutes of play and at least one hit
  (`hudPeakHitsText` pure, tested). No new setting — it is a stat, not a
  preference.
- Version 1.65 everywhere; 5163 checks (5 new rows), renders regenerated.

## 1.64 — profile quick slots

- Three one-click save/load slots in the profile card (`Save S1..S3` /
  `Load S1..S3`), landing next to nightfall.exe as
  `nightfall-slot-1/2/3.txt` (`profileSlotPath` pure, tested).
- Version 1.64 everywhere; 5158 checks (5 new rows), renders regenerated.

## 1.63 — staged re-verify + swap recovery

- The staged `.new` exe is re-hashed and MZ-checked from disk right before
  the swap (`written == size` is not corruption-free).
- An interrupted swap heals itself at the next start: the pure
  `recoveryPlan` (`selfupdate.hpp`) decides between restoring the staged
  `.new`, rolling back to the previous `.old`, or nothing;
  `app::recoverInterruptedUpdate()` runs once at startup.
- Version 1.63 everywhere; 5153 checks (4 new rows), renders regenerated.

## 1.62 — LOW fps flag in the HUD strip

- The stats strip now ends with ` | LOW` once the rolling 120-frame window's
  average drops under 24 fps (`hudLowFpsText` in `src/hudlayout.hpp`).
  Needs a real window (60+ frames) and a positive average; a slideshow stays
  unnamed like in `frameMsText`. No new setting — it is a warning, not a
  preference.
- Version 1.62 everywhere; 5149 checks (5 new rows), renders regenerated.

## 1.61 — hit chain window setting

- How long hits keep chaining into the streak is now a setting: a
  `Hit chain window` slider (300–2000 ms, default 1000) on the same page as
  snaplines, persisted as `hit_chain_ms` and wired through snapshot load,
  defaults, profile export and the undo list like every other setting
  (`hitChainMsClamp` in `src/espmodel.hpp`).
- Version 1.61 everywhere; 5144 checks (4 new rows), renders regenerated.

## 1.60 — best chain of the session in the HUD stats strip

- The chain counter of 1.43 now keeps a session best: once a chain of 2+
  lands, the HUD strip names it — ` | best x12` (`bestStreakText` in
  `src/humanize.hpp`, tracker `gHitStreakBest` raised lock-free from the
  hit-marker path). A single hit never names itself.
- Version 1.60 everywhere; 5140 checks (4 new rows), renders regenerated.

## 1.59 — session hit counter in the HUD stats strip

- Every hit-marker fire bumps a session total and the HUD strip names it once
  the first hit lands: ` | hits 27` (`hitsText` in `src/humanize.hpp`,
  counter `gHitHits`). Zero hits stay silent — an empty overlay adds nothing.
- Version 1.59 everywhere; 5136 checks (3 new rows), renders regenerated.

## 1.58 — frame time in the HUD stats strip

- The HUD stats strip names the average frame time right after the avg/low
  fps pair: ` | 5.6ms` (one decimal, 1000/avg rounded down — the frame time
  is a floor of what the game actually spent). A non-finite or non-positive
  average stays silent, and a 100 ms+ slideshow is not worth naming
  (`frameMsText` in `src/hudlayout.hpp`).
- Version 1.58 everywhere; 5133 checks (6 new rows), renders regenerated.

## 1.57 — local clock in the HUD stats strip

- The top-centre HUD stats strip closes with the local time, ` | 14:05` in
  24-hour form (`hudClockText` in `src/hudlayout.hpp`); a failed local time
  read or an out-of-range hour/minute renders nothing instead of a fake clock.
- Version 1.57 everywhere; 5127 checks (6 new clock rows), renders regenerated.

## 1.56 — session uptime in the HUD stats strip

- The top-centre HUD stats strip appends ` | up 12m` once the overlay has been
  up for a minute, and ` | up 2h05m` after an hour (`hudUptimeText` in
  `src/hudlayout.hpp`, fed from `GetTickCount64()` in `drawHudStripImpl`).
  Under a minute the strip stays exactly as it was.
- Tests: 5121 checks (9 new), renders regenerated at 1920x1080, 1440x900 and
  390x844.

## 1.55 — average fps and 1% low in the HUD stats strip

- The top-centre HUD stats strip keeps a rolling window of the last 120 frames
  (`FpsWindow` in `src/hudlayout.hpp`) and appends ` | avg 60 | low 48` when the
  1% low is more than 10 % under the average (`fpsLowText`). Fewer than 60
  samples, a steady frame rate, or zero/NaN samples leave the strip unchanged.
  Fed each frame in `drawHudStripImpl` (`src/render.cpp`).
- Tests: 5112 checks (21 new), renders regenerated at 1920x1080, 1440x900 and
  390x844.

## 1.54 — peak fps in the dismissible HUD stats strip

- The top-centre HUD stats strip now keeps the session peak like the HUD chip
  does: `nightfall 1.54 | world ok | 7 players | nearest 42 m | camera ok | 60
  fps | peak 144`. It uses the same 10 % and 1 fps gap as `(peak 144)`, so a
  steady frame rate leaves the strip unchanged (`hudStripText` optional peak in
  `src/espmodel.hpp`, fed by `hudPeakFps` in `src/render.cpp`). The update pill
  still shows only when a newer release exists; the download checks SHA-256.
- Tests: 5091 checks, renders regenerated at 1920x1080, 1440x900 and 390x844.

## 1.53 — narrow HUD keeps the peak fps

- Narrow displays (under 480 px, e.g. 390x844) now show the session peak on
  the compact HUD line too: `world ok  p 7  42 m  cam ok  60 fps  pk 144`.
  It uses the same 10 % and 1 fps gap as the wide `(peak 144)` suffix and
  stays inside 370 px at 15 px (43 chars max). `hudNarrowText` in
  `src/hudlayout.hpp` takes the peak as an optional argument; the update pill
  still shows only when a newer release exists.
- Tests: 5083 checks, renders regenerated at 1920x1080, 1440x900 and 390x844.

## 1.52 — session peak fps in the HUD strip

- The wide HUD status strip now shows the session peak frame rate next to the
  current rate when the peak is clearly above it: `... 60 fps  (peak 144)`.
  A spike or a stutter is visible at a glance. Pure helpers `hudPeakFps` and
  `hudShowPeak` in `src/hudlayout.hpp` (zero, negative or non-finite samples
  never corrupt the peak; the suffix needs a 10 % and 1 fps gap).
- Tests: 5074 checks, renders regenerated at 1920x1080, 1440x900 and 390x844.

## 1.51 — clean scroll edge, preset sidebar, low-FPS warning

- The sidebar preset block no longer overlaps the shortcut hint line: the
  PRESET label and the four pills are anchored above the hint (pure
  `presetBlockLayout` in `src/menulayout.hpp`).
- A row cut by the footer edge (the half visible "FOV pulse" line at 1920) now
  fades out under a soft 22 px gradient instead of reading as a ghost line.
- Low-FPS warning chip: after the overlay has run under 45 fps for 2 s, an
  amber chip at the bottom right shows `low fps 24  (3s)` so a slow PC gets a
  reason for sluggish aim (pure `lowFpsWarning` in `src/hudlayout.hpp`).
- Tests: 5062 checks, renders regenerated at 1920x1080, 1440x900 and 390x844.

## 1.50 — narrow HUD and preview version pill

- Narrow displays (under 480 px, e.g. 390x844) get a compact HUD: the status
  line shortens to `world ok  p 7  42 m  cam ok  60 fps` at 15 px and every
  hint has a short form, so nothing clips on the right edge (pure
  `narrowHud`, `hudNarrowText`, `hudNarrowHint` in `src/hudlayout.hpp`).
- The bottom hotkey strip drops the bind pairs that do not fit the screen
  width instead of running off the edge (pure `hudKeyLine`).
- The preview fixture takes its version from `versionString()` and is marked
  up to date, so renders never show a stale `update 1.49` pill; the update pill still appears only when a newer release exists.
- 5047 checks, renders regenerated at 1920x1080, 1440x900 and 390x844.

## 1.31 — aim priority

- **Priority selector** in Aimbot: Crosshair (default, screen pixels),
  Physical (world metres weigh into the score) and Visible first (unspotted
  candidates take a flat penalty). Re-ranks candidates already inside the FOV,
  never widens it. Pure `aimPriorityScore` / `aimPriorityNext`.
- 4912 checks, renders regenerated.

## 1.49 — snapline width

- Snapline thickness slider, 1-4 px (pure `snaplineWidthClamp`).
- 5022 checks, renders regenerated.

## 1.48 — auto-save pill

- A quiet "saved" pill fades in the top-right for 1.5 s after each auto-save
  (pure `savedFlashAlpha`).
- 5017 checks, renders regenerated.

## 1.47 — lock age

- The locked-target chip ages the hold: "locked name 87 m 42s", then m:ss.
- 5012 checks, renders regenerated.

## 1.46 — threat ring

- The radar border reddens as the nearest visible enemy closes inside radar
  range (toggle, pure `radarThreatColor`).
- 5006 checks, renders regenerated.

## 1.45 — spectator chip count

- The "eyes" flash chip carries the live watcher count ("eyes x2" and up).
- 5001 checks, renders regenerated.

## 1.44 — knocked tint

- Boxes of knocked (DBNO) players blend 60% toward knock orange so downs
  read at a glance (toggle, pure `knockedTint`).
- 4997 checks, renders regenerated.

## 1.43 — hit streak

- Consecutive chained trigger fires tint the hit marker toward gold and show
  the chain count under it (pure `hitStreakNext` / `hitStreakColor`).
- 4994 checks, renders regenerated.

## 1.42 — crosshair hide-in-menu

- Toggle that vanishes the crosshair while the settings menu is open
  (pure `crosshairVisible` gate).
- 4987 checks, renders regenerated.

## 1.41 — name pills, on-screen text clamp

- **Name pills**: soft dark rounded pill behind player names (toggle).
- **Text clamp**: names and distance text clamp inside the screen instead of
  clipping at the edges (pure `clampCenteredTextX`).
- 4982 checks, renders regenerated.

## 1.40 — zen HUD, crosshair gap bounce

- **Zen HUD**: one toggle keeps only the crosshair and hit marker on screen
  (strips, sparkline, radar, chips, spectators all drop).
- **Gap bounce**: the crosshair gap breathes open up to 4 px for 300 ms after
  each sent click, decaying linearly (pure `crosshairGapBounce`).
- 4977 checks, renders regenerated.

## 1.39 — trigger fire mode

- **Hold / Tap trigger modes**: tap fires exactly one shot per crosshair entry
  (re-arms when the target leaves) with a minimum tap cadence slider
  (50-2000 ms). Pure `triggerShouldFire` gates.
- 4970 checks, renders regenerated.

## 1.38 — rounded boxes, dashed FOV ring

- **Corner radius slider** (0-16 px, clamped to 40 % of the short side) for
  the box outline styles.
- **FOV circle style**: solid ring or dashed (segment count scales with the
  radius, pure `fovDashSegments`).
- 4964 checks, renders regenerated.

## 1.37 — box fill opacity

- **Box fill slider** (0 = outline only, 100 = the classic solid fill) for the
  box styles that paint a fill; locked-target accent follows the same alpha.
  Pure `boxFillAlpha` with clamps.
- 4957 checks, renders regenerated.

## 1.36 — skeleton width and color

- **Skeleton width slider** (50-300 % of the classic 1.3 px line, pure
  `skeletonLineWidth` with clamps) and **skeleton color mode**
  (team color / accent / white, pure wrap picker) in Visuals.
- 4952 checks, renders regenerated.

## 1.35 — radar trails

- **Radar motion trails**: a fading 12-sample trail behind each radar blip
  (pure fixed ring, render-thread only, auto-pruned when a pawn leaves the
  snapshot). Visuals toggle, on by default.
- 4945 checks, renders regenerated.

## 1.34 — name limit, spectator alert

- **Name limit slider** (Visuals): clip long ESP names to N characters with an
  ellipsis (0 = full). Pure `truncateEspName`.
- **Spectator alert**: an "eyes" chip flashes for 6 s when the local spectator
  count goes 0 -> 1+ (pure edge detect, no spam on count growth).
- 4939 checks, renders regenerated.

## 1.33 — radar zoom cycle key

- **Radar zoom cycle hotkey** (slot 9 in key binds): one key steps the radar
  through 100 / 200 / 400 / 800 m presets, wrapping back to 100 and saving.
  Pure `radarRangeNext`; custom slider values land on the next preset up.
- 4929 checks, renders regenerated.

## 1.32 — session clock

- **Session clock**: the footer status bar shows how long the overlay has been
  open (`session 12:34 · nightfall 1.31 · read-only`), counting up from the
  start. Format is `mm:ss` under an hour and `h:mm:ss` from the first hour
  (pure `sessionClockText` / `footerRightText`, unit tested).
- **Toggle**: Config → Session clock (Simple and Advanced pages, on by default,
  saved in `offsets.json` as `session_clock`, included in profiles).
- 4923 checks, renders regenerated at 1920x1080, 1440x900 and 390x844.

## 1.30 — preset cycle key, config auto-save

- **Preset cycle hotkey**: bind a key that steps Legit -> Legit+ -> Semi-rage
  -> Rage and saves, same as clicking the sidebar pill (slot 8 in the key
  binds page; pure `presetCycleNext`, custom configs restart at Legit).
- **Config auto-save**: settings.json is written every 30 s when enabled
  (Config toggle, on by default) so a crash never eats a tuning session.
- 4905 checks, renders regenerated.

## 1.29 — smart rebind, stream-proof toggle

- **Smart rebind**: when the chosen key is already bound to another action, the
  other slot frees it instead of leaving a silent conflict (Config toggle;
  pure `resolveBindConflict` with tests covering duplicates, null and range).
- **Stream-proof toggle**: the overlay stays hidden from screenshots and
  captures by default; the Config switch applies WDA_NONE /
  WDA_EXCLUDEFROMCAPTURE live without a restart.
- 4900 checks, renders regenerated.

## 1.28 — hit marker, FOV pulse

- **Hit marker**: small white X at the crosshair for 180 ms after each trigger
  fire (Config toggle). The worker stamps GetTickCount64 ms and the render
  thread tests the window — no clock bridge between threads
  (`hitMarkerVisible`, pure + tested).
- **FOV pulse**: the FOV circle breathes (sine, ~0.83 s cycle, up to 25 %)
  while a target is locked (`fovPulseScale`, pure + tested).
- 4888 checks, renders regenerated.

## 1.27 — snapline anchors, FPS sparkline

- **Snapline anchor styles**: Bottom (classic), Corner (bottom-left) and Top
  (drop-down from the screen centre top) — combo on the Visuals page, persists,
  undo + NF1 bundle aware.
- **FPS sparkline**: optional tiny frame-rate graph at the top-left of the HUD
  (Config → FPS sparkline). Rolling 64-sample ring buffer with min/max envelope,
  pure logic unit tested (`FpsSparkline`, `sparklineBarHeight`).
- 4876 checks, renders regenerated.

## 1.26 — crosshair cycle key, ESP distance fade

- **Crosshair cycle key**: bindable hotkey (Config → Key binds) that steps the
  overlay crosshair through dot → cross → T-shape → circle without opening the
  menu; included in key-conflict detection, undo and NF1 bundles.
- **ESP distance fade**: boxes and their colors ease down to ~35 % alpha as a
  player approaches the max-distance filter (full alpha under 60 %); locked
  targets keep full highlight (`distanceFadeAlpha`, pure + tested).
- 4774 checks, renders regenerated.

## 1.25 — crosshair customization, aim smoothing curve, sound alerts, HUD strip

- **Crosshair customization**: dot / cross / T-shape / circle with size, thickness,
  gap and color (red / cyan / green / yellow), drawn at the overlay centre and shown
  live in a mini preview on the Visuals page (`drawCrosshairOverlay`, pure helpers in
  `src/espmodel.hpp`). Persists as `crosshair_*` settings, included in undo + NF1 bundles.
- **Aim smoothing curve**: 0-100 % extra smoothing on top of the smoothing slider
  (`aim_smooth_percent`). Scales the smoothing constant, adds an eased settle tail under
  15 px and extends the reaction delay on new targets via `aimReactionTotalMs`.
- **Sound alerts**: short 880 Hz beep when the trigger fires, cadence-capped
  (`soundBeepAllowed`, 250 ms floor) with a 0-100 % volume setting.
- **HUD stats strip**: dismissible top-centre strip with profile, player count,
  nearest enemy and fps (`hudStripText`, same wording as the HUD chip line).
- 4760 checks, renders regenerated for 1920/1440/390.

## 1.24 — profile share (clipboard + file), panic disable key, FPS cap / render scale, 3D box style

- **Profile import/export as a share blob**: the whole settings bundle is encoded as
  `NF1:` + base64(gzip) and copied to the clipboard ("Copy profile") or restored from
  it ("Paste profile"). The gzip codec is self-contained (`src/profile_codec.hpp`):
  the encoder writes valid stored-block DEFLATE (any tool can gunzip it), the decoder
  is a full inflate (stored / fixed / dynamic Huffman) with CRC32 + ISIZE verification,
  so blobs produced by real gzip implementations also decode. Rounded-trip tested.
- **Profile file save/load**: "Save to file" writes the readable JSON bundle to
  `nightfall-profile.txt` next to the exe via `std::filesystem`; "Load from file"
  accepts the JSON bundle or an `NF1:` blob. Menu buttons live in Config →
  **Profile share** (Simple and Advanced).
- **Panic disable key** (`panic_disable_key`, default **F12**, rebindable in Key
  binds): one press instantly turns aimbot, triggerbot and ESP off and flashes the
  status bar (accent outline around the menu) and the HUD banner for 1.5 s. Edge
  triggered — holding the key does not re-flash. Pure handler `nf::panicDisableApply`
  + flash envelope `nf::panicFlashAlpha` covered by tests.
- **FPS cap** (`fps_cap`, 30–240, default 60) and **render scale** (`render_scale`,
  50–150 %, default 100 %) sliders in Config → Settings (both views), wired into the
  overlay loop: the cap paces frames (replacing the hard-coded 66 fps wait), the
  scale sizes the D3D render target and the present path stretches it back onto the
  full-size DIB (fast memcpy path at 100 %). Both clamp on load and persist.
- **ESP box style "3D box"** (`box_style` 3, combo now "Full (2D) / Corners (2D) /
  Filled (2D) / 3D box"): projects the eight world corners (`nf::box3DCorners`,
  half-width 35 cm, 8 % head margin) and draws the 12 edges only when every corner
  projects. A mini preview next to the combo shows the selected style before it hits
  the overlay.
- New settings (`fps_cap`, `render_scale`, `panic_disable_key`) round-trip through
  offsets.json load/save, profile export/import (JSON and blob), the undo snapshot
  list and reset-to-defaults; `box_style` clamps to 0..3 everywhere.
- Tests: **4713 checks, 0 failures** (`tests.bat`), including base64 RFC 4648
  vectors, gzip round trip + corruption rejection, blob round trip, panic-disable
  handler, clamps and the 3D box geometry.
- Renders regenerated at 1920x1080, 1440x900 and 390x844 (`NF_PREVIEW_SIZES=1`) plus
  the page / advanced / RGB frames.

## 1.23 — periodic auto-update, update pill, full auto

- Auto-update check at launch, every 10 minutes and on game-window focus
  (`pollUpdateCheck`, pure schedule helpers in `src/update_schedule.hpp`), background
  thread, never blocks the render loop.
- Update pill in the header when a newer release with a `nightfall.exe` asset exists;
  Updates card with tag, 3-line changelog and **Update now**.
- Download with 3 retries and `Range` resume, SHA-256 verify against
  `SHA256SUMS.txt`, in-place swap (`nightfall.exe.old` kept), relaunch with the same
  arguments.
- **Full auto** (`auto_play`, on by default): attach alone, keep aimbot + triggerbot +
  ESP on for the whole session, re-attach after the game restarts. `--auto` forces it
  for one run.
- RGB accent cycle on by default (`rgb_accent`).
- 4371 checks, 0 failures.

## Older releases

Condensed history lives in the `RELEASE-NOTES-1.*.md` files in the repo root
(1.3 auto-update helpers, 1.4 ESP parity + radar 2.0, 1.5 visibility heuristic +
keybind conflicts, 1.6 config caching, 1.7 offsets 44.10 + menu redesign + undo/redo,
1.8 smart radar + page fade, 1.9 FOV arrows, 1.10 Simple/Advanced view, 1.11 loot ESP
+ spectators + filters, 1.12 portable profiles + `--info` + verified updates,
1.13 profile import + in-menu update check, 1.14 RGB accent cycle, 1.15 target HUD,
1.16 zero-decrypt names + null bullet fallback, 1.17 radar pulse, 1.18 UI themes,
1.19 animated glass sheen, 1.20 setup wizard + UX polish, 1.22 key bind presets +
menu scale + reset defaults).
