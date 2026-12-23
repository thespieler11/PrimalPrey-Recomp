# December registration, child keys and attachment inputs

## Verified

**A repeated registration is a weaker explanation for face 608.** The reviewed object wrapper checks a flag and the parent list checks pointer identity. Both paths can supply the same descriptor address, but the renderer still needs positions in the saved box. In a new offline control, **0 of 27** marked positions from the candidate child were inside the box with the saved local transform and an identity incoming matrix.

### Which pointer reaches the queue?

These are static paths in the pinned image, using the matching x86 libraries on EVE. Offsets are hexadecimal. The object, its descriptor, its model instance and its list node are different addresses.

| Stage | Evidence |
| --- | --- |
| Registration | 00413C0C rejects null and skips registration if byte +140 is nonzero (00410AB1, 00413C4C). It passes flag 3 and the object to parser +20C at 00413CD5. The path writes 1 to +140 through 00413CFF and 0040E9DA without checking insertion success. |
| Cell insertion | Mode 2 at 004E6310 converts two coordinates and calls +208 at 004E634B. Table 005C4AE4 +208 is 005C4CEC, pointing to 004E6500. Its 12-byte node holds the object at +0, flags at +4 and previous head at +8. The prepend itself has no duplicate search. |
| Dispatch | 004709CD–E0 passes 00424F10 through parser +1F0. The matching method at 00513A50 stores it at +4200. Bit 0 of 3 selects the callback at 00509CE6. Bit 1 permits the callback's object +24 call at 00424F42. The other four reviewed +20C calls at 004E3E78, 004E6121, 004F7F3E and 004F85DC pass flag zero, bypassing this callback. |
| Descriptor | The base constructor at 00409BC4–C05 requests 6C bytes and stores the result of descriptor initialization at object +110. The base +24 method 0040B584 returns that pointer through 0040B9C6–F6. It is reused across calls while the field stays fixed. |
| Queue key | 00509CF9 places the returned descriptor in packet +0 before top-level submission. The first submission arm publishes the descriptor as queue +6C and its child pointer array as +74. The resolver compares these descriptor addresses. See [queue provenance](EVE_QUEUE.md). |

The [static checker](clip_registration.py) examines 20 candidate tables sharing initializer 00409C4A at +80. All 20 point to 0040D46C at +44 and 0040D7E4 at +50. Fifteen use 0040B584 at +24. The other five have these effects. This count does not identify either runtime object.

| +24 implementation | Return and submission consequences |
| --- | --- |
| 004CCB36 | Calls the base at 004CCB53. When object +1AC is 1, sets descriptor +58 to 1 and +5A to 0. This moves the object to the alternate arm. |
| 004BCE82 | Calls the base at 004BCEA2. When object +1CC is 1, writes +5A = 1 at 004BCF76. A descriptor still on the ordinary arm then needs the static gate. |
| 004CC3F3 | Calls the base at 004CC40D. With signed object +1C8 above −1, sets +58 and +5A to 1. |
| 004D93A0 | Every local normal return passes 004D94CF or 004D95CE. Both set +58 to 1 through the descriptor getter. The two +5A values are 1 and 3. The final getter call is 004D97E1. |
| 004DB581 | Returns zero. The top-level loop skips null results. |

