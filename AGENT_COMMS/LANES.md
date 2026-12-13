# LANES — parallel Codex lanes for Primal Prey Recomp

Lead & integrator: **Home Lab AI** (Clint's home-lab assistant). It reviews each lane and is the ONLY one who merges lane branches into `main`. Lanes never merge each other and never push (there is no remote).

Read first: TRIAGE.md, PHASE-1.md, BACKUP.md, STABILITY-PLAN.md. Lab\original.zip is the verified backup. The profile formerly called "windowed" is now **legacy-fullscreen-request** (it is really fullscreen: gfx_fullscreen 1, dgVoodoo FullScreenMode true).

## Lanes
| Lane | Where | Branch | Owns |
|---|---|---|---|
| main thread (existing, offline focus-loss audit) | H:\Primal Prey Recomp | main | Focus-Test.cmd, focus_test.py, Play-Test.cmd, existing root scripts |
| stability | H:\PP-lanes\stability | lane/stability | TRIAGE.md (extend, don't redo), STABILITY-PLAN.md, incident.py, diagnose.py, Docs/stability/** |
| graphics | H:\PP-lanes\graphics | lane/graphics | Docs/graphics/**, staged/graphics/** (proposed dgVoodoo/wrapper/ini configs, upscaling tools) |
| controls | H:\PP-lanes\controls | lane/controls | Native/** input code, Docs/controls/**, staged/controls/**, packaging/launcher plan docs |

## PERMISSIONS (Clint, 12/13 5:22 PM: "let them do whatever they want when they need it")
Codex lanes MAY, without asking:
- run Unity (batch or editor), make Windows player builds, launch the game or test builds for testing and captures, and run browser tests;
- download free/CC0 assets (Fab free, Quixel, Poly Haven) with license notes recorded in the lane's docs;
- push your OWN lane branch (lane/<lane>) to origin. Primal Prey has no remote, so there is nothing to push there.
Still FORBIDDEN:
- running ANYTHING heavy while Clint is gaming. Run unity-lock.ps1 -Action check|acquire before any Unity run, build or game launch, and never steal focus or press keys. Minimize or close test windows when done;
- spending money or any purchase; force-push or history rewrites; deleting branches or files outside your lane;
- pushing to main or agent/codex/night-shift (only Home Lab AI merges);
- applying Primal Prey staged config to the real game folder (it stays staged until the lead applies it with Clint's OK).
Primal Prey lanes may use Play-Test.cmd for automated captures when Clint isn't gaming.
This section supersedes any older "never launch / never push / ask first" lines in this file and in earlier prompts.

## Rules
- The game folder **H:\Primal Prey Recomp\Primal Prey** and **Lab\** are git-ignored and shared by everyone: treat them as READ-ONLY. Stage proposed config/file changes under staged/<lane>/ in your worktree with an apply/rollback note. Only the lead applies them, after Clint's OK.
- Shared files you don't own (README-type docs, BACKUP.md, PHASE-1.md, this file): propose edits in AGENT_COMMS/lanes/<lane>-proposals.md. Keep a running log in AGENT_COMMS/lanes/<lane>-status.md.
- Never steal focus or press keys, never sleep/reboot EVE, delete nothing. You may run Play-Test.cmd for automated captures when Clint isn't gaming (see PERMISSIONS); still write Play-Test checklists for Clint's own eyes-on tests.
- Faithful-but-better remaster: no visual downgrades.
- Commit locally on your lane branch only (git -c user.name=Codex -c user.email=codex@localhost commit ...). Reports use Verified / Not verified / Assumptions.
- Gaming = a launched game process is running (Steam game child, emulator, *Recomp* game exe, any fullscreen-exclusive app) OR a fullscreen game window is in the foreground. Merely open launchers are not gaming. Don't run heavy jobs (big upscaling batches, builds) while Clint is gaming: check with powershell -NoProfile -ExecutionPolicy Bypass -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check.