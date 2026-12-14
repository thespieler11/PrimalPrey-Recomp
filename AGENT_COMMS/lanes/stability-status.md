# Stability lane · 13 December 2026

## Verified

- Started on clean `lane/stability` at `612a487`. Read the five intake docs. Gaming check returned `NOT_GAMING`. Work is offline and read-only against the shared evidence.
- Located five archived WER reports. Four separate earlier sessions share one failure bucket. December's report links to the saved events by integrator ID.
- Compared the captured 256-byte instruction window to the archived image. Traced the saved index and the endpoint slots through the triangle loop using the x86 dump and MSVC DUMPBIN.
- Committed [triage](../../TRIAGE.md), the offline frame check and [settings ledger](../../Docs/stability/SETTINGS.md) in `c2fa85c`. The 32-step clip replay matches all three scratch pairs. Verified three inner direct returns and the four outer return slots against the archive, including three candidate virtual targets. Ten deliberately altered in-memory inputs were rejected by the frame check.
- Prepared [Play-Test cards](../../Docs/stability/BISECT_PLAN.md) and [staged deltas](../../staged/stability/README.md). Independently checked all 189 ledger rows, nine trial hashes by whole-line substitution, coverage of all ten deltas, report headings and local links. No variant files were written into Lab.
- Checked the run directory for a Phase 1 handoff. Only the 12 December legacy run was present. No new A/B run to classify yet.
- Follow-up gaming check with `-Lane stability` returned `NOT_GAMING`. Continued offline. [WER field comparison](../../Docs/stability/WER_CORRELATION.md) in `cf9f0f9` covers 1,156 fields. The matching x86 system DLL maps RVA 884F to SurfaceFlipNotify+0F.
- [Producer analysis](../../Docs/stability/VERTEX_PRODUCER.md) traces the projected pair writer and face gather. All six components are outside the expected range. The arithmetic check covers 20,806 pairs across three target sizes. [Ranked cards](../../Docs/stability/BISECT_PLAN.md) retain the staged IDs and hashes. Left [ENGINE handoff](stability-to-engine.md) with the data layout and open model-loader questions.
- Checked count and fill traversals against the surviving counts. Verified the 113-member model audit, all nine ranked card IDs and keys, local links, and rejection of 14 altered in-memory frame or coverage inputs. No staged setting changed.
- Read ENGINE `fdb0c83` via Git and independently checked parser/texture RTTI, the hunt caller, the +98 producer input and both 1152 × 864 rectangles. The remaining disk-to-runtime mapping is in the ENGINE handoff.

## Not verified

No gameplay, focus audit, change to the game or Lab, or claimed fix. The trigger, origin of the extreme coordinates, live virtual targets and effective settings remain open. Trial hashes are pre-launch expectations only.

## Assumptions

Next evidence task is to compare the ENGINE loader mapping to the candidate face layout and use actual submitted indices when heap coverage is available. When a Phase 1 result exists, classify by run ID, matched fault and configuration drift. B follows only after a clean A. If the December fault repeats, S1 is the first proposed settings comparison. See the [launcher proposal](stability-proposals.md).

## EVE December rerun and upper clip follow-up

### Verified

