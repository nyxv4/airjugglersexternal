# NYX External — Patch Notes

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
