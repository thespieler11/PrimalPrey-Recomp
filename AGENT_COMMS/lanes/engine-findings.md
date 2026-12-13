# ENGINE → stability · December clipping fault and display recovery

## Verified

Read stability `c2fa85c` and `b318195` on top of `612a487`, especially TRIAGE.md, Docs/stability/SETTINGS.md and BISECT_PLAN.md. Use the stability version of triage for the saved-index analysis until the lead integrates it. This note extends its unwind. Addresses and offsets below are hex unless marked decimal.

**Correction for the lead.** There is no demonstrated null object at +260. The value read as an address is the caller's saved triangle ordinal, 608 decimal. The failure at 00528DCA occurs inside the CPU texture renderer. A focus transition is a separate possible trigger. The December dump supplies evidence of a hunt render, a specific renderer class and two very different sets of dimensions.

### Evidence and scope

Read-only evidence from the installed PE and the incident minidump under Lab/incidents/20261213-161014. Hashes match stability's build and dump. Used local MSVC 14.44.35207 DUMPBIN address ranges, PE imports and RTTI, the dump's MemoryList stream and Windows SDK 10.0.26100.0 um/ddraw.h and um/d3d.h for x86 COM slots and HRESULT names.

- EXE SHA-256 `4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278`
- Dump SHA-256 `009A7C6281A3D1E26BB572E3E915C0EA35CB80ADDFB37E23556AEDD981159858`
- Captured stack range starts at 001AE7D4, length 182C. The region starting at 005ED000, length 1B03C0, includes the mode recovery flags. Addresses in the 005C tables below were read from the matching file. Table contents are static evidence. Saved addresses and descriptor fields are dump evidence.

### Extending the frame chain

| Evidence | Interpretation |
| --- | --- |
| 001AFBC8 holds 0050A2F6. Function 0050A280 saves ESI once, leaving 001AFBCC for saved ESI and 001AFBD0 for return 0041CC34. | 0041CC31 calls slot +50. Table 005C4AE4 maps that slot to 004DD8C0. On the enabled state-2 branch 004DD8D3 jumps to 0050A280. The function references the SD3D6Parser::Hunt_RenderFrame start and finish strings. |
| 0041C68D uses a 0C-byte exception registration, D0 local bytes and two saved registers. After the +50 call the caller stack top is 001AFBD4, so its frame base is 001AFCB8. | Independent checks include handler 005A4841 at frame −8 and return 00560AA7 at frame +4, immediately after the indirect call at 00560AA4. Parser local −20 is 0F680048. The same value is saved at 001AF810 by the triangle loop. |
| 0041CB05 calls slot +90 with addresses of locals −1C and −48. Table 005C4AE4 maps it to 004DDDF0, copying two four-word rectangles from +64 and +74. | At 001AFC9C and 001AFC70 both read (0, 0, 1152, 864) decimal. Locals −34, −64 and −74 agree. This supports the game_res pair in the settings ledger despite the separate gfx_res string. It does not establish physical output mode. |
| The word at 005C4AE0 points to RTTI locator 005CE790 and type descriptor 005ED6A8. The word at 005C56A0 points to 005CF2B0 and descriptor 00600708. | The respective MSVC names are SD3D6Parser and CTex2XAARen. These are separate objects. |
| 00512ACF loads the texture renderer via parser +472A0. 00512AD5 loads its table into EBX. 00512AE9 calls [EBX+28]. 00529933 saves that EBX at frame 001AF844 −30 = 001AF814. | **The captured saved EBX is 005C56A4**. Its +28 entry is 00529933. This independently selects CTex2XAARen for this invocation. Its constructor writes that table at 00528AFF. The parser's initialization branch at 004DC492–004DC554 chooses this constructor for selector 1. |

The nonzero record pointer 0E8B78D4 is saved at 001AF844 and passed at 001AFB08. Its +DC address 0E8B79B0 matches argument 001AFB14 and the LEA at 0051318A. Do not interpret this record, the parser or the renderer as the low address 00000260. The heap instance behind +472A0 is unavailable.

### Geometry and surface boundary

