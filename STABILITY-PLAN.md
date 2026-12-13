> Historical plan. Superseded by PHASE-1.md and TRIAGE.md. Only Clint starts tests via Play-Test.cmd. Menu idle time never counts as gameplay.

# Primal Prey stability review and roadmap

12 December 2026 · Static review of the supplied Windows installation

## Recommendation

Keep the installed build as a reference. First prove we can repeat a hunt, retain progress, and explain any failures. Ship the smallest reversible stability fix that passes the same tests. Decide how much native code to replace from those results. No gameplay was run during this review.

## Evidence

- Primal Prey/ contains 1,063 files totaling 78,797,051 bytes. PrimalPrey.exe is 2,240,597 bytes, x86, version 1.0.0.1, labeled DinoHunter Application. SHA-256 is 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278.
- The executable imports MFC42, legacy Microsoft C++ runtimes, DirectDrawCreateEx, DirectDrawEnumerateExA, DSOUND, DirectInputCreateA, MSACM32, timeGetTime and GetTickCount. This supports investigating display lifecycle, audio and timing. Imports alone establish neither runtime behavior nor a failure cause.
- Local dgVoodoo DDraw and D3DImm report 4.7.1.3000. D3D8 and D3D9 report different versions and neither is a direct EXE import. Record actual loaded paths during play before changing any DLL. dgVoodoo.conf requests fullscreen, app-controlled mode, unforced resolution, forced DirectX VSync and no file logging.
- config.cfg and config.bak are byte-identical. Settings include 640×480, 16-bit color, W-buffering, all three shadow switches off, sound on and software 3D audio enabled. Verify effective settings after first start and exit.
- readme.txt lines 205–211 flag DirectDraw exit errors and possible trophies.txt or config.cfg corruption. Lines 264–269 flag shadows during hunts. Shadows are a lower priority given the saved settings. The audio FAQ suggests disabling 3D sound for broken audio.
- No .log or .dmp files found in the installation, no matching dump seen in the default user CrashDumps folder and no PrimalPrey.exe matches in the prior 30 days of Application events 1000, 1001 and 1002. Silent hangs and older incidents remain possible.
- Home/maps contains cretaceous13.zon, cretaceous24.zon and trophy_gallery.ZON. The installation includes 307 STX, 113 SSM, 118 WAV and 14 SSS files. No source project was evident. Treat format semantics as unverified.

## Milestone 0 — reproducible baseline

1. Before launching, make a private hash manifest and snapshot the entire installation outside the game folder. Use a disposable working copy and test profile. Preserve config.cfg, config.bak, trophies.txt, Prefs and any additional writes discovered under the user profile or registry. Verify a restore in the copy. Keep original files and personal data out of version control.
2. Build a small external Windows runner. Set the copy as working directory. Record build and settings hashes, OS, GPU/driver, desktop refresh, loaded graphics/audio modules and paths, elapsed time, exit code and matching Application events. Sample private bytes, handles and CPU every five seconds. Record frame times if the capture method works with this renderer. Run one control without capture to measure interference.
3. Give each run an ID. Record map, mission, route, last successful action, elapsed time, expected outcome, observed behavior and whether progress survives relaunch. On failure save local diagnostics, faulting module and relative offset if available. For a hang, capture two thread snapshots several seconds apart before closing. Keep dumps private.
4. Repeat the same route three times with unchanged settings. Separate crashes, hangs, display loss, stutter and save failures. If a player reports a specific trigger, reproduce that sequence first.

| Scenario | Initial exercise | What to verify |
| --- | --- | --- |
| Startup and persistence | Create test profile, change one option, exit and reopen | Profile and setting persist |
| Active gameplay | 20 minutes on each accessible hunting map with movement, encounters and menu transitions | No freeze, audio loss or simulation speed change |
| Resource turnover | Repeat mission to menu to gallery and back ten times | No accumulating handles or sustained memory growth after warm-up |
| Focus and shutdown | Five focus switches in menu and during a hunt, then normal exit | Picture, input and sound recover, process exits |
| Endurance | Two-hour session including repeated transitions | No failure or lost progress |

## Milestone 1 — isolate and fix

Use the failing route with one variable changed at a time. Restore the baseline between trials. Report failures per attempt and time to failure. Compare equal exposure and rerun the original condition to check reproducibility.

- Black screen, focus loss or exit fault — verify the loaded DirectDraw path, compare windowed and fullscreen, then separately test a coherent wrapper version in a fresh copy.
- Audio breakup or encounter-related hang — toggle only 3D sound, then separately test sound off. Check whether resources grow across repeats.
- Speed changes or uneven motion — measure the same timed movement at 60 Hz and the native refresh rate. Test a frame cap separately. Check simulation timing before changing clocks.
- Lost progress — compare file changes across clean exits and interrupted writes in disposable profiles. Add validated backups and recovery before changing any save format.
- Repeatable crash — group by build, module, relative offset and stack. Map only the implicated subsystem first. Turn the smallest reproducer into a regression test. If nothing fails, retain the measured baseline and avoid speculative patches.

Proposed release gate per supported machine configuration — ten clean startup/exit cycles, ten successful repeats of any known trigger, both hunting maps and gallery exercised, two two-hour sessions, zero crashes, hangs or lost progress, and no unexplained sustained resource growth. Publish actual run counts and remaining limitations. These are targets, not results.

## Milestone 2 — native modernization

A Windows x86 executable already contains native machine code. A maintainable source build requires reconstruction and validation. Start with an independently written, read-only settings parser and compare its interpretation with observed game behavior. Document data formats, state transitions and timing using small fixtures. Keep original assets local.

If compatibility fixes meet the stability gate, preserve that playable release while developing the native project separately. If failures persist inside the engine, prioritize the implicated subsystem. Build a vertical slice that loads user-owned data, displays one map, accepts movement and returns to the menu. Compare fixed viewpoints, traversal times, audio cues and profile state against the reference. Expand only after repeatable parity tests. Keep existing saves read-only until round-trip tests pass on copies.

Later enhancements in proposed order — borderless display and focus recovery, widescreen projection and UI scaling, frame pacing independent of simulation, modern input and audio options, then optional visual upgrades. Keep a reference preset for comparisons. Distribute independently authored tools and code separately from the supplied game files.
