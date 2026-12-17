# nightfall

External ESP / aim tooling for **Fortnite** (Unreal Engine 5, `FortniteClient-Win64-Shipping.exe`).
No injection, no DLL, no hooks, no writes to the game process: it opens a **read-only** handle,
follows the public pointer chain, and draws in its own layered overlay window.

```
Game                    Fortnite, UE5
Read path               OpenProcess(PROCESS_VM_READ) -> GEngine -> GameViewport -> UWorld
Overlay                 D3D11 -> DIB -> UpdateLayeredWindow, WS_EX_LAYERED | WS_EX_TRANSPARENT
                        + SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)
Offsets                 offsets.json, hot-editable, one-command update from a public dump
```

## Features

- **ESP** — boxes, skeleton (16 bones, 15 links), names (decrypted from `PlayerState`), distance,
  snaplines, per-team colours, knocked / bot filters, distance cutoff.
- **Radar** — 2D blip map with view cone, rotated by the local camera yaw.
- **Aimbot** — smoothed relative mouse movement (`SendInput`) to the head bone, pixel FOV circle,
  key hold.
- **Triggerbot** — left click when an enemy head is inside a pixel radius around the crosshair.
- **Presets** — Legit / Semi-rage / Rage, saved straight into `offsets.json`.
- **Offsets updater** — `nightfall --update-offsets` downloads the current public
  `itsunderscores/Fortnite-Offsets` dump and merges the engine / player / aim keys.
- **Diagnostics** — `--verify`, `--dump`, HUD line ("world ok", "player list unreadable", ...).

## Quick start

```bat
build.bat
```

Start Fortnite, be in a match, then:

```bat
run.bat
```

`INSERT` opens the menu (the overlay becomes interactive while it is open). Aim and trigger only
fire while the menu is closed. Settings are saved to `offsets.json` on exit and from the Config tab.

After a Fortnite update, refresh the offsets:

```bat
build\nightfall.exe --update-offsets
build\nightfall.exe --verify
```

`--verify` prints the resolved world / local pawn / game state pointer, the camera, and every
player in `PlayerArray`. If the world does not resolve, the offsets are stale — update them first.

## Layout

```
src/memory.hpp    process attach by module, RPM, chunked image read (read-only)
src/sdk.hpp       UE5 reader: Offsets, camera, PlayerArray walk, bone TArray, name decrypt,
                  rotation matrix and world-to-screen (header-only, pure math testable)
src/overlay.hpp   layered click-through window, D3D11 offscreen target, UpdateLayeredWindow
src/theme.hpp     palette and rounding from the LianFlow ImGui kit
src/widgets.hpp   animated tab row from the kit
src/fonts_poppins.*  Poppins 17/21 embedded (SIL OFL 1.1)
src/main.cpp      entry: flags, attach, bootstrap, overlay loop
src/config.cpp    settings, presets, save/load
src/gameplay.cpp  state reader, aimbot, triggerbot, worker thread
src/render.cpp    ESP, radar, menu, HUD
src/modes.cpp     --verify / --dump / --update-offsets
offsets.json      every version-dependent number
third_party/      ImGui 1.90 WIP (LianFlow kit), nlohmann/json v3.11.3 (vendored, offline build)
```

## Pointer chain

```
base + gEngine                     UEngine
  + GameViewport (0xB70)           UGameViewportClient
    + 0x78                         UWorld
      + GameInstance (0x248)       UGameInstance -> LocalPlayers[0] -> PlayerController
      |                              + LocalPawn (0x320)            local pawn
      |                              + FOV (0x37C) * 90             camera fov
      + GameState (0x1D0)          AGameState -> PlayerArray (0x290)
      |                              AFortPlayerStateAthena*: PawnPrivate, TeamIndex,
      |                              PlayerName, bIsDying, bIsDBNO, bIsABot
      + LocationPointer (0x178)    Vec3 camera location
      + RotationPointer (0x188)    RotationData {A, B, C}:
      |                              pitch = asin(C), yaw = atan2(-A, B)
      + GameState / PersistentLevel / Levels (kept in offsets.json)

pawn + Mesh (0x2F8) -> BoneArray (0x660, TArray<FTransform>)
  FTransform = 0x60 bytes: FQuat at 0x00, translation at 0x20 (stride 96, translation 32)
  head = 68, neck = 67, spine = 5, pelvis = 2, arms 9/10/11 + 38/39/40, legs 71/72/75 + 78/79/82
```

`UWORLD` is encrypted in current builds, so the world comes from the `gEngine` chain. The static
`UWORLD` in `offsets.json` is only a fallback for older builds.

Name decryption (`PlayerState + 0xA70` -> pointer -> data at `+0x8`, length at `+0x10`) reproduces
the public dump's routine: every UTF-16 unit except the last has a repeating `(i & 7)` offset added.

## Modes

| Mode | What it does |
|---|---|
| *(none)* | overlay + menu, `INSERT` toggles mouse capture |
| `--verify` / `--dump` | print chain, camera, players once |
| `--update-offsets` | download public dump, merge keys into `offsets.json` |
| `--menu` | start with the menu open |
| `--capturable` | keep the overlay in screen captures (diagnostics only) |
| `--solid` | fill the overlay (diagnostics only) |

## Build and tests

```bat
build.bat          :: MSVC C++20, src\ at /W4 /permissive-, vendored ImGui at /W0
tests.bat          :: 52 checks over projection, name decrypt, JSON hex, offsets loading
```

`cmake -B build -A x64 && cmake --build build --config Release` works too.

## Detection notes

What this design avoids: no module inside the game, no thread in the game, no renderer hook, no
writes to game memory, overlay excluded from captures. What it does not avoid: a layered topmost
window owned by an unsigned process is visible to the anti-cheat's window census, `OpenProcess`
on the game is visible to kernel callbacks / ETW, and the read pattern is visible to a kernel
driver. No external tool can honestly promise "undetected"; treat that as a moving target and do
not use this on an account you care about.

## Status

- Compiles clean with `/W4 /permissive- /std:c++20` on MSVC 14.51.
- `tests.bat`: 52 checks, 0 failures (rotation matrix, world-to-screen, FString name decrypt,
  offsets JSON loading and validation, hex parsing).
- `--update-offsets` verified live against `itsunderscores/Fortnite-Offsets` (30 keys merged).
- **Not verified against a running Fortnite client**: the game was not available in the build
  environment, so the chain, camera rotation layout and bone ids come from the public 44.00 dump
  and are untested here. Run `--verify` in a match; if the camera is invalid or boxes are in the
  wrong place, the camera layout or `bones.*` values need adjusting in `offsets.json`.
