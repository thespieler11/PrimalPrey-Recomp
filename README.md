# Primal Prey Recomp (unofficial, work in progress)

An early, **unofficial** effort to make the 2001 PC dinosaur-hunting game *Primal Prey* run reliably on modern Windows, and over time to rebuild its engine as native code.

> **Not a full recompilation yet.** Today this repository is a stability / compatibility investigation of the original Windows game, a display/mouse/window fix, test tooling, and a small native asset viewer. The game itself still runs from your own original install.

## No game data
This repository and its releases contain **no part of Primal Prey**: no executable, models, textures, sounds, maps or other assets, and no images made from them. You need your own legal copy of Primal Prey for PC (build 1.0.0.1). Primal Prey is (c) 2001 Sunstorm Interactive, Inc.; distributed by ValuSoft, Inc.; published by ARUSH Entertainment. This project is not affiliated with or endorsed by them. See [NOTICE.txt](NOTICE.txt).

dgVoodoo2 (by Dege) is a separate project and is **not** included. Get it from https://dege.fw.hu/.

## What is here
- `mousefix/` - source of the replacement `dinput.dll` (x86) used by the release: monitor-sized borderless window, correct mouse mapping, menu text/list position fixes, no freeze on lost exclusive mode. It patches the running game in memory only and never changes your files on disk. Build with `mousefix/build_mousefix_v5.cmd` (Visual Studio 2022 Build Tools).
- `release/` - `recomplauncher.json` and the two small scripts shipped in the release for RecompLauncher.
- `Native/` - experimental native asset viewer (reads your installed files in place).
- `TRIAGE.md`, `PHASE-1.md`, `AGENT_COMMS/`, `*.py` - crash triage notes and test tooling.

## Releases
See the Releases page. v0.1.0 is a pre-release and says plainly what works and what does not.

## Known issues
- The original build can crash during hunts (`PrimalPrey.exe`, access violation at RVA 0x128DCA). We believe we found the cause but a fix is **not confirmed**.
- The display/mouse fix was tested only on one modified copy of build 1.0.0.1, not on an unmodified exe. It checks the bytes it patches and does nothing if they differ.
- 4:3 only; no widescreen, 60 FPS, upscaling or controller support yet.

## AI assistance
Code, documentation and test tooling were written with help from AI coding agents (OpenAI Codex / ChatGPT and Claude-family assistants) under the owner's direction.

## v1.0.5 notes (audit-fix integration candidate)

v1.0.5 integrates Google Antigravity's audit fixes on top of v1.0.4 and keeps every v1.0.4 behavior (darts sticking to terrain, trees and rocks, the pushed-back east pond fog, the collection vortex shrink/lift/spin animation, portal and dart audio dedupe, the main menu flicker fix, Trophy Hunt selection, authentic tranq dosing, and the F7 Issue Reporter and F8 clean screenshots).

- Audio: fixed an AudioBank use-after-free. `AudioBank::clips_` is now a `std::deque`, so clip pointers held by active mixer voices stay valid when clips are added, and all voices are stopped before `loadCorpus()` reloads the bank.
- Quicksand: `resolveSolidObstacles()` no longer subtracts `quicksandSinkDepth` a second time from the eye height, and restores the pre-step ground and eye height when an obstacle push-out would land off valid terrain.
- Modern Reflections: the first-person weapon reflection branch is bounded to `kind > 1.5 && kind < 2.5`, so quicksand and other surfaces no longer pick up metallic gun reflections. The weapon viewmodel reflection pass now runs in camera space, and the TSU hologram pass uses `kSurfaceNormal`.
- Modern effects clock: `modernClockSeconds` advances by the clamped, unpaused raw frame time instead of the fixed simulation step, so animated effects keep real-time speed at high refresh rates and stop while paused.
- Dinosaur obstacles: `resolveAnimalStaticObstacles()` now checks that the Z bounds are finite and skips water-only ground samples.
- Tranq: leftover and additional sedative keeps absorbing at 76 pts/sec while a dinosaur is asleep, so excess darts can overdose it to Defeated as in the original `PrimalPrey.exe`, and stale sedative is cleared on wake-up or defeat.
- Build: portable (non-Windows / GCC) build and test fixes.
- Debug: the `%TEMP%\pp_native_uprez_bindings.log` diagnostic appends are off by default. Set `PREY_NATIVE_DEBUG_LOG=1` to enable them.

## License
MIT for the code and documents in this repository (see [LICENSE](LICENSE)). Not for Primal Prey or dgVoodoo2.
