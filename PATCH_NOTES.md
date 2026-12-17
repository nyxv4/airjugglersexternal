# NYX External — Patch Notes

## Unreleased interface changes

- The menu shows a summary of recent interface changes on first open. Select **Got it** to dismiss it or **Config > View changelog** to reopen it.
- Under **Config > Binds**, turn off **Lock position**, drag the Keybinds header, then click **Lock**. Use **Show active binds only** to hide idle rows. **Reset panel position** returns the panel to the upper left.
- **Config > Menu** has independent fade and particle options. Turning off **Animations** disables both effects.
- **Config > Appearance > Interface colors** changes seven colors independently. Reset one color or all seven to follow the selected theme. Matcha and Matcha V2 now survive a config reload.
- Choose **Save config** to keep changes. Changelog dismissal is independent of profiles.

Run `tools\test_ui.cmd` from an x64 Visual Studio developer command prompt to exercise the UI and profile logic in isolation.

## v58 — Fix: exe wouldn't open (update loop + menu gate)

- **Updater loop:** `NYX_VERSION` in settings.h was never bumped past 56, so
  remote VERSION=57 always looked "newer" — every launch downloaded the same
  exe, swapped it, relaunched, and re-updated forever. Overlay never started.
  Now 58.
- **Menu gate:** Right Shift/INSERT only worked while Roblox was focused —
  with no game running the menu could never open. Now toggles anywhere when
  not attached; focus gate applies only in-game.

