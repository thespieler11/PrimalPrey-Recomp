# December 13 · what the saved exception stack adds

## Verified

**The crash thread has a second, usable floating-point snapshot.** The minidump exception stream has AA padding in both floating-point areas. The same exception also appears in the thread's saved stack, with both x87 control words intact. This is distinct from the later thread-list register snapshot. The default CrashDumps copy has the same SHA-256 as the Lab dump, so it adds no heap coverage.

### Matching the exception

The [reader](clip_dispatch.py) uses only the pinned incident. The thread list selects thread 74D4 and its stack at 001AE7D4, length 182C hex. Both the stack descriptor and memory list must give identical bytes over the entire comparison. Two consecutive pointer pairs at 001AEC4C and 001AEC54 lead to the same addresses.

| Saved address | Match |
| --- | --- |
| 001AEC5C | x86 exception record, C0000005 at 00528DCA, two parameters, read at 00000260 |
| 001AECAC | 716-byte x86 context. Flags 0001007F and all 16 dwords from GS through SS match the exception stream, including ESP, EIP and EDX |
| 001AECC8 / 001AED78 | Legacy and extended control words both 007F. Precision is 24 bits, rounding to nearest |
| 001AED90 | MXCSR 9FBB, nearest rounding, flush-to-zero enabled |

### Projection cross-check

The full XMM0–6 pattern required by the original reader **fails**. XMM0 lacks the expected duplicated Z and W. The new check uses only the lanes surviving in XMM1–6 and corroborates them against separate data. It requires the 12 method slots, current receiver loop checks, direction, repeated active box and a valid exception copy.

- At 005BB840, XMM4–6 broadcast the source XYZ components. All 12 lanes agree with 007AE5C0–C8. XMM3 holds a candidate translation of (−41.4652862549, 39.2738304138, −47.9834365845) with W = 1. Its X agrees with the unique active-box and receiver estimate.
- XMM1 retains the Y product. XMM2 retains the Z product with translation added. On a pure X rotation the input X contributes nothing to output Y and Z. Adding the two registers with binary32 rounding recovers both outputs. The independent active-box X span and XMM3 recover X. All three agree with the globals at 007AE580–88.
- Searching positive binary32 coefficients below one for each surviving product gives unique paired magnitudes of 0.0125187607482 for projected Y and 0.00747021147981 for projected Z. The Y coefficients have opposite signs and the Z coefficients agree. A rounded interval admitting multiple coefficients fails this check.

### Conversion implementation

The [runtime check](clip_runtime.py) reads the x86 file as data. Its SHA-256 is `EE42755429A48F9101D014BFB0E6B9A8C639D28EEBE954DB928476D38271FC63`. Version 7.0.26100.9711, image size C7000, timestamp ACFF24F7 and checksum D0390 match the recorded MSVCRT module. The local export at RVA A0B30 has a straight-line return path. It selects truncation, performs a **64-bit** integer store at A0B49, restores the previous control word, and loads the low dword into EAX at A0B4F. EDX gets the high dword. The game stores EAX.

Under this implementation the positive-scale third X spill of 2,149,720,320 becomes the signed value −2,145,246,976. The corresponding negative-scale reconstruction also reproduces all three X words. A signed-32 saturation model is inappropriate for this local implementation. This result is independent of the identity of the model.

### Two adjacent-slot reads

The [replay](clip_replay.py) now evaluates the two upper copies independently. For every integer limit from 1 through 127 the observed decreasing second edge puts the low point in the right slot. The increasing closing edge puts the high point there. The neighbor on the right is always saved EDI = 608. The neighbor on the left references the updated right point, whose first word is X.

| Hypothetical point-level Y reads | First predicted read through 608 | What happens at limit 127 |
| --- | --- | --- |
| Neither or only the second | Edge 2 at 00528DCA | Stops before upper bisection |
| Only the first | Edge 3 at 00528DDF | Edge 2 silently takes zero for high Y and yields (127, −1046475049) |
| Both | Neither | Edge 2 yields (127, −1046474985) and edge 3 yields (127, −1040962531) under wrapped arithmetic |

Only the first stop was observed. With both point-level reads the wrapped and wide controls still predict vertical rejection as detailed in [the earlier replay](CLIP_REPLAY.md). No executable or settings were changed.

### Does any captured word fit a dimension?

The incident reader tested 5,617,339 complete, four-byte-aligned words across 1,556 memory descriptors. **Zero X hits and zero Y hits** against the conditional scale sets below. For each little-endian signed value d it looked up the binary32 rounding of d − 1. Alignment follows virtual addresses. The search excludes partial words, descriptor boundaries, unaligned storage and uncaptured memory. This rules out recovering even a stray aligned copy of either proposed dimension this way. It cannot rule out values held only in the missing objects.

