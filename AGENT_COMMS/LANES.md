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

## Rules
- The game folder **H:\Primal Prey Recomp\Primal Prey** and **Lab\** are git-ignored and shared by everyone: treat them as READ-ONLY. Stage proposed config/file changes under staged/<lane>/ in your worktree with an apply/rollback note. Only the lead applies them, after Clint's OK.
- Shared files you don't own (README-type docs, BACKUP.md, PHASE-1.md, this file): propose edits in AGENT_COMMS/lanes/<lane>-proposals.md. Keep a running log in AGENT_COMMS/lanes/<lane>-status.md.
- Never launch the game, never steal focus or press keys, never sleep/reboot EVE, delete nothing. Write Play-Test checklists for Clint instead of running the game.
- Faithful-but-better remaster: no visual downgrades.
- Commit locally on your lane branch only (git -c user.name=Codex -c user.email=codex@localhost commit ...). Reports use Verified / Not verified / Assumptions.
- Gaming = a launched game process is running (Steam game child, emulator, *Recomp* game exe, any fullscreen-exclusive app) OR a fullscreen game window is in the foreground. Merely open launchers are not gaming. Don't run heavy jobs (big upscaling batches, builds) while Clint is gaming: check with powershell -NoProfile -ExecutionPolicy Bypass -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check.
