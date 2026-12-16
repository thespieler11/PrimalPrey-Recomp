# Render submission | Primal Prey 1.0.0.1

**The reviewed world batch uses Direct3D 7 fixed-function vertex processing.** It has a buffer for XYZ input and a second buffer for XYZRHW output. Both the intermediate and final paths ask Direct3D to transform, clip and light. Their indexed draws pass different buffers. There are also direct draws with XYZ coordinates. A renderer that accepts only projected triangles would miss these paths.

This is a static result. A processed buffer descriptor alone says nothing about who did the projection. CPU visibility tests, geometry generation, other projection paths and the relative use of these branches remain open. No live device, pixel result or frame frequency was measured.

## Evidence and method

[Export-NativeRenderer.ps1](../../Tools/native/Export-NativeRenderer.ps1) checks the pinned scratch image and uses Windows SDK 10.0.26100.0 headers in the local um directory. It computes x86 COM offsets including IUnknown from d3d.h, derives flags and state names from d3dtypes.h and compares interface identifiers with ddraw.h and d3d.h. Reproduce with `-ScratchImage <private .bin> -Check`. Use `-SdkUm` to identify a different header directory. The check reads the existing [state map](D3D7-STATES.csv) without writing it.

All addresses are VAs at image base 00400000. Field displacements, vtable offsets and vertex formats are hexadecimal. State IDs in the CSV are decimal. The [earlier buffer analysis](../graphics/HUNT_VISIBILITY.md) guided the branch checks. The [RTTI map](VTABLES.md) locates SD3D6Parser at vtable 005C4AE4 and CTex2XAARen at 005C56A4. Class names do not select the API version.

| Interface | Evidence |
| --- | --- |
| IDirectDraw7 | IID at 005CA558, pushes 00483248, 0054CF2F and 0054DD14. Calls at 0054CF42 and 0054DD28 target 0059BAC6, an import jump through DirectDrawCreateEx at 005C0000. |
| IDirect3D7 | IID at 005CA348, pushes 0052AC84 and 0054CF6A. The CreateDevice slot +10 occurs at 0052ACDA and 0052AD5C with the output field at +38. CreateVertexBuffer +14 occurs at 0052AE3D and 0052AE7F. |
| IDirect3DVertexBuffer7 | Unlock +10 at 004FED31 and 00500BE1. ProcessVertices +14 at 004FED4E and 00500CDA. |
| IDirect3DDevice7 | The +38 device field is used with DrawPrimitive +64, DrawIndexedPrimitive +68 and DrawIndexedPrimitiveVB +80. State and resource calls are listed below. |

## World batch

0050A306 calls 004FEB90. The descriptor FVF fields at 0052AE2C and 0052AE6E are 0252 and 02C4. Both have capacity 1,450, also compared at 004FEC3E. The output pointer fields are +64 and +68. At 004FEBAD and 004FEBB0 these fields load into ESI and EDI. Stores 004FEBB9 and 004FEBBF pair with reloads 00500BDA and 00500BD6.

The word comparisons at 004FEC52 and 00500BEC use parser field +49A6. Nonzero branches target 004FED8B and 00500D0B. The meaning of the flag is unknown.

| Path | Input and operation | Draw evidence |
| --- | --- | --- |
| Zero, intermediate | 004FED4E processes ESI into EDI with 0405, the SDK transform, clip and light flags | 004FED6D passes EDI, the output buffer, to 004FED71 |
| Zero, final | 00500CDA processes ESI into EDI with the same flags | 00500CF9 passes ESI, the source buffer, to 00500CFD |
| Nonzero | Direct XYZ stream, FVF 0142 | Line-list argument at 004FEDB4 and 00500D34 |

The two buffer draws request triangle lists. Preserve the input buffer identity, operation flags, active matrices and current state in future comparisons. Equal setup does not establish equal results. On 2026-12-16 a read-only Capstone trace (run 18 in [PARITY.md](PARITY.md)) independently observed `004FED4E`/`004FED71` and `00500CDA`/`00500CFD` with no runtime execution.

## Vertex layouts