For each of the first three, removing the base call, its immediate result store or the final reload independently cuts every normal return path. The only explicit frame-relative write overlapping that local after the base call is the result store. This supports a shared key even when the wrapper edits the descriptor. It assumes returning calls, ordinary stack checks and no indirect replacement. The [alternate arm](EVE_QUEUE.md#alternate-arm-and-packet-lifetime) can forward descendants even though it lacks the reviewed append.

### How attachment affects duplicates

1. **Within a parent.** 0040D4FF–515 searches object +118 from the beginning for the child pointer. The [matching MFC42 image](clip_runtime.py) at ordinal 2761 follows the list from +4 and compares node +8. A hit skips insertion and goes to the descriptor refresh at 0040D58E. On a miss, 0040D524 calls 0040F950, which uses MFC42 ordinal 1081 to append the pointer. The parent allocates four bytes per current entry for its descriptor array at object +1C.
2. **Between top-level and child lists.** 0040D530 calls 0040EE14 on the child with the parent. This sets child object +114. With the registration byte set and the owner available, 0040EF07 calls 00413D15. It first tries removal using coordinates from object +28, then on failure tries +34. Mode 2 goes through parser +204 and +200 to 004E6270. A match unlinks one node by object pointer. The caller continues without requiring a successful removal. A miss in both cells, a skipped removal or an existing extra node could leave the object independently registered. No such event has been observed.
3. **Publishing the child key.** The base +24 method calls +50 at 0040B970. For an ordinary non-self child, 0040D88E asks that child for its +24 result and 0040D89B stores it into the parent array. The parent publishes the low count word and array at descriptor +5C/+64. With the base implementation on the child, this can be the same pointer returned by the cell callback.

These checks distinguish a repeated object in one list from the same object remaining in two different lists. A successful search in the first list does not establish membership in the second.

### Which values select the renderer path?

On the nonnull model branch, 0040B77F–85 copies object +12C to descriptor +0. The base method sets descriptor +58 and +5A to zero and copies object **+E4** to descriptor **+48** at 0040B899–9F. The initializer at 00409E4B supplies 1.0, and 0040E986 can replace it. Use this source when checking the [parent scale cancellation](EVE_ATTACHMENT.md#assumptions). The submission still needs the enable and queue gates.

The descriptor initializer sets signed +60 and +62 to −1. One later path at 004BF4A0 invokes the parent +44 method **before** writing the following child descriptor fields through 00408E70. A descriptor refresh inside the parent method therefore precedes these stores. A saved pointer to the same descriptor will see the later values on subsequent access.

| Input record | Child descriptor | Write |
| --- | --- | --- |
| +B4 low word | +60 face index | 004BF4BC |
| +A4 dword | +24 first weight | 004BF4D1 |
| +A8 dword | +28 second weight | 004BF4E5 |

For finite weights, 004BF4F0–520 changes a pair of zeroes to approximately (0.001, 0). The second weight remains zero. At 00504366–396 **either zero** takes the fallback. For negative +62 and nonnegative +60, only the synthetic pair (0.5, 0.5) reaches the face route among the four tested pairs. A negative face index also bypasses it. This is a branch test, not evidence of any particular face or weight.

### Where the face and weights come from

On table 005C44D4 the same record pointer passes through three methods. The [image checker](clip_registration.py) verifies these slots and selected instruction sites.

| Slot and target | Necessary conditions on this path |
| --- | --- |
| +68 → 004BD265 | Record present and record +0 different from object +1B4. For unchanged record +4, earlier masks 10, 02, 100 and 400 must all miss and 20 must hit. Equivalently `(flags & 0x532) == 0x20`. At 004BD50C–522 the record is argument two to +9C. |
| +9C → 004BEB0D | Rechecks record +0 against object +1B4. At 004BF034–042 the getter 00416900 returns the address of object +12C. A null model skips +AC. Otherwise 004BF046–058 passes argument two as the sole argument to +AC. |
| +AC → 004BF42E | Record +0 must be nonnull for parent +44 and the three descriptor writes. The local copy at 004BF080 via 004BFBB0 happens **after** +AC returns. It cannot supply the face or weights to this call. |

The record and the constructor argument have separate roles. With a nonnull first argument, constructor 004BC51E stores it at object +1B0 and copies its +84 dword to object +1CC at 004BC5F2. The +24 override reads +1CC at 004BCEAD. A value of 1 there selects type 1, which would need the static gate even for a child. Check this field at callback time. The constructor value alone does not establish its lifetime. Calls between the pointer checks can also change the pointed-to record.

For the proposed 594-face parent, a valid signed +60 is **0 through 593** on this route. It indexes the parent's 36-byte face records. **608** is the later ordinal in the combined emitted list, with a 12-byte stride. They need separate validation. The [blend check](EVE_ATTACHMENT.md#can-a-valid-parent-face-collapse-during-interpolation) covers every candidate parent face without assuming a particular index.

### What selects the scale and group?

**The crash dump holds 16.0 at 005ED758.** The disk initializer there is 8.0. The parser setup supplies a concrete source of 16.

* 004812A7–C4 allocates 473A0 hex bytes and calls 004DB710. The constructor installs table 005C4AE4 at 004DBB5C. Before publishing the parser, 004812EA–F8 passes 16.0 from 005C2A18 to slot +B0. Its target 00513920 writes parser +A4.
* 00481310 calls 004709AA. It publishes the pointer at 0078EFC8 +10 before installing callback 00424F10. The other direct caller at 00405C11 passes null.
* 0047ACA7–B3 retrieves that pointer via 0047094F and 00408DB0. On the success path 0047AF77–80 copies parser +A4 to the global. The dump has the pointer 0F680048 but lacks 0F6800EC, so only the destination value is available. Parser +A4 belongs to a different structure from the attachment record.

The [published pointer and two frame copies](DISPLAY_RECOVERY.md) at 0078EFD8, 001AFC98 and 001AF810 all equal 0F680048. This ties the parser lookup to the saved renderer address. It cannot date the model bindings.

All 20 candidate tables share +18 → 0040B381. On a nonnull input, 0040B402/41A stores the model at object +12C and descriptor +0. The first lookup at 0040B437 uses 005EDA04 (`Normal`). On failure it tries 005ED9FC (`Camera`). 00517840 searches with `_stricmp`, and 00517D20 checks the index before writing instance +10. From the pinned archive the only Normal matches are **parent group 2 and child group 0**. Neither candidate has a Camera match. Both lookup paths converge at 0040B4E6, which passes the global to 00517930 for instance +B8. This agrees with the child's scratch scale if the child descriptor factor is one. It gives a conditional parent attachment ratio of 1/16 with the unit frame numerator.

The parent descriptor has a separate scale source. Under table 005C1EA4 the +90 method 00449BA1 does the following.

1. At 00449BF6–C0F it uses 00418E90 with limits 0 and 1. The reviewed x86 MSVCRT `rand` export masks the result with 7FFF. Division by 32767 gives an interpolation fraction at object +1D4.
2. At 00449F63–76 it requests `Size` through 0044E875 and divides by 100. The property getter reaches a virtual call at 0044EC74. The nonempty path uses `strtok` and `atof`. The selected pair depends on object +1C0 and a comparison to 18 decimal. All four pairs in the archived Gastonia block of `Dinosaurs.sss` are 90 to 130. At 0044EB92–BAD the result is low + (high − low) × fraction.
3. 00449F86 passes the result to 0040E986, writing object +E4. The getter 00425A70 reads it back for +1D8 and +3A0. The base +24 method uses +E4 for descriptor +48. A later +60 update at 0044AFCA–B009 subtracts +3A4 if current scale exceeds +3A0. The initial +3A4 at 00448E8E is about 0.01. The target +3A0 itself can change at 0044BF7B–FD8.

Run the existing `--selection`, image and runtime checks below. The [reader](clip_attachment.py) checks the script digest, object and size pairs, then evaluates each 15-bit input with 24-bit nearest rounding. The initial scale range is **0.89999998 to 1.29999995**. This is a conditional lookup by matching object and model names. No script or model data was extracted to disk.

### Independent submission control

The [stream reader](clip_stream.py) composed the captured local matrix with identity, then applied the reviewed loader axes and SSE point order to all 27 marked child positions. None lay inside the saved XYZ box. The control uses neither the fitted dimension pair nor the empty-tag x87 values. Both previously fitted incoming transforms still reproduce the six corner inputs and 16 preceding child rejections.

Run the [two December readers](EVE_DECEMBER.md#results), then from the same lane root use

```powershell
python -B Docs/stability/clip_image.py --trace
python -B Docs/stability/clip_runtime.py "$env:windir\SysWOW64\msvcrt.dll" --mfc "$env:windir\SysWOW64\mfc42.dll"
python -B incident.py --lab "H:\Primal Prey Recomp\Lab" --selection
python -B -m unittest discover -s Docs/stability -p 'test_*.py'
```

## Not verified

No runtime class, registration history, duplicate key, child ID, face attachment, weights or dimension words were recovered. A failed registration or removal is a possibility, not a finding. The immediate [saved ordinal fault](DECEMBER_CAUSE.md) and the predicted closing-edge failure at 00528DDF remain separate from the question of how the coordinates arose. No game execution, visual change or fix.

## Assumptions

With the [scale cancellation assumptions](EVE_ATTACHMENT.md#assumptions), a correctly resolved Gastonia property and unchanged initial scale, only **Kx = 1599101824** intersects the three incoming X intervals. The two negative cases need at least 1.31869 and 9.27734 respectively. The positive case includes 6,003 of 32,768 draws in its outward-rounded interval (26765 through 32767). This is a filter, not a probability or a recovered draw. An update that only decreases a positive scale within the initial upper limit preserves the negative-case exclusion. An override, a different object or a non-unit incoming packet requires rechecking it.

At 00512678/684 the signed child +22C value enters the subtraction exactly before rounding. The surviving Kx has spacing 128 and an odd significand, so both half-way endpoints round away. The resulting conditional raw range is **5F505B42–5F505BC0** inclusive (127 integers), and the [final X prediction](EVE_LAST_VERTEX.md) is **7E5A6880**. An ordinary value of 16 in +B8 would be consistent with this transform. It cannot explain the enormous +22C dimension by itself. Neither raw field is confirmed for the parent or child instance at submission.

As a check on possible reuse, none of the 93 loaded module spans in dump stream 4 intersects that numeric range. A leftover address into one of those images would therefore fail the conditional X test. Stream 5 covers no address in the interval, and there is no stream 16 memory map. This says nothing about unrecorded allocations or non-pointer data.

With the same uncached local transform, an intact identity packet, the candidate's marked vertices and the same prepass box, an earlier top-level copy cannot be the source of those marked positions. A different local transform, cached matrix, earlier **nested** submission or changed stream breaks that inference. An earlier ID still needs the [surface retention evidence](EVE_QUEUE.md#how-many-surfaces-were-already-occupied) under the stable scan. Prioritize an actual descriptor +60/+62 and +24/+28 comparison, then the parent +E4 and the child's independent dimension fields. Do not substitute the registration flag for a successful list lookup.
