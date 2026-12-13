# Incident 20261213-161014 · original build 1.0.0.1

## Verified

Windows Application event 1000 records the crash on 13 December 2026 at 16:10:14 Central, PID 160164. Event 1001 at 16:10:17 describes the same failure. Count it once. Local evidence is in Lab/incidents/20261213-161014. Reproduce the offline dump and complete config diff with `python incident.py`. No debugger required for these fields.

| Dump field | Value |
| --- | --- |
| SHA-256 | 009A7C6281A3D1E26BB572E3E915C0EA35CB80ADDFB37E23556AEDD981159858 |
| Faulting image | PrimalPrey.exe, timestamp 3B33887F, base 00400000, image size 003B2000 |
| Exception | C0000005, thread 74D4, parameter 0 = 0 (read), parameter 1 = 00000260 |
| Instruction | EIP 00528DCA, RVA 00128DCA, bytes 8B 12, x86 MOV EDX, DWORD PTR [EDX] |
| Registers (hex) | EAX 1159D310, EBX 00000000, ECX 001AF78C, EDX 00000260 |
| Other registers | ESI 00792D60, EDI 00792D68, EBP 00792D48, ESP 001AF754 |
| Control | EFLAGS 00210246, CS 0023, SS 002B |

The dump's memory stream contains the fault instruction. Its bytes also agree with the installed image. The CPU tried to read four bytes from the address already in EDX. 0x260 is 608 bytes above zero, consistent with a missing object plus an offset or a small invalid value used as a pointer. The instruction itself adds no displacement. It does not identify the object's owner or establish a null base.

### Complete settings comparison

The preserved incident config differs from the verified installation in exactly these ten lines. No binding changes. The wrapper file is byte-identical. trophies.txt also differs and must stay fixed across comparisons.

| Key | Original | Incident |
| --- | ---: | ---: |
| last_mission | 1 | 2 |
| ambient_animals | 0 | 1 |
| game_res_width | 640 | 1152 |
| game_res_height | 480 | 864 |
| gfx_treedensity | 1 | 3 |
| gfx_treepop | 20 | 46 |
| gfx_landpop | 8 | 18 |
| gfx_texdetail | 0 | 1 |
| gfx_shadowactors | 0 | 1 |
| gfx_terrainblending | 0 | 1 |

Both configs retain gfx_res "640 480", gfx_fullscreen 1, gfx_shadowstatics 0 and gfx_shadowtree 0. All four legacy profiles and both old focus trials had the same dgVoodoo.conf with FullScreenMode and AppControlledScreenMode true. The crash folder formerly called windowed is now legacy-fullscreen-request. Its config hash matches the incident. The old trial folders now start with legacy-mixed-request and legacy-fullscreen-request. Their inventories differ only in config.cfg. The game flag was 0 vs 1, but both wrappers requested fullscreen. This was never proof of different display modes. Historical paths in WER and existing run logs remain unchanged.

### Two separate failure signatures

Windows ReportArchive APPCRASH entries for PrimalPrey 1.0.0.1 show the following. Dates are local archive write dates.

| Date | Count | Fault site | Graphics modules listed |
| --- | ---: | --- | --- |
| 2026-03-06 | 2 | D3DIM700.DLL 10.0.26100.5074 + 0000884F, C0000005 | System DDRAW and D3DIM700 |
| 2026-05-16 | 2 | Same DLL, version, offset and exception | System DDRAW and D3DIM700 |
| 2026-12-13 | 1 | PrimalPrey.exe + 00128DCA, C0000005 | Local DDraw and D3DImm plus system ddraw |

The older pattern recurred in the system graphics path. Keep a separate regression record. The December crash surfaced in game code with wrapper modules loaded. The common exception code alone does not connect the faults or prove the wrapper fixed or caused either one.

## Not verified

No foreground timeline exists for this crash. Alt-Tab or another app stealing focus is Clint's recollection, unconfirmed. Actor shadows alone were an unjustified attribution. There is no verified call chain, active mission, render resolution or exclusive presentation mode. The old menu session provides no gameplay evidence. A window covering the monitor also cannot distinguish borderless from exclusive fullscreen. No debugger was installed. If matching builds continue to fail, a symbolized stack from an existing Windows debugger and matching symbols would help name callers. Neither is required for the current triage.

## Assumptions

Ranked for information gained per comparison. Start from the incident snapshot each time. Keep the route and time in gameplay fixed. Compare the same exception, module and RVA, recording different failures separately. After a signal, repeat in reverse order before drawing conclusions.

1. **Focus transition during active play.** Compare no switch with one scheduled switch and return using the [checklist](PHASE-1.md). A repeated matching crash only after the switch strengthens the case. A crash before the first transition weakens it. A focus change at process teardown is inconclusive.
2. **Display recovery or render size.** If switching matters, repeat that route changing only the requested presentation mode as a coordinated game and wrapper setting, then independently compare the resolution pair 1152×864 against 640×480. Require window evidence and record any config rewrite. Never infer internal resolution from bounds alone.
3. **Actor rendering.** Compare gfx_shadowactors 1 versus 0 with other variables fixed. The supplied readme mentions this risk, but there is no direct link from the dump. Separately compare ambient_animals 1 versus 0.
4. **Terrain and draw workload.** Revert one field per comparison in order of gfx_terrainblending, gfx_texdetail, gfx_treedensity, gfx_treepop, gfx_landpop. Return to the incident values between comparisons. If no single field matters but a baseline reproduces differently, split the five into surface and distance groups, bisect a positive group, then reintroduce individual settings to check interactions.
5. **Mission state.** Compare the saved mission selection separately from actual route changes. Verify the selected mission visually. Keep trophy data fixed. Never treat last_mission alone as proof of the active scene.

Only the first comparison is scheduled for Clint. No change to production visuals or wrapper versions is justified by this evidence.