| FVF | Decoded fields | Checked call VAs or descriptor |
| --- | --- | --- |
| 0042 | XYZ, diffuse | 0050B671 and 00513485, triangle lists |
| 0142 | XYZ, diffuse, one texture coordinate set | 004FEDB4, 00500D34, 00500DE3 and 00501648, line lists |
| 0152 | XYZ, normal, diffuse, one set | 0050C38D and 0050C8C2, triangle strips |
| 01E2 | XYZ, reserved 32-bit field, diffuse, specular, one set | 0052A5AC, triangle list |
| 0252 | XYZ, normal, diffuse, two sets | 0052AE2C input descriptor. 00500DCB selects this layout for the shared call at 00500DE3. Other triangle lists at 0050162F, 0050CABE and 0050CCA2. |
| 02C4 | XYZRHW, diffuse, specular, two sets | 0052AE6E processed output descriptor |

## State coverage

The [selector inventory](D3D7-STATES.csv) records the field-load VA, selector-push VA, method and SDK name at each reviewed site. This is a bounded scan of 004F8000 through 0050FFFF with five individually reviewed sites at 004E091B, 004E096F, 004E9A29, 004E9B1C and 0052AE0E. Restricting receivers matters because other interfaces reuse these slot offsets.

- SetRenderState +50 has 48 matches for 29 selectors. They cover depth testing and writes, bias, fill, shade, culling, alpha testing and blending, fog, lighting, material sources and legacy raster controls. Two 161-byte initialization sequences at 004F8950 and 0050D8D0 compare equal. The names use the SDK spellings, including FOGTABLESTART and FOGTABLEEND.
- SetTextureStageState +94 has 19 matches for 14 selectors. These include color and alpha operations and arguments, coordinate index, addressing, filtering, mip bias, level and anisotropy. Three COLOROP assignments at 004FAB02, 004FAE45 and 004FAEBA are **candidates**. They pass EBP and rely on the assignment of 1 at 004FA76E. The stage-zero argument is separate from MAXANISOTROPY at 004E9A29 and 004E9B1C.
- SetTexture +8C occurs at 004FAD98, 004FADF5, 004FAE09, 004FAE2A and 004FAE9E. SetMaterial +40 occurs at 004FADB5. SetViewport +34 occurs at 0052B092.
- SetLight +48 occurs at 0050A3E6, 0050A5C0, 0050DF3C, 0052B24C and 0052B2A9. LightEnable +B0 occurs at 0050A3F8, 0050A5DA, 0050A615, 0050A641, 0050DF4E, 0050DF89, 0050DFBF, 0052B1C0, 0052B208, 0052B258 and 0052B2BF.

These checks match file operands and SDK signatures. Static selector names do not establish successful calls, state values, active texture contents, indirect helpers or whole-program coverage. No replay or visual comparison has run.

## Offline argument check

[check_world_batch.py](../../Tools/native/check_world_batch.py) adds a headless offline argument check registered under `PREY_ORACLE_IMAGE` as CTest target `world_batch_compare` using Python `-B` with a 60-second timeout. It imports `oracle.load_image` to pin build 1.0.0.1 x86 at image base 00400000 and stops before every external COM call. On 2026-12-16 in commit `b06439e`, `world_batch_compare` passed on Release x64 and Win32 in runs 38 and 40 (27/27 suites, recorded in [PARITY.md](PARITY.md)) and re-passed in every subsequent suite through runs 84 and 86. Each suite verified 5/5 synthetic batches across all 4 setup spans stopping before COM calls, confirming ESI source into EDI destination in both `ProcessVertices` frames (`004FED4E` and `00500CDA`, op `0405`, flags 0) and `DrawIndexedPrimitiveVB` at `004FED71` (vb EDI) and `00500CFD` (vb ESI) with primitive type 4, start 0 and flags 0, leaving the vertex buffer as the only differing draw argument. Neither GPU execution nor transforms, index contents or draw results were tested.

| Path and stage | Setup span | Stop VA and COM slot | Expected buffer role |
| --- | --- | --- | --- |
| Intermediate process | 004FED34 to 004FED4E | 004FED4E, slot +14 | Source ESI into destination EDI, op 0405, flags 0 |
| Intermediate draw | 004FED51 to 004FED71 | 004FED71, slot +80 | Draws destination EDI, primitive type 4, start 0, flags 0 |
| Final process | 00500CC0 to 00500CDA | 00500CDA, slot +14 | Source ESI into destination EDI, op 0405, flags 0 |
| Final draw | 00500CDD to 00500CFD | 00500CFD, slot +80 | Draws source ESI, primitive type 4, start 0, flags 0 |

