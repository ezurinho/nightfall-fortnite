# nightfall v1.7 - UI/UX reference survey and redesign spec

Scope: read-only research for the nightfall menu (`src/theme.hpp`, `src/widgets.hpp`,
`src/render.cpp`) and the spectre-hwid Win32 dialog (`../spectre-hwid/src/gui.cpp`).
No source files were edited; this is the only file written.

Method: current UI code read first, then style values and widget code pulled straight from
`raw.githubusercontent.com` and the GitHub REST API for 14 repositories. Every parameter in
section 1 was extracted from actual source, not from screenshots or README marketing.
License is the one GitHub reports for the default branch at the time of this pass.

> **Baseline note (live file state).** The survey below was taken against the v1.6 menu:
> top tab row, fixed 455 px page child, 1 px scrollbar, raw `Checkbox/Slider/Combo` rows.
> While this report was being written, `src/theme.hpp`, `src/widgets.hpp` and `src/render.cpp`
> were changed in the working tree (header/sidebar/footer shell, `toggleRow`/`sliderRow`/
> `comboRow`/`searchBox`/`drawChip`/`drawIcon`, `theme::smallFont`, `Card`, sidebar "ACTIVE"
> flags, an AlwaysVerticalScrollbar content child, one fixed 780x680 NoResize window, filter
> via `widgets::matchesFilter`). The spec in section 2 was NOT rewritten for that
> intermediate state; the deltas that still apply are listed at the start of section 2.

