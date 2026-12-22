# Primal Prey — Native Recomp

A native 64-bit C++17 / Direct3D 11 reimplementation of Sunstorm Interactive's *Primal Prey* (2001), built to run cleanly on modern Windows without the 2001 installer, compatibility shims, or dgVoodoo.

> **Assets notice:** No copyrighted *Primal Prey* game files are included in this repository. You must supply your own original *Primal Prey* (v1.0.0.1) ISO image or installed `Home` folder.

## In-Game Screenshots

Captured directly from the native Direct3D 11 build (`PreyNative.exe`) using authentic *Primal Prey* 2D art and full-resolution uprez assets.

### Main Menu
![Primal Prey Native Recomp — Main Menu](Docs/screenshots/01-main-menu.png)

### Forest Hunt & Authentic Bottom-Center HUD
![Primal Prey Native Recomp — Forest Hunt and Bottom-Center HUD](Docs/screenshots/02-hunt-forest-hud.png)

### Ceratopsian Herd in the Redwoods
![Primal Prey Native Recomp — Ceratopsian Herd in the Redwoods](Docs/screenshots/03-hunt-ceratopsian-herd.png)

### Styracosaurus Close-Up
![Primal Prey Native Recomp — Styracosaurus Close-Up](Docs/screenshots/04-hunt-styracosaurus-closeup.png)

## Implemented Features

- **Native Direct3D 11 Renderer (`PreyRendererD3D11`):** 64-bit D3D11 pipeline rendering original `.zon` terrains, skyboxes, water, flora/ferns, 3D weapon viewmodels, blood/footprint decals, and animated 3D dinosaurs.
- **Full-Resolution Uprez Asset Support:** Automatic resolution-aware texture routing (`UprezTextureIndex`) that loads high-resolution upscaled world, model, menu, and HUD textures alongside original assets.
- **Authentic 2D UI & Minimal Hunt HUD:** Original fossil-frame menus, Choose Mission, Choose Equipment (with live 3D previews), Trophy Room, Options, and the bottom-center hunt HUD (half-dial compass, left health bar, symmetrically mirrored right red/yellow/green status strip, bullet icon, square ammo digits, and green 3-prong reticle; radar stays off unless toggled with `M`).
- **WASAPI Spatial Audio:** Native Windows audio mixer and WASAPI backend for weapon fire, reload, wildlife vocalizations, and combat cues.
- **Direct ISO / Folder Preparation:** Built-in ISO9660/Joliet reader (`--prepare-source`, `--data-dir`, `--uprez-dir`, `--prepare-dry-run`) that extracts `/Setup/*` read-only without mounting or modifying your original media, plus a RecompLauncher manifest draft in `Docs/native/recomplauncher-iso.json`.
- **Automated Verification Suite:** 90 CTest targets covering core asset parsers (`.sss`, `.zon`, `.ssm`, `.wav`, `Dino.cat`, saves), D3D11 WARP pixel-level rendering checks, HUD mirror/layout checks, visual parity, menus/saves, and Win32 app shell lifecycle.

## Building (Windows x64)

### Prerequisites
- Windows 10/11 (x64)
- Visual Studio 2022 (or Build Tools) with the C++ desktop workload
- CMake 3.20 or newer

### Configure, Build, and Test
```powershell
cmake -S Native -B build/x64 -G "Visual Studio 17 2022" -A x64
cmake --build build/x64 --config Release -j 8
ctest --test-dir build/x64 -C Release -j 8 -E "^installed_assets$" --output-on-failure
```

## Running With Your Own Game Files

Point `PreyNative.exe` at a copy of your original *Primal Prey* `Home` directory:

```powershell
.\build\x64\Release\PreyNative.exe --home "C:\path\to\PrimalPrey\Home"
```

Or prepare game data directly from an original *Primal Prey* 1.0.0.1 ISO or extracted folder (your source is never modified):

```powershell
.\build\x64\Release\PreyNative.exe --prepare-source "C:\path\to\Primal-Prey-V100.iso" --data-dir "C:\path\to\PrimalPreyData"
```

To run an automated offscreen smoke pass and write frame captures:

```powershell
.\build\x64\Release\PreyNative.exe --smoke --home "C:\path\to\PrimalPrey\Home" --smoke-capture-dir ".\captures"
```
