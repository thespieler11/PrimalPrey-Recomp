# Stability → Engine · projected triangle 608

## Verified

- [Blended example](../../Docs/stability/EVE_BLEND.md) at 26 → 27, fraction 1463/2048 and file face 20 agrees with the fitted child matrix. Only ordinal 591 of the 592 modeled parent faces matches the saved older polygon. Parent box error reaches 0.005859375. Rebuilding the X projection fails. Two nearby samples reproduce four projected X words with different multipliers and translations. Require the actual endpoints as a separate check. Check +68, +6C, +BC and packet +A0 on matching evidence. The parser +4230 value is absent.

- The [expanded parent check](../../Docs/stability/EVE_PARENT.md) retained 93 combinations through all three widths and the X attachment check. None passed Z placement with convex weights on a stored frame. First check instance +68/+6C and +BC, then child descriptor +24/+28. The current nonzero gate alone does not establish weights in [0,1].

- [Discrete draw controls](../../Docs/stability/EVE_STREAM.md#discrete-scale-and-parent-box) reproduced the child for 30583 and 30576. With those specific matrices and parent +B8 = 16, no stored parent frame matched both X and Y widths. The rounded face basis preserves orientation throughout the stored-frame census. Prioritize a positive determinant for an ordinary uncached positive-scale root.

- [Scale binding](../../Docs/stability/EVE_REGISTRATION.md#what-selects-the-scale-and-group) found 16.0 in dump global 005ED758. All 20 +18 slots use 0040B381. Normal selects parent group 2 and child group 0 in the archive. The Gastonia Size property would initialize object +E4 between 0.90 and 1.30.

- [Parent geometry](../../Docs/stability/EVE_ATTACHMENT.md#can-a-valid-parent-face-collapse-during-interpolation) clears the first normalization for all 594 candidate parent faces and 8,633,790 frame-pair intervals under the stated model. The [attachment record](../../Docs/stability/EVE_REGISTRATION.md#where-the-face-and-weights-come-from) goes through 005C44D4 slots +68, +9C, +AC. Check the parent face index at child descriptor +60 separately from combined ordinal 608.

- [Registration follow-up](../../Docs/stability/EVE_REGISTRATION.md) traced 005C4CEC to the mode-2 insertion wrapper. The flag-3 cell callback and the parent array both use object +24 virtual dispatch. Fifteen of 20 reviewed tables return the base descriptor at object +110 through 0040B584. Object +E4 feeds descriptor +48. The identity control with the same saved local matrix put 0/27 marked points inside the saved box.

- [Submission and reuse](../../Docs/stability/EVE_QUEUE.md) narrows the two callers. 004FDDB2 supplies signed words (0, 2, 0) at +58/+5A/+5C. These miss the queue gate and child loop. In the alternate arm 00509A73 writes only packet +0 before 00509A7A. The dump contains the type-0 and type-1 refresh thresholds of 0 and 100 ms respectively.

- [Attachment follow-up](../../Docs/stability/EVE_ATTACHMENT.md) found exactly one 007AEAF0 translation match in 3,376 records, the predicted child. 007AE440/400 together match a record outside the candidate pair. Only the face-based scale builder lacks direct references to both vector bases. Both earlier root packet builders initialize identity and +84 to 1.

- [Submission and SSE follow-up](../../Docs/stability/EVE_STREAM.md) checked all three position loops. Queue +14 copies the incoming matrix. The three loops use EBX for XYZ. Five scratch products match byte for byte, including a local scale of 16. Both fitted SSE examples still reproduce the six inputs and the 16 preceding child rejections.
- The [offline selection example](../../Docs/stability/EVE_SELECTION.md) reproduces all six corner values and rejects the previous 16 child faces. Keeping the source positions fixed and using 64 × 64 instead places all components at 53–84. The example uses fitted scales and is not a live observation.
- [Point binding and x87 residue](../../Docs/stability/EVE_LAST_VERTEX.md) confirm the point setter receives capacity, the face setter receives the emitted count, and both point counts are 372. Empty-tag slots 4 minus 3 reproduce Tx exactly.
- The [EVE allocator trace](../../Docs/stability/EVE_CONTEXT.md#does-allocation-clear-the-queue) joins the two AF04 requests to MFC42 ordinal 823 and MSVCRT malloc. At the recorded selector of 1 the successful path requests no zero fill. The queue page containing all four candidate dimension pairs is absent.
- [EVE incident results](../../Docs/stability/EVE_DECEMBER.md#results) select the zero-counter branch for 607. [Exception stack and arithmetic](../../Docs/stability/EVE_CONTEXT.md) show x87 007F twice and an independent XMM1–6 receiver match. The offline replay predicts that a first-only change leaves the second lookup reading through 608 on the closing edge.
- Read ENGINE `fdb0c83`. Rechecked both type names, matching parser pointers, the outer return and both 1152 × 864 rectangles. The conservative 0–125 check includes your expected 0–124 interval. All 20,806 normal pairs across the three texture classes skip the upper branch.
- [Producer trace and missing ranges](../../Docs/stability/VERTEX_PRODUCER.md) and [offline reproducer](../../incident.py) use the original 1.0.0.1 image at 00400000. Candidate sequence by VA is 00512E30 → 005115E0 (matrix), 005128D0 → 005124E0 (count), 00512570 (project and index), then 00529933 → 00529457 → 00528E70 → 00528CB0. These calls form successive stages. Only the rasterizer and its callers are active at the fault.
- Triangle 608 of 628 uses record 0EB76CA0. The submitted point count is 372. All six gathered components exceed the expected magnitude for the candidate 64 × 64 pass. The upper clip dereferences saved EDI = 608. No overlap exists with the face or vertex allocations, matrix or receiver in this dump.
- [Model count audit](../../Docs/stability/model_counts.py) checked 113 archived members. Under the proposed disk layout all 84,486 signed index words are in local bounds. No one-to-three-entry header sum matches the observed capacities. Check runtime mesh conversion before inferring asset identity.
- The [native WER site](../../Docs/stability/WER_CORRELATION.md) maps to SurfaceFlipNotify+0F in the matching local DLL. Track it separately.

## Not verified

The model, three live indices, renderer object fields, first bad write, exact actor switch and any earlier focus transition remain unknown. No source symbol names, executable edits, instrumentation or gameplay results are implied.

## Assumptions

If the unchanged Gastonia Size, identity root and scale cancellation tests apply, prioritize **child record +22C in 5F505B42–5F505BC0** and final X 7E5A6880. This interval is a prediction for this incident. Compare the live parent +E4, +1D8, +3A0 and +3A4 before excluding the other X scales. Do not confuse instance +B8 with queue dimensions.

For an earlier match, distinguish a remaining top-level node from a prior nested submission. The former needs a different transform or a failed identity-control assumption. Check child descriptor +60 from input +B4 and +24/+28 from +A4/+A8 at 004BF4BC–E5. A zero pair becomes roughly (0.001, 0), still taking the fallback. These stores follow the parent +44 call. No runtime attachment or failed removal established.

Prioritize the descriptor from 00509CF9 and its descendants over the temporary 004FDDB2 descriptor if fields remain stable. At root 4 and surface 4, a resolved child ID of 1–3 needs an occupied lower surface at root-scan entry. Without one only 5 fits. For any matching evidence distinguish queue +90 time from instance +5C status. Even with type 0, an equal tick or negative signed age can retain a slot. No live child ID recovered.

With unchanged scratch after the predicted child and valid selected groups, check 00504885 first. Look for child descriptor signed +62 negative, +24/+28 nonzero, signed +60 nonnegative and parent instance +10 selecting group 2. Parent +B8 cancels when the same frame length is used in both stages. With the original identity packet and length-preserving rotations, compare root descriptor +48 to the incoming X norm intervals. For 004FDDB2 follow EBP+10 to ESP+C4. The neighboring 1 at ESP+C8 belongs to +4C. No heap or runtime confirmation yet.

The [root-frame bound](../../Docs/stability/EVE_STREAM.md#assumptions) separates a direct parent matrix copy from scaled child submission. With only these two prepass visits, common affine error at most 1/128, convex frame blending and the recorded local matrix on this uncached child, the root X column needs length at least 16.83642. Every incoming child candidate needs at most 9.37039. Check the ratio branches at 00504258, 00504865 and 00504A66 and their interpolated counterparts 0050412B, 00504849 and 005049CA. The middle builder can also receive literal 1.0 from 00504871.

If the two-visit candidate and shared affine transform hold within 1/128 source unit, last X must be 81A58780, 8CED2980 or 7E5A6880. The forward example gives 7E5A6880. If the captured local matrix also belongs to that child, the incoming X column must have length at least 1.22673. Check +14/+24/+34 only after verifying the resolved record and excluding a cache hit. A fresh direct append after root 4 predicts slot 5 and a +98 cursor difference of 341 or 682 under the recorded counts. An earlier duplicate key breaks the fresh-append assumption. Nonuniform scaling retains the affine check but invalidates the tighter uniform test.

If the final vertex shares the scale of 608, all 26 predictions for X at ID 371 differ from all three fault corners. On matching evidence only, compare the final X after checking the binding and all three corners. A hit selects one rounded X scale and three source X predictions for comparison with the +98 stream. No change to capture settings is requested.

Under the two-visit model only one merged pair survives. The child starts at 592 and predicts IDs 357, 358, 359. Check the loaded +98 stream, binding lifetime and child dimensions at +228 (Y) and +22C (X) independently. With unchanged precision and projection, the signed scale sets are disjoint. An equal pair conflicts with this explanation even if both words are enormous. The dump omits the proposed child fields and submitted points.

The highest-value join with ENGINE is the renderer's face and vertex ownership. Your trace agrees on the +98 base into the 24-byte stream. Please cross-reference the model loader's signed index convention and child ID zero semantics with the two traversals at 00512524/43 and 0051286B. Counting and emission end at 372 points, so a fill-only child with extra positive vertex count fits poorly if traversal inputs are stable. No need to repeat the WER or clip analysis.

If matching heap evidence becomes available, first compare the three submitted indices to [0,372) for this incident, using the actual count on a new run. Check gathered pairs against the producer's integer output before assigning a source. Preserve normal visual quality. Route any new capture or change through the lead.
