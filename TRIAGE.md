# Incident 20261213-161014 · original build 1.0.0.1

## Verified

For the two read-only commands and the dump words that distinguish the upstream causes, see [Clint’s one-page EVE check](Docs/stability/EVE_DECEMBER.md).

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

The CPU tried to read four bytes from the address already in EDX. The instruction itself adds no displacement. **The caller had saved triangle index 608 (0x260) in the stack slot read as a pointer.** This explains the low address without assuming a null object.

### Where the index came from

From a linked lane run `python -B incident.py --lab "H:\Primal Prey Recomp\Lab"`. It checks the pinned dump and the four archive members used against the manifest. The normal checkout's no-argument run also checks the full backup and installation. MSVC DUMPBIN supplied the static x86 disassembly. All 256 bytes captured around EIP match the archived EXE. Addresses below are virtual addresses in hex. Function descriptions are inferred from operations.

| Stack slot | Return PC | Call site → target | Evidence |
| --- | --- | --- | --- |
| 001AF768 | 00528F0D | 00528F08 → 00528CB0 | Second edge of three, passing addresses of adjacent point-pointer slots |
| 001AF788 | 00529473 | 0052946E → 00528E70 | Clipped points feed the scanline routine at 005291A0 and byte span fill at 00529561 |
| 001AF800 | 00529A65 | 00529A60 → 00529457 | Loop at 00529933 gathers three indexed coordinate pairs and repeats the first to close the triangle |

These are frame-derived return slots, each checked against the archived direct call displacement. Both inner functions save five words and return with `ret 8`. The following frames use EBP at 001AF7FC and 001AF844. The current EBP register has already been repurposed.

1. **Region.** The edge helper spans 00528CB0–00528E62 (RVA 00128CB0–00128E62). The fault is +11A in its upper-bound clipping branch. It orders signed first coordinates, rejects wholly outside edges and bisects straddling edges against zero and a limit at object +4024.
2. **Inputs.** The second and third points at 001AF820 and 001AF828 are `(7F36A300,4074B700)` and `(80222100,4224AB00)`. Their signed first coordinates straddle zero. Replaying the lower clip with 32-bit wrapping addition and arithmetic shifts takes 32 midpoints and matches all three scratch pairs. The result at 00792D68 is `(0,C1A00E99)`. These unusually large inputs merit investigation.
3. **Pointer level.** The second call builds its two arguments with LEA at 00528EF1/5. The helper reuses the argument words, so reconstruct the addresses from the caller. ECX points to slot 001AF78C → 001AF820. The ordering flag at ESP+18 is 1. The lower endpoint slot 001AF790 now points to 00792D68 after the store at 00528D92. At 00528DB0/BA the code follows that slot to read the first component.
4. **Failure.** At 00528DC2 the code instead takes the word **beside the pointer slot**, `[old EBP+4]` at 001AF794. At 00528DC5 it sets EBP to scratch address 00792D48. At 00528DCA it dereferences the adjacent word as an address. The lower clip at 00528D14/21 reads the second component **inside the pointed-to pair**. The upper clip also uses adjacent-slot addressing on the other endpoint at 00528DDC/DF, beyond this crash.
5. **Independent cross-check.** 001AF794 is the saved EDI of the function at 00529457 (frame base −68 hex). EDI in its caller counts triangles from zero. The loop advances its index by one and its byte offset by 12 at 00529A6E–74. The offset at 001AF840 is 1C80 hex = 7,296 = 608 × 12. This is distinct from the live EDI register at the fault.

The [Mac arithmetic replay](Docs/stability/CLIP_REPLAY.md) isolates one Y overflow. Wider addition changes the final Y but leaves all 32 X decisions unchanged. Edge two alone reaches upper through 2,134,287,104. At equality edge one would already have made the same failing read. With stable state and a nonnegative limit, the second-edge fault tightens the maximum to 2,134,287,103. The [Mac image review](Docs/stability/CLIP_IMAGE.md) confirms both adjacent-slot operands. The self-XOR at 00528DB3 forces ZF after the upper comparison. The saved flag cannot establish equality with the limit.

The [December cause review](Docs/stability/DECEMBER_CAUSE.md) ranks the upstream hypotheses, specifies a read-only check of at most 52 heap bytes for the first decision and keeps the mitigation proposal separate from the evidence.