Each run enters only the minimal setup spans on synthetic state across five batches including boundary vertex counts 1, 3, 1449 and 1450. Preconditions supply `EBP` as the parser base, `[EBP+4210]` pointing to a read-only context with the device pointer at `+38`, `[EBP+71DC]` as an unmapped index pointer, original `[ESP+18]` as the index count, `EBX` as vertex count, `ESI` as source vertex buffer and `EDI` as destination vertex buffer. Every pointer and vtable address is distinct so swapped buffers or counts cannot pass. Between process and draw setup, the harness wipes the pushed frame with a fresh sentinel, resets `ESP` to model a stdcall pop, sets `EAX` to zero for `D3D_OK` and poisons `ECX` and `EDX`.

Static and runtime sentinels fail closed on drift. Capstone verifies the zero-flag guards at `004FEC52` (nonzero target `004FED8B`) and `00500BEC` (nonzero target `00500D0B`), the preceding Unlock call at `004FED31` (slot +10), allowlisted move and push operands inside all four spans, and indirect vtable call operands at the four stop VAs without executing any call instruction. Unicorn maps active code pages read-execute with trap bytes outside the spans, maps parser and object pages read-only, leaves vtable and index targets unmapped, enforces a bounded step count and exact executed address trace, checks preserved registers and confirms stack sentinel bytes stay intact.

Untested branches and limits remain outside this harness.

- Nonzero parser `+49A6` branches at `004FED8B` and `00500D0B` (direct FVF 0142 line-list draws) are not executed.
- Parser `+49AA` texture-coordinate loops (`004FEC60` through `004FED2E` and `00500BFA` through `00500CC0`) are not executed.
- Buffer Lock and Unlock calls (`004FED31`, `00500BE1` and relock from `004FED77`), batch capacity checks (`004FEC3E`), function epilogue (`00500D03` through `00500D0A`) and COM failure returns are not executed.
- Vertex buffer contents, index generation and index contents are not checked because only the index pointer identity is passed.
- GPU transforms, clipping, lighting, active matrices, render state values, driver behavior, pixel output and live runtime coverage are not tested here.

## M2 portable scene input and offscreen D3D11 library

Portable C++17 scene batch types and geometry builders live in `Native/core/scene.hpp` and `Native/core/scene.cpp` inside `PreyCore` with no Windows headers.

- `pp::buildModelScene` builds indexed per-group `pp::DrawBatch` lists from one decoded `pp::Model` frame using exact stored UVs, explicit caller visibility and skin selection, explicit caller material bindings, and seam-preserving vertex deduplication. Missing materials follow the caller's `pp::MissingMaterialPolicy` (`Reject`, `Skip`, or `AllowUnbound`) with no fallback texture.
- `pp::buildZoneScene` consumes `pp::ZoneMap::layerCorner` directly so raw UVs (including values outside `[0, 1]`), file-order RGB bytes, raw layer alpha bytes, seams, hard geometry boundaries, zero-layer faces, and distinct layer ordinals stay intact. Blended layers never reorder across faces.
- `pp::validateDrawBatch`, `pp::validateViewport`, `pp::validateFog`, `pp::validateDrawState`, and `pp::validateMatrix` reject non-finite values, unusable enabled fog ranges whose subtraction or float inverse overflows, out-of-range indices, unbound textures when upload is required, and mismatched caller buffers before GPU upload.
- `Native/tests/scene_tests.cpp` (`PreySceneTests`, committed in `5880e79`) links only `PreyCore` and registers `scene_synthetic`, optional `scene_model_corpus` (`PREY_MODEL_ROOT`, 113 models), and optional `scene_zone_corpus` (`PREY_ZONE_ROOT`, 3 zones, 657,309 layer corners). All three passed on both Release x64 and Win32 in runs 60 and 62 (38/38 green) and re-passed through runs 84 and 86, measuring 113 models frame zero only (28,162 faces, 411 CPU batches), each hunt (43,806 faces, 105,657 layers, 23 batches), gallery (7,789 faces, 7,789 layers, 13 batches) and 657,309 layer corners total.
- `Native/tests/scene_range_tests.cpp` (`PreySceneRangeTests`, CTest `scene_range_synthetic`) originated as an unaccepted working-tree draft from job `105342` (excluded from `5880e79` and `d69fe86`) that failed on `"material index"` in runs 64 through 82 on both architectures (prior draft SHA-256 `735CDE7AB58351FF0CD13A5218866D1116D57D5F5DD61471F026E94D8C9D9ACC`) because `makeMinimalModel` wrote 3 bytes for a 1-group SSMO frame against the archive-validated 1-byte-per-group rule, confirming correct production parser rejection. Production fog-range guards in `Native/core/scene.cpp` were committed in `d69fe86`. Job `114714` corrected `makeMinimalModel` to pass 1 byte via `makeMinimalModelBytes(1u)` while explicitly retaining a rejection check for malformed 3-byte 1-group SSMO frames via `makeMinimalModelBytes(3u)`. Accepted in `89e174c`, `scene_range_synthetic` passed on both Release x64 (run 84, 48/48) and Win32 (run 86, 47/47). No renderer is linked or instantiated by any CTest target.

