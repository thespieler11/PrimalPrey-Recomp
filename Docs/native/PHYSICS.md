# Movement data | 1.0.0.1

## Scope and evidence

[Test-NativeMotion.ps1](../../Tools/native/Test-NativeMotion.ps1) reads the archived Dinosaurs.sss in memory after a manifest hash check. It compares key references and arithmetic operands against the pinned private image at base 00400000. The [typed reader](../../Native/core/motion.hpp) retains the original order, source lines and repeated keys. The generic [SSS report](SSS-SPEC.md) still uses its original cross-file vocabulary. The motion schema applies only to the animal objects.

Ten of the twelve objects have movement fields. These ten keys account for 49 scalar and 34 list assignments, 83 total. Each list contains eight nonnegative decimal integers that fit int32, 272 components altogether. The duplicate Size at lines 929 and 931 is preserved. No precedence rule has been chosen.

| Key | Count | Literal VA | Push VA | Static consumer evidence |
| --- | ---: | --- | --- | --- |
| WalkSpeed | 10 | 005EDFC0 | 0041996B | Virtual +58, float store +28 at 00419994 |
| RunSpeed | 10 | 005EDFCC | 00419999 | Virtual +58, float store +24 at 004199C2 |
| WalkTurnRate | 10 | 005EDFD8 | 004199C7 | Virtual +58, float store +30 at 004199F0 |
| RunTurnRate | 10 | 005EDFE8 | 004199F5 | Virtual +58, float store +2C at 00419A1E |
| FlightHeight | 2 | 005F29EC | 00449E21 | Call 00449E30 to 0044EBEA. A second call at 00451E78 follows the push at 00451E66 of 005F31F4. |
| TreeColDistance | 7 | 005F2A10 | 00449EE1 | Call 00449EF0 to 0044EBEA |
| FootPrintScale | 10 | 005F29DC | 00449DFF | Call 00449E0A to 0044E875, division at 00449E0F |
| Weight | 10 | 005F2A20 | 00449F41 | Call 00449F4C to 0044E875 |
| Size | 11 | 005F2A28 | 00449F63 | Call 00449F6E to 0044E875, division at 00449F76 |
| HerdRadius | 3 | 005F31E8 | 00451E4A | Call 00451E58 to 0044E875 |

Field offsets are hexadecimal. The two division sites use the float 100 at 005C1F64. The returned scalar and the caller's conversion are separate operations. The native reader keeps the raw numbers. A reference to an animal parameter does not establish a player-physics field, a collision shape or a unit.

## Eight-component selection

The helper starting at 0044E875 reads one selector through the call at 0044E8CF to 00451350. A second selector is the receiver's 32-bit field +1C0. The comparison at 0044EAB4 uses a signed threshold of 18. The two +1C0 comparisons are at 0044E9E4 and 0044EB28. The branch structure identifies these zero-based component pairs.

| Selector | +1C0 nonzero | +1C0 zero |
| --- | --- | --- |
| At most 18 | 0, 1 | 2, 3 |
| Above 18 | 4, 5 | 6, 7 |

The split calls reference strtok through 005C07A4. Each numeric conversion uses atof through 005C07AC. Ten static split calls cover eight tokens because the second pair has two alternate paths.

| Split calls | Result |
| --- | --- |
| 0044E986, 0044E9B8 | Set the first two endpoints |
| 0044E9F6, 0044EA28 | Replace the endpoints with the second pair when +1C0 is zero |
| 0044EA59, 0044EA8B | Consume the same pair into a different local when +1C0 is nonzero |
| 0044EACA, 0044EAFC | Replace both endpoints for the upper half |
| 0044EB3A, 0044EB6C | Replace them again for the fourth pair |

At 0044EB92 through 0044EBAD the selected endpoints A and B produce `A + (B - A) * factor`. The multiply at 0044EBA1 uses +1D4. No clamp appears in this expression. The reader's helper accepts the three inputs explicitly. It does not guess which gameplay property sets the threshold, flag or factor. The original converts text through floating point. The integer component grammar is limited to the archived corpus.

The independent check compared sequential writes to pair indexing, then compared two equivalent interpolation formulas using 34 archived lists and one synthetic list, selectors 18 and 19, fields 0, 1 and -1 and factors 0, 0.25, 1 and 1.5. All 840 checks passed. These are arithmetic and file checks, and no original function ran. Both `motion_synthetic` and `motion_corpus` cover malformed input, duplicate ordering, source round trips and interpolation boundaries, and both passed in the 14/14 Release Win32 and x64 CTest runs on 2026-12-15 using manifest-verified private files, recorded in [PARITY.md](PARITY.md). These are reader results only. Floating-point parity with the x87 implementation, collision and ground behavior remain open.

## Unresolved physics work

- [PlayerStart](ZON-SPEC.md) construction passes zero Y before physics. The first terrain contact, grounded height, collision hull and camera offset still need tracing.
- [Sound references](AUDIO.md) cover the footstep and splash slots. The mapping from a surface or animation step to a slot remains unknown.
- [SClientPhysics](VTABLES.md) has a table at 005C1694. Its field consumers, per-model bounds, surface codes and hard-coded tuning remain unverified. Neither the actor's Size nor the visual mesh alone establishes a collision shape.
