# NYX External

Native C++ Roblox external — separate process, no injection. Reads/writes
`RobloxPlayerBeta.exe` memory via `ReadProcessMemory`/`WriteProcessMemory`,
renders ESP and the menu through a transparent topmost DirectX11 + ImGui
overlay, and simulates input with `SendInput`.

## Repo layout

```
├── CMakeLists.txt          build definition
├── include/                public headers (memory, sdk, offsets, overlay, settings)
├── src/
│   ├── main.cpp            entry point
│   ├── core/               memory.cpp (RPM/WPM), http.cpp (WinINet)
│   ├── game/               offsets.cpp (runtime offset fetch), sdk.cpp (datamodel traversal)
│   ├── render/             overlay.cpp (DX11 window + ImGui + ESP + features)
│   └── menu/               settings.cpp (config load/save)
├── ext/imgui/              Dear ImGui (v1.91.9b) + win32/dx11 backends
├── assets/                 images/logo
└── config/nyx.cfg          generated settings file
```

## How externals like this are built (GitHub workflow)

GitHub only hosts source — it doesn't compile anything by itself. The usual
flow:

1. Create a repo, clone it locally.
2. Write C++ sources (`src/`), headers (`include/`), vendored deps (`ext/`).
3. Build locally with MSVC/CMake or Visual Studio — GitHub never runs the
   compiler for you (GitHub Actions *can* automate builds, but that's optional).
4. Commit changes, push to `main`, tag releases, upload compiled `.zip`/`.exe`
   artifacts under `releases/` for download.

## Building

Requirements: Windows 10/11 x64, Visual Studio 2022+ (or Build Tools) with
the C++ workload, CMake.

```bat
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

Output: `build/Release/NyxExternal.exe`

Or open the folder in Visual Studio and build `Release|x64`.

## Usage

1. Run `NyxExternal.exe` **as administrator** (memory access requires it).
2. It auto-attaches to `RobloxPlayerBeta.exe` once you join a game.
3. `INSERT` toggles the menu. `END` closes the app.
4. Config is saved to `config/nyx.cfg` on exit.

## Features (v53)

- **On-screen HUD master toggle** (Config → ON-SCREEN HUD): hides/shows the
  watermark pill, keybind list, FOV circle and debug ray drawn over the game;
  watermark/keybind list also have individual toggles
- Cleaned-up menu: font-relative row heights (no more cropped/clipped text at
  any UI scale), screen-clamped window, ellipsized labels

- Sidebar menu (Aimbot / Visuals / Hitbox / Movement / Keybinds / Config)
  with feature search, live ESP preview, theme swatches, config slots
- ESP: box, name + kit, distance, health bar, snaplines, team check,
  visibility rays, chams, skeleton, hitbox bounds, object/item-drop ESP
- Aimbot: hold/toggle/always activation, FOV + draw circle, X/Y smoothing,
  humanized shake/prediction, team/knock/health/range/wall filters,
  priority modes, trigger assist
- Hitbox expander (hold/toggle/always, stud cap - `hitbox_max=14.4` default
  is Bedwars-safe), hit-fix swing plant, reach lunge
- Movement: walkspeed, jump power, fly, spin, anti-void, anti-AFK
- HUD: watermark pill + active keybind list (toggleable in Config)
- Streamproof overlay (`WDA_EXCLUDEFROMCAPTURE`)
- Runtime offsets, multi-source with disk cache: theo (`imtheo.lol`) ->
  rbxoffsets latest dump -> theo archive; last-good dump cached in
  `config/offsets_cache.cs` so launches work while dumpers lag a Roblox update

## Notes

- Offsets are fetched at runtime — no manual offset updates needed unless the
  dumper changes.
- Untested against live Roblox; memory layouts can shift between client builds.
- For educational purposes.