The [two-visit prediction](EVE_DECEMBER.md#results) would place IDs 357, 358, 359 at point addresses 0EC59E70, 0EC59E78, 0EC59E80. No descriptor overlaps those 24 bytes or the twelve bytes of face 608 at 0EB76CA0. In a more complete copy of this event, validate the binding and read the actual IDs before using any predicted address.

### Does allocation clear the queue?

The [image check](clip_image.py) verifies both AF04 requests and the jump at 0059AACE through 005C0534 to MFC42 ordinal 823. The x86 MFC42 file on EVE matches the dump's version 6.6.8063.0, image size 13C000, timestamp BC38BA7E and checksum 14026E. SHA-256 is 893811154DDEF2F99C2E91CCC46C942243AFB64573A079D64852348306545194. The [runtime check](clip_runtime.py) follows the first successful path in the two pinned files. Addresses below are module-relative.

1. MFC42 ordinal 823 at 2D4A0 forwards the size to MSVCRT malloc at 2D4AF. A nonzero return takes the branch to 2D4F3 and returns the same pointer.
2. The minidump contains **selector 1** at MSVCRT +BEBA4 and a nonzero heap handle at +BDB68. These are fault-time values. With that state, malloc at 48A30 passes the nonzero size unchanged through 48A79–88.
3. At 48AB7–C0 the arguments to HeapAlloc are the heap handle, **flags zero**, and AF04 bytes. This path requests no zero fill. The successful branch at 48ACA returns without clearing the buffer.

The [reviewed constructor, reset and append](CHILD_PROJECTION.md#what-writes-the-dimensions-before-recursion) leave +228 and +22C untouched. The normal root stores set them equal. For this event root 4 at 0E8B78D4 implies base 0E8B7014. The entire six-record span and the count prefix fit within 0E8B7000–0E8B7FFF. None of this page was captured.

| Eligible child | Y at +228 | X at +22C |
| --- | --- | --- |
| 1 | 0E8B746C | 0E8B7470 |
| 2 | 0E8B769C | 0E8B76A0 |
| 3 | 0E8B78CC | 0E8B78D0 |
| 5 | 0E8B7D2C | 0E8B7D30 |

Use these addresses only for the same exception. Derive the queue again on a different occurrence. Resolve the root's list pointer and first signed ID before attributing any values to the emitter.

### Reproduce offline

From the stability worktree use the [two EVE commands](EVE_DECEMBER.md), then run the following in PowerShell. The image reader also recognizes the shared installation from a PP-lanes checkout.

```powershell
python -B Docs/stability/clip_runtime.py "$env:windir\SysWOW64\msvcrt.dll" --mfc "$env:windir\SysWOW64\mfc42.dll"
python -B Docs/stability/clip_image.py --trace
python -B Docs/stability/clip_replay.py
python -B -m unittest discover -s Docs/stability -p 'test_*.py'
```

## Not verified

The loaded import cell, live conversion target, actual projection matrix, face triplet and emitting dimensions remain missing. The register evidence cannot time the last writer of XMM1–6 or prove that precision was unchanged during vertex production. No live correction, display transition or gameplay was tested.

The allocation-time selector, actual dispatch, initial contents and previous owners are unknown. An allocation without a clearing request can still return zeroed memory.

## Assumptions

If these controls and surviving receiver terms apply to the emitting visit, both translations constrain the pre-clamp terms to a binary32 grid of 2⁻¹⁸. Under [the 24-bit product model](PROJECTION_PRECISION.md), the observed X triple leaves 26 signed rounded scales after the box check. The Y triple leaves 108 positive rounded scales before checking the actual source. Negative Y fails the spacing test. **The sets do not intersect.** This excludes a single shared scale, including an identical fill word in both dimension fields, under those conditions. Distinct stale dimensions remain possible. This is a necessary-condition test. No combination has been established as the original pair.

The minimum separation between the two rounded scale sets is 9,349,120. For each of the 108 Y scales the checker found separate binary32 Y/Z points inside the recorded box that reproduce the three required normalized inputs. It tries each Z endpoint and their rounded midpoint, then searches Y monotonically. This establishes arithmetic feasibility within the box, without requiring the actual mesh to contain these points. The X and Y witnesses need not describe the same geometry.

The normal root history cannot supply these unequal scales without a later write. A never-sized child with distinct residual words remains possible. The next discriminating evidence would be the two signed dimensions at offsets +228 and +22C of the same emitting child, plus the submitted triplet. Compare the two dimensions separately, then check the indexed points against the caller copies. A bad binding or changed storage remains a competing explanation.