## v57 — CatVape + MINEXE feature parity pack
- **Killaura (CatVape algorithm + MINEXE options):** swing-range detection → nearest-first sort → max-angle facing cone → wall check → max-targets cap; CPS two-slider (min/max); new options — target mode (Distance/Health), air hit chance, swing mode (Normal/Swing only/No swing), require left mouse, face target, limit to items (sword-only), target NPCs.
- **CV movement suite:** Velocity (H%/V%/chance/targeting), Speed (CFrame move, damage boost, wall check, auto/always jump), Fly (oscillating-mass trick + TP-down + wall check + vertical), High Jump (Velocity/CFrame/Instant + auto-disable), Long Jump (Velocity/CFrame + auto-disable), AutoClicker (LMB CPS + RMB block-placing CPS), anti-void Velocity rescue mode.
- **Hitbox:** CatVape welded-box `(3+E/5, 6+E/5, 3+E/5)` expand formula; MINEXE per-axis X/Y/Z sizes (native 2×2×1 — dragging any axis off native switches to direct sizes).
- **ESP additions:** Bed ESP (Blanket-child detection, green = yours), chest/storage ESP, generator tier labels (GEN T#), item-drop stack counts, health HUD (`hp ❤`), new object ESP icons (satellite, wren coin, chicken egg, ore nodes by type, resource drill).
- **Intel (MINEXE-style):** bed defense block icons + DEF count above each bed, pearl alert above telepearl holders, status-affect tags above boxes, recall spy (`RECALLING n.ns`), inventory-lite (armor + held tool beside box), counter panel (orbs/bees/stars/metals/gens/beds), bed alarm toast when an enemy nears your bed (your bed = nearest to your respawn), cycler notifier (toast before gen drops, attribute-driven when present).
- **Blatant (MINEXE-style):** fling (spin your root into nearest enemy at set rad/s), freecam (WASD+Space/Ctrl, Shift = slower, character frozen), headless (shrink own head), auto-collect (presses E near metals/bees/stars), spectate (camera parks behind selected player).
- **World visuals:** no fog, brightness, exposure (Lighting writes; originals captured once and restored).
- **Overlay/app:** info bar (FPS + session + Roblox name while menu open), hide console, overlay FPS cap while menu closed, menu-at-refresh-rate mode; streamproof was already supported.
- **UI:** new "Minexe" sidebar tab (Blatant / World / Overlay sections); new "Matcha" theme (cream + matcha green); CatVape options merged into existing tabs.
- Note: MINEXE's Hybrid-only features (native SwordHit firing, constant patching for break/place range & no-slowdown) need an injected payload — architecture is mapped for a future injector subsystem.

## v56 — Valex feature pack (9 → 10 tabs, ~120 documented settings)
- New tabs: **Exploits** (kill-all TP loop, unfair, mass TP, CTRL+click TP, high-TP loop, noclip, infinite jump, float, anti-fling, cframe speed, auto strafe, hip height, anti-aim), **Crosshair** (type/size/gap/rotation/outline/shadow/gradient/pulsate/spin/rainbow), **Players** (per-player TP / spectate / orbit / hump / head-top + whitelist/blacklist marks), **Game** (coords HUD, custom FOV, VSync, watermark color, place-id detection + per-place auto-load + favorites, anti-cheat heuristic scan, instance explorer with teleport, kill Roblox).
- Aimbot: sticky aim, aim-part select (head/upper torso/root/closest), min-distance + invisible + forcefield filters, shake amplitude, sine/arc paths, curve easing, stabilization + speed-stab + DPI-restrictor caps, drop compensation, camera-method fallback warning.
- Killaura: invisible/forcefield/whitelist filters + aim-part select.
- Visuals: 3D box method, custom box/team/enemy colors, team tag (above name / below box), tool ESP, head/chest 3D shapes, beacons, velocity lines, trails, look lines, direction arrows, ping waves, offscreen arrows, radar, local-player circle + highlight, dick ESP.
- Spin axis select (X/Y/Z), exploit keybinds (noclip/inf-jump/float/high-TP/mass-TP), named-config auto-load at boot, per-place config auto-load, notifications feed.
- Camera aim method notes: `Camera.Rotation`/`Position` and `Humanoid.HipHeight` offsets are unavailable in current dumps — camera-write aiming falls back to mouse deltas (warned once), hip-height stays guarded.

## v53 — Clean rebuild (overlay rewritten, root-cause fixes)
- Rebuilt `src/render/overlay.cpp` from scratch in sections (input → player cache → bedwars gate → occluders → ESP → aimbot/killaura → hitbox → hitfix → movement → HUD → menu → host). Removed the stale `NYX_FEATURES.cpp` reference, probe/test scratch files, the reach feature, and 50 old release zips.
- HUD: new master **"Show HUD on screen"** switch (Config tab, top section) that hides everything drawn over the game — watermark, keybind list, FOV circle, debug ray. Watermark/keybind list keep their own toggles underneath.
- Fix (cropped letters): every row height, label column, title-bar line and footer block is now sized from the live font metrics instead of fixed pixels (24px toggle rows and a fixed 132px label column clipped glyphs at UI scale > 1). Labels ellipsize instead of running under switches/sliders; the menu window is clamped to the screen.
- Fix (hitbox expander never wrote): the part map was keyed by primitive pointer but ownership-checked as if it were a part address, so entries were erased before any write. Now keyed by part, with the primitive stored inside.
- Fix (kit ESP / TeamID dead): the replicated-attributes component id moved from 11 to 9 on current clients — GetAttributes now auto-detects it (cached-id fast path + full scan) instead of hardcoding one id. Verified live: `TeamID`, `Level`, `DisplayELO` read correctly.
- Fix (combat features silently gated off): the Bedwars gate trusted a raw PlaceId read. It now accepts the Bedwars GameIds (incl. ranked lobby), treats a zero read as unknown (allow), and falls back to content detection (kit attributes / DisplayELO / map objects).
- Fix: ModelInstance/Team offset detection results are cached properly instead of rescanning every 1.5 s; primitive-offset statics refresh if offsets loaded late.
- Killaura: external-realistic implementation — snaps crosshair to the best target in range/FOV and SendInput-clicks at the set CPS only once the crosshair is on target; never swings while a bow is drawn. Default range 15 studs (Bedwars sword reach ≈14.4).
- Kit ESP: labels/colours from `PlayingAsKit(s)` attributes (deduped kit table), with `[UNKNOWN]` shown when no attribute source is readable.
- Verified live against `RobloxPlayerBeta.exe` (version-70bb79661b974de9): attach/resolve/attributes/ESP collection and the menu at UI scale 1.3 all confirmed via `nyx_debug.log` + screenshot.

## v50 — Sidebar UI rebuild + offsets resilience (nothing-worked fixes)
- UI: sidebar layout (Aimbot / Visuals / Hitbox / Movement / Keybinds / Config) replacing top tabs; menu now scrolls instead of clipping controls off-window
- UI: feature search in the sidebar filters every control by name/section
- UI: real Segoe UI 15px font (was blurry 13px bitmap scaled up), bold headers
- UI: ESP preview dummy target in Visuals tab (box/name/kit/health/chams/skeleton/snaplines/hitbox react to toggles live)
- UI: label-left/right-aligned widgets everywhere (toggles, sliders with right-aligned values, combos, key rows); dependent sliders grey out instead of hiding
- UI: watermark pill (top-right) + active keybind list (top-left) replacing the old status strip; both toggleable in Config
- UI: theme swatch grid, custom-accent override is now opt-in (themes recolor the accent again), accent edits apply instantly (HSV-derived hover/active shades)
- UI: config slots list (load/delete saved configs in place), save/load status feedback, sanitized config names, two-click Reset/Destroy with confirmation, settings autosave on rebind/menu-close
- Fix: config Load of a missing file no longer wipes current settings to defaults; Save reports failure
- Fix: offsets fetch is multi-source (theo -> rbxoffsets latest -> theo archive by version) with a disk cache of the last-good dump and essential-field validation, so a single dead/slow dumper host no longer leaves the external dead
- Fix: WorldToScreen finds the Roblox window by PID (window title is the experience name, not "Roblox")
- Fix: DataModel resolve falls back to the FakeDataModel global pointer chain
- Fix: string reads are single bounded RPMs instead of one syscall per character
- Fix: synced config clamps with UI slider ranges (values no longer silently rewritten on load)

## v49 — Full UI overhaul (palette theme system)
- Feat: 8-theme system (Midnight, Incognito, Neon, Light, Vape, Nyx, Cherry, Ocean)
- Feat: NyxToggle — animated capsule toggle replacing all checkboxes
- Feat: NyxSlider — thin accent slider replacing all SliderFloat/SliderInt calls
- Feat: NyxSection — section headers with separator lines
- Feat: NyxKeyPicker — click-to-bind key picker for aimbot/hitbox/menu keys
- Feat: NyxButton — full-width styled button for config tab
- Feat: Status strip — always-visible top-right HUD showing attach/aim/hitbox/hitfix state
- Feat: FOV circle — optional accent-colored circle drawn at crosshair
- Feat: Custom accent color picker in CONFIG tab with per-theme reset
- Feat: Opacity and scale sliders in CONFIG tab

## v48 — Aimassist / Shake / Hitbox / Hitfix fixes + IncognitoX UI
- Fix: aimassist smoothing is now frame-rate independent (dt-based lerp)
- Fix: shake now applies oscillator offset to aim point, not to mouse delta
- Fix: hitbox expander no longer compounds on rescan; orig size locked on first capture
- Fix: hitfix rising-edge click detection, full CFrame freeze (pos+rot), offset validation with log
- Feat: incognito theme (uiTheme=6) with new menu layout and status strip

## v10 — UI Themes
- 4 switchable menu themes: Midnight, Incognito, Neon, Light
- Live accent color picker (tints sliders, tabs, buttons, checkmarks)
- Theme + accent persist in `config/nyx.cfg`

## v9 — Streamproof hardening
- Streamproof toggle verified: affinity result logged to `nyx_debug.log`
- `WDA_EXCLUDEFROMCAPTURE` re-applied every 2s so capture setups can't reset it
- Misc tab checkbox turns it on/off

## v8 — Activation modes + Kit ESP
- Aim Assist / Triggerbot / Hitbox each get an **Activation** mode:
  `Hold key` / `Toggle key` / `Always on`
- Hitbox defaults to Always on (script-style, no key hold needed)
- **Kit ESP**: scans player/backpack/character names, draws `[KIT]` above heads
  - BedWars kits: Void Knight, Block Kicker, Elk Master, Summoner, Paladin,
    Davey, Airbender, Hatter, Mage, Archer, Assassin, Emerald, Fireball,
    Pyromancer, Frosty, Gravity, Healer, Invis, Knight, Lucky, Mason,
    Shepard, Smelly, Soapy, Spider, TNT, Warrior, Wizard
  - Singles: Metal, Elder, Iron, Steel, Bronze, Copper, Silver, Gold,
    Diamond, Ruby, Sapphire, Topaz, Amethyst, Quartz, Jade, Onyx, Pearl,
    Opal, Netherite
- Hitbox memory writes logged for diagnosis

## v7 — Lag fix
- Player part addresses (Head/HRP/Humanoid) cached, refreshed ~2hz or on respawn
- View matrix cached 8ms instead of re-read per projection
- Health read directly from cached humanoid (~10x fewer memory reads)
- Local player position/humanoid cached
- Render loop capped ~120fps (was uncapped, pinning a core)

## v6 — Aim Assist options
- Enable smoothing + smoothing style (None / Linear)
- Enable shake + shake px slider
- Enable prediction + prediction ms (velocity-based target leading)
- Checks: Team, Knock, Health, Range

## v5 — Live fixes
- Offsets URL fixed (imtheo.lol → offsets.imtheo.lol)
- Player name reading fixed via NameContainer
- Transparency offset corrected to BasePart
- `nyx_debug.log` diagnostics added

## v4 — Destroy/Unload
- DESTROY / UNLOAD button in Misc tab: restores hitboxes, detaches, exits clean

## v3 — Aim Assist rename + tuning
- AIMBOT → Aim Assist, FOV → ANGLE
- Smoothness slider 1–10, range capped at 30 studs

## v2 — Menu & performance
- Menu key default Right Shift, starts closed
- Keybinds rebindable in Misc tab
- Menu/features only work while Roblox is focused
- ESP pauses when Roblox unfocused; child enumeration throttled

## v1 — C++ rewrite
- Full native rewrite (C++ / DX11 / ImGui), ~275KB exe, no .NET required
- Auto-attach to Roblox, live offset fetch
- ESP: box, name, distance, health, snaplines, team check
- Triggerbot, hitbox expander (14.4 stud cap support)
- Streamproof overlay, `INSERT` menu / `END` quit