1. The record dimensions are set from 005FCE24 at 0050AB4C–60. The captured size table begins 64, 32, 16, 8 decimal. In 005128D0 the stack base after locals and four pushes is 001AF850. The pointer at +24 is 0FA5B990. The call at 005129A7 is consistent with surface Lock at +64, null rect, DDLOCK_WAIT and descriptor at +38. A nonzero return branches away at 005129AC before projection. This invocation reached projection and clipping.
2. The descriptor at 001AF888 has size 7C, flags 0012100F, width and height 64 decimal, pitch 128 bytes, surface data pointer 08AFEBD8, pixel format size 20, flags 41, bit count 16 decimal and R/G/B/A masks 0F00/00F0/000F/F000. This is consistent with a **64×64 ARGB4444 texture**. 005129DB–005129FC clears two bytes per pixel. The matching Unlock at 00512B09 is after the call that faulted. No failed Lock return leads straight into this invocation. There is no basis here for treating a null primary surface as the bad operand.
3. Parser slots +288 and +28C map to 005124E0 and 00512570. 00512A46 counts capacity, 00512A58 and 00512A6A allocate 8 bytes per projected point and 12 per triangle. 00512A9B fills them. 00512AAF and 00512AC0 bind them. At stack +14 and +18 the capacities are 372 and 632 decimal. At +20 and +10 the emitted counts are 372 and 628 decimal. **608 fits the emitted triangle count.** Its presence does not establish an out-of-range triangle. No vertex-index range can be established without the actual triplet.
4. In the candidate +28C path the affine transform at 005125B8–005125F9 produces two floats. The clamps at 005125FD–00512665 compare to 0 and 0.99. Slots +10/+14 of CTex2XAARen load 2.0 from 005C1630. Each component is multiplied by (dimension − 1) and that factor, then converted via the imported _ftol thunk 0059B058. Stores are at 005126C1 and 005126D3. Under normal finite inputs, dimensions 64 and ordinary truncation, the expected interval is **0 through 124** decimal, since 0.99 × 63 × 2 = 124.74. The +18/+1C setters at 00529F70 and 00529FA0 derive inclusive clip bounds of 2 × dimension − 1, or 127 for 64. This bound is inferred from code, not a captured +4024 word.
5. All three first components at 001AF818, 001AF820 and 001AF828 are already exceptional (7F9D3600, 7F36A300, 80222100). The loop gathers them before any edge bisection. Even the first point is anomalous. **Investigate the projection-to-gather boundary separately from the adjacent-slot mistake.** The clamp makes simple off-screen motion a poor explanation by itself. The original captured pairs are in the caller's local copy, not the missing upstream buffers.

### First upstream check for stability

The count callback reads the mesh's two 16-bit totals at +8A and +8C (005124F9 and 00512509). The emission callback transforms three float components with a 24-byte input stride using parser +47364 and record +98, then applies the matrix at record +DC. At 005126FD-00512749 the group selection also depends on flags, a per-group byte and a positive face-list length. Only marked groups enter the 36-byte face lookup at 005127A3-00512817. Each emitted triplet uses the running base vertex. Thus the observed 632 capacity and 628 emitted triangles can differ without an error. The four-count gap cannot identify a particular omitted group. No single file among the 113 local SSM headers has the exact pair 372 vertices and 632 triangles. The callbacks can combine records, so do not assign the incident to a species by nearest count or use 608 as an unmodified source mesh face number.

### Focus and display recovery in the original engine

| Stage | Static path and implications |
| --- | --- |
| DirectDraw and Direct3D | DirectDrawCreateEx import thunk 0059BAC6, IID_IDirectDraw7 at 005CA558 passed at 0054DD14. The IID_IDirect3D7 at 005CA348 is used in QueryInterface paths at 0054CF70 and 0052ACA2. The SD3D6Parser name alone does not select Direct3D 6. Stability's December loaded-module evidence supports a wrapper path. The four D3DIM700 incidents remain a different bucket. |
| Mode selection | SGraphics +108 is read by 004028B0. Zero selects +10C = 1 and 004815A0. Nonzero selects +10C = 10 and 004819CB. The former passes mode 0 at 00481608 to 0054DDC0, selecting DDSCL_NORMAL (8) at 0054DE70. The latter passes 1 at 00481A2E, selecting DDSCL_EXCLUSIVE plus DDSCL_FULLSCREEN (11) at 0054DE54. SetDisplayMode is dispatched at 0054DF60. A low desktop depth can change the stored request at 0048109F–004810A8. |
| Activation | Message 1C routes via 0040127D and 00401435 to 00401D3F. On loss with +108 set, 00401E04 attempts SetForegroundWindow and returns zero, skipping the downstream state handler. Its success is not checked here. On gain with +108 clear, 00401DB4 writes state 2 through 004028D0 and calls 00482182. The common path calls 0047C92A and DefWindowProcA. 0047B964 toggles states 4 and 6 under the gates at 0047C947–0047C987. The WM_ACTIVATEAPP debug string sits behind an unconditional skip. Do not depend on a debug log of activation. |
| Fullscreen frame | 00482182 dispatches to 00482370. TestCooperativeLevel at 004823B3 returning DDERR_NOEXCLUSIVEMODE (887600E1) sets 0078F2A0, calls WaitMessage and returns zero. DDERR_WRONGMODE (8876024B) reaches mode setup 00480F26. When the pending flag is set, 0048241C invokes 00482927 and 00482421 clears it. RestoreAllSurfaces at 00482958 has no immediate HRESULT branch. A callback, 00482F8A and parser +58 follow. The outer dispatcher returns 1 at 004821EA regardless of the helper's zero. Only the helper's path skips presentation. |
| Presentation | 004821FD routes fullscreen to 0054B340 and Flip at 0054B3CE. Errors reach 0054C5A0. The other path uses 00482282 with a distinct flag 0078F29C for DDERR_EXCLUSIVEMODEALREADYSET (88760245). Windowed Blt at 0054B7E9 checks DDERR_SURFACELOST (887601C2), calls 0054BD30 twice for the participating surfaces and retries at 0054B828. Restore at 0054BDBA separately recognizes wrong mode. Do not assume identical recovery on both paths. |