What "LianFlow" is: a Dear ImGui cheat-kit style (purple `#AD8FE9` accent, Poppins,
`authguards.com` / `discord.authguards.com` headers, 850x596 rounded window). The copy that
already sits in `third_party/imgui/imgui_settings.h` comes from that kit. The original
example lives in [`lovrobandalo58-ai/ImGui-LianFlow`](https://github.com/lovrobandalo58-ai/ImGui-LianFlow)
(`ImGui LianFlow/examples/example_win32_directx11/`: `custom_widgets.cpp` 82 KB,
`main.cpp`, `main.h`, `notifications.h`, `imgui_settings.h`). It has **no license**; the
other LianFlow repos are an empty repo, a zip-only repo, and a GPL-3.0 blur fork, so treat
LianFlow as *visual reference only* - do not copy more code from it into nightfall.
`JaminCO/LianFlow-Frontend` is an unrelated Neo X hackathon project.

## 1.67 UI pass (December 2026)

Short pass on the menu, HUD, ESP and radar. All new text is in simple English.

Sources checked for this pass:

- WCAG 2.2 contrast rules (1.4.3 text 4.5:1, 1.4.11 UI parts 3:1) and the
  relative-luminance formula. The theme palettes are tested against these
  numbers in `tests.cpp`.
- Dear ImGui `FONTS.md` and `imgui_draw.cpp` for font sizes and draw list
  order. The kit uses Poppins 12 / 14 / 17 / 21.
- Radar and minimap design notes: fixed rings, a sweep wedge, a range label,
  blip outlines and a clear locked marker.
- `docs/UI-REFERENCES.md` sections 1 and 2 (LianFlow, imgui-glass-menu,
  imgui-facet, imgui-modern-kit) for motion timing, reduced motion and
  contrast targets.

What changed:

- **Themes**: Ember added as theme 4. Config shows five swatches with color
  dots. `theme_id` clamps to 0..4.
- **Reduce motion**: new setting. `nf::animApproach` snaps, the menu blobs
  stop, the radar sweep is fixed and the FOV pulse is off. Saved in
  offsets.json and profiles.
- **Team colors**: `localTeamCache` was never set, so `teamColor()` returned
  white for every player. It is set in `drawEsp`, `drawRadarAt` and the ESP
  preview now.
- **HUD**: status card with dot, brand and label/value pairs
  (`nf::hudStatusModel`), hint pill, keycap hotkey strip, panic banner, saved
  pill, low-fps pill. The hotkey strip moves right of the radar when the radar
  is on.
- **ESP**: shared `drawEspBox` / `drawEspSkeleton` helpers with dark underlay,
  gold locked brackets, FOV ring underlay, hit marker underlay, name and
  distance pills, head dot, snapline underlay.
- **Radar**: `drawRadarAt` with rings, ticks, sweep wedge, range label, blip
  outlines, gold diamond for the locked target, threat ring and trails.
- **Menu**: 820x700 window, open fade, page header with icon tile and divider,
  card icons, scroll chevron, footer with accent dot and status dot, live ESP
  preview, radar preview card, restyled crosshair preview, keybind conflict
  dot, Info page status chips and Check for updates button.
- **Key labels**: `nf::keyDisplayName` shows "Unbound" for key 0.
- **Preview tool**: 1080x800 canvas, 5 themes, new `NF_PREVIEW_ESP=1` scene
  (1920x1080 fake match frame with HUD, ESP, loot, radar, crosshair, strip).

## 1.72 UI pass (December 2026)

Short UI round on the menu. No logic changed. All new text is in simple English.

Sources checked for this pass:

- [Linear - how we redesigned the Linear UI](https://linear.app/now/how-we-redesigned-the-linear-ui)
  and the [Linear design system tokens](https://open-design.ai/plugins/design-system-linear-app/):
  darker layered surfaces, fewer borders, stronger type hierarchy, accent
  only on selection and primary actions, tighter density.
- [Mobbin - settings and preferences screens](https://mobbin.com/explore/mobile/screens/settings-preferences)
  and [SaaSUI - settings page UI design](https://www.saasui.design/settings-page-ui-design):
  grouped settings with section labels, status banners, clear empty states
  and a visible save state.
- [imgui.fun - Amethyst](https://imgui.fun/menus/amethyst) and
  [imgui.fun - Avocet](https://imgui.fun/menus/avocet): sidebar icon tiles,
  active pill, hover accent bar, toggle / slider / combo styling and theme
  preview swatches.

What changed:

- **Theme**: deeper window, sidebar, header and card surfaces for all five
  themes. New fonts: 12 px label, 18 px card title, 24 px page title. Window
  rounding 18, popup 12, child 14. New `theme::compact` flag.
- **Menu geometry**: `menuWindowSize`, `menuWindowRect`, `menuSidebarWidth`,
  `menuCompact` and `menuContentPadding` in `src/espmodel.hpp`. The Menu scale
  setting (80-140%) now sets the window size. The window is centered and
  clamped to the screen. Narrow windows use a 164 px sidebar, no subtitle and
  16 px content padding.
- **Shell**: window border and top highlight, header accent gradient, centered
  Simple / Advanced switch, sidebar "MENU" label, icon tiles, "PRESETS"
  divider with quick preset dots, hint divider, 24 px page title and a live
  status chip in Simple view.
- **Pages**: section labels on Visuals, Aimbot, Radar, Config and Info. Theme
  swatches are mini window previews with an active check. Wizard has progress
  labels, preset cards, a Skip button and an offsets chip. Info has status
  banners with spinner / check / error icons and icon buttons. Empty search
  shows a card with a Clear search button. Footer has a status toast pill.
- **Widgets**: redesigned `Card`, `toggleRow`, `sliderRow`, `comboRow`,
  `actionButton`, `searchBox` and `segmented`. New `sectionLabel`,
  `drawSpinner`, `statusBanner`, `presetCard` and 12-18 px icons.
- **Simple / Advanced**: the switch is in the header and the choice is saved
  in offsets.json. Simple shows only the basic options; Advanced shows every
  fine setting, key binds, offsets, profiles, performance and runtime info.
- **Search box fix**: the vendored ImGui `InputTextEx` built its frame and
  total size from the content width and a wrong frame height, so the search
  box was clipped off-screen in Advanced view. It now uses `CalcItemWidth()`
  and the real frame size. It also uses the pushed ImGui style colors and
  `style.FramePadding` now, so the frame, border, icon and text line up.
- **Preview tool**: new compact 1024x720 render at 80% scale.
- **Tests**: `testRound16_72` covers menu size, rect, clamp, centering,
  sidebar width, compact flag, content padding and the saved Simple / Advanced
  preference. 5966 checks.

---

## 1. Source survey (concrete parameters from source)

| # | Source | What it is | What to borrow (extracted values) | License |
|---|---|---|---|---|
| 1 | [lovrobandalo58-ai/ImGui-LianFlow](https://github.com/lovrobandalo58-ai/ImGui-LianFlow) | Original LianFlow ImGui kit/example (already partly vendored here) | Palette: accent `rgba(173,143,233,1)`, second `(100,92,122)`, window `(22,22,22,0.71)`, child `(60,60,60,0.25)`, page `(16,17,18)`, active page `(21,22,25)`, label active `255,255,255` / hovered `205` / default `(150,150,150,220)`. `Tab`: 20+text width, text slides `0->15` px (`ImLerp` per frame), accent dot at `min.x+6` radius `text_offset/5`; `Keybind`: 19 px row, right chip `[max.x-25-w, max.x-5]`, active chip fills accent, label `"..."` while capturing; `KnobScalar`: 32 px frame, arc radius 10 (+1 when active, `dt*6`), stroke 3, value position `dt*18`, `+/-` keys step 0.05; Toggle: 40x20 capsule (rounding 25), knob offset `0->20`, fill lerps grey->accent; notifications: slide x from -150 to 0 with `ImLerp`, 1500 ms hold, card = 40 px + text, rounding 4. Fonts in example: Poppins 17/20/21/23/41. Style: `WindowRounding = 20`. | No license (reference only) |
| 2 | [sfr-development/imgui-glass-menu](https://github.com/sfr-development/imgui-glass-menu) | MIT D3D11 glass-blur menu kit (sidebar, hotkeys, command palette, D3D11) | `ui_theme.h`: PrimaryBg `(13,14,16)`, SecondaryBg `(18,19,22)`, Surface `(24,25,29)`, SurfaceHi `(34,36,41)`, Border `(46,48,55)` @170, Text `(236,233,226)`, TextDim `(164,160,151)`, TextFaint `(130,126,118)`, OnAccent `(14,14,16)`, Success `(132,180,106)`, Warning `(232,163,61)`, Danger `(222,92,86)`. Radii: window 10, card 6, frame 4, scrollbar 4; `ScrollbarSize=6`, `GrabMinSize=10`, `FramePadding=(10,6)`, `ItemSpacing=(10,8)`, `WindowPadding=(0,0)` (custom). `ui_anim.cpp`: open 0.22 s ease-out cubic, close 0.20 s smoothstep, dt clamped to 1/30. `ui_kit.h`: `Approach(cur,target,speed) = cur+(target-cur)*(1-exp(-speed*dt*scale))`, dt clamp 0.05; `Spring(id,k=260,d=22)` with 4 substeps; `FadeVerts()` for page fades; `DrawLogo()` = 4-vertex diamond outline + inner filled diamond. `ui_layout.cpp`: sidebar open 216 / closed 68, nav item 34 px, padX 10, icon at `mn.x+14+shift`, label at `mn.x+42+shift`, hover `Approach(...,18)`, select `Approach(...,14)`, sliding pill `Spring(id,targetY,340,26)`, pill fill accent `0.18` (gradient to `0.12` when collapsed), 2 px accent bar inset 7 px, 18 px scroll edge fades, hotkey chip `"PRESS KEY"` while capturing, toggle track 30x14 with 5.5 px knob. README: Ctrl+K command palette, right-click resets a changed value, profiles autosave. | MIT |
| 3 | [velyndev/imgui-facet](https://github.com/velyndev/imgui-facet) | MIT C++ design framework (180+ widgets, tokens, motion) | Identity motif: sliding selection pill on the standard spring (leading edge at 0.7 response). Dark ramp: bg `#000000`, secondary `#111113`, tertiary `#19191C`, elevated `#18181B` / `#1E1E21` / `#26262A`; fills = white at 14/10/7/4 %; accent `#1F6FEB`; status dark `#FF6B5F` / `#32D74B` / `#FFD60A`; separator opaque `#242426`. Motion: `quick {0.25 s, damping 1.0}`, `standard {0.35 s, 0.85}`, `gentle {0.5 s, 1.0}`; fast 120 ms, standard 200 ms, slow 350 ms; popup opens 150 ms from 96 % size, closes 100 ms; toast 5 s; underline 2 px; focus ring 2 px (keyboard modality only); hairline 1 px and **state never changes a stroke width**; capsules = radius >= half shorter side; slider/toggle knobs grow 15 % while held; accent used only on selection, primary action, focus; reduced motion follows Windows Animation effects. | MIT |
| 4 | [AokiMotohide/imgui-modern-kit](https://github.com/AokiMotohide/imgui-modern-kit) | MIT C++20 design system ("ImKit", 14 themes, 321 icons) | `MakeBrandTheme` builds a theme from 4 colors (canvas, surface, text, accent); `radius.controlShare`: Sharp = px, Soft = `.25`, Round = `.36` of control height; density presets 24 / 30 / 44 px; normal text >= 4.5:1 against canvas/surface/input/raised, accent and destructive foreground pairs >= 4.5:1; surface zones stepped in OKLCH with neighbouring zones >= 1.14:1; `SetAccent` re-derives accent, focus, on-accent text and selection; motion `AnimationState` with Linear / EaseOut / EaseInOut and `reducedMotion`; CommandPalette and SearchField patterns. | MIT |
| 5 | [aqwa1337/umbra-ui-kit](https://github.com/aqwa1337/umbra-ui-kit) | MIT header-only tokens + analytical spring | `ThemeTokens`: bg_canvas `0x0D0E12F5`, bg_card `0x14161DFF`, bg_elevated `0x1B1E28FF`, border_subtle `0xFFFFFF14`, border_focus `0xA78BFA80`, text_primary `0xF3F4F8FF`, text_muted `0x8A90A2FF`, accent_primary `0xA78BFAFF`, accent_active `0x7C3AEDFF`, status_ok `0x4ADE80FF`; radius window 16, card 12, pill 999, row 38. `spring_step(state,target,halflife,dt)`: exact critically-damped exponential step (identical at 60/144/240 Hz, no overshoot); `ease_out_quint(t) = 1-(1-t)^5`. Its tests assert 60 Hz vs 240 Hz positions within 1e-4. | MIT |
| 6 | [current/divinity](https://github.com/current/divinity) | MIT general ImGui menu framework (win32 + dx9) | Palette: background `(15,15,15)`, outline `(32,32,32)`, header `(25,25,30)`, header mark `(35,35,35)`, subtab area `(15,15,15)` / mark `(25,25,25)`, disabled element `(18,18,18)`, disabled text `80`, active text `215`, accent `(189,203,242)`. Window: 167 px sidebar, 2 px accent strip at `x=165`, header 28 px, content inset 15 px, 1 px outline, rounding 4. `elem_checkbox.cpp`: 16x16 box rounding 3, fill scales in/out (out-circ on, `1-(1-t)^5` off), hover alpha via `3*min(0.4,dt)`; animation state = `std::map<id,float>`; tabs transition at `3*min(0.2,delta)`, where `get_min_deltatime(0.2f)` caps the per-frame delta at 0.2 s. | MIT |
| 7 | [MmAllocateIndependentPages/despair-menu](https://github.com/MmAllocateIndependentPages/despair-menu) | ImGui + D3D11 menu base with custom addons and keybinds | `IMADD_ANIMATIONS_SPEED 0.07f`, applied as `ImLerp(cur, target, dt/0.07)`; addon API: `SelectableFrame` (with glow), `CheckBox`, `KeyBindEx(key, mode)` with `Toggle`/`Hold`, `InputText` placeholder, `ColorPalette`, `DrawLabelShadow`; palette: window `(16,16,16)`, child `(17,17,17)`, frame `(13,13,13)`, button `23/27/20`, border `(82,82,82,150)`, separator `(58,58,58)`, slider grab `(118,125,216)`, scrollbar 1 px, all rounding 0, Verdana 13 px. Menu 690x540. | No license (ideas only) |
| 8 | [Madam-Herta/Moonlight](https://github.com/Madam-Herta/Moonlight) | "Modern theme" style preset (43 stars) | `WindowPadding (12,12)`, `WindowRounding 11.5`, `ChildRounding 0`, `FramePadding (20,3.4)`, `FrameRounding 11.9`, `ItemSpacing (4.3,5.5)`, `ItemInnerSpacing (7.1,1.8)`, `ScrollbarSize 11.6`, `ScrollbarRounding 15.9`, `GrabRounding 20`, `GrabMinSize 3.7`; window `#14161A`, child `#181A1E`, border `#282B31`, frame `#1D2027`, title `#0C0E12`, pure white text. Cautionary: `ChildRounding 0` beside `FrameRounding 11.9` and `ScrollbarSize 11.6` feels inconsistent next to a compact overlay. | No license |
| 9 | [RequestFX/ImGUI-Advanced-Cheat-Menu](https://github.com/RequestFX/ImGUI-Advanced-Cheat-Menu) | 316-star modular cheat menu (SFML + ImGui) | Poppins 18 body + 24 big via `FontDataOwnedByAtlas=false`; FontAwesome 18; `WindowRounding 6`, `ChildRounding 6`, `FrameRounding 2`, `GrabRounding 2`, `PopupRounding 2`, `ItemSpacing (4,4)`; left rail built from 158 px `BeginChild` cards (Logo / User / tabs 158x220); selected tab = `ButtonActive` with `FrameRounding` pushed to 10; content as 300 px-tall bordered child cards; custom `Checkbox_`/`Checkbox2` (filled square in frame), `SliderFloat_*`, `Hotkey`, `ImGuiTextFilter2` built on `InputTextWithHint`. | No license (layout ideas) |
| 10 | [ennoxreal/csgo-imgui-cool-menu](https://github.com/ennoxreal/csgo-imgui-cool-menu) | 134-star CS:GO internal menu with custom nav widgets | Fonts: PTRootUI Medium/Bold 15, Clarity icon font 15, logo 21, tab title Bold 19, tab icon 18, subtab title Bold 15, combo arrow 9; `OversampleH/V = 5`, `RasterizerMultiply 1.2`, glyph ranges Basic Latin + Latin Supplement `0x20-0xFF` + Cyrillic + icon PUA `0xE000-0xE226`; structure = 7 `heads` (top tabs) + per-tab `sub_heads` (sub-tabs); nav and element drawing live in `ext/imgui/nav_elements.cpp`, `etc_elements.cpp`. | MIT |
| 11 | [vayn1337/Clean-imgui-menu](https://github.com/vayn1337/Clean-imgui-menu) | 134-star clean blur menu (ImGui fork + D3D9 example) | Menu 905x624, rounding 10; left rail 190 px child with `ImDrawFlags_RoundCornersLeft`; 190x40 tab buttons with 24 px icon glyph + label; brand icon 24, bold 40, underline from x=70 to x=163 at y=51; top bar hairline at y=75; accent `(0.745, 0.151, 0.151)`; gradient text/panel via `ImGui::ShadeVertsLinearColorGradientKeepAlpha`. | MIT |
| 12 | [fallrisk/purpur-fetthenne-theme](https://github.com/fallrisk/purpur-fetthenne-theme) | Small dark purple ImGui theme (18 stars) | Purple accent set: check/slider `(0.56, 0.27, 0.68)` (`#8F45AD`), hovered `(0.61, 0.35, 0.71)` (`#9C59B5`), window/child `(0.27, 0.27, 0.28)` (`#454547`), frame bg `(0.18, 0.18, 0.19)`, popup `#141414`, `FrameRounding 3`. Cautionary: mid-grey window clashes with a saturated purple accent; the kit's near-black surfaces are the better base. | No license |
| 13 | [Patitotective/ImThemes](https://github.com/Patitotective/ImThemes) | 583-star ImGui style browser/editor (Nim) | Not a code source; reference for how a style is described (style + colors export to C++/Nim/C#/TOML), filtering by tags/author, live preview. Useful as vocabulary for palette tables. | MIT |
| 14 | [Ch1nChun/ImGuiMenu-s](https://github.com/Ch1nChun/ImGuiMenu-s) | 435-star archived collection of 22 ImGui menu examples | Index of menu archetypes (numbered folders `1/`..`22/`). No license, archived; look up layout ideas only. | No license |

Also seen but not surveyed in depth: `KingsleydotDev/ImGui-Menus` (no license),
`NotSlater/External-Cheat-Menu-Example`, `benmaat4-bit/blur-lianflow` (GPL-3.0),
`kxndxx2/imgui-Lianflow` (zip only, no license), `Patitotective/ImStyle`.

### 1.1 What not to copy

- Glass blur / backdrop shaders (glass-menu, Clean-imgui-menu): the overlay is layered-window
  D3D11 readback; blur is out of scope and costs frame time.
- Icon PUA fonts (csgo-cool-menu `0xE000-0xE226`, glass-menu Lucide): nightfall embeds only
  Poppins Regular/Medium with `GetGlyphRangesDefault()` (U+0020-U+00FF), so icons must be
  drawn with `ImDrawList` primitives (see section 2.6).
- Docking / multi-viewport: vendored ImGui is `1.90 WIP` (`IMGUI_VERSION_NUM 18993`) with
  `ImGuiConfigFlags_DockingEnable` / `ViewportsEnable` / `IMGUI_HAS_DOCK` not present. Do not
  plan around them.
- **API trap in this exact ImGui revision:** it predates `ImGuiChildFlags`. `BeginChild` takes
  `bool border`, there is no `ImGuiChildFlags_AutoResizeY`, and `ImGuiWindowFlags_AlwaysUseWindowPadding`
  still exists (`imgui.h`: `BeginChild(const char*, const ImVec2&, bool border=false, ImGuiWindowFlags flags=0)`).
  Cards must therefore avoid auto-resizing children: either an **explicit computed height**
  (pure `cardHeight(rows, hasSubtitle)`) or the `ImDrawList::ChannelsSplit` +
  `ChannelsMerge` trick the working tree now uses in `widgets::Card` (draw the card fill
  behind any stack of widgets - simpler, no height formula, recommended). Tables are
  available (`IMGUI_HAS_TABLE`, `BeginTable`, `ImGuiTableFlags_SizingStretchProp`,
  `TableNextRow(0, height)`), as are `GetStateStorage()->GetFloatRef`, `InputTextWithHint`,
  `IsKeyPressed(ImGuiKey_Escape)`, `ImDrawList::ChannelsSplit`, `BeginDisabled`,
  `SetNextWindowSizeConstraints`, `ImDrawList::AddText(font, size, pos, col, text)`.
- LianFlow/despair/RequestFX code is unlicensed: ideas and numbers only.

---

## 2. nightfall v1.7 menu redesign spec (on the vendored LianFlow kit)

### 2.0 Deltas against the in-progress working tree (file state at end of this pass)

While this report was being written, another editor added a header/sidebar/footer shell to
`render.cpp` (`drawMenu`, from line 467; file now ~905 lines) and new helpers in
`widgets.hpp`/`theme.hpp`. Section 2 below is the reference spec; the tree already meets or
varies from it as follows, so reconcile against the live code before more edits there:

1. **Already in the tree and worth keeping:** 188 px sidebar with 42 px items, 4 px accent
   bar and 16 px row gap; 62 px header + footer shell drawn from `winSize`; `theme::col`;
   `drawChip`; `drawIcon`; `Card` (background drawn with `ImDrawListSplitter` behind any
   stack of widgets - a better answer than explicit heights for this 1.90 WIP ImGui, so
   **do not** replace it with the `cardHeight` / `BeginChild` scheme in 2.2/2.7);
   `toggleRow`/`sliderRow`/`sliderIntRow`/`comboRow`/`pillButton`/`actionButton`/`searchBox`;
   three Poppins sizes (`smallFont` 14, `regularFont` 17, `mediumFont` 21);
   `ScrollbarSize = 6`; semantic colors; hairline `strokeColor`.
   Live theme values differ from table 2.3 (window `#0F1013` @0.96, window rounding 16,
   child rounding 12, frame rounding 8, success `#6EDEA2`, warning `#FFC660`, danger
   `#FF7070`, info `#7ABAFF`, card bg white 3.5 %); they are internally consistent - either
   keep them as the new baseline or align to 2.3, but do not mix edge radii.
2. **Window is fixed:** `SetNextWindowSize(780, 680, FirstUseEver)` +
   `ImGuiWindowFlags_NoResize`. Drop `NoResize`, add
   `SetNextWindowSizeConstraints(500, 520, FLT_MAX, FLT_MAX)`; the shell already derives
   everything from `winSize`, so the remaining fixed parts are the sidebar/footer layout and
   the `208.f` search width (shrink it below ~640 px window width).
3. **Drag surface:** `InvisibleButton("##titlebar")` + `IsMouseDragging(0)` starts a drag on
   any mouse button. Use `ImGui::IsMouseDragging(ImGuiMouseButton_Left)` and `IsItemActive()`
   (already checked), or set a NoMove window and rely only on the header drag.
4. **Header chips:** currently state (`matchLabel`), offsets short text and FPS sit in the
   header; the spec puts FPS + offsets freshness + keybind hints in the footer. Keep at most
   one of each: header = state, `pid`, build; footer = world/players/fps/offsets/preset/saved
   + hints (2.5).
5. **Presets** are a card only on the Aimbot page (`render.cpp:665-681`). Requirement: always
   visible. Move/duplicate them as full-width pills in the sidebar bottom (above or instead
   of the "ACTIVE" flag list, which is optional).
6. **Search:** `filterBuf` + `widgets::setFilter` + `widgets::matchesFilter` hide non matching
   rows and clear on tab click. Still missing: per-tab result count, empty-state line
   (`no matches for "..."`), Esc-to-clear, Ctrl+F focus, and a result list that switches to
   the owning tab. `filterStorage()` is a function-local `std::string`; moving
   `containsIgnoreCase`/`matchesFilter` (and the filter storage) into a no-ImGui header makes
   them unit-testable.
7. **Scrollbar:** content child uses `AlwaysVerticalScrollbar` - a 6 px thumb now shows even
   when the page fits. Use `ImGuiWindowFlags_None` (and keep the 6 px grab).
8. **Footer:** 34 px, one line: transient `status` if set, otherwise only three hints
   (`menu`, `panic`, `esp toggle`) and right-aligned `nightfall 1.7 · read-only`. Missing:
   FPS, offsets freshness, preset, saved/unsaved, the aim/trigger keys, 4 s transient fade,
   and clear-vs-status separation. Compose the line with a pure `statusLine(StatusInfo)` so
   it is testable.
9. **Card bug to check:** `Card::~Card` measures `GetCursorScreenPos().y`, then leaves the
   cursor at `max.y + 10` after a 1 px `Dummy`; if the last row's cursor is not advanced by the
   row helper (e.g. a drawlist-only line) the next card can overlap. Verify with a card that
   has no rows or only drawlist text.
10. **Missing tests:** `matchesFilter`, `containsIgnoreCase`, `animate` frame-independence,
    `drawChip` width, key names, freshness, `statusLine`, Latin-1 scan. `tests.bat` compiles
    `tests.cpp + config.cpp + selfupdate.cpp` with no ImGui, so put pure helpers in a header
    like `src/menu_model.hpp` (section 2.7).
11. **Nav animation IDs collide:** in `render.cpp:553-554` `ImGui::GetID("act")` and
    `ImGui::GetID("hov")` are evaluated before the per-item state is distinct - every nav item
    shares the same animated float, so selecting one tab animates all five. Hash the item
    index too (`ImGui::GetID("act" + i)` or `PushID(i)` before `GetID`). Also
    `widgets::animate` should use the frame-rate-independent form (section 2.8).

### 2.1 Goals and constraints

Keep the identity: purple `#AD8FE9` accent, deep neutral surfaces, Poppins, rounded 20 px
window, animated selection. Fix the known v1.6 problems (`docs/RESEARCH-NOTES.md` 3.8):
fixed 455 px page child with dead space / clipping, 1 px invisible scrollbar, presets only on
the Aimbot tab, no search/cards/status strip/hotkey hints, sparse tooltips, no unsaved or
bind-conflict visibility.

Hard constraints: public ImGui API only (no `imgui_internal.h`, no addons), Latin-1 glyphs
only (U+0020-U+00FF; `·` U+00B7 is the only non-ASCII glyph used), existing atomic `gSet`
settings untouched, `pollKeyCapture()` semantics kept, no new `.cpp` required (new code
header-only so `build.bat` and `CMakeLists.txt` stay unchanged).

### 2.2 Layout grid

Window: `Begin("nightfall", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar)`,
`SetNextWindowSize(620, 640, FirstUseEver)`, `SetNextWindowSizeConstraints(500, 520, FLT_MAX, FLT_MAX)`.
No title bar (the custom header replaces it, saves ~30 px; the window still drags from empty
header space because `ConfigWindowsMoveFromTitleBarOnly` is false, and still resizes via the
bottom-right grip). Never fix child heights to the window.

Inside `WindowPadding = (14,14)` the inner area splits vertically:

| Band | Height | Contents |
|---|---|---|
| Header bar | 40 (+6 gap + 1 px hairline rgba(255,255,255,0.06)) | Left: 20 px diamond logo, `"nightfall"` Poppins Medium 21, `"v1.7"` chip (muted, 12.5 px). Right: state chip with dot (`"attached"` success / `"waiting"` warning), `"pid 4820"` chip (`gGamePid`, `"pid --"` while 0), `"build 44.10"` chip (cached offsets build, `"build --"` when unknown). |
| Body row | `GetContentRegionAvail().y - footer` | Left: **sidebar rail 148 px** (child, `NoScrollbar`), 10 px gap, right: **main column** (rest). |
| Footer | 42 px (hairline on top) | Two rows of 12.5 px Poppins: row 1 = hotkey hints, row 2 = status strip (see 2.5). |

Sidebar (148 px wide, `ChildBg = sidebarBg`, rounding 10, border hairline, padding `(8,10)`):

- Top: nav list of 5 items, 36 px tall, 4 px gap, pill inset 8 px horizontally.
  Item: 16 px geometry icon (section 2.6) in accent/muted 26 px column, label 17 px at
  `pill.x + 38`, height 36. Selected: pill fill accent `0.18`, 3x18 px accent bar at
  `pill.x` inset 9 px top/bottom (radius 2), text `#FFFFFF`, icon accent. Hover: pill fill
  `rgba(255,255,255,0.06)`, label lerps to `#DEDEE2`. Idle: label `#969CCD`.
- Bottom: caption `"PRESET"` (12.5 px, `#969CCD`), then 4 full-width pills 26 px tall
  (gap 4): `Legit`, `Legit+`, `Semi-rage`, `Rage`; active = accent `0.20` fill + accent
  `0.75` hairline + white text + 3 px accent bar; hover = `rgba(255,255,255,0.07)`; when
  `detectPreset() == -1` show a muted `"Custom"` row under them. Click applies the preset,
  saves settings, sets transient status (section 2.8). Presets are now visible on every tab.

Main column:

- Title row 32 px: page title (`Visuals`/`Aimbot`/`Radar`/`Config`/`Info`) in Poppins Medium
  21; search box right-aligned, 200x30 (shrinks to fill when width < 560).
- Content: `BeginChild("page", ImVec2(0, GetContentRegionAvail().y - 6), false, ImGuiWindowFlags_None)`
  with real scrollbar and 6 px grab; cards stacked with 8 px gap. Cards have explicit height
  `cardHeight(rows, hasSubtitle) = 12 + 22 + (hasSubtitle ? 18 : 0) + 6 + rows*30 + (rows-1)*6 + 12`
  (top pad, section header, optional subtitle, gap, rows, bottom pad), `BeginChild(id, ImVec2(0, h), true, NoScrollbar | NoScrollWithMouse)`
  with pushed `ChildBg = cardBg`, `WindowPadding = (14,12)`, `ChildRounding = 10`. Inside,
  each row is `label left / control right` in a 30 px row (control column fixed 176 px,
  right-aligned) using a 2-column table (`SizingStretchProp | NoSavedSettings | NoBordersInBody`,
  col 0 stretch, col 1 fixed 176, `TableNextRow(0, 30)`). No two-column toggle grid in v1.7;
  a 620 px window with a 148 px rail leaves ~430 px of card width, which is a single column.
  (Two columns only become worthwhile at window width >= 760; keep `cardHeight(rows, cols)`
  ready for that.) If the in-tree `Card` class (`ImDrawListSplitter`, see 2.0) is kept, it
  produces the same look without any height formula; `cardHeight` is then only needed for a
  `BeginChild` variant or for a future two-column grid.

### 2.3 Exact palette

Keep kit tokens where they still work; add semantic tokens and opaque muted text (the kit's
`mutedText` at 0.65 alpha lands around 3.5:1 on dark cards, which is too low). Hex is what
the RGBA evaluates to over the window background.

| Token | RGBA (0-255) | Hex / effective | Use |
|---|---|---|---|
| `accent` (kit `mainColor`) | 173,143,233,1 | `#AD8FE9` | selected icon/bar/check, slider grab, focus border, primary button |
| `accentHover` | 191,166,243,1 | `#BFA6F3` | slider grab active, primary button hover |
| `accentPressed` | 142,112,204,1 | `#8E70CC` | primary button pressed |
| `accentSubtle` | 173,143,233,0.18 | tint | active nav pill, selected preset chip, selected table row |
| `accentSoft` | 173,143,233,0.10 | tint | hover on accent-tinted items, chip hover |
| `onAccent` | 16,17,20,1 | `#101114` | text/icon on solid accent (7.2:1; white on accent is only 2.6:1) |
| `windowBg` | 18,18,20,0.94 | `#121214` @94 % | outer window (`WindowBg`) |
| `sidebarBg` | 14,15,17,0.96 | `#0E0F11` | sidebar child |
| `cardBg` | 28,29,34,1 | `#1C1D22` | cards (`ChildBg` pushed inside cards) |
| `inputBg` | 14,15,17,1 | `#0E0F11` | search field, popup bg at 0.98 |
| `controlBg` | 255,255,255,0.06 | `#27282C` over card | `FrameBg`: slider tracks, combo frames, secondary buttons |
| `controlHover` | 255,255,255,0.10 | `#33343A` over card | `FrameBgHovered`, `ButtonHovered` |
| `controlActive` | 173,143,233,0.24 | tint | `FrameBgActive`, `ButtonActive` |
| `text` | 222,222,226,1 | `#DEDEE2` | body text, active labels |
| `textMuted` | 150,162,205,1 | `#969CCD` | captions, idle labels, hints, subtitles (6.5:1 on card) |
| `textDisabled` | 150,162,205,0.45 | tint | `TextDisabled`, disabled controls |
| `hairline` | 255,255,255,0.06 | tint | `Border`, `Separator`, card/control outline, dividers |
| `hairlineStrong` | 255,255,255,0.10 | tint | hover border on controls, separator under header |
| `success` | 120,230,150,1 | `#78E696` | attached dot, world ok dot, offsets fresh, `+` log lines |
| `successSubtle` | 120,230,150,0.14 | tint | success chip bg |
| `warning` | 255,190,80,1 | `#FFBE50` | waiting dot, offsets 3-5 days, key conflict, dry run |
| `warningSubtle` | 255,190,80,0.14 | tint | warning chip bg |
| `danger` | 255,120,110,1 | `#FF786E` | offsets old/unknown, conflict text emphasis, destructive hover |
| `dangerSubtle` | 255,120,110,0.14 | tint | destructive hover bg, error chip bg |
| `gold` | 255,205,70,1 | `#FFCD46` | locked-target ESP/radar markers (already used in `render.cpp`) |
| `popupBg` | 18,19,22,0.98 | `#121316` | combo popup, tooltips (tooltip bg = `#0E0F11`, 0.96) |

Additions to `theme.hpp`: the tokens above, plus `accentHover`, `accentPressed`,
`onAccent`, `sidebarBg`, `cardBg`, `inputBg`, `hairline`, `success/warning/danger` and
their `*Subtle` variants.

### 2.4 Rounding, spacing, typography

`applyStyle()` target:

| Style var | Value | Note |
|---|---|---|
| `WindowRounding` | 20 | keep kit identity |
| `WindowBorderSize` | 0 | |
| `ChildRounding` | 10 | sidebar + cards |
| `ChildBorderSize` | 1 | hairline via `ImGuiCol_Border` |
| `FrameRounding` | 4 | slider track, combo, buttons; chips/toggles use half-height radius |
| `FrameBorderSize` | 1 | one hairline rule (fill + 1 px hairline, never a thicker outline on state) |
| `GrabRounding` | 4 | slider grab, scrollbar thumb (3) |
| `PopupRounding` | 8 | combos, tooltips |
| `PopupBorderSize` | 1 | |
| `ScrollbarSize` | 6 | **fixes the 1 px invisible scrollbar** |
| `ScrollbarRounding` | 3 | |
| `GrabMinSize` | 10 | |
| `WindowPadding` | (14,14) | |
| `FramePadding` | (10,6) | 29 px control height |
| `ItemSpacing` | (8,6) | rows are explicit 30 px + 6 gap in cards |
| `ItemInnerSpacing` | (6,6) | |
| `CellPadding` | (8,6) | table rows |
| `IndentSpacing` | 14 | |
| `SeparatorTextBorderSize` | 1 | hairline |

`ImGuiCol_Border = hairline` (was fully transparent). Keep `WindowBorderSize = 0`.
Key colors: `Text=text`, `TextDisabled=textDisabled`, `WindowBg=windowBg`,
`ChildBg=cardBg` (overridden per sidebar), `PopupBg=popupBg`, `FrameBg=controlBg`,
`FrameBgHovered=controlHover`, `FrameBgActive=controlActive`, `CheckMark=onAccent` on accent
switch, `SliderGrab=accent`, `SliderGrabActive=accentHover`, `Button=controlBg`,
`ButtonHovered=controlHover`, `ButtonActive=controlActive`, `Header=accentSubtle`,
`HeaderHovered=accentSoft`, `HeaderActive=accentSubtle`, `Separator=hairline`,
`ScrollbarBg=(0,0,0,0)`, `ScrollbarGrab=(150,162,205,0.35)`,
`ScrollbarGrabHovered=(173,143,233,0.65)`, `ScrollbarGrabActive=accent`,
`TextSelectedBg=(173,143,233,0.35)`, `NavHighlight=accent`, `TableRowBg=(0,0,0,0)`,
`TableRowBgAlt=(255,255,255,0.02)`, `TableBorderLight=hairline`.

Typography - Poppins only, no new atlas entries required:

- **Heading 21:** `theme::mediumFont` (Poppins Medium 21) for `"nightfall"` in the header
  and the page title (one per screen).
- **Body 17:** default Poppins Regular 17 for nav labels, row labels, control values, card
  section titles, chips at their natural 17 px height if desired.
- **Caption 12.5:** Poppins Regular rendered scaled from the same atlas with
  `draw->AddText(font, 12.5f, pos, col, text)` for header chips, sidebar caption, footer
  hints and status, card subtitles. Slightly soft at 0.74x with Oversample 1, acceptable for
  short captions; if it looks too soft, add a 12.5 px Poppins Regular entry to
  `theme::loadFonts()` (still Poppins 12.5/17/21) - the 17/21 entries stay untouched.
- Row label vertically centered in the 30 px row: `y + (30 - 17) * 0.5` ≈ `y + 6.5`.
- Section header: 3 px x 14 px accent bar (radius 1) + 8 px gap + 17 px title in `text`;
  optional 12.5 px subtitle in `textMuted` under it; 6 px gap before rows.

### 2.5 Components

**Header chips** (`chip(text, tone, dot)`): height 22, padding x 8, rounding 11,
`text 12.5`, bg `toneSubtle` (or `controlBg` for neutral), hairline `tone` at 0.35 alpha,
dot radius 2.5 at x+10 for state chip. Right-aligned in the order state, pid, build, 6 px gaps,
last chip flush right. State dot pulses only while attached (see 2.8).

**Search box:** 200x30, bg `inputBg`, rounding 8, hairline border; magnifier glyph drawn at
x+9 (13 px), text starts x+28; hint `"Search settings..."` (ASCII dots, Latin-1 safe) in
`textMuted`; while focused: border lerps to accent at 0.85 alpha, hairline stays 1 px;
Ctrl+F (or `/`) focuses it via `ImGui::SetKeyboardFocusHere()` on the frame it is pressed;
Esc clears the buffer and drops focus; a clear `x` glyph appears at the right (12x12 hit
area >= 20 px) when non-empty. Typing filters across **all** tabs; non-empty query replaces
the title row's cards with a flat results list: one card per match group showing the row
label, a muted tab chip (`Visuals`, `Aimbot`, ...) and the tooltip one-liner; clicking a
result switches to its tab. No match: centered `textMuted` line `"no matches for \"...\""`.
Matches are case-insensitive substrings over `label + keywords + tab name` (section 2.7).

**Cards / section header:** as in 2.2. Content mapping (current controls only, no invented
features):

| Tab | Cards (rows) |
|---|---|
| Visuals | **Players**: ESP, Boxes, Box style, Skeleton, Names, Distance, Snaplines, Head dot, Badges. **Filters**: Visible only, Team filter, Show bots, Show knocked, Max distance. |
| Aimbot | **Activation**: Aimbot, Aim toggle, Triggerbot, Trigger only while aiming, FOV circle; footer line `Aim key: MOUSE2 · Trigger key: MOUSE5` (muted, 12.5). **Targeting**: FOV px, Smoothing, Trigger radius, Trigger delay, Sticky px, Hitbox, Prediction. **Humanization**: Humanize aim, Jitter px, Curve, Reaction ms, Humanize trigger, Hold ms. |
| Radar | **Radar**: Radar, View cone, Size, Range m; muted note `Rotates with your own yaw, needs only world positions`. |
| Config | **Keys**: 6 keybind rows + inline conflict line + `Reset keys`. **Offsets**: freshness line (from cached mtime/build), `Update offsets`, muted hint `Restart in a match after updating`. **Settings**: `Save settings`, unsaved dot, config path (selectable, muted, truncated middle). |
| Info | **Chain**: world, local pawn, controller, game state. **Runtime**: players, camera, fps, frame ms. **Aim state**: aim target, panic. **About**: nightfall version, config path, `Quit` (danger ghost). |

**Rows:**

- `rowCheckbox`: whole 30 px row is one `InvisibleButton` (click anywhere toggles); label
  body 17 at left, switch right (32x18 track, rounding 9, knob radius 6.5 with 1 px hairline
  and subtle drop shadow); off track `controlBg` + hairline, on track `accent`; knob slides
  left 7 to right `w-7`; hover track `controlHover`/`accentHover`; tooltip on row hover.
- `rowSliderFloat` / `rowSliderInt`: label left; slider fixed 176 px right, 29 px tall,
  `FramePadding (10,6)`; value text right-aligned inside/above; grab 8x18 rounding 4
  (`accent`, hover `accentHover`, grows to 10 px wide while held); hover/active label lerps
  `text -> #FFFFFF`; `"0 means no limit"`-style helper lines are 12.5 px `textMuted` rows,
  not extra widgets.
- `rowCombo`: label left; combo 176x29 right; chevron drawn as two 4 px lines rotated by
  `180° * open` (section 2.8); popup bg `popupBg`, rounding 8, hairline, 4 px vertical pad,
  items 28 px tall, hover `accentSoft`, selected `accentSubtle` + accent check.
- Keybind row: label left; key chip (`keyName`, min 56 px, 24 px tall, rounding 6,
  `controlBg` + hairline; while capturing accent border pulse + text `"press a key..."`),
  `Rebind` button 72x26 right; `Esc` cancels capture (existing `pollKeyCapture` already
  ignores VK_ESCAPE and clears); conflict rows get a 12.5 px `warning` line under the keys
  card (`"key conflict: N shared binding(s)"`), plus the conflicting chip border turns
  `warning`.
- Buttons: primary (`Save settings`, `Update offsets`) = solid accent, `onAccent` text,
  rounding 4, padding (12,6); secondary = `controlBg` + hairline, `text`; ghost/danger
  (`Quit`) = transparent, `danger` text, hover `dangerSubtle`.
- Preset chips in sidebar: 26 px tall, rounding 13, full width 132 px; active as in 2.2.
- Scroll: 6 px thumb; content child gets 14 px gradient edge fades (`AddRectFilledMultiColor`
  from `windowBg` to transparent) when `scrollY > 1` and when `scrollY < maxY - 1`, like
  glass-menu's 18 px fades.

**Footer (42 px, full width under sidebar and main):**

- Top hairline `rgba(255,255,255,0.06)`.
- Row 1 (18 px): hotkey hints, 12.5 px `textMuted`, left-aligned:
  `[INSERT] menu · [DELETE] aimbot · [END] panic · [MOUSE2] aim · [MOUSE5] trigger`,
  built from `keyName()` whenever keys change. At inner width < 560 show only
  `[INSERT] menu · [END] panic`.
- Row 2 (24 px): status dot (r 3) + pure `statusLine(StatusInfo)` composition, 12.5 px:
  `world ok · 12 players · 144 fps · offsets 3d ago · Semi-rage · saved`.
  Dot/offsets colour: `success` attached & offsets <= 2 days, `warning` 3-5 days or waiting
  for world, `danger` older/unknown, `textMuted` when no data. Segment order and priority
  when narrow: world state, fps, offsets, preset, saved/dirty; omit `players` first, then
  preset, then shorten `offsets updated 3 days ago` to `offsets 3d ago`. `dirty` prints
  `unsaved` in `warning` instead of `saved`.
- Transient action feedback uses the same row for 4 s in accent/semantic colour (section 2.8),
  replacing row 2; it never appears as a stray separator/line under the page (current
  `render.cpp:695-698` behaviour goes away).

### 2.6 Geometry-drawn icons (no icon font)

`widgets::drawIcon(ImDrawList*, Icon, ImVec2 center, float size, ImU32 col, float thickness = 1.6f)`
inside a 16x16 box, with `enum class Icon { Visuals, Aimbot, Radar, Config, Info, Search, Chevron, Help, Warning, Check }`:

- `Visuals`: eye = two quadratic arcs meeting at left/right corners + filled 4 px pupil.
- `Aimbot`: crosshair = circle r 5.5 + 4 radial ticks 3.5 px at N/E/S/W + center dot 1.3 px.
- `Radar`: two concentric arcs (r 7 sweep -50°..50° from center, r 4) + diagonal sweep line +
  dot at (2.5, -2.5).
- `Config`: three horizontal slider lines at y -4/0/+4 with knobs at x +2/-3/+1.
- `Info`: circle r 6.5 + `i` (dot + 1.6x5 px stem, drawn as primitives).
- `Search`: circle r 4.5 at (-1.5,-1.5) + handle line to (5,5).
- `Chevron`: two 4 px lines from center forming a v; rotate by `angle` for combos.
- `Help`, `Warning`, `Check`: 14 px circle/triangle with `?`/`!`/tick drawn as primitives.
- Brand logo: glass-menu `DrawLogo` idea - 4-vertex diamond (20 px) accent outline + inner
  diamond fill (8 px), 22 px box at (x+12, header center).

All coordinates rounded with `ImFloor` for crisp 1 px lines; anti-aliased lines are on by
default. No PUA codepoints, no atlas changes.

### 2.7 New helpers and widgets

**Pure header `src/menu_model.hpp`** (no `imgui.h`, no Windows headers; included by
`render.cpp` and `tests.cpp`):

```cpp
namespace menu {
inline constexpr float kRowH = 30.f, kRowGap = 6.f, kCardPadY = 12.f, kHeaderH = 22.f;
inline constexpr float kSidebarW = 148.f, kFooterH = 42.f, kHeaderBarH = 40.f;

struct SettingEntry {
    int tab;                 // 0 Visuals .. 4 Info
    const char* label;       // shown in the row and search results
    const char* keywords;    // extra search terms, ASCII
    const char* tooltip;     // one-liner, Latin-1 safe
};
const std::vector<SettingEntry>& settingsModel();          // single source of truth
std::vector<int> filterSettings(const std::vector<SettingEntry>& model, const char* query);
const char* tabName(int tab);                              // "Visuals", ...
const char* presetChipLabel(int index);                    // "Legit", ...; out of range -> "Custom"
int ageDays(long long mtimeSeconds, long long nowSeconds); // -1 unknown/clock skew
enum class Freshness { Unknown, Fresh, Stale, Old };       // <=2d, 3-5d, >5d
Freshness offsetsFreshness(int days);
const char* offsetsShortText(int days);                    // "offsets 3d ago", "offsets today", "offsets unknown"
const char* keyName(int vk);                               // moved verbatim from render.cpp
inline float approachStep(float cur, float target, float speed, float dt); // cur+(target-cur)*(1-exp(-speed*dt))
float cardHeight(int rows, bool hasSubtitle = false);      // optional: only for a BeginChild card; the in-tree Card uses ImDrawListSplitter instead
struct StatusInfo { bool worldOk; int players; int fps; int offsetsDays; int preset; bool dirty; };
std::string statusLine(const StatusInfo& info, int maxWidthClass = 0); // 0 wide, 1 narrow
} // namespace menu
```

`settingsModel()` covers every control listed in the 2.5 table (currently ~34 entries across
5 tabs), with keywords such as `"fov aim smooth trigger delay"` and one-line tooltips; the
same table drives tooltips, search, and could later drive the hotkey list. `filterSettings`
returns indices in model order; empty/whitespace query returns all indices; matching is
case-insensitive substring over `label`, `keywords`, `tabName(tab)`; `"..."`/leading/trailing
spaces are trimmed. `statusLine` returns Latin-1-only text (below). `approachStep` is the
frame-rate-independent lerp used by all new animations (testable: 60 Hz vs 240 Hz equivalence).

**Drawing helpers in `src/widgets.hpp`** (public ImGui API only, keep existing `tab` /
`tabUnderline` until the old row is removed; they can be deleted in the same commit once the
new menu compiles):

```cpp
inline float approach(float cur, float target, float speed); // wraps approachStep with dt clamp 0.05
inline float& anim(ImGuiID id, float init = 0.f);            // GetStateStorage()->GetFloatRef

// primitives
inline void drawIcon(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 col, float thickness = 1.6f);
inline void drawChevron(ImDrawList* dl, ImVec2 center, float size, float angle, ImU32 col, float thickness = 1.6f);
inline void drawDiamondLogo(ImDrawList* dl, ImVec2 center, float size, ImU32 col);
inline void statusDot(ImDrawList* dl, ImVec2 center, float radius, ImVec4 color, float pulse);
inline void statusChip(ImDrawList* dl, ImVec2 pos, const char* text, ImVec4 tone, bool withDot); // returns width via CalcSize

// layout blocks
inline void sectionHeader(const char* title, const char* subtitle = nullptr);
inline bool cardBegin(const char* id, int rows, bool hasSubtitle = false); // pushes style, BeginChild(h), draws header
inline void cardEnd();
inline bool sidebarItem(Icon icon, const char* label, int index, int* current, float width, float y, float height = 36.f);
inline void sidebarPill(const char* bar, int current, float width);        // sliding pill in ChannelsSplit
inline bool chip(const char* label, bool active, const ImVec2& size = ImVec2(0, 0));
inline bool searchBox(const char* id, char* buf, size_t cap, float width); // InputTextWithHint + magnifier + Esc
inline bool rowCheckbox(const char* label, bool* v, const char* tooltip = nullptr);
inline bool rowSliderFloat(const char* label, float* v, float min, float max, const char* fmt,
                           const char* tooltip = nullptr, float width = 176.f);
inline bool rowSliderInt(const char* label, int* v, int min, int max, const char* fmt,
                         const char* tooltip = nullptr, float width = 176.f);
inline bool rowCombo(const char* label, int* current, const char* const* items, int count,
                     const char* tooltip = nullptr, float width = 176.f);
inline bool rowKeybind(const char* label, int* key, bool capturing, bool conflict,
                       const char* captureText, bool* startCapture, bool* cancelCapture);
inline void hintText(const char* text);                    // 12.5 px muted line
inline void footerStatus(const StatusInfo& info, float width, float transientAlpha, const char* transientText, ImVec4 transientTone);
```

Notes:

- `cardBegin` pushes `ChildRounding=10`, `WindowPadding=(14,12)`, `ChildBg=cardBg`, and
  calls `BeginChild(id, ImVec2(0, cardHeight(rows, hasSubtitle)), true, NoScrollbar | NoScrollWithMouse)`;
  it draws the section header (3 px accent bar + title + optional subtitle). `cardEnd` pops
  the style stack and ends the child.
- `rowCheckbox` uses one full-row `InvisibleButton` + drawlist label/switch; `rowSlider*`
  and `rowCombo` draw the label with the drawlist at left and place the real ImGui widget in
  the right 176 px column via `SetCursorScreenPos`, then restore the cursor to
  `rowStart + (0, rowH + kRowGap)` so rows stay on a fixed 30+6 rhythm. No tables needed
  inside cards; anchors and tooltips stay exact. (Tables remain an option for the search
  results list.)
- `rowCheckbox` returns true when toggled; `rowSlider*`/`rowCombo` return the underlying
  widget's change; callers keep the existing `bool x = gSet.x.load(); if (widget) gSet.x = x;`
  or pass the atomic target through a tiny lambda in `render.cpp`.
- `sidebarItem` records pill rects into a `SidebarState` keyed by `ImGui::GetID("nav")`
  (same pattern as existing `widgets::bars()`); `sidebarPill` draws the gliding accent pill
  with `ChannelsSplit(2)` behind the items, using `Spring`-style approach on the target Y
  (approach speed 16, or critically damped spring: `v += (-k*(x-target) - d*v)*dt`,
  `k=340, d=26` as in glass-menu), fill `accentSubtle`, 3 px accent bar.
- `searchBox` sets `ImGui::SetKeyboardFocusHere()` when Ctrl+F is pressed and renders the
  clear button; returns true while the text changed so the caller re-filters.
- Existing `widgets::tab` / `tabUnderline` stay public-API; the new menu drops the top tab
  row in favour of the sidebar (keep them only if another surface uses them; otherwise
  removing them trims dead code, but that is optional this round).

### 2.8 Animations and interaction details (10)

All new animation uses `approach(cur, target, speed)` (`1 - exp(-speed*dt)`, dt clamped to
0.05, snap when |delta| < 0.002) or a critically damped spring with substeps; never raw
`cur += (target-cur)*k` without a dt clamp. Speeds below are `speed` in 1/s (approach);
time constant is 1/speed.

1. **Sidebar sliding pill.** Target Y is the selected item's pill top; pill Y = critically
   damped spring (k 340, d 26, 4 substeps of dt/4) -> ~0.18 s settle; fill `accentSubtle`,
   3 px accent bar; label shifts 2 px right and icon + label cross-fade from `textMuted` to
   `#FFFFFF` (`approach` speed 14). The page title and content switch immediately.
2. **Nav hover.** Per-item hover `approach(..., 18)` drives pill fill `rgba(255,255,255,0.06)`
   and label colour `textMuted -> #DEDEE2`; a 2 px icon nudge (glass-menu uses
   `3*hov + 2*sel` px shift).
3. **Toggle switch.** On/off `t = approach(t, on ? 1 : 0, 16)` (0.15 s), knob x = `lerp(7, w-7, t)`,
   track colour lerps `controlBg -> accent`, hover lerps track toward `accentHover`/`controlHover`.
   Pressing adds a 1 px inward inset on the knob (scale 0.92) while `IsItemActive()`.
4. **Slider grab.** Hover/active state widens the grab from 8 px to 10 px and lerps colour
   `accent -> accentHover` (speed 18); value text switches to `#FFFFFF` on hover. No grab
   animation while dragging the value itself (it tracks the mouse 1:1).
5. **Combo chevron + popup.** Chevron angle = `lerp(0, PI, approach(angle, open?PI:0, 16))`;
   popup opens over 150 ms from 96 % width/height and closes in 100 ms (facet), or simply
   fade in 120 ms with `GetStyle().Alpha` multiplied; hovered item shows `accentSoft`,
   selected row shows `accentSubtle` + accent `Check` icon.
6. **Search focus and clear.** Border colour = `lerp(hairline, accent@0.85, approach(focus, 0.16))`;
   magnifier icon lerps `textMuted -> accent`; `Ctrl+F` focuses, `Esc` clears + unfocuses in
   one frame; a result-count caption `"3 matches"` (12.5 px muted) fades in over 120 ms.
7. **Chip press / preset apply.** Chip hover lerps bg toward `controlHover` (speed 18);
   pressing scales the label offset 1 px down (no geometry animation). Preset selection
   triggers the sidebar pill slide (1) and sets transient status `"preset: Semi-rage (saved)"`.
8. **Transient status + fade.** Action feedback replaces footer row 2 for 4.0 s with
   `alpha = min(1, remaining/0.4) * min(1, elapsed/0.15)`; tone = accent for saves/presets,
   `success` for updated offsets, `danger` for failures. After expiry the regular
   `statusLine` fades back in. No layout jump because row 2 has fixed height 24.
9. **Status dot pulse.** When attached and world ok, dot alpha = `0.72 + 0.28 * sin(time*3.0)`
   (2.1 s period), radius 3; waiting-for-world shows static `warning` dot, no pulse.
10. **Keybind capture and conflict.** While capturing: key chip border = `lerp(accent,
    accent@0.45, 0.5+0.5*sin(time*8))`, chip text `"press a key..."`, Rebind button becomes
    `Cancel`; Esc cancels (existing `pollKeyCapture` ignores VK_ESCAPE and clears the slot);
    when a key is accepted the chip flashes `accent` for 120 ms; if `keyConflictCount > 0`
    the conflict line fades in 150 ms and conflicting chips keep a `warning` border (no
    shake, no looping attention-seeker).
11. **Page switch micro-fade (optional).** When `page` changes, fade the content child in
    from 0.6 to 1.0 over 120 ms via `FadeVerts` (glass-menu `ui_kit.h`) or simply skip if
    it causes any flicker with the overlay's 60 fps readback.

Respect the user's Windows "Animation effects" preference only if a cheap read is wanted;
otherwise a compile-time `kAnimScale = 1.f` is enough for v1.7.

### 2.9 Strings (Latin-1 safe, U+0020-U+00FF only)

Every new string is ASCII plus `·` (U+00B7). Forbidden glyphs in the current atlas: `…`,
`—`, `•`, arrows, check marks, any emoji. Use `"..."` (three ASCII dots), `"->"` if an
arrow is ever needed, and `"·"` for separators. Full inventory:

- Navigation/headers: `"Visuals"`, `"Aimbot"`, `"Radar"`, `"Config"`, `"Info"`,
  `"nightfall"`, `"v1.7"`, `"MENU"`, `"PRESET"`, `"Custom"`, `"Build 44.10"`/`"build 44.10"`,
  `"pid 4820"`/`"pid --"`, `"attached"`, `"waiting"`.
- Search: `"Search settings..."`, `"no matches for \"%s\""`, `"%d matches"`, `"1 match"`.
- Cards/sections: card titles as listed in 2.5; notes `"0 means no limit"`,
  `"Rotates with your own yaw, needs only world positions"`,
  `"Restart in a match after updating"`, `"Aim moves the mouse (SendInput)."`,
  `"Panic hides the overlay and stops aim. Press it again to restore."`,
  `"ESP and Aimbot toggle keys flip those switches without the menu."`,
  `"Bind them in the Config tab."`, `"Aim key: %s · Trigger key: %s"`.
- Keys: `"press a key..."`, `"esc cancels"`, `"Rebind"`, `"Cancel"`, `"Reset keys"`,
  `"key conflict: %d shared binding(s)"`.
- Footer/status: `"world ok"`, `"waiting for world"`, `"%d players"`, `"%d fps"`,
  `"offsets today"`, `"offsets %dd ago"`, `"offsets unknown"`, `"Legit"`, `"Legit+"`,
  `"Semi-rage"`, `"Rage"`, `"Custom"`, `"saved"`, `"unsaved"`,
  `"[INSERT] menu · [DELETE] aimbot · [END] panic · [MOUSE2] aim · [MOUSE5] trigger"`,
  `"[INSERT] menu · [END] panic"`.
- Actions: `"Save settings"`, `"Update offsets"`, `"Reset keys"`, `"Quit"`,
  `"settings saved"`, `"save failed"`, `"keys reset to defaults"`,
  `"preset: %s (saved)"`, `"offsets updated - restart in a match"`, `"offset update failed"`.
- Tooltips: one line each from `settingsModel()` (ASCII; e.g. `"Skip players whose mesh was
  not rendered recently"`, `"Small dot on each visible player's head"`).

Add a pure test that walks every `SettingEntry` (label, keywords, tooltip), every preset
label, every status text and both hotkey strips and asserts each UTF-8 decoded codepoint is
`>= 0x20 && <= 0xFF` (so `·` U+00B7 passes and `…`/`—`/`•` fail).

### 2.10 Interaction and accessibility rules

- One accent role per screen: selection, primary action, focus. Everything else is neutral.
- Every state is carried by fill + text + a 1 px hairline; never by border width alone
  (facet rule). Focus gets a 2 px accent ring only while keyboard navigation is active
  (`io.NavActive`), since `ImGuiConfigFlags_NavEnableKeyboard` is already on in
  `overlay.hpp:91`.
- Minimum hit target 26 px (chips 22 px visually, expand hit rect by 2 px vertically in
  `InvisibleButton`); sliders 29 px, nav pills 36 px, switches 30 px row.
- Every row has a tooltip; card subtitles only where the card needs a concept note.
- Keyboard: `Ctrl+F` search, `Esc` clears search / cancels key capture, `Tab` cycles focus
  (ImGui nav), `Enter` activates. Window toggle stays `INSERT`; panic stays `END`.
- Contrast targets: text 13:1 on card, muted 6.5:1 on card, accent 7:1 on window bg,
  `onAccent` 7.2:1 on accent, success/warning/danger >= 6:1 on card.
- Layout checks: 500x520 (minimum: sidebar 148, content ~320; search collapses under the
  title; hotkey row shortens), 620x640 (default), 900x700 (wide). Outer window never scrolls;
  only the content child does; footer stays fixed.

---

## 3. spectre-hwid Win32 dialog (`../spectre-hwid/src/gui.cpp`)

Current: plain `CreateWindowExW` dialog (`SpectreGuiWindow`, 552x556, `WS_OVERLAPPED |
WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX`), default `DEFAULT_GUI_FONT`, `COLOR_WINDOW+1`
brush, fixed pixel coordinates in `WM_CREATE` (`gui.cpp:187-218`), `SetProcessDPIAware()`
(line 347), controls created via the `make(...)` lambda (lines 191-196), IDs 101-114,
`runAction` + `WM_COMMAND` dispatch (lines 220-292), testable pure helpers at lines 306-343.

### 3.1 Bug to fix first (real functional bug)

`kIdUpdate = 111` (line 30) and `kIdElevate = 112` (line 31) collide with the inline IDs
`kIdUpdate + 1` (line 210, "Download and update") and `kIdUpdate + 1` in `WM_COMMAND` (line
238), while `kIdElevate` is checked later at line 280:

- Clicking **Run elevated** sends ID 112, caught at line 238 (`id == kIdUpdate + 1`), so it
  runs `update-apply` instead of elevation. Elevation is unreachable from the GUI.
- `updateSummaryAndControls` line 121 `EnableWindow(GetDlgItem(hwnd, kIdElevate), ...)`
  resolves to the first child with ID 112, "Download and update" (created line 210 before
  line 214), so the elevated state toggles the wrong button and "Run elevated" stays enabled.
- `kIdDryRun + 100` (202) at lines 205/233 works only by accident of arithmetic.

Fix: explicit constants `kIdPreview = 115`, `kIdUpdateApply = 116` (keep 101-114 as-is),
replace lines 205, 210, 233, 238; check `HIWORD(wp) == BN_CLICKED` for button IDs so
`WM_COMMAND` cannot fire twice; in `runGui` (line 362) pass `widen(guiTitle()).c_str()`
instead of the hard-coded `L"spectre - HWID spoofer"` so the title matches `guiTitle()`
(tested helper). Also in `updateSummaryAndControls`, when `entry == nullptr` clear the
summary or show `"no profile selected"` instead of leaving stale text.

### 3.2 Small safe visual changes (in order, all inside `gui.cpp` + pure helpers)

1. **Dark title bar.** In `WM_CREATE`: `BOOL dark = TRUE;
   DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));`
   with fallback attribute 19 for older Win10; `#include <dwmapi.h>` and
   `#pragma comment(lib, "dwmapi.lib")` so `build.bat` / `tests.bat` need no link changes.
2. **Fonts and DPI.** Replace `DEFAULT_GUI_FONT` with two `CreateFontW` handles created in
   `WM_CREATE` (stored in `GuiState`, deleted in `WM_DESTROY`):
   `-MulDiv(9, dpi, 72)` Segoe UI body and `-MulDiv(13, dpi, 72)` Segoe UI Semibold title,
   where `dpi = GetDpiForWindow(hwnd)` and `S(px) = MulDiv(px, dpi, 96)`.
   Use `MulDiv` for every coordinate so the layout follows the monitor DPI.
3. **Palette + brushes.** Same palette as nightfall: window `#121214`, surface `#1C1D22`,
   sidebar/input `#0E0F11`, hairline `#2A2C33`, text `#DEDEE2`, muted `#969CCD`, accent
   `#AD8FE9`, accentHover `#BFA6F3`, success `#78E696`, warning `#FFBE50`, danger `#FF786E`.
   Create solid brushes once in `WM_CREATE` (or as function-local statics), set the class
   `hbrBackground` to the window brush (created before `RegisterClassW`, deleted after the
   message loop), and handle `WM_ERASEBKGND` by filling with the window brush.
4. **`WM_CTLCOLOR*` handler.** Return the right brush and set text colours:
   `WM_CTLCOLORSTATIC` -> transparent bg, `text` for the title, `textMuted` for labels and
   summary, `success`/`danger` for the admin state, and `controlBg`-equivalent for chips;
   use `GetDlgCtrlID((HWND)lp)` to pick. `WM_CTLCOLOREDIT` -> log/input bg `#0E0F11`,
   text `#DEDEE2`. `WM_CTLCOLORLISTBOX` -> combo dropdown bg `#1C1D22`, text `#DEDEE2`.
   `WM_CTLCOLORBTN` -> surface brush.
5. **Owner-draw buttons (`WM_DRAWITEM`).** Create action buttons with `BS_OWNERDRAW` and
   give each a role through a small static table keyed by ID: primary ("Spoof now",
   "Download and update") = accent fill, `onAccent` dark text; secondary = `#1C1D22` fill +
   hairline border; danger ("Clean traces") = transparent + `danger` text, hover
   `dangerSubtle`; ghost ("Close") = transparent, muted text. In `WM_DRAWITEM`: rounded rect
   (GDI `RoundRect`, radius 6*S), hairline border, `DrawTextW` centered, dim when
   `ODS_DISABLED`, pressed when `ODS_SELECTED`, 2 px accent focus rect when `ODS_FOCUS`.
   Hover: `WindowFromPoint(cursor)` == `item->hwndItem` (no subclassing needed).
6. **Owner-draw checkbox.** Make the dry-run checkbox `BS_OWNERDRAW`: draw an 18x18 box
   (rounding 4, `controlBg` + hairline; accent fill when checked), a 2 px white/`onAccent`
   check polyline, and the label text at right; `ODS_SELECTED` shows checked state.
7. **Dark combo.** Switch the profile combo to `CBS_OWNERDRAWFIXED | CBS_DROPDOWNLIST` and
   handle `WM_DRAWITEM`/`WM_MEASUREITEM`: item height 26*S, selected item `accentSubtle` +
   accent text, normal items `#DEDEE2`, disabled items `#969CCD`; `WM_CTLCOLORLISTBOX` dark
   list background. Keep `CB_ADDSTRING`/`CB_GETCURSEL` logic untouched.
8. **Log box.** Stage 1 (low risk): keep the plain `EDIT`, let `WM_CTLCOLOREDIT` paint
   `#0E0F11` bg and `#DEDEE2` text, and `EM_SETMARGINS` to 8*S. Stage 2 (only if time):
   `LoadLibraryW(L"Msftedit.dll")` before creating the control and use `MSFTEDIT_CLASS`
   (RichEdit 4.1): `EM_SETBKGNDCOLOR` with `#0E0F11`, `EM_SETCHARFORMAT` default font
   Segoe UI 9 pt / `#DEDEE2`; in `appendLog` select the end, set `CHARFORMAT2W` colour by
   tone, `EM_REPLACESEL`, restore. Tone via pure `guiLogTone(line)`:
   `[!]`/`  !` -> Danger, `[dry run]`/`[update]` prefix -> Warning/Accent, `[i]`/`  .` ->
   Muted, `  +` -> Success, default Text.
9. **Layout on an 8 px grid + `WM_SIZE`.** Replace fixed coordinates with `layout(hwnd, state, w, h, S)`:
   16 px margin, title at top (title 24, chips right), profile row 32, dry-run row 28,
   summary card 48, action button rows 32+8, log fills remaining height (`h - y - 16`),
   log buttons above it. Call from `WM_CREATE` and `WM_SIZE`; add `WM_GETMINMAXINFO` min
   560x600 (scaled); optional `WM_DPICHANGED` re-runs layout with the suggested rect and
   recreates fonts. Initial window size `S(560) x S(600)`.
10. **Status chips.** Replace the two plain static texts with owner-draw `SS_OWNERDRAW`
    statics (handled in `WM_DRAWITEM`) or keep `STATIC` text but prefix a coloured dot via
    `WM_CTLCOLORSTATIC`: `elevated` -> success/danger dot, `backup` -> success/muted dot.
    Keep the strings produced by existing pure helpers (`guiSummaryText`, `guiBackupState`)
    so tests stay valid.
11. **No embedding ImGui in spectre this round.** Embedding the vendored ImGui + D3D11 in a
    separate swapchain would unify the look but adds `imgui_lib`, `d3d11`, `dxgi` to
    `build.bat` and `tests.bat` (which compiles `gui.cpp`), a second render loop, and
    input/capture handling. It is a separate project, not a "small safe change".

Pure helpers to add for tests (declared in `gui.hpp`, defined in `gui.cpp`):
`int guiLogTone(const std::string& line)` -> enum/int, `std::vector<int> guiControlIds()`
for a duplicate-ID assertion, `struct GuiChip { const char* text; int tone; };
std::vector<GuiChip> guiStatusChips(bool admin, bool backupExists)`.

---

## 4. Prioritized implementation order (one round, tests for pure logic only)

Nightfall first (the primary surface), spectre-hwid second (separate repo, independent
build). The working tree already contains a first pass of the shell and widget set (2.0),
so the remaining nightfall work is hardening and completion rather than a rewrite. Keep new
code header-only (`menu_model.hpp`, `widgets.hpp`, `theme.hpp`) so no build script edits are
needed; `render.cpp` is at ~905 lines, which is still workable, but if it passes ~1100 move
`drawMenu` into `src/menu.cpp` and update `build.bat` + `CMakeLists.txt` together.

| Step | Work | Files | Test gate |
|---|---|---|---|
| 1 | Pure model + tests first: new `src/menu_model.hpp` (no ImGui, no Windows headers) with `SettingEntry`/`settingsModel()` (every control currently in `drawMenu`, ~34 rows, label + keywords + one-line tooltip), `filterSettings`, `containsIgnoreCase`, `tabName`, `presetChipLabel`, `keyName` (moved from `render.cpp`), `ageDays`/`offsetsFreshness`/`offsetsShortText`, `approachStep`, `StatusInfo`/`statusLine`. Add `testMenuModel()` to `tests.cpp` (empty/whitespace query, case-insensitive label/keyword/tab hits, trim, no match, order; key names for mouse/F/letters/VK fallback; preset labels incl. out-of-range; freshness 0/2/3/5/6 days + unknown; statusLine wide/narrow/dirty; approach 60 Hz vs 240 Hz within 1e-3; Latin-1 codepoint scan over every model string, preset label, status text and both hotkey strips). Run `tests.bat`. | `src/menu_model.hpp`, `tests.cpp` | `tests.bat` exits 0, new CHECKs pass |
| 2 | Finish the shell against 2.0: drop `NoResize` + add size constraints `(500,520,FLT_MAX,FLT_MAX)`; left-button-only drag; move preset pills into the sidebar bottom (always visible), keep the ACTIVE list only if it fits; swap `AlwaysVerticalScrollbar` for normal scrolling; shrink the 208 px search below ~640 px window width; fix icon hover/active ids (`GetID("act")`/`GetID("hov")` are currently shared by all five nav items - push `act`/`hov` inside `PushID(i)`); guard `Card::~Card` row-advance; keep the live palette values (or switch fully to 2.3, not a mix) and remove any unused `theme::tab`/`tabUnderline`/old top-tab code in `widgets.hpp`. | `src/render.cpp`, `src/widgets.hpp`, `src/theme.hpp` | `build.bat` exits 0; manual smoke: open menu, click every tab/control, resize |
| 3 | Search completion + footer: result count and `no matches for "..."` empty state, Esc clears (only when search is focused or non-empty), Ctrl+F focuses the field via `SetKeyboardFocusHere`, header chips trimmed to state/pid/build, footer = hint row (`[INSERT] menu · [DELETE] aimbot · [END] panic · [MOUSE2] aim · [MOUSE5] trigger`, shortened below 560 px) + `statusLine` row (world/players/fps/offsets/preset/saved) with semantic dot; transient status replaces the status row for 4 s with fade; hoist the cached offsets mtime/build (1 s cache) out of the Config page so the footer can read it too; `gGamePid` chip (`pid --` while 0). | `src/render.cpp`, `src/widgets.hpp`, `src/menu_model.hpp` | `tests.bat`; manual smoke: type search on every tab, Ctrl+F, Esc, trigger a save/update/preset and watch the 4 s message |
| 4 | Motion/polish pass: sliding pill in the sidebar (ChannelsSplit behind items, spring k 340 d 26 or `approach` speed 16), hover lerps, toggle/slider/chevron/search-focus/status-pulse/capture animations per 2.8 (never raw unclamped lerp), scroll edge fades, 2 px focus ring only when `io.NavActive`, Latin-1 audit of every new literal. | `src/widgets.hpp`, `src/render.cpp` | `tests.bat`; manual resize/DPI check at 500x520, 780x680, 900x700 |
| 5 | spectre-hwid bug fix + pure helpers: explicit IDs `kIdPreview = 115`, `kIdUpdateApply = 116` (drop `+100`/`+1` arithmetic), `BN_CLICKED` guards, `guiTitle()` used by `runGui`, clear/placeholder summary when no profile is selected; add `guiLogTone(line)`, `guiControlIds()` (uniqueness test), `guiStatusChips(admin, backupExists)`; extend `tests.cpp`. Run `tests.bat`. | `spectre-hwid/src/gui.cpp`, `gui.hpp`, `tests.cpp` | `spectre-hwid/tests.bat` exits 0 |
| 6 | spectre-hwid dark theme: DWM dark title bar (attr 20, fallback 19), Segoe UI `CreateFontW` scaled by `GetDpiForWindow` + `MulDiv` layout, brushes + `WM_ERASEBKGND` + `WM_CTLCOLORSTATIC/EDIT/LISTBOX/BTN`, owner-draw buttons (`BS_OWNERDRAW` + `WM_DRAWITEM` roles primary/secondary/danger/ghost), owner-draw dry-run checkbox, `CBS_OWNERDRAWFIXED` profile combo, dark log (`WM_CTLCOLOREDIT` first; RichEdit `Msftedit.dll` + `EM_SETCHARFORMAT` only if time), 8 px grid layout in `layout(hwnd, state, w, h, S)` called from `WM_CREATE`/`WM_SIZE`, `WM_GETMINMAXINFO` min 560x600. | `spectre-hwid/src/gui.cpp` | `spectre-hwid/build.bat`, `tests.bat`; manual smoke: spoof dry run, clean, restore, update check, copy/save log, close, Run elevated |
| 7 | Optional stretch (skip if the round is tight): RichEdit coloured log lines in spectre, two-column card grid in nightfall when window width >= 900, cross-tab search results list, page fade. | respective files | tests + smoke |

Guardrails for the round:

- No new dependencies, no `imgui_internal.h`, no docking/viewports, no icon-font PUA
  codepoints, no non-Latin-1 strings.
- Do not change `gSet` defaults, preset membership (`detectPreset` fields), `offsets.json`
  format, key names or `pollKeyCapture` behaviour; the menu only moves where controls live.
- Tests only cover pure logic (no game process, no overlay): `filterSettings`,
  `containsIgnoreCase`, `keyName`, `presetChipLabel`, freshness, `statusLine`,
  `approachStep`, Latin-1 scan; spectre: ID uniqueness, `guiLogTone`, `guiStatusChips`, plus
  the existing `guiSummaryText`, `guiProfileLines`, `guiBackupState`, `guiTitle` tests.
  ImGui-dependent widget code is validated by `build.bat` + manual smoke, not by tests.
- If the round is tight, ship steps 1, 2, 3, 5; motion polish (4) and spectre theming (6)
  are independent and safe to defer.

---

## 5. Most impactful recommendations (summary)

1. **Keep the LianFlow identity with the shell already in progress:** header (diamond logo,
   `nightfall`, `v1.7`, state/pid/build chips), sidebar rail with geometry-drawn icons, nav
   pills with accent bar, and presets always visible (move the Aimbot-only preset card to
   the sidebar or header). No top tab row, no fixed 455 px child, no fixed-size window
   (`NoResize` currently blocks resizing; the shell already reads `winSize`).
2. **Fix the scroll and card details:** `ScrollbarSize = 6` is in place; drop
   `AlwaysVerticalScrollbar` so the 6 px thumb appears only when needed. `widgets::Card`
   (`ImDrawListSplitter`) is the right approach for this 1.90 WIP ImGui (no
   `ImGuiChildFlags_AutoResizeY`); add the 3 px accent bar + hairline it already draws and
   keep row heights on a fixed 30+6 rhythm with label left / control right.
3. **Make the footer answer the real questions:** hint row
   `[INSERT] menu · [DELETE] aimbot · [END] panic · [MOUSE2] aim · [MOUSE5] trigger` and
   status row `world ok · 12 players · 144 fps · offsets 3d ago · Semi-rage · saved` with
   semantic dots (success `#6EDEA2`/`#78E696`, warning `#FFC660`/`#FFBE50`, danger
   `#FF7070`/`#FF786E`) and a 4 s fading transient message; move FPS/offsets out of the
   header so each fact appears once.
4. **Search + one pure settings table:** `src/menu_model.hpp` (no ImGui) with
   `settingsModel()`, `filterSettings`, `containsIgnoreCase`, `statusLine`, `keyName`,
   `presetChipLabel`, freshness helpers - testable via `tests.bat`. Add result count,
   `no matches for "..."`, Esc clears, Ctrl+F focuses; the same table feeds tooltips.
5. **Contrast/accessibility fixes with exact values:** opaque muted text (live tree already
   uses `150,154,172` @1.0 - keep 1.0 alpha, never the old 0.65), `onAccent #101114` for
   text on solid accent (7.2:1 vs 2.6:1 for white), 1 px hairline surfaces that never
   thicken on state, one accent role (selection/primary/focus), 2 px focus ring only under
   keyboard navigation, contrast >= 4.5:1 for body/muted text on cards.
6. **Ten short, state-marking animations** (`approach` = `1-exp(-speed*dt)` - the existing
   `widgets::animate` is a per-frame lerp and should use this so it is frame-rate
   independent; speed 14-18; spring k 340 d 26 for the sliding pill; toggle 150 ms, chevron
   150 ms, search focus 160 ms, status pulse 2.1 s, capture pulse, 4 s toast). No looping
   decoration; all dt-clamped.
7. **Keep strings Latin-1 safe by test:** inventory is ASCII + `·` (U+00B7); add a unit
   test that decodes every model/status/preset/hotkey string and fails on any codepoint
   outside U+0020-U+00FF. (The live footer already uses `\u00b7` correctly.)
8. **spectre-hwid first fix is a real bug:** `kIdUpdate + 1` (112) collides with
   `kIdElevate` (112), so "Run elevated" runs `update-apply` and the enable logic targets
   "Download and update". Then dark DWM title bar, Segoe UI DPI-scaled fonts, brush/
   `WM_CTLCOLOR*` dark theme, owner-draw buttons/checkbox/chips, 8 px grid + `WM_SIZE`
   layout, and log colouring (plain EDIT first, RichEdit optional) - all within `gui.cpp`
   plus pure helpers for tests.
9. **One-round order:** pure model + tests -> shell hardening (resize, presets, search,
   scrollbar, nav IDs, footer) -> search/footer completion -> polish -> spectre bug
   fix/helpers -> spectre dark theme. Ship steps 1-3 + 5 even if polish slips; do not start
   ImGui embedding in spectre this round.