- Started level with main at b942209. Lock reported NOT_GAMING. Installed Capstone 5.0.7 and pefile 2024.8.26 for the user. Both requested readers passed. Recorded [results](../../Docs/stability/EVE_DECEMBER.md#results) in 0dd32e2.
- The [exception stack](../../Docs/stability/EVE_CONTEXT.md) corroborates the register context, both 007F control words and the receiver calculation using XMM1–6. The pinned x86 runtime has a wide conversion with a low-dword return. Both X sign reconstructions reproduce the three stored words.
- Read-only image trace passed. The replay covers four lookup choices at 127 limits. First-only predicts a wrong Y followed by 00528DDF on edge three. All 126 stability tests passed. Updated the [ENGINE handoff](stability-to-engine.md).

### Not verified

Only 00528DCA was observed. Missing heap, import cell, actual dimension values and last writers prevent a live root-cause or fix claim. No game launch, capture, game or Lab write, or configuration change.

### Assumptions

With the precision, projection and source-box assumptions, no X and Y rounded scale is shared and none of 5,617,339 captured aligned words fit either set. The two-visit prediction puts the child start at 592. Checked coverage of its proposed face and point addresses. All are absent. Next, distinguish the dimension hypothesis from a stale binding by tracing the lifetime of those fields across queue reuse.

## EVE queue allocation follow-up to 6187974

### Verified

The [allocator trace](../../Docs/stability/EVE_CONTEXT.md#does-allocation-clear-the-queue) checks both AF04 requests, MFC42 ordinal 823, malloc and the successful selector-1 HeapAlloc path. The recorded selector is 1. This path passes flags zero. Checked all four candidate dimension pairs against coverage. The whole page is missing. Reran both readers, static image and DLL checks, replay and all 126 tests successfully.

### Not verified

No proof of allocation-time state, residual bytes or a stale binding. No game launch, new capture or fix.

### Assumptions

A slot last sized by a normal root retains equal dimensions unless overwritten. Under the recovered projection model that history fails. Distinct values in a never-sized slot remain possible. Next compare child-list binding and point submission lifetimes with ENGINE's ownership analysis.

## EVE repeat and final vertex check

### Verified

NOT_GAMING. No incoming main revisions. Repeated the requested user install, both readers and archive checks in 1682435. Traced the two binding counts against ENGINE, checked the last x87 writers and reproduced Tx from two empty-tag payloads. [Results and optional four-byte check](../../Docs/stability/EVE_LAST_VERTEX.md). Static trace, runtime check, replay and 131 tests passed. The optional comparison stopped at the missing binding on the archived dump.

### Not verified

The live binding, actual payload writers, scale and index triplet are unobserved. No game launch, new capture, game or Lab write, or fix claim.

### Assumptions

With intact final-vertex residue and common scales, ID 371 cannot be on face 608. Checked earlier connectivity for the conditional two-visit result. None of its 16 earlier child faces uses that point, so its sign remains open. Only two of 108 Y scales reach signed overflow at the last vertex's modeled upper bound. An ordinary final Y would contradict this model.

## EVE marked vertex selection

### Verified

NOT_GAMING. Branch already contained main. Repeated the user install and both requested commands in 21a93f4. Ran both readers again, the [selection check](../../Docs/stability/EVE_SELECTION.md), static image trace, runtime check, clip replay and 137 tests successfully. The numerical example matches all six inputs and earlier child rejections. Same positions at 64 × 64 give 53–84. Updated ENGINE handoff.

### Not verified

No live transform, selected record, actual dimension pair or first bad write. No game launch, capture, configuration change or fix. The second lookup failure remains a prediction.

### Assumptions

The three-scale result needs stable marks, the two-visit candidate and shared affine transformation within 1/128 per axis. The tighter pair counts also need uniform scaling. Started tracing parser +47364. The growth block copies the stream before republishing it at 004F321A. The producer at 00501E46 computes a 24-byte destination and branches on +BC and +6C. Next check the transform and subsequent writes on those branches.

## EVE source stream and SSE replay

### Verified

NOT_GAMING. No incoming main commits. Repeated the user install and both requested readers in 349b230. Traced three position loops, cursor advances and later group writes. Nine dispatch cells and five complete scratch products match. [Both SSE examples](../../Docs/stability/EVE_STREAM.md) reproduce all six inputs and earlier child rejections. Reran the readers, selection check, static trace, runtime check, replay and all 143 tests successfully.

### Not verified

No evidence tying scratch to a specific queue record, no live dimensions or incoming transform, and no first bad write or fix claim. No game launch, capture, game or Lab write.

### Assumptions

The conditional incoming scale and cursor bounds require the same candidate, stable storage, applicable transform path and no intervening submission. Checked the direct parent copy against 171 root frames. The bound excludes that case under the stated assumptions. Traced the three scale builders to six current or interpolated division sites plus a unit-scale fallback. Next bound the scale ratio on paths where the other factors preserve length.

## EVE attachment comparison and root packet

### Verified

NOT_GAMING. The branch had no incoming main commits. Repeated the user install and both readers in 6a2dbd7. [Attachment comparison](../../Docs/stability/EVE_ATTACHMENT.md) found one exact local translation match across 3,376 records, the independently predicted child. The other two scratch vectors match a different record together. Both candidate lengths round to one throughout. Reran both readers, selection, static trace, runtime and replay checks successfully. All 146 tests passed.

### Not verified

Scratch age, execution of the face route, the parent descriptor, live indices and both dimension words remain unresolved. The second lookup failure is a replay prediction. No game launch, configuration change, new capture or fix.

### Assumptions

With stable scratch, valid groups and length-preserving companion transforms, prioritize 00504885. The denominator cancels against the same parent local factor. Started the packet lifetime check. Both submission callers initialize identity and the reviewed arm restores its position matrix and scale. The second matrix save overlaps the next depth by one dword outside the position save. Next check whether either caller can bypass the normal restore or reuse a different position matrix before the root append.

Follow-up to b259a3b. With ordinary returning calls the only normal exit reachable after 0050306D or 00504BB2 passes both restore sites. The trace now checks that property. Pre-append and alternate-arm reuse remain open.

## EVE alternate submission and surface retention

### Verified

NOT_GAMING. No incoming main commits. Repeated the user install and committed both reader results in ffa76ce. [Queue follow-up](../../Docs/stability/EVE_QUEUE.md) checked 4,919 alternate-arm instructions, 65 direct packet reads and one direct packet store at +0. The temporary descriptor at 004FDDB2 has type 2 and zero children. Both timer calls import timeGetTime. Thresholds in the dump are 0 and 100 ms. The two readers, selection, static, runtime and offline replay checks passed along with all 153 tests.

### Not verified

The actual queued descriptor, callback result, child ID, prior surface occupants, timestamps, independent dimension words and first bad write remain unavailable. No game launch, capture, configuration change or fix. A one-lookup correction still predicts a closing-edge fault at 00528DDF.

### Assumptions

Unchanged descriptor fields exclude the temporary caller from direct append and recursion. Stable root 4 and slot 4 require one or more retained lower surfaces for child IDs 1–3. Only 5 fits without retention. Started checking earlier list reuse. 00509C89 reads a head from parser +71F0. 004E6537–5A prepends a node without a local duplicate test. Next check whether repeated cell visits or repeated registration could supply an earlier match before the direct child submission.

Follow-up to e8b6555. Verified all three reviewed cell-list sequences test and set the same marker index. With intact markers and 16-bit IDs, repeated cell visits alone cannot produce an earlier duplicate. Registration and callback key uniqueness remain unverified. Next trace the callers of the 004E6500 insertion routine for duplicate suppression.

## EVE registration and identity control

### Verified

Both lock checks returned NOT_GAMING. No incoming main commits. Repeated the user install and both readers, recorded in cea172c and 049ff4b. [Registration trace](../../Docs/stability/EVE_REGISTRATION.md) connected the callback to the child array and the parent scale to object +E4. Verified the MFC42 pointer search on the pinned x86 library. The identity control put 0 of 27 marked child positions in the saved box. The default readers, selection, static, runtime and replay checks and all 156 tests passed.

### Not verified

No actual duplicate, removal failure, live callback, child ID, weights or dimension fields established. The 00528DDF result remains a replay prediction. No game or Unity launch, new capture, configuration change or fix claim.

### Assumptions

The identity exclusion needs unchanged scratch attribution, uncached submission, marks and box. It does not exclude an earlier nested submission. Started checking the five +24 overrides. Three contain direct calls to 0040B584. Next distinguish which preserve the returned descriptor, scale and child list, and which bypass the base path.

Follow-up to 85f54ca. Three overrides must reload the base pointer on ordinary local returns. The fourth sets +58 to 1 and the fifth returns null. The static and runtime checks and 157 tests passed. The actual class and any indirect field changes remain unknown. Next trace the input record behind the attachment weights and face index at 004BF4B5.

## EVE attachment dispatch and blend check

### Verified

Lock checks returned NOT_GAMING. No new main commits at start. Repeated the per-user install and both readers, recorded in 5197403. Traced [attachment dispatch](../../Docs/stability/EVE_REGISTRATION.md) through +68, +9C and +AC. The separate [normal check](../../Docs/stability/EVE_ATTACHMENT.md) cleared 101,574 endpoints and 8,633,790 face and frame-pair intervals, including 146 directed rounding checks. Default readers, selection, image, runtime, replay and 161 tests passed.

### Not verified

Live face selection, record contents, second normalization and projection dimensions remain unknown. No game or Unity launch, new capture, file deployment or fix.

### Assumptions

Applies to valid candidate faces and convex two-frame blends under the saved precision. Next check the scale source. The 00449F86 setter receives the result of a Size lookup divided by 100.

Follow-up to 85837bc. Verified the dump global 005ED758 is 16, the two archive group keys match and all four Gastonia Size ranges are 90–130. Both readers, selection, image, runtime, replay and 162 tests passed. Under the [documented binding assumptions](../../Docs/stability/EVE_REGISTRATION.md#assumptions), only the positive X case survives the initial scale cap. The actual draw, later setters and missing heap words remain unverified. Started tracing the global's source to 0078EFD8 → 0F680048. Its +A4 is absent. Next check the source's initialization and later writes against the binding order.

The parser setup passes 16 to +B0 before publishing the pointer. Both frame copies and the global agree on the parser. The conditional X interval misses all 93 loaded module spans. Next check whether the two fitted orientations still pass with scale restricted to the script's discrete draws. Nearest draws to the printed first-row norms are 30583 and 30576. These are numerical starting points only.

## EVE discrete draws and parent spans

### Verified

Lock checks returned NOT_GAMING. No incoming main commits at start. The per-user install and default readers passed, recorded in d7d4f74. Both constrained examples match all six child components. The [parent check](../../Docs/stability/EVE_STREAM.md#discrete-scale-and-parent-box) tested 101,574 cases per fit. Only 15 and 13 matched X. None also matched Y. Selection, parent fit, image, runtime, clip replay and 166 tests passed.

### Not verified

No runtime draw, matrix, parent frame, dimensions or initiating write identified. The second read at 00528DDF remains a replay prediction. No game or Unity run, deployment, capture or fix.

### Assumptions

Two visits, matching archive, local scratch and marks, common face attachment with parent +B8 = 16, stored frames and 1/128 error per endpoint. Next narrow the possible script draws using the final SSE point evaluation separately from matrix composition error.

## EVE attachment position

### Verified

The [extended parent test](../../Docs/stability/EVE_PARENT.md) found 15 shared X translations and 288 conditional script draws. It checked the positive orientation without choosing a fitted draw. After X placement and all three widths, 93 combinations remained. None cleared Z placement. Closest gap 4.0101 against 0.25 allowed. The full parent reader, image, runtime, replay and 171 tests passed.

### Not verified

No actual draw, frame blend, weight range or stale dimension established. Wider exploratory margins admit additional cases. No game launch, new capture or fix.

### Assumptions

The result depends on the stated precision, positive scale and transform bounds, a stored frame, convex weights, and correct scratch and last-point attribution. Began checking blend candidates. Reading the first signed-word array in each of eight animation records as frame IDs gives 164 distinct adjacent pairs, all consecutive. Next verify the key layout against the loader before interpreting interpolation results.

The image dispatch at 0051B798 checks the .FMF extension. The other path calls slot +8 at 0051B889. Constructor 00519010 installs 005C52BC, whose +8 points to 005195A0. Continue at that archive reader's animation array copies.

## EVE animated parent and projection controls

### Verified

Both requested readers passed at 94945ef. Results committed in 9fbf33c. The [blend analysis](../../Docs/stability/EVE_BLEND.md) traces the key and duration arrays into the playback fields. At 1463/2048, only 26 → 27 and face 20 passed the shared placement test. The synthetic fit predicts the older polygon at 591 using the saved projection. It fails to regenerate the X projection. Across 513 fixed-weight samples, two reproduce all four X words with rebuilt terms. Neither reproduces the saved terms or endpoints. Image, runtime, replay, stored-frame and sampled checks passed, with 176 unit tests passing. Correcting only the first point lookup still predicts a second ordinal read at 00528DDF.

### Not verified

No live playback, queue dimensions, source of the extreme scales or fix established. No game launch, capture or change to the installation.

### Assumptions

The same parent and child visits, positive scale, signed frame indices, shared blend and convex attachment apply. The earlier polygon may be stale. Started checking the rotation table to constrain the fitted parent orientation independently of its box.

## EVE angle table

### Verified

The [single-rotation check](../../Docs/stability/EVE_BLEND.md#independent-check-against-the-captured-angle-table) found all 16,385 quarter-wave entries. None of the 513 reconstructed matrices retained a scaled pure sine. Both default readers, the 1463/2048 sample, image, runtime, replay and 177 tests passed.

### Not verified

The combined orientation, actual angles and scale source remain open. No capture or game launch.

### Assumptions

This check isolates one rotation about each axis with a single uniform scale. The actual blended path contains two rotation calls. Traced the first back to the three group angle writes at 0051CCF9, 0051CD7C and 0051CDB7. Next reconstruct the group 2 angle calculation and apply the +54 method before testing descriptor angles.

## EVE combined rotations and child projection

### Verified

Default readers at 107ef7c passed and were recorded in 3702df5. The [new pose replay](../../Docs/stability/EVE_POSE.md) reproduces the saved box, the older polygon at 591, X rejection of 592–607, the six signed components of 608 and the conditional final X/Z. The correction is a quarter turn followed by transpose. One of 81 nearby tick and size combinations matches all endpoints at fixed translation and fraction. One rounded scale per axis fits this example. The raw pair is absent from 1,063 verified archive members and the tested top-level texture conversions. Both readers, image, runtime, replay, stored-frame control, pose and 183 unit tests passed.

### Not verified

No live pose, first bad write, allocator history, shadow toggle effect or fix established. The game was never launched. No capture.

### Assumptions

The fitted pose uses two visits, the selected group order, an identity root packet, a shared fraction and attachment weights, matching scratch and saved receiver terms. Started a queue lifetime review. A preliminary search for the literal receiver displacement +47294 in executable sections found 36 candidate instruction references. Two stores at 004F367A and 0050D296 publish arrays. The other three candidate stores are 004DBBB6, 004DCDD8 and 004DD57F. Next check those three against complete instruction boundaries and register definitions. This scan does not cover computed aliases.

## EVE queue lifetime

### Verified

The two default readers passed at 204a34f and their results were committed in d91c000. The [lifetime review](../../Docs/stability/EVE_LIFETIME.md) verifies the three clears and two publication paths. The post-draw pass has 36 explicit stores through other parser buffers. The saved status pointer predicts root +0C for the actor path. No part of the 80-record allocation is captured. The pose, image, runtime, replay and 192 unit tests passed. The original dump used as a negative control stops at the missing binding.

### Not verified

No live child ID, first bad write, evidence that the slot was never sized or fix established. The optional matching-heap path has synthetic positive tests only. No game launch or capture.

### Assumptions

The lifetime inference assumes stable nonaliasing records and the same allocation. The fitted scales need unequal dimensions. A record previously sized as a root would need another writer to reach that state. Next trace writes through the root's embedded vector at +20C and its transform helpers to bound the remaining indirect writes near +228.

## EVE receiver and prepass writes

### Verified

Both requested readers passed at 46067c7. Results committed in 42cbb9a. The [receiver review](../../Docs/stability/EVE_VECTOR.md) tracks both resets and the two append helpers. Direct header writes end before the dimensions. Six modeled spans are disjoint. Image, runtime, replay, pose, queue and 199 unit tests passed. The original dump used as a second input stopped at the missing binding.

### Not verified

No heap confirmation, child ID, first bad write or fix. The 144-byte surface output has no recovered base. No game launch or capture.

### Assumptions

With current loop residues and default growth, the input uses 64 of 160 bytes. The prepass flag values 0 and 1 cannot directly supply either fitted dimension. Next check the model preparation predictions for vertex marks beyond each flag allocation, including generated groups.

## EVE prepared vertex flags

### Verified

Receiver checks committed in 3d7bb59. All 84,486 predicted corners fit their flag arrays. Largest group 4,608 corners, largest flag array 3,248 bytes. All 200 tests passed.

### Not verified

No runtime tuple contents or first writer. No generated faces predicted in the archive. No fix, game launch or capture.

### Assumptions

The group bound assumes at most one tuple per corner. The count store at 0051D0FF and the prepass read at 00512C6F fit. Next trace the temporary tuple allocation and copy lengths before the +1C publication.

## EVE tuple preparation and first crossing

### Verified

At 9aced5b the default readers passed, recorded in 74d205f. The [tuple and axis replay](../../Docs/stability/EVE_TUPLES.md) checks the scratch allocation, both corner paths and the group copy. No modeled group exhausted the scratch allocation. The fitted X alone reproduces the first upper lookup on 608 edge two. Point 18 is the only negative X among used child IDs. All 146 signed projection samples agreed with the interval calculation. Both readers, image, runtime, pose, queue, replay and 209 tests passed.

### Not verified

No complete aligned match for either selected group's two modeled arrays within one dump range. No live child dimensions, first writer or fix confirmed. No game launch or capture.

### Assumptions

The geometric test uses the same fitted pose, caller layout and X bound 127. Archive replay assumes intact group order and UVs. Next compare possible earlier allocation contents at the candidate slots against the fitted dimension words.

## EVE prior tuple contents

### Verified

Tuple and axis replay committed in 12f5ac6. Zero fitted pairs in 41,817 index, 76,821 tuple and 61,717 scratch windows. One scratch request could cover the full queue. All four same-base candidate offsets were written and missed. The pose and queue checks and 210 tests passed.

### Not verified

No allocator history, untouched tail data or first writer confirmed. No fix, launch or capture.

### Assumptions

The reuse test requires intact reconstructed bytes. Next compare allocation order and neighboring block sizes for the two queue publication paths.