`Native/renderer/scene_shaders.hpp` (committed in `d69fe86`) holds the shared inline `vs_5_0`/`ps_5_0` HLSL source, entry names, profile names, strict compile flags, and 176-byte `pp::d3d11::BatchConstants` definition without including `<d3d11.h>` or `D3D11Renderer`.

- `Native/tests/shader_compile_tests.cpp` (`PreyShaderCompileTests`, CTest `scene_shader_compile`, 64-bit Windows only, committed in `d69fe86`) links only `PreyCore` and `d3dcompiler` with no `d3d11` library, device, window, or GPU work. It passed on Release x64 from run 64 through run 84 via CPU `D3DCompile` and `D3DReflect`, measuring `vs_5_0` with 3 inputs, 4 outputs, 1 resource, 1 cbuffer, 176 cbuffer bytes, 2 used vars and 13 instructions, `ps_5_0` with 4 inputs, 3 consumed inputs, 1 output, 3 resources, 1 cbuffer, 176 cbuffer bytes, 3 used vars and 23 instructions, and union 176 cbuffer bytes with 5 used vars. This verifies CPU HLSL compilation and constant offsets only, not active shaders, GPU execution or live visual parity.

`PreyRendererD3D11` (`Native/renderer/d3d11.hpp`, `Native/renderer/d3d11.cpp` and, from commit `6a79e08`, `Native/renderer/texture_upload.hpp` and `Native/renderer/texture_upload.cpp`) is a separate static library built on 64-bit Windows (`WIN32` and `CMAKE_SIZEOF_VOID_P == 8`, built compile-only through run 81 and linked by no CTest target). Commit `89e174c` added the first x64 terrain capture tool `PreyZoneCapture.exe` (`Native/renderer/zone_capture.cpp`, documented in [ZONE-CAPTURE.md](ZONE-CAPTURE.md)), built in Release x64 run 83 and executed outside CTest.

- The caller owns and supplies `ID3D11Device` (feature level 11.0 or higher), its immediate `ID3D11DeviceContext`, offscreen `ID3D11RenderTargetView`, `ID3D11DepthStencilView` (when depth is enabled), and `ID3D11ShaderResourceView`. No window, swapchain, device creation, readback, or static auto-initialization exists in the library.
- `D3D11Renderer::initialize` compiles the shared inline `vs_5_0`/`ps_5_0` HLSL pair from `scene_shaders.hpp` through `D3DCompile` with no external shader files and creates immutable sampler, depth, blend, and rasterizer states plus a 16-byte aligned constant buffer.
- `D3D11Renderer::submitBatch` validates the target, Feature Level 11.0 numeric viewport bounds, device ownership of the context and views, view dimensions (including `Texture2D` SRV and writable depth views for `DepthMode::ReadWrite`), and batch before uploading dynamic vertex, index, and constant buffers, binds every pipeline stage explicitly for one indexed draw, and unbinds the caller's SRV and render targets on return.
- After the away window lifted the capture hold, two locked x64 Release runs invoked `V\x64\Release\PreyZoneCapture.exe` outside CTest with `S=H:\PP-scratch\native` and `V=S\verify-1215`. The first run passed literal placeholders `${zone}` and `${tag}` instead of `cretaceous13` and `terrain13a` and exited 1 with zone file not found. The second run passed `V\corpus\zones\cretaceous13.zon V\stx V\corpus\catalog\Dino.cat S\captures\terrain13a.png`, exited 0 and wrote diagnostic image `S\captures\terrain13a.png` outside git measuring 43,806 triangles, 105,657 layers, 0/13 real bindings, 14.07% coverage and luma 163.59. No original game launch, viewer launch or visual parity is claimed.