At the December exception **both pending words 0078F29C and 0078F2A0 and byte 0078F144 were zero** in captured memory. This rules out those flags being set at that instant only. A transition could have completed, or the attempt to take back focus could have bypassed the state toggle. The stack identifies an active hunt render rather than a call within the focus handler.

### Cross-check against stability cf9f0f9

Stability's Docs/stability/WER_CORRELATION.md maps the earlier DLL site conditionally to SurfaceFlipNotify. The game has a concrete candidate route into flip handling. The only direct relative call found to 0054B340 in the main code section is 0048226F, with SGraphics +120 as the receiver. The callee checks its +4 and +8C fields, then requests Flip with a null override and flag 1 at 0054B3CE. The null override is a call argument, not evidence of a null surface or a match to the historical DLL's internal argument. The windowed presentation branch at 00482247 instead uses +120 and +124 for Blt. No historic stack proves which path those four sessions took.

The December dump ModuleList independently records local DDraw at 73510000, system ddraw at 731A0000, system d3d11 at 71BA0000 and local D3DImm at 6B6E0000. D3DIM700 is absent. A common earlier transition would need independent evidence. Neither signature should be counted as a recurrence of the other.

### Native viewer review at main 85907ae

Native/main.cpp lines 81-91 reset the time origin on activation changes. The timer advances animation only while unpaused, foreground and not minimized. It limits a step to 100 ms and updates the time origin even when inactive. The paint path from line 102 uses GDI StretchDIBits and does not inspect its return. The main timer registration at line 147 is unchecked. There is no explicit display-change or resize recovery state in the switch. Repainting a CPU buffer after exposure exercises different logic from restoring a DirectDraw texture. No runtime defect in this viewer is inferred from those differences.

## Not verified

- No game, viewer, launcher, test or build was run. No evidence establishes the foreground sequence, effective exclusive mode, wrapper implementation, live actor, exact shadow category, or a causal link between focus and the malformed geometry.
- No heap capture for the point base 0EC59348, triangle base 0EB75020, parser 0F680048 or source record 0E8B78D4. The projection arithmetic is conditional on the inferred parser dispatch and normal conversion semantics. The file's tables cannot establish every runtime call. The dump does not show which of the 372 projected points were fetched or whether their stored values changed.
- The two parser rectangles do not establish desktop dimensions or the actual displayed image. The surface descriptor alone cannot establish that all resources survived an earlier restore.

## Assumptions

**Handoff to stability.** Keep b318195's existing A/B order and stop rules. No new test or settings change requested. A same-site failure in A weakens a required Alt-Tab trigger. A B-only failure after return still needs a repeated comparison. Examine the time between the last real foreground transition and the fault, excluding process teardown. Separate immediate display loss from a later failure in the hunt renderer. Keep S1 a reversible diagnostic only.

**Next evidence to compare if Clint provides another dump.** Reconstruct frame addresses afresh. Compare saved renderer table, actual rectangle pair, surface descriptor, counts, three pre-clip points and recovery flags. When temporary buffers are captured, compare the emitted triplet against point count, then compare those three entries against the caller's copies. Valid stored points with invalid copies implicate the gather path. Already extreme stored points move the investigation earlier. Missing buffers leave both open. No additional capture service or debugger installation requested.

**Native implications for the lead.** Preserve the shadow pass. Keep triangle ordinals and coordinate values distinct, validate dimensional bounds and finite projected positions before rasterization, and require successful restoration before presenting again. The viewer's activation clock reset and foreground check in Native/main.cpp do not implement original surface recovery or shadow rendering. They cannot close either regression.