**Mitigation proposal only.** Even the smallest signed Y entering the failed triangle is 1,081,390,848. Every original Y exceeds all three standard shadow limits. A signed whole-triangle Y rejection before horizontal clipping would exclude this triangle under those limits. Correcting only the first adjacent-slot lookup would expose the other lookup on edge three. [Replaying both corrected reads](Docs/stability/CLIP_REPLAY.md#where-would-the-triangle-go-with-both-lookups-corrected) predicts no spans from the submitted coordinates, with or without widening the sums. The intended geometry and actual limit remain unknown. No patch was made.

### Evidence for a shadow rendering path

The [vertex producer analysis](Docs/stability/VERTEX_PRODUCER.md) traces the likely projection and face builder to 00512570. All six components exceed the normal projected range in magnitude. Triangle 608 is inside the 628 submitted records. Its three indices and the point allocation have zero coverage in the dump. The candidate matrix argument, 64 × 64 surface and nested conversion residue favor a shadow texture pass. The [recursive projection review](Docs/stability/CHILD_PROJECTION.md) shows that the parent sets the clip limit while each child reads its own scale dimensions. The 64 × 64 descriptor cannot establish those child fields. The [queue gate](Docs/stability/SHADOW_QUEUE.md) connects actor shadows to type 0 and static shadows to type 1. With the incident values passed through unchanged, only type 0 clears those checks. The bad data's first appearance remains unresolved.

Unwinding the outer frames by their local sizes, saved registers and return cleanup yields the following matches. These links are weaker than the three direct calls because the runtime receiver objects are unavailable.

| Stack slot | Return PC | Static match |
| --- | --- | --- |
| 001AF848 | 00512AEC | Indirect call +28 at 00512AE9. Table 005C56A4 maps +28 to 00529933 |
| 001AFB04 | 005131A0 | Call +274 at 0051319A. Table 005C4AE4 maps +274 to 005128D0 |
| 001AFB60 | 0050ABA9 | Call +25C at 0050ABA3. Same table maps +25C to 00512E30 |
| 001AFBC8 | 0050A2F6 | Direct call at 0050A2F1 to 0050A660 |

At 004F7694 the initializer references `Generic_Shadow.stx`, uses size table 005FCE24 and stores a surface reference in the table at receiver +4729C, entry +4. The path through 0050AB1B–0050ABA3 uses the same tables, stride and field to pass a surface down this chain. A 64 × 64 descriptor is present on the stack at 001AF888. This is an offscreen rendering clue, independent of the requested game resolution.

### Complete settings comparison

The [complete archive comparison](Docs/stability/SETTINGS.md) lists all 71 settings, 37 bindings and 81 wrapper assignments with file hashes. Exactly these ten lines changed. No binding changes. The wrapper file is byte-identical. trophies.txt also differs and must stay fixed across comparisons.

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

### Report-level correlation

See the [complete WER comparison](Docs/stability/WER_CORRELATION.md) for session age estimates, the module matrix and the matching local x86 DLL. Its export table maps the old offset to `SurfaceFlipNotify+0x0F`, a read through the first argument. Keep native flip failures separate from the December clipping defect.

Read `Report.wer` under `C:\ProgramData\Microsoft\Windows\WER\ReportArchive\AppCrash_PrimalPrey.exe_*_<ReportIdentifier>`. Times below use WER EventTime (FILETIME converted to Central, truncated to milliseconds). These differ from archive write times and the Application log clock. All five report distinct AppSessionGuid values, game timestamp 3B33887F and version 1.0.0.1.

| 2026 local EventTime | ReportIdentifier | Bucket |
| --- | --- | --- |
| Mar 06 22:56:15.377 CST | c39959bd-a8bb-4379-8885-59c8bbcaa21c | D3DIM700 |
| Mar 06 22:56:42.794 CST | 98ada19e-6b72-40e1-ab49-5f43956b7738 | D3DIM700 |
| May 16 19:58:56.829 CDT | 315f3f4b-ca7f-45af-a3d4-9ad3294e1bf9 | D3DIM700 |
| May 16 19:59:31.749 CDT | 913435f3-63cf-42ce-b871-49c122ab0d00 | D3DIM700 |
| Dec 13 16:10:15.049 CST | 2ec70048-cde4-4a0f-99b1-8fd7f8c8c8ca | Game |

- **D3DIM700** · Response.BucketId `fe4c769039d0816edec780b845213eb9`, DLL timestamp B546C162. All four list the same GameVault installation path. Within-day intervals of 27.417 s and 34.920 s measure gaps between reports in separate sessions.
- **Game** · Response.BucketId `c59633ed50aab9b48f98b26e232649fe`. The historical Lab profile path and IntegratorReportIdentifier `dcfea269-3095-4072-bfe8-1f005b242da9` tie this archive entry to both saved events. Event 1000 places process start at 16:07:03.370 CST, roughly 191 seconds before the crash. Gameplay duration is unknown.

## Not verified

No foreground timeline exists for this crash. The [display recovery review](Docs/stability/DISPLAY_RECOVERY.md) separates a pending restore from parser replacement and identifies a four-byte check for changed publication. Alt-Tab or another app stealing focus is Clint's recollection, unconfirmed. The dump lacks the clipping object's limit and the upstream vertex buffers. The origin of the extreme coordinates, runtime virtual dispatch, exact shadow type, active mission, render resolution and exclusive presentation mode remain open. No symbols identify source names. Older WER signatures alone cannot supply access direction, caller chain, historical settings or binary hash equality. The old menu session provides no gameplay evidence.

## Assumptions

**Likely immediate cause** — the upper clip reads an adjacent stack value as a point pointer while trying to fetch the second coordinate. The extreme points appear to have exercised both clip bounds in a shadow texture pass. This supports testing actor shadows early. It cannot establish why the coordinates arose or whether that switch alone is necessary or sufficient. No patch or quality change follows from this one dump.

Use the [ordered bisect and Play-Test cards](Docs/stability/BISECT_PLAN.md). Keep the route and exposure fixed. Match build, exception, module and RVA. Record other failures separately and reverse the order before drawing conclusions.

1. **Focus transition during active play.** Compare no switch with one scheduled switch and return using the [checklist](PHASE-1.md). A repeated matching crash only after the switch strengthens the case. A crash before the first transition weakens it. A focus change at process teardown is inconclusive.
2. **Actor rendering.** Compare gfx_shadowactors 1 versus 0 with other variables fixed. The supplied readme mentions this risk. Separately compare ambient_animals 1 versus 0.
3. **Render size.** Compare the requested resolution pair 1152×864 against 640×480. Record any config rewrite. Never infer internal resolution from bounds alone. Coordinate any separate display-mode test with main and graphics.
4. **Terrain and draw workload.** Revert one field per comparison in order of gfx_treedensity, gfx_treepop, gfx_landpop, gfx_terrainblending, gfx_texdetail. Return to the incident values between comparisons.
5. **Mission state.** Compare the saved mission selection separately from actual route changes. Verify the selected mission visually. Keep trophy data fixed. Never treat last_mission alone as proof of the active scene.

Only the first comparison is scheduled for Clint. No change to production visuals or wrapper versions is justified by this evidence.