### Items requiring later frame checks

Offline CPU scene batch and range checks (`scene_*`, `scene_range_synthetic`) passed on both architectures in runs 84 and 86, CPU HLSL compilation and reflection (`scene_shader_compile`) passed on x64 through run 84, and the first diagnostic x64 Release terrain capture (`PreyZoneCapture.exe` on `cretaceous13.zon`, outside CTest) exited 0 with 0/13 real bindings, 14.07% coverage and luma 163.59. No original game launch, real zone texture binding or pixel parity comparison ran. The following behavior remains unverified and requires later traces and same-camera frame checks before claiming parity with 1.0.0.1.

- Sampler addressing (`Wrap` vs `Clamp`) and filtering per texture and terrain layer, especially for the 316,389 of 316,971 corners per hunt that fall outside `[0, 1]`.
- Exact alpha blending factors, alpha test thresholds, and depth-write rules for nonbinary zone alpha (129,274 corners) and model skins.
- Vertex color byte order (`RGB` vs `BGR`), diffuse modulation mode, and the role of `ZoneMap::Vertex::extra` and fixed-function lighting.
- Real original `PlayerStart` camera projection parameters, clip depth range, culling and winding order, and linear fog distance calculation (the inline HLSL currently interpolates fog over clip-space `w` as an explicit placeholder, not a verified match to D3D7 `FOGTABLESTART`/`FOGTABLEEND`).
- Zone texture resolution, world and model visibility rules, animation clip playback, model and material selection defaults, legacy batch ordering, and the intermediate vs final `DrawIndexedPrimitiveVB` buffer discrepancy (`004FED71` vs `00500CFD`).
- Real texture upload and binding on terrain, GPU driver behavior, and rendered image output against a measured baseline and predeclared threshold.

## Boundary fog evidence audit

**No original 1.0.0.1 max distance, fog start, fog end, or near and far clip value is established in the reviewed docs or state inventory.** Current static records locate Direct3D 7 fog selector sites only and do not capture pushed numeric values, active fog formulas, or per-pass state order. No original game launch, runtime state log, or visual parity capture has run.

| Item | Current status | Documented VAs and sources | Evidence limits |
| --- | --- | --- | --- |
| Original max distance | Unknown | None recorded in `RENDER-SPEC.md`, [D3D7-STATES.csv](D3D7-STATES.csv), [ZON-SPEC.md](ZON-SPEC.md), [CAMERA.md](CAMERA.md), [TERRAIN-REVIEW.md](TERRAIN-REVIEW.md), or `Native/core/zone.hpp` | No view-distance cap or per-zone visibility radius is traced. Header opaque bytes at offset 30, header metadata pairs, and sections 20 and 21 (`00533220` and `005335D3`, stored in `records20` and `records21`) remain semantically unassigned. |
| Fog start and end | Values unknown | [D3D7-STATES.csv](D3D7-STATES.csv) lists 15 `SetRenderState` (`+50`) fog sites across 6 selectors, covering `FOGCOLOR` (34) at `004E091B`, `004F97EB`, `0050D140`, `FOGTABLESTART` (36) at `004E096F`, `004F9811`, `004FE3D3`, `0050D178`, `FOGTABLEEND` (37) at `004F9829`, `004FE3EB`, `0050D18E`, `FOGTABLEMODE` (35) at `004F97A6`, `004F97C3`, `FOGVERTEXMODE` (140) at `004F9791`, `004F97D9`, and `FOGENABLE` (28) at `004FAA04` | Scan covers `004F8000` through `0050FFFF` plus five individually reviewed sites (`004E091B`, `004E096F`, `004E9A29`, `004E9B1C`, `0052AE0E`). Static selector IDs do not establish pushed floats, colors, mode enums, callers, or whether `FOGTABLEEND` pairs with `004E096F` outside the scan. `D3DRENDERSTATE_FOGDENSITY` and `D3DRENDERSTATE_RANGEFOGENABLE` are absent from this bounded scan. |
| Near and far clip planes | Unknown | `SetViewport` (`+34`) appears at `0052B092` without recorded bounds. [CAMERA.md](CAMERA.md) defines `D3DLeftHandedZeroToOne` as a native math contract independent of 1.0.0.1. | No `SetTransform` projection call, FOV, handedness, near clip, far clip, or depth range is recovered. [TERRAIN-REVIEW.md](TERRAIN-REVIEW.md) notes that diagnostic capture `terrain24d` fits all vertices inside custom camera planes with culling off, so stored boundary walls and outer water sheets are not yet separated from original clipping or fog. |
| Distance blend rule | Unknown | Inline HLSL in `Native/renderer/scene_shaders.hpp` currently interpolates fog over clip-space `w` as an explicit placeholder | Placeholder is not verified against D3D7 table fog, vertex fog, planar eye depth, or radial range fog. |

