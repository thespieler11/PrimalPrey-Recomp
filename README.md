# Primal Prey Recomp

An unofficial 64-bit native Windows (Direct3D 11) recompilation of the 2001 PC dinosaur-hunting game *Primal Prey*. This README covers v1.0.25.

## No Game Data Included

This repository and its releases contain **no original game assets** (no executable, maps, models, textures, or audio). You must provide your own legal copy of *Primal Prey* for PC (build 1.0.0.1).

*Primal Prey* is (c) 2001 Sunstorm Interactive, Inc.; distributed by ValuSoft, Inc.; published by ARUSH Entertainment. This project is not affiliated with or endorsed by them. See [NOTICE.txt](NOTICE.txt).

## What's New in v1.0.25

- The original messages appear when you win a hunt, lose by leaving through the Time Portal early, run out of time, die, or enter the Trophy Room.
- Nightvision cannot be used during the day. Attempting to claim when nothing can be taken shows the original message.
- The HUD shows countdowns on timed missions, the selected dinosaur call (right-click to cycle species), and dinosaur information through the hi-res binoculars.
- Lava immediately damages you and takes 10% of your maximum health per second.
- Death removes at most one weapon, chosen by the original game's priority order. The free tranquilizer pistol is kept.

## Screenshots

Captured from v1.0.25.

| In-Hunt: Styracosaurus | Firing at a Herd |
|---|---|
| ![Styracosaurus in the forest](Docs/screenshots/01-hunt-styracosaurus.png) | ![Muzzle flash while firing at a herd](Docs/screenshots/02-hunt-muzzle-flash.png) |

| TSU Hologram Map | Trophy Room |
|---|---|
| ![TSU hologram map](Docs/screenshots/03-tsu-map.png) | ![Trophy Room](Docs/screenshots/04-trophy-room.png) |

| Trophy Kiosk | Mission Results |
|---|---|
| ![Trophy kiosk](Docs/screenshots/05-trophy-kiosk.png) | ![Mission Complete results](Docs/screenshots/06-mission-results.png) |

## Custom Rules

These differ from the original game:

- **Custom tranquilizer rules (enabled by default):** A tranquilized dinosaur stays asleep for the rest of the mission. Shooting an already downed dinosaur again with tranquilizer causes an overdose that kills it.
- **Optional extended fog:** The Graphics setting **Fog: Reduced** pushes fog farther away, increasing visibility over areas such as the lake. **Fog: Original** uses the original fog distances.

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
| `Right Click` | Zoom / Scope; cycle species when a dinosaur call is selected |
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

- The live side-by-side combat comparison with the original game for v1.0.25 was interrupted by another agent's input and remains incomplete.
- Some edge-case mission scripts, animation timings, and audio triggers have not been fully checked against the original game.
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
