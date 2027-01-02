# Primal Prey Recomp

An unofficial 64-bit native Windows (Direct3D 11) recompilation of the 2001 PC dinosaur-hunting game *Primal Prey*.

## No Game Data Included

This repository and its releases contain **no original game assets** (no executable, maps, models, textures, or audio). You must provide your own legal copy of *Primal Prey* for PC (build 1.0.0.1).

*Primal Prey* is (c) 2001 Sunstorm Interactive, Inc.; distributed by ValuSoft, Inc.; published by ARUSH Entertainment. This project is not affiliated with or endorsed by them. See [NOTICE.txt](NOTICE.txt).

## Screenshots

| Main Menu | In-Hunt (Time Portal & Mission HUD) |
|---|---|
| ![Main Menu](Docs/screenshots/01-main-menu.png) | ![In-Hunt](Docs/screenshots/02-hunt-mission-portal.png) |

| TSU Hologram Map | Trophy Room |
|---|---|
| ![TSU Map](Docs/screenshots/03-tsu-map.png) | ![Trophy Room](Docs/screenshots/04-trophy-room.png) |

| Trophy Kiosk |
|---|
| ![Trophy Kiosk](Docs/screenshots/05-trophy-kiosk.png) |

## Requirements

- Windows 10 or 11 (64-bit)
- Direct3D 11-compatible GPU
- A legal PC copy or ISO of *Primal Prey*

## Easy Install (ISO Drop-In)

1. Download the latest release zip from the [Releases](../../releases) page and extract it (or install via [RecompLauncher](release/recomplauncher.json)).
2. Drop your *Primal Prey* `.iso` into the game folder (or run with `--prepare-source <path-to-iso-or-install>`).
3. Launch `PrimalPreyRecomp.exe` (or `PreyNative.exe --home <path-to-Home>`).

## Controls

| Key / Input | Action |
|---|---|
| `W` `A` `S` `D` + Mouse | Move & Look |
| `Left Click` / `RT` | Fire Weapon |
| `Right Click` | Zoom / Scope |
| `R` | Reload |
| `Shift` / `Space` | Run / Jump |
| `1`–`9` / Scroll | Switch Weapon / Equipment |
| `M` | Toggle TSU Hologram Map |
| `Q` | Claim Downed Dino / Open Trophy Room Kiosk |
| `Tab` | Show Mission Objectives |
| `Esc` | Pause / Return to Menu |
| `F7` | Built-in Issue Reporter (circle screen issues & save report) |
| `F8` | Save Clean Screenshot (no HUD/reporter overlay) |
| `F9` | TSU Hologram Map Layout Editor |

## Known Issues

- Some edge-case mission scripts, animation timings, and audio triggers are still being audited against the original `PrimalPrey.exe`.
- Multiplayer / network play is not implemented.

## Building from Source

Requires Visual Studio 2022 (C++20) and CMake:

```powershell
cmake -S Native -B build/x64 -G "Visual Studio 17 2022" -A x64
cmake --build build/x64 --config Release --target PreyNative -j 8
ctest --test-dir build/x64 -C Release --output-on-failure
```

## Credits

- Original game: Sunstorm Interactive, Inc. (2001).
- Native recompilation, reverse engineering, and test tooling developed with AI coding assistance under the project owner's direction.