### Verification plan for boundary fog

- **Actual per-zone wall.** Trace callers and memory reads feeding the five fog clusters (`004E091B` with `004E096F`, `004F9791` through `004F9829`, `004FAA04`, `004FE3D3` through `004FE3EB`, and `0050D140` through `0050D18E`) in the pinned 1.0.0.1 image to find whether values come from zone data, global defaults, or user distance settings. Inspect header metadata, the 14 opaque header bytes at offset 30, and consumers of sections 20 and 21 (`this + 0x40120` and `this + 0x40134`) across `cretaceous13.zon`, `cretaceous24.zon`, and `trophy_gallery.ZON` to check whether hunts and gallery carry distinct wall distances or colors. Combine mesh bounds and face-code masks with those recovered limits to separate stored boundary walls and outer water sheets from fog and clipping.
- **Exact original values.** Extend static operand tracing outside `004F8000` through `0050FFFF` for any missed fog calls, including `D3DRENDERSTATE_FOGDENSITY`, `D3DRENDERSTATE_RANGEFOGENABLE`, and any `FOGTABLEEND` near `004E096F`. Trace `SetTransform` projection matrix writes, `SetViewport` operands at `0052B092`, and world scale setup (`005C2A18`, `00513920`, and `004F3975` through `004F3A95` in [ZON-SPEC.md](ZON-SPEC.md)) to confirm whether fog distances use raw map units or scaled world units. Verify exact binary32 bit patterns for fog start, fog end, fog color, fog mode, near clip, and far clip with pre-COM offline argument harnesses first and then gated live D3D7 state logs once the launch hold lifts.
- **Smooth camera distance blend.** Confirm from `FOGTABLEMODE` (`004F97A6`, `004F97C3`), `FOGVERTEXMODE` (`004F9791`, `004F97D9`), and any `D3DRENDERSTATE_RANGEFOGENABLE` site whether 1.0.0.1 uses linear or exponential fog and whether eye-space planar depth, clip `w`, or radial camera distance drives the factor. Verify that the factor ramps smoothly from zero at start to full fog at end ahead of far clip across both screen center and off-axis screen edges so distant geometry fades cleanly instead of hard-popping at far clip. Replace the current clip-space `w` shader placeholder only after those operands and mode rules are confirmed.
- **Custom-independent wall for terrain, objects, and sky.** Map `FOGENABLE` (`004FAA04`) and every fog state update against terrain, object, and sky draw sequences in 1.0.0.1 so one shared verified rule governs all three passes rather than ad-hoc capture camera bounds or per-pass custom overrides. Verify whether sky draws with fog disabled while matching `FOGCOLOR` at the horizon or shares the same distance ramp, and check that terrain, placed models, and sky meet the exact same horizon color and cutoff distance without bright or dark silhouettes popping through the wall.

## Next comparison

With zero-flag argument setup verified offline in `world_batch_compare`, M2 adds verified CPU scene batch and range checks, CPU HLSL compile/reflection on x64, portable camera math ([CAMERA.md](CAMERA.md)), offline material matching ([MATERIALS.md](MATERIALS.md)), CPU texture upload planning ([TEXTURE-UPLOAD.md](TEXTURE-UPLOAD.md)), the x64 D3D11 static library and the first x64 diagnostic terrain capture tool ([ZONE-CAPTURE.md](ZONE-CAPTURE.md), `terrain13a.png` with 0/13 real bindings), with full Release CTest suites green in runs 84 and 86 while viewer, `installed_assets` and original game launches remain under hold. M2 still needs zone texture resolution, terrain lookup, real `PlayerStart` camera parameters, visibility rules, model selection and parity evidence. Record state changes in order, including fog and texture stages, before attempting runtime parity. Keep all frame data private. Projection parameters, clipping boundaries and the final draw discrepancy need an independent trace before selecting a D3D11 equivalent. A later same-camera image comparison needs a measured baseline and a predeclared threshold.
