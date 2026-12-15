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

## License
MIT for the code and documents in this repository (see [LICENSE](LICENSE)). Not for Primal Prey or dgVoodoo2.
