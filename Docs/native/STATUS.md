# pp-native | 2026-12-17 | lane/native

## 2026-12-17 Measured Open-Strip Contact Probe & `mesh_boundary_synthetic` (`fog2060`; DIAGNOSTIC ONLY)
Usage last reported **91%** (**stale**, not re-queried). Logs: `H:\PP-scratch\native\verify-1215\{2162-x64-build,2163-x64-test,20601-20604-x64-still}.run` (all 6 `NOT_GAMING`, `ACQUIRED`, `Exit=0`, `RELEASED`; `2162`/`2163` `.err` empty).
- **Commands (still suffixes `1..4` `<z>,<m>` = `(13,edge)`, `(13,interior)`, `(24,edge)`, `(24,interior)`):**
  - `2162` build: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
  - `2163` CTest: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
  - `20601`–`20604` stills: `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous<z>.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog2060-terrain<z>-<m>.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view <m>`
- **Verified:**
  - **Build & CTest (`2162`/`2163`):** x64 Release build `2162` (`7.16s`, reconfigured CMake and built `zone_capture.cpp` and `mesh_boundary_tests.cpp` -> `PreyZoneCapture.exe`, `PreyMeshBoundaryTests.exe`) and CTest `2163` (`0.79s`, `53/53` passed in `0.71s` real excluding `installed_assets`, incl. new `#50 mesh_boundary_synthetic` `0.03s` covering `Native/renderer/mesh_boundary.hpp` and `#53 boundary_render_synthetic` `11/11` WARP) both exited `0` (`RELEASED`).
  - **Diagnostic stills (`20601`–`20604`, `0.84s`/`0.62s`/`0.79s`/`0.62s`, all `Exit=0`, `RELEASED`):** `20601`–`20604-x64-still.out` match `20591`–`20594-x64-still.out` on all geometry, camera, `fog_view`, `fog_policy`, `readback` (`edge` `17.14%` depth `157951/921600`, `mean_brightness_terrain_255` `174.69`/`175.41`, `min` `96.64`/`95.89`; `interior` `63.94%` `589244/921600`, `134.64`/`109.63` and `141.31`/`120.06`), and slot fields, except `edge` now reports `mesh_vertical_wall_faces=50` (all 50 faces from the 4 validated open strips vs `19` Pass-1 upright faces in `2059`) and `output_png`. Visual review of `fog2060-terrain{13,24}-{edge,interior}.png` matches `fog2059`: `edge` shows left slope/water/rock fading into pale fog (lower-left ground/water diagonal seam and upper-left sliver still present, sharper texture on `terrain24`); `interior` shows clear sky, hazy hills, right-edge water, and crisper cracked mud on `terrain24`.
  - **Exact contact limits (`20601`/`20603-x64-still.err`, `Native/renderer/zone_capture.cpp:4670-5895,6036-6082`, `Native/renderer/mesh_boundary.hpp:1740-1775,1918-1928`):** On both `cretaceous13.zon` and `cretaceous24.zon`, Pass 2 still rejects a closed wall loop (`reason=open_chains_no_cycle`, `cand_faces=50`, `comps=4`, `disks=4`, `strips_valid=4`, gaps `33.9145`–`1169.9883` vs `weld_tol=0.0180`). Stage-2 open-strip contact probing finds `measured_open_strips=4`, `valid_open_strip_contacts=0`, rejecting all `50` strip faces on `strip_reject_interior=50` (`strip_reject_offset=0`, `strip_reject_outward=0`, `strip_reject_inward_terrain=0`, `strip_reject_eye_y=0`) because every strip face's mid-height slice center lies strictly inside (`BoundaryRegion::Interior`) the 341-vertex `pp::estimateStillBoundary` ground-outline polygon. No polygon edge is wall-backed at eye height (`edges_wall_backed=0`, `edges_valid_outward_wall_backed=0`, `real_wall_backed=0`). Thus exact contact (`camera_region=boundary`, `camera_boundary_dist=0.0000`, `blend_factor=0.0000`, `wall_opacity_at_cam=1.0000`, `exact_contact_fog=1`, `exact_contact_far_clip=1`) holds **only** on the offline `still_approximation` ground-outline fallback (`edge_index=192`, `oblique_outward_fallback`, `heading_yaw_deg=-28.00°`, `heading_outward_dot=0.8829`) with `illustrative_scale_relative` fog ranges—never on the 4 interior open strips or authentic collision walls.
- **Not verified:** Diagnostic offline static PNGs only; no PNG byte/hash comparison (`fog2060` vs `fog2059`); no authentic wall/collision loop or original fog/wall values; no `installed_assets`, `trophy_gallery.ZON` still, Win32, Debug, or visual/original parity.
- **Assumptions:** Usage last reported `91%` (stale) from Codex handoff; all 6 `.run`/`.out`/`.err` logs, `fog2060` PNGs, `2059` `.out`/`.err` baselines, `Native/CMakeLists.txt:272-279`, `Native/tests/mesh_boundary_tests.cpp`, `Native/renderer/mesh_boundary.hpp:1500-1946`, and `Native/renderer/zone_capture.cpp:4550-6100,7000-7290` read directly without running commands, git, or editing code.
- **Next:** Locate authentic boundary/collision source and original fog/wall parameters in original binary/data (the 50 steep non-rendered transparent strip faces sit inside the ground outline and do not form a closed perimeter wall).

---

## 2026-12-16 `fog2057` Shader Revert & Metadata Wall-Loop Diagnostics (`fog2058`, `fog2059`; DIAGNOSTIC ONLY)
Usage **91%**. Logs: `H:\PP-scratch\native\verify-1215\{2157-x64-build,2158-x64-test,20581-20584-x64-still,2159-x64-build,2160-x64-build,2161-x64-test,20591-20594-x64-still}.run` (all 13 `NOT_GAMING`, `ACQUIRED`, `RELEASED`; `2159` `Exit=1`, other 12 `Exit=0`).
- **Commands (`<p>` in `{2058,2059}`; suffixes `1..4` `<z>,<m>` = `(13,edge)`, `(13,interior)`, `(24,edge)`, `(24,interior)`):**
  - `2157`, `2159`, `2160` build: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
  - `2158`, `2161` CTest: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
  - `20581`–`20584`, `20591`–`20594` stills: `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous<z>.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog<p>-terrain<z>-<m>.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view <m>`
- **Verified:**
  - **Shader revert (`2157`/`2158`/`20581`–`20584`):** Reverted the rejected `fog2057` near-boundary shader heuristic (`Native/renderer/scene_shaders.hpp:110-126`, `Native/renderer/d3d11.cpp:642-654`; `boundaryParams.z/w = 0.f`, no `blendFactor < 1` floor). Build `2157` (`6.51s`, recompiled `d3d11.cpp`, `shader_compile_tests.cpp`, `zone_capture.cpp`), CTest `2158` (`0.9s`, `52/52` passed in `0.81s` real excluding `installed_assets`, incl. `11/11` WARP), and diagnostic stills `20581`–`20584` (`0.99s`/`0.73s`/`0.91s`/`0.72s`) all exited `0` (`RELEASED`), restoring `fog2056` brightness/coverage metrics (`edge` `17.14%` depth, `mean_brightness_terrain_255` `174.69`/`175.41`, `min` `96.64`/`95.89`; `interior` `63.94%`, `134.64`/`109.63` and `141.31`/`120.06`).
  - **Mid-edit failure (`2159`):** Interrupted-editing x64 Release build failed (`Exit=1`, `1.99s`, `RELEASED`) with `C2039` in `Native/renderer/zone_capture.cpp:5419-5420` (`candidateTransparentFaces` and `pairedComponentCount` not members of `pp::detail::mesh_boundary::MeshBoundaryDetailed` at `Native/renderer/mesh_boundary.hpp:218`).
  - **Metadata wall diagnostics (`2160`/`2161`/`20591`–`20594`):** Final x64 Release build `2160` (`6.52s`, recompiled `zone_capture.cpp`), CTest `2161` (`0.78s`, `52/52` passed in `0.69s` real excluding `installed_assets`, incl. `11/11` WARP), and diagnostic stills `20591`–`20594` (`0.84s`/`0.64s`/`0.8s`/`0.63s`) all exited `0` (`RELEASED`). All four `20591`–`20594-x64-still.out` logs match `20581`–`20584-x64-still.out` across all geometry, camera, `fog_view`/`fog_wall_camera`/`fog_policy`, `readback`, and slot fields (only `output_png` differs). Visual review of `fog2059-terrain{13,24}-{edge,interior}.png` confirms foreground contrast restored from `fog2057` washout on `edge` (left terrain/water fading into uniform pale fog, with the lower-left diagonal ground/water seam and upper-left sliver still present, sharper texture on `terrain24`) and clear sky/hills/water on `interior` (crisper cracked mud on `terrain24`).
  - **Wall-loop rejection evidence (`20591`–`20594-x64-still.err`, `Native/renderer/mesh_boundary.hpp:933-1734`):** Both `cretaceous13.zon` and `cretaceous24.zon` report identical Pass 1/Pass 2 diagnostics: Pass 1 finds `pass1_upright=19` (`open_chains_no_cycle`); Pass 2 (`meta_src=transparent_nonrendered`, `has_face_codes=1`, `|ny| < 0.70`) finds `cand_faces=50` (`cand_upright=42`, `cand_sloped=8`, all `cand_codes=2:50`, `cand_slots=4:50` = `GroundTexture-transparent--24-0`, `rendered_trans_steep=0`, `other_nonrendered_steep=0`) forming `4` manifold topological-disk strips (`unique_tris=50`, `comps=4`, `cyl=0`, `disks=4`, `other_comps=0`, `nonmanifold_edges=0`, `strips_valid=4`, `strips_rejected=0`) whose `25` rim edges leave `8` open endpoints (`deg1=8`, `deg2=21`, `deg3p=0`, `core_verts=0`, `rim_reason=open_chains_no_cycle`) separated by gaps `33.9145`–`1169.9883` vs `weld_tol=0.0180`. Both zones therefore fall back to `pp::estimateStillBoundary` (`poly_verts=341`, `visible=32913`, `excl_trans=7394`, `kept_water=3741`, `overlap_water=13`, `excl_water=3499`, `overlap_mode=adjacent_surface`), and `--fog-view edge` falls back to `edge_index=192`, `heading_yaw_deg=-28.00` (`est_terrain_coverage_pct=18.6`).
- **Limitations / Not verified:** Diagnostic offline static PNGs only (`still_approximation`, `illustrative_scale_relative`, not authentic walls/collision). In both `cretaceous13.zon` and `cretaceous24.zon`, the `50` steep non-rendered transparent faces do not form a closed perimeter loop (open gaps up to `1169.9883`), and `mesh_boundary.hpp` refuses to fabricate edges or bridge gaps beyond `weld_tol`, so real boundary/collision geometry is not established by mesh wall extraction alone. No PNG byte/hash comparison (`fog2056` vs `fog2058` vs `fog2059`), no `fog2058` PNG visual review, no `2157`–`2161` `.err` reads, no `trophy_gallery.ZON` still diagnostic, and no real collision, original fog/wall values, `installed_assets`, Win32, Debug, or visual/original parity.
- **Assumptions:** Usage `91%` and `2159` interrupted-editing context from Codex handoff; all 13 `.run` logs, `2157`/`2159`/`2160` build `.out`, `2158`/`2161` test `.out`, `20581`–`20584` and `20591`–`20594` still `.out`/`.err`, `fog2059` PNGs, and `Native/renderer/{mesh_boundary.hpp,zone_capture.cpp,scene_shaders.hpp,d3d11.cpp}` read directly without running commands, git, or editing code.
- **Next:** Locate authentic boundary/collision source and original fog/wall parameters in binary/data rather than relying on the 4 open transparent mesh strips.

---

## 2026-12-16 Near-Boundary Wall-Fade Shader Review (`fog2057` vs `fog2056`; DIAGNOSTIC ONLY — REJECT)
Usage **91%** start (end not re-queried). Logs: `H:\PP-scratch\native\verify-1215\{2151-2154-x64-trace,2155-x64-build,2156-x64-test,20571-20574-x64-still}.run` (all 10 `NOT_GAMING`, `ACQUIRED`, `RELEASED`, `Exit=0`).
- **Commands (still suffixes `1..4` `<z>,<m>` = `(13,edge)`, `(13,interior)`, `(24,edge)`, `(24,interior)`):**
  - `2151` trace: `"C:\Program Files\Python311\python.exe" -B H:/PP-scratch/native/verify-1215/probe.py 4e0850:1b0 4f96c0:1d0 4fa9a0:b0 4fde20:600 50d080:180`
  - `2152` trace: `"C:\Program Files\Python311\python.exe" -B H:/PP-scratch/native/verify-1215/probe.py 4dc350:160 4f3440:140 4ddbf0:240 52a7a0:160 52b040:90`
  - `2153` trace: `"C:\Program Files\Python311\python.exe" -B H:/PP-scratch/native/verify-1215/probe.py 4f5840:120 50a280:160 50d200:260 405922:e0`
  - `2154` trace: `"C:\Program Files\Python311\python.exe" -B H:/PP-scratch/native/verify-1215/probe.py 50cb90:500 4f5960:500`
  - `2155` build: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
  - `2156` CTest: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
  - `20571`–`20574` stills: `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous<z>.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog2057-terrain<z>-<m>.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view <m>`
- **Verified:** All 10 runs exited `0` (`RELEASED`): `2151`–`2154` traces (`0.16s` each), `2155` x64 Release build (`2.31s`, recompiled `d3d11.cpp` and `shader_compile_tests.cpp`), `2156` CTest (`0.81s`, `52/52` passed in `0.73s` real excluding `installed_assets`, incl. `11/11` WARP), and diagnostic stills `20571`–`20574` (`fog2057-terrain{13,24}-{edge,interior}.png`; `1.05s`/`0.76s`/`0.96s`/`0.74s`). **Recommendation: REJECT shader change** (`Native/renderer/scene_shaders.hpp:136-164`, `Native/renderer/d3d11.cpp:646-651`; no code edits made). Comparing `20571`–`20574` against `20561`–`20564`: geometry, camera, `visible_faces=32913`, and depth coverage (`17.14%` `edge`, `63.94%` `interior`) are unchanged; `interior` stills (`blend_factor=1.0000`) are visually and numerically identical (`terrain13` `134.64`/`109.63`, `terrain24` `141.31`/`120.06` mean all/terrain brightness). On `edge` (`blend_factor=0.0000`, `fogEnd=198.4114`), the new `blendFactor < 1` shader branch raises the near-boundary fade floor from `4.7241` to `~10.91`–`21.83`, softening the mid-left water wedge tip but heavily washing out foreground terrain/water (`mean_brightness_terrain_255` `174.69`->`200.35` on `terrain13`, `175.41`->`200.73` on `terrain24`, vs `216.97` max fog; `min_brightness_terrain_255` `96.64`->`109.50` / `95.89`->`112.92`) while leaving the sharp lower-left water/ground diagonal seam and upper-left triangular sliver visible. It also adds GPU-only heuristic coupling (`0.055`, `0.11`, `0.60`, `0.25`) that diverges from `Native/core/boundary_fog.hpp:829-858` (`evaluateBoundaryWallOpacity`) and is unexercised by `BoundaryRenderTests` (whose checks use `blendFactor == 1` or `wallFadeWidth=60 > 0.11*fogEnd`).
- **Not verified:** Diagnostic only; no code edits or revert performed; no PNG byte/hash check; no `.err` logs read; no real collision, original fog/wall values, `installed_assets`, Win32, Debug, or visual/original parity.
- **Assumptions:** Usage start `91%` from Codex handoff; all 10 `.run` logs, `2155-x64-build.out`, `2156-x64-test.out`, `20561`–`20564`/`20571`–`20574-x64-still.out`, all 8 `fog2056`/`fog2057` PNGs, and `Native/renderer/{scene_shaders.hpp,d3d11.cpp,d3d11.hpp}`, `Native/core/boundary_fog.hpp`, `Native/tests/boundary_render_tests.cpp` read directly without running commands, git, or editing code.
- **Next:** Revert the `fog2057` near-boundary shader heuristic (keep `fog2056` baseline) and confirm real collision and original fog/wall values.

---

## 2026-12-16 Conservative Adjacency & Area Water Filter (DIAGNOSTIC ONLY)
Usage **91%** to **91%**. Logs: `H:\PP-scratch\native\verify-1215\{2147-x64-build,2148-x64-test,20551-20554-x64-still,2149-x64-build,2150-x64-test,20561-20564-x64-still}.run` (all 12 `NOT_GAMING`, `ACQUIRED`, `RELEASED`, `Exit=0`).
- **Commands (`<p>` in `{2055,2056}`; suffixes `1..4` `<z>,<m>` = `(13,edge)`, `(13,interior)`, `(24,edge)`, `(24,interior)`):**
  - `2147`, `2149` build: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
  - `2148`, `2150` CTest: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
  - `20551`–`20554`, `20561`–`20564` stills: `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous<z>.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog<p>-terrain<z>-<m>.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view <m>`
- **Verified:** First pass (`2147` x64 Release build `4.57s`, `2148` CTest `0.83s` `52/52` in `0.75s` real excluding `installed_assets`, incl. `11/11` WARP; stills `20551`–`20554` `fog2055-terrain{13,24}-{edge,interior}.png` `0.96s`/`0.72s`/`0.95s`/`0.72s`; all `Exit=0`, `RELEASED`) tested an overlapping water approach (`visible_faces=33024`, `interior` `63.94%`) and was rejected for overdraw (`42.24%` `edge` depth, `389328/921600`). Second pass (`2149` x64 Release build `4.66s`, `2150` CTest `0.86s` `52/52` in `0.78s` real excluding `installed_assets`, incl. `11/11` WARP; stills `20561`–`20564` `fog2056-terrain{13,24}-{edge,interior}.png` `1s`/`0.73s`/`0.95s`/`0.73s`; all `Exit=0`, `RELEASED`) applied a conservative adjacency and area filter: `32913` visible faces vs `32900` baseline (`2054`), `17.14%` `edge` depth (`157951/921600`) and `63.94%` `interior` depth (`589244/921600`), with all four logged `camera` lines identical to `20541`–`20544`.
- **Not verified:** Diagnostic only; no real collision or original values confirmed; no PNG visual inspection; no `installed_assets`, Win32, Debug, or visual/original parity.
- **Assumptions:** Usage `91%`, overlapping-water overdraw rejection, and conservative adjacency/area filter attribution recorded from Codex handoff; all 12 `.run` logs, `2148`/`2150-x64-test.out`, and `20541`–`20544`/`20551`–`20554`/`20561`–`20564-x64-still.out` read directly without running commands, reading `.err` logs, reading source files, or inspecting PNGs.
- **Next:** Confirm real collision and original values.

---

## 2026-12-16 Continuous Clear Terrain Sampling for Offline Oblique Edge Fallback (`zone_capture.cpp`; DIAGNOSTIC ONLY)
Usage **91%** to **91%**. Logs: `H:\PP-scratch\native\verify-1215\{2145-x64-build,2146-x64-test,20541-20544-x64-still}.run` (all 6 `NOT_GAMING`, `ACQUIRED`, `RELEASED`, `Exit=0`).
- **Commands (suffixes `1..4` `<z>,<m>` = `(13,edge)`, `(13,interior)`, `(24,edge)`, `(24,interior)`):**
  - `2145` build: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
  - `2146` CTest: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
  - `20541`–`20544` stills: `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous<z>.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog2054-terrain<z>-<m>.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view <m>`
- **Verified:** x64 Release build `2145` (`4.64s`), CTest `2146` (`0.81s`, `52/52` passed in `0.73s` real excluding `installed_assets`, incl. `11/11` WARP), and diagnostic stills `20541`–`20544` (`fog2054-terrain{13,24}-{edge,interior}.png`; `0.95s`/`0.72s`/`0.89s`/`0.7s`) all exited `0` (`RELEASED`). Continuous clear terrain sampling for offline oblique edge fallback selected `-28°` on both `terrain13` and `terrain24` (`oblique_outward_fallback`, `heading_yaw_deg=-28.0000`, `heading_outward_dot=0.8829`, `edge_index=192`, `peripheral_clear_rays=6`, `peripheral_clear_samples=16`), yielding `17.07%` `edge` depth (`157321/921600`, vs `7.88%` in `2053`); `interior` remained `63.94%` (`589244/921600`) with PNG hashes identical to `2053`.
- **Not verified:** Diagnostic only; no real collision or original values confirmed; no PNG visual inspection; no `installed_assets`, Win32, Debug, or visual/original parity.
- **Assumptions:** Usage `91%`, continuous clear terrain sampling attribution (`zone_capture.cpp`), and `interior` PNG hash identity to `2053` recorded from Codex handoff; all 6 `.run` logs, `2146-x64-test.out`, and `20541`–`20544-x64-still.out` read directly without running commands, reading `.err` logs, reading `zone_capture.cpp`, hashing PNGs, or inspecting PNGs.
- **Next:** Confirm real collision and original values.

---

## 2026-12-16 Offline Straight-Outward Preference & 22° Fallback (`zone_capture.cpp`; DIAGNOSTIC ONLY)
Usage **91%** to **91%**. Logs: `H:\PP-scratch\native\verify-1215\{2139-x64-build,2141-x64-build,2142-x64-test,20521-20524-x64-still,2143-x64-build,2144-x64-test,20531-20534-x64-still}.run` (all 13 `NOT_GAMING`, `ACQUIRED`, `RELEASED`; `2139` `Exit=1`, other 12 `Exit=0`).
- **Commands (`<p>` in `{2052,2053}`; suffixes `1..4` `<z>,<m>` = `(13,edge)`, `(13,interior)`, `(24,edge)`, `(24,interior)`):**
  - `2139`, `2141`, `2143` build: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
  - `2142`, `2144` CTest: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
  - `20521`–`20524`, `20531`–`20534` stills: `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous<z>.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog<p>-terrain<z>-<m>.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view <m>`
- **Verified:** Build `2139` failed (`Exit=1`, `1.9s`) on `C2975` (`std::array` non-constant `_Size` in `Native/renderer/zone_capture.cpp:3381,3382,3496`), then fixed. First passing pass (`2141` build `4.59s`, `2142` CTest `0.92s` `52/52` in `0.84s` real excluding `installed_assets`, incl. `11/11` WARP; stills `20521`–`20524` `0.68s`/`0.72s`/`0.63s`/`0.72s`) exited `0` (`RELEASED`) with blank `edge` (`0.00%` depth coverage, `0/921600`, `open_outward_fallback`, `0°` yaw) and `63.94%` `interior` (`589244/921600`). Final pass (`2143` build `4.66s`, `2144` CTest `0.8s` `52/52` in `0.73s` real excluding `installed_assets`, incl. `11/11` WARP; stills `20531`–`20534` `0.8s`/`0.65s`/`0.71s`/`0.65s`) exited `0` (`RELEASED`) using offline straight-outward preference with `22°` fallback on both `terrain13` and `terrain24` (`oblique_outward_fallback`, `heading_yaw_deg=22.0000`, `heading_outward_dot=0.9272`, `edge_index=109`), giving `7.88%` `edge` depth (`72584/921600`) and `63.94%` `interior` depth (`589244/921600`).
- **Not verified:** Diagnostic only; no real collision or original values confirmed; no PNG visual inspection; no `installed_assets`, Win32, Debug, or visual/original parity.
- **Assumptions:** Usage `91%` recorded from Codex handoff; all 13 `.run` logs, `2139-x64-build.out`, `2142`/`2144-x64-test.out`, and `20521`–`20524`/`20531`–`20534-x64-still.out` read directly without running commands, reading `.err` logs, reading `zone_capture.cpp`, or inspecting PNGs.
- **Next:** Confirm real collision and original values.

---

## 2026-12-16 Depth-Scaled Illustrative Perimeter Fade (`scene_shaders.hpp`; DIAGNOSTIC ONLY)
Usage **91%** to **91%**. Logs: `H:\PP-scratch\native\verify-1215\{2137-x64-build,2138-x64-test,20511-20514-x64-still}.run` (all 6 `NOT_GAMING`, `ACQUIRED`, `RELEASED`, `Exit=0`).
- **Commands (suffixes `1..4` `<z>,<m>` = `(13,edge)`, `(13,interior)`, `(24,edge)`, `(24,interior)`):**
  - `2137` build: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
  - `2138` CTest: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
  - `20511`–`20514` stills: `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous<z>.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog2051-terrain<z>-<m>.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view <m>`
- **Verified:** Depth-scaled illustrative perimeter fade in `Native/renderer/scene_shaders.hpp` (`evaluateEffectiveWallFadeWidth`, lines 110–126, called from `evaluateBoundaryWallOpacity` at line 187 with `fogDepth` from `PSBoundaryScene` line 278): x64 Release build `2137` (`7.06s`), CTest `2138` (`1.11s`, `52/52` passed in `1.03s` real excluding `installed_assets`, incl. `11/11` WARP), and diagnostic stills `20511`–`20514` (`fog2051-terrain{13,24}-{edge,interior}.png`; `0.78s`, `0.72s`, `0.64s`, `0.68s`) all exited `0` (`RELEASED`).
- **Not verified:** Diagnostic stills only; original values and collision loop unverified; no PNG visual inspection; no `installed_assets`, Win32, Debug, or visual/original parity.
- **Assumptions:** Usage `91%` recorded from Codex handoff; `2137`/`2138`/`20511`–`20514` `.run` logs, `2138-x64-test.out`, `20511`–`20514-x64-still.out`, and `Native/renderer/scene_shaders.hpp:110-126,187,278` read directly without running commands, reading `.err` logs, or inspecting PNGs.
- **Next:** Verify original values and collision loop.

---

## 2026-12-16 Illustrative Wall-Fade Width Ratio (`zone_capture.cpp`, `0.20` to `0.01`; DIAGNOSTIC ONLY)
Usage **91%** to **91%**. Logs: `H:\PP-scratch\native\verify-1215\{2131-x64-build,2132-x64-test,20491-20494-x64-still,2135-x64-build,2136-x64-test,20501-20504-x64-still}.run` (all 12 `NOT_GAMING`, `ACQUIRED`, `RELEASED`, `Exit=0`).
- **Commands (`<p>` in `{2049,2050}`; suffixes `1..4` `<z>,<m>` = `(13,edge)`, `(13,interior)`, `(24,edge)`, `(24,interior)`):**
  - `2131`, `2135` build: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
  - `2132`, `2136` CTest: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
  - `20491`–`20494`, `20501`–`20504` stills: `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous<z>.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog<p>-terrain<z>-<m>.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view <m>`
- **Verified:** First pass (`2131` build `4.37s`, `2132` CTest `0.77s` `52/52` excluding `installed_assets`, stills `20491`–`20494` `fog2049-terrain{13,24}-{edge,interior}.png` `0.69s`/`0.67s`/`0.67s`/`0.73s`; all `Exit=0`, `RELEASED`) narrowed `kIllustrativeWallFadeRatio` from `0.20` to `0.01` in `Native/renderer/zone_capture.cpp`, which accidentally changed the `edge` camera (`20491` shifted to `azim_deg=78.00`, `eye_offset=0.6614`). Second pass split framing (`kIllustrativeFramingWallFadeRatio = 0.20`, line 75) vs visual fade width (`kIllustrativeWallFadeRatio = 0.01`, line 72) in `Native/renderer/zone_capture.cpp`: x64 Release build `2135` (`4.41s`), CTest `2136` (`0.82s`, `52/52` passed in `0.74s` real excluding `installed_assets`, incl. `11/11` WARP), and diagnostic stills `20501`–`20504` (`fog2050-terrain{13,24}-{edge,interior}.png`; `0.76s`, `0.71s`, `0.68s`, `0.7s`) all exited `0` (`RELEASED`). All four logged `camera` lines in `20501`–`20504-x64-still.out` match `20481`–`20484-x64-still.out` identically (`wall_fade_width=4.7241` vs `94.4816`); brief PNG review of `fog2050` shows textured left-slope terrain (`30.87%` depth coverage, sharper detail on `terrain24`) fading cleanly into pale fog on the right for `edge`, and blue sky over hills/water (`63.94%` coverage, crisp cracked mud on `terrain24`) for `interior`.
- **Not verified:** Diagnostic stills only; not verified against original fog or collision; no boundary-source validation; no `installed_assets`, Win32, Debug, or visual/original parity.
- **Assumptions:** `2131`/`2132`/`20491`–`20494` `.run` details and `52/52` (`2132`) / prior `0.20` / usage `91%` to `91%` carried from prior entry and Codex handoff (`20491-x64-still.out` read to confirm `2049` camera shift); `2135`/`2136`/`20501`–`20504` `.run` logs, `2136-x64-test.out`, `20501`–`20504` vs `20481`–`20484` `.out` logs, `Native/renderer/zone_capture.cpp:72,75`, and `fog2050` PNGs read directly without running commands or reading `.err` logs.
- **Next:** Validate boundary source.

---

## 2026-12-16 Oblique Still Camera & Capture Runs (`f34ac05`, `a43a5c5`, `zone_capture.cpp`; DIAGNOSTIC ONLY)
Usage **91%** to **91%**; parallel Neon `211717` / `211720` (reviews) and `211854` (camera). Logs: `H:\PP-scratch\native\verify-1215\{2117-2122-x64-{build,test},20461-20464-x64-still,20471-20474-x64-still,20481-20484-x64-still}.run` (all 18 `NOT_GAMING`, `ACQUIRED`, `RELEASED`, `Exit=0`).
- **Commands (`V`=`H:\PP-scratch\native\verify-1215`, `Vf`=`H:/PP-scratch/native/verify-1215`, `C`=`H:\PP-scratch\native\captures`; `<p>` in `{2046,2047,2048}`, `<z>` in `{13,24}`, `<m>` in `{edge,interior}`):**
  - `bld`: `"C:\Program Files\CMake\bin\cmake.exe" --build <Vf>/x64 --config Release -j 8 -- /nodeReuse:false`
  - `tst`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir <Vf>/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
  - `still(<p>,<z>,<m>)`: `"<V>\x64\Release\PreyZoneCapture.exe" "<V>\corpus\zones\cretaceous<z>.zon" "<V>\stx" "<V>\corpus\catalog\Dino.cat" "<C>\fog<p>-terrain<z>-<m>.png" --scope "<V>\scope.txt" --fog-view <m>` (suffixes `1..4` = `(13,edge)`, `(13,interior)`, `(24,edge)`, `(24,interior)`).
- **Verified:** All 3 x64 Release build/CTest pairs and 12 diagnostic still runs exited `0` (`RELEASED`): `f34ac05` (`2117` `bld` `4.34s`, `2118` `tst` `0.81s` `52/52`, `20461`-`20464` `fog2046` `0.72/0.71/0.67/0.7s`); `a43a5c5` (`2119` `bld` `4.38s`, `2120` `tst` `0.89s` `52/52`, `20471`-`20474` `fog2047` `0.72/0.76/0.62/0.7s`); oblique still camera in `Native/renderer/zone_capture.cpp` (`2121` `bld` `4.32s`, `2122` `tst` `0.82s` `52/52`, `20481`-`20484` `fog2048` `0.72/0.7/0.68/0.71s`). Diagnostic findings: `fog2046` and `fog2047` are identical with zero coverage on `edge`; `fog2048` `edge` has `30.87%` depth coverage, still very pale, `78°` off normal with positive outward dot `0.2079`.
- **Not verified:** Diagnostic stills only; no verified original fog or collision parity; no wall-source validation; no `installed_assets`, Win32, Debug, or visual/original parity.
- **Assumptions:** Exact commands, exit codes, elapsed times, and `NOT_GAMING`/`ACQUIRED`/`RELEASED` states read directly from the 18 `.run` logs; commit mapping (`f34ac05`, `a43a5c5`, `Native/renderer/zone_capture.cpp` oblique still camera), `52/52` CTest counts, diagnostic image/depth metrics (`fog2046`=`fog2047` zero edge coverage; `fog2048` `30.87%` depth coverage, very pale, `78°` off normal, dot `0.2079`), Neon `211717`/`211720`/`211854` attribution, and usage `91%` to `91%` recorded from Codex handoff without running commands, reading `.out`/`.err` logs, or inspecting PNGs.
- **Next:** Validate wall source.

---

## 2026-12-16 Offline PNG Eye-Height Wall Coverage (94f8002)
Usage **91%** to **91%**; parallel Neon `210054` (scratch text logs: no verified numeric ranges) and `210057` (camera changes). Logs: `H:\PP-scratch\native\verify-1215\{2115-x64-build,2116-x64-test}.run` (both `NOT_GAMING`, `ACQUIRED`, `RELEASED`).
- **Verified:** `94f8002` (`Native/renderer/zone_capture.cpp`, offline PNG eye-height wall coverage), x64 Release build (`2115`: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`, `Exit=0`, `4.46s`, `RELEASED`) and CTest excluding `installed_assets` (`2116`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`, `Exit=0`, `0.87s`, `52/52` passed, `RELEASED`).
- **Not verified:** No PNGs (wrapper forbids `.exe`); no collision or fog parity; no verified numeric ranges in scratch text logs; no `installed_assets`, Win32, Debug, or visual/original parity.
- **Assumptions:** Exact commands, exit codes, durations, and `RELEASED` state read from `2115`/`2116` `.run` logs; commit `94f8002` (`Native/renderer/zone_capture.cpp`), `52/52` pass count, parallel Neon `210054`/`210057` findings, wrapper no-exe restriction / no PNGs, and usage `91%` to `91%` from Codex handoff without running commands or reading `.out`/`.err` logs.
- **Next:** Gated capture validation.

---

## 2026-12-16 Offline PNG Camera Vertical Mesh Preference & Fallback (a885cfa)
Usage **91%** to **91%**; parallel Neon `204734` (script review: no verified fog distances in `weather.sss`, `Missions.sss`, `no_fog.sss`) and `204737` (still camera). Logs: `H:\PP-scratch\native\verify-1215\{2058-x64-build,2059-x64-test}.run` (both `NOT_GAMING`, `ACQUIRED`, `RELEASED`).
- **Verified:** `a885cfa` (`Native/renderer/zone_capture.cpp`, offline PNG camera vertical mesh preference and explicit fallback), x64 Release build (`2058`: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`, `Exit=0`, `4.34s`, `RELEASED`) and CTest excluding `installed_assets` (`2059`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`, `Exit=0`, `0.83s`, `52/52` passed, `RELEASED`).
- **Not verified:** No PNGs (wrapper forbids `.exe`); no collision or fog parity; no verified fog distances in `weather.sss`, `Missions.sss`, or `no_fog.sss`; no `installed_assets`, Win32, Debug, or visual/original parity.
- **Assumptions:** Exact commands, exit codes, durations, and `RELEASED` state read from `2058`/`2059` `.run` logs; commit `a885cfa` (`Native/renderer/zone_capture.cpp`), `52/52` pass count, parallel Neon `204734`/`204737` findings, wrapper no-exe restriction / no PNGs, and usage `91%` to `91%` from Codex handoff without running commands or reading `.out`/`.err` logs.
- **Next:** Authorized capture validation.

---

## 2026-12-16 Offline Edge Contact Stills Verification (b37145e)
Usage **91%** to **91%**; parallel Neon `203515` (camera) and `203517` (source review), `204404` capture blocked by worker no-exe permission (no bypass). Logs: `H:\PP-scratch\native\verify-1215\{2044-x64-build,2045-x64-test}.run` (both `NOT_GAMING`, `ACQUIRED`, `RELEASED`).
- **Verified:** `b37145e` (`Native/renderer/zone_capture.cpp`, offline edge contact stills), x64 Release build (`2044`: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`, `Exit=0`, `6.31s`, `RELEASED`) and CTest excluding `installed_assets` (`2045`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`, `Exit=0`, `1.19s`, `52/52` passed including `scene_range_synthetic` and `camera_synthetic`, `RELEASED`).
- **Not verified:** No new PNGs (`204404` capture blocked by worker no-exe permission, no bypass); no authentic wall or original fog verification; no `installed_assets`, Win32, Debug, or visual/original parity.
- **Assumptions:** Still polygon fallback and configured values are approximations; exact commands, exit codes, durations, and `RELEASED` state read from `2044`/`2045` `.run` logs; commit `b37145e` (`Native/renderer/zone_capture.cpp`), `52/52` pass count (`scene_range_synthetic`, `camera_synthetic`), parallel Neon `203515`/`203517`/`204404` status, no new PNGs, and usage `91%` to `91%` from Codex handoff without running commands or reading `.out`/`.err` logs.
- **Next:** Gated image verification by authorized operator.

---

## 2026-12-16 Generic Polygon Camera Verification (42210a2)
Usage **91%** to **91%**; parallel Neon `202610` (header) and `202613` (tests) overlapped the header despite assignments (`202610` reconciled the duplicate before finishing). Logs: `H:\PP-scratch\native\verify-1215\{2030-x64-build,2031-x64-test,2032-x64-build,2033-x64-build,2034-x64-test}.run` (all `NOT_GAMING`, `ACQUIRED`, `RELEASED`).
- **Verified:** `42210a2` generic polygon camera (x64 Release). Build (`"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release --target PreyBoundaryFogTests -j 8 -- /nodeReuse:false`) and CTest `boundary_fog_synthetic` (`"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 1 -R "^boundary_fog_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`): interim `2030` build (`Exit=0`, `1.59s`) and `2031` test (`Exit=0`, `0.14s`, `1/1` passed); mid-edit `2032` build failed (`Exit=1`, `0.88s`, `C2011` duplicate struct while editing); final `2033` build (`Exit=0`, `1.62s`) and `2034` test (`Exit=0`, `0.12s`, `1/1` passed); all `RELEASED`.
- **Not verified:** Captures, map integration, other targets/configs, or visual/original parity.
- **Assumptions:** Exact commands, exit codes, durations, and `RELEASED` state read from `2030`–`2034` `.run` logs; commit `42210a2`, `1/1` test pass counts, `C2011` duplicate struct cause, Neon `202610`/`202613` overlap/reconciliation, and usage `91%` to `91%` from Codex handoff without running commands or reading `.out`/`.err` logs.
- **Next:** Verify with supplied polygon and fog settings.

---

## 2026-12-16 D3D11 Projected Horizon & Pitch Verification (edcc51c, 49550d1)
Usage **91%** start/end; Neon `201525` tests, `201527` renderer, `201833` pitch checks. Runs: `2016`/`2017`, `2020`/`2021` (all four `RELEASED`).
- **Verified:** `edcc51c` (`d3d11.cpp`/`d3d11.hpp`) and `49550d1` (`boundary_render_tests.cpp`); runs `2016`/`2017` x64 Release build (`"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release --target BoundaryRenderTests -j 8 -- /nodeReuse:false`) and CTest `boundary_render_synthetic` (`"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 1 -R "^boundary_render_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`) passed 1/1, 11/11 WARP shifted and offscreen horizons; repeat runs `2020`/`2021` passed 1/1, 11/11 including pitch `+/-atan(.5)` with FOV `pi/2` vs horizons `.25`/`.75` and invalid inputs.
- **Not verified:** Captures or scene integration. **Assumption:** Symmetric projection, no roll.
- **Next:** Check actual camera integration.

---

## 2026-12-16 D3D11 Projected Horizon Parameter (57d6bd1)
Usage **91%** start/end; Neon `201114` production, `201117` review. Logs: `2011-x64-build.run`, `2012-x64-test.run` (both `RELEASED`).
- **Verified:** `57d6bd1` D3D11 projected horizon optional parameter in `d3d11.cpp`/`.hpp` and `scene_shaders.hpp`; x64 Release build exit 0 (`"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release --target BoundaryRenderTests -j 8 -- /nodeReuse:false`); CTest `boundary_render_synthetic` 1/1, 11/11 WARP checks (`"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 1 -R "^boundary_render_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`).
- **Not verified:** Shifted horizon pixels or camera integration; no captures. **Assumption:** Callers default midpoint.
- **Next:** Verify projected horizon independently.

---

## 2026-12-16 Numerical Review
Usage **91%** start/latest; no builds, tests, or captures. Prior Neon reviews: `agy-20261216-195006` and `195009`.
- **Verified:** Codex PowerShell arithmetic: `S(2^-24) = 2.11758217880914e-21`, `1 - S` rounds to `1`, `S` times float `1e38` is `2.11758211110701e17`, and `1e200 * 5e199` overflows `double`; `native/renderer/d3d11.cpp:863` passes `blendFactor` to the sky path (`skyConstants.fogColorBlend`).
- **Not verified:** C++ extreme behavior, sky sensitivity to `blendFactor` rounding, or visual parity; no builds, tests, or captures.
- **Assumptions:** Geometry example is outside the `float` input domain.
- **Closure:** Verified PowerShell `255*2^-25 = 7.5995922088623e-6`. Static review only (Neon `195928`, `195931`): `d3d11.cpp:586,639` uses resolved fog and clip for `submitBatch` and `:863` passes `blendFactor` to sky; `scene_shaders.hpp:280-285` normalized sky lerp sensitivity `<= 1`, so isolated binary32 nearest rounding near `1` gives `<= 2^-25` normalized channel error assuming exact remaining arithmetic (a UNORM8 threshold can still shift by one code; no observed pixel result). No change warranted from rounding alone.

---

## 2026-12-16 Cross-Config Verification (`6402b2b`)
Usage **91%** start/latest; all 4 locks released; no captures. Codex ran `cmake --build D --config C --target T -j 8` then `ctest --test-dir D -C C -R ^boundary_ -j 2 --output-on-failure` (`D=H:\PP-scratch\native\verify-1215\ARCH`; logs `D\cmake-1943.log`, `D\ctest-1943.log`).
- **Win32 Release (`T=PreyBoundaryFogTests`):** built; `boundary_fog_synthetic` passed `1/1` (`0.11s`).
- **x64 Debug (`T=PreyBoundaryFogTests BoundaryRenderTests`):** built; `boundary_fog_synthetic` and `boundary_render_synthetic` passed `2/2` (`0.14s`).
- **Verified:** These build/CTest results; all 4 locks released.
- **Not verified:** Visual parity or extreme values.
- **Assumptions:** Synthetic scope only.
- **Next:** Check extreme values.

---

## 2026-12-16 Baseline & Post-Change (`6402b2b`, x64 Release Boundary Synthetic Tests)
Usage **91%** start/end. Locks released; synthetic only; no captures. Codex personally ran both baseline and post-change runs with identical commands (`D` = `H:\PP-scratch\native\verify-1215\x64`):
- **Commands:** `cmake --build D --config Release --target PreyBoundaryFogTests BoundaryRenderTests -j 8`; `ctest --test-dir D -C Release -R ^boundary_ -j 2 --output-on-failure`
- **Baseline (19:37 CT):** x64 Release build succeeded; CTest passed `2/2` (`boundary_render_synthetic`, `boundary_fog_synthetic`) in `0.09s` (`D\cmake-1934.log`, `D\ctest-1934.log`).
- **Post-change (`6402b2b`, CPU complementary fog interpolation and shader guards):** x64 Release build succeeded; CTest passed `2/2` (`boundary_render_synthetic`, `boundary_fog_synthetic`) in `0.11s` (`D\cmake-1941.log`, `D\ctest-1941.log`).
- **Verified:** Codex personally ran both baseline (`0.09s`) and post-change `6402b2b` (`0.11s`) x64 Release builds and `^boundary_` CTest (`2/2`); locks released.
- **Not verified:** Numerical extremes, visual parity, or non-synthetic coverage; no captures.
- **Assumptions:** Synthetic coverage only.
- **Next:** Verify numerical extremes.

---

## 2026-12-16 Checkpoint (Existing Edge Still Luma, DIAGNOSTIC ONLY)
**DIAGNOSTIC ONLY** handoff from existing stills only. Usage **91%** start/end. No new builds, tests, captures, code, or game work.
- **Verified:** Prior Dec 16 measurements under `H:\PP-scratch\native\captures\fog{178,191}-terrain{13,24}-edge.png` (`1280x720`), sampling every eighth pixel each axis starting `(4,4)`, luma `.2126R+.7152G+.0722B`. Mean/p05/p95: `178` `terrain13` `148.8/112.7/208.3`, `terrain24` `148.8/107.0/208.3`, `191` both `192.3/173.3/212.8`. Decoded 32bpp ARGB SHA256 differs across maps within each pair.
- **Not verified:** Cause or matched cameras. No new builds, tests, or captures.
- **Assumptions:** Grid is representative, recorded from prior handoff without commands.
- **Next:** Skip repeats unless new matched still evidence arrives.

---

## 2026-12-16 Checkpoint (Existing PNG Inventory, DIAGNOSTIC ONLY)
**Integrator warning:** Existing `H:\PP-scratch\native\captures\fog*.png` edge files differ across runs for each terrain (`NN` in `{13,24}`): unnumbered `fog-terrainNN-edge.png` differs from every numbered edge; `fog153-terrainNN-edge.png` and `fog161-terrainNN-edge.png` are each unique; `fog167-terrainNN-edge.png` = `fog178-terrainNN-edge.png`; `fog173-terrainNN-edge.png` = `fog191-terrainNN-edge.png`. Usage **91%**; no new captures or builds (**DIAGNOSTIC ONLY**).
- **Verified:** Codex ran `Get-ChildItem H:\PP-scratch\native\captures\fog*.png | Get-FileHash | Group-Object Hash`, verifying for `terrain13` and `terrain24` separately that `fog-terrainNN-interior.png` is hash-identical to `fog153-terrainNN-interior.png`, `fog161-terrainNN-interior.png`, `fog167-terrainNN-interior.png`, and `fog178-terrainNN-interior.png`, while edge hashes partition into `{unnumbered}`, `{153}`, `{161}`, `{167,178}`, and `{173,191}`.
- **Not verified:** No attribution of pixel visibility or cause from hashes; no new captures, builds, tests, visual/original parity, or image inspection.
- **Assumptions:** Recorded directly from Codex's 2026-12-16 `Get-FileHash` handoff and usage `91%` without running commands, hashing/inspecting PNGs, or modifying any other file.

---

## 2026-12-16 Checkpoint (Runs 191-195: Matched-Camera Edge Frustum Probe & Restored Verification, DIAGNOSTIC ONLY)
Logs: `H:\PP-scratch\native\verify-1215\{191-x64-build,192-x64-still,193-x64-still,194-x64-build,195-x64-test}.run`, `192`/`193-x64-still.err`, and `195-x64-test.out` (all `NOT_GAMING`, `ACQUIRED`, `RELEASED`, exit `0`); usage **91%** to **91%**. **DIAGNOSTIC ONLY** standalone static PNG stills and restored-source verification (no production changes, no parity, no game recreation or animation).
Commands (`V` = `H:\PP-scratch\native\verify-1215`, `Vf` = `H:/PP-scratch/native/verify-1215`, `C` = `H:\PP-scratch\native\captures`; `<z>` in `{13,24}`):
- `bld_x64`: `"C:\Program Files\CMake\bin\cmake.exe" --build <Vf>/x64 --config Release -j 8 -- /nodeReuse:false`
- `still191(<z>)`: `"<V>\x64\Release\PreyZoneCapture.exe" "<V>\corpus\zones\cretaceous<z>.zon" "<V>\stx" "<V>\corpus\catalog\Dino.cat" "<C>\fog191-terrain<z>-edge.png" --scope "<V>\scope.txt" --fog-view edge`
- `tst_x64`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir <Vf>/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
- **191** (`2026-12-16 19:11:09 -06:00`, `idle=38.78`, `ACQUIRED`/`RELEASED`, exit `0`, `4.55s`): `bld_x64` (temporary `measure178.patch` + `camera191.patch`)
- **192** (`2026-12-16 19:11:20 -06:00`, `idle=38.96`, `ACQUIRED`/`RELEASED`, exit `0`, `0.94s`): `still191(13)`
- **193** (`2026-12-16 19:11:27 -06:00`, `idle=39.08`, `ACQUIRED`/`RELEASED`, exit `0`, `0.82s`): `still191(24)`
- **194** (`2026-12-16 19:11:40 -06:00`, `idle=39.3`, `ACQUIRED`/`RELEASED`, exit `0`, `4.26s`): `bld_x64` (restored source after removing temporary `measure178.patch` + `camera191.patch`)
- **195** (`2026-12-16 19:11:50 -06:00`, `idle=39.47`, `ACQUIRED`/`RELEASED`, exit `0`, `0.85s`): `tst_x64` (`52/52` passed in `0.76 sec` real excluding `installed_assets`, incl. `11/11` WARP)
- **Verified:** Release `x64` runs `191`–`195` all exited `0` under host guard (`NOT_GAMING`, `ACQUIRED`, `RELEASED`). In `192`/`193-x64-still.err`, both `cretaceous13.zon` and `cretaceous24.zon` report identical `WATER_DIAG[TEMP]` counts (`kept_in_frustum=21`, `all_in_frustum=12`, `straddle_in_frustum=9`, `exp_in_frustum=21`, `exp_touches_excl_in_frustum=21`, `exp_interior_in_frustum=0`, all in `exp_comp[2/13]` at `y=85.36`, `tris=186`, `out_wall=32`) — `21` kept frustum candidates each, **NOT** pixel visibility. Codex verified SHA-256 `fog191-terrain{13,24}-edge.png` equals `fog173-terrain{13,24}-edge.png` per map, removed temporary `measure178.patch` + `camera191.patch` before `194`, rebuilt cleanly (`194`, `4.26s`), and passed CTest `52/52` in `0.76 sec` real excluding `installed_assets` (`195`, incl. `boundary_render_synthetic` `11/11` WARP).
- **Not verified:** Frustum candidate counts (`21`) are **not** pixel visibility or occlusion; no production changes; no original parity (visual, water, boundary, fog, sky, or runtime); diagnostic static stills only (no game recreation or animation); no Win32, Debug, `installed_assets`, hardware GPU run, or viewer/game launch.
- **Assumptions:** Recorded from `191`–`195` `.run` logs, `192`/`193-x64-still.err`, and `195-x64-test.out` without running commands, git, reading `191`/`194` `.out`/`.err`, `192`/`193` `.out`, `195` `.err`, or hashing/inspecting PNGs; SHA-256 `fog191`=`fog173` per-map equality, temporary `measure178.patch` + `camera191.patch` removal before `194`, no production changes, and usage `91%` to `91%` come from Codex handoff alongside the read logs on the approximate terrain boundary (`poly_verts=341`, `visible=32900`, `excl_trans=7394`, `kept_water=3728`, `excl_water=3512`).

---

## 2026-12-16 Checkpoint (Runs 178-183, 189-190: Water-Extent Diagnostic Stills & Restored Verification, DIAGNOSTIC ONLY)
Logs: `H:\PP-scratch\native\verify-1215\{178-x64-build,179-x64-still,180-x64-still,181-x64-still,182-x64-still,183-x64-build,189-x64-build,190-x64-test}.run`, `179`–`182-x64-still.{out,err}`, `183-x64-build.err`, `190-x64-test.{out,err}`, and `H:\PP-scratch\native\audit190-result.txt` (all `NOT_GAMING`, `ACQUIRED`, `RELEASED`; runs `184`–`188` unused). **DIAGNOSTIC ONLY** standalone static PNG probe and restored-source verification (no production change, game recreation, animation, original parity, or visual progress claims).
Commands (`V` = `H:\PP-scratch\native\verify-1215`, `Vf` = `H:/PP-scratch/native/verify-1215`, `C` = `H:\PP-scratch\native\captures`; `<z>` in `{13,24}`, `<m>` in `{interior,edge}`):
- `bld_x64`: `"C:\Program Files\CMake\bin\cmake.exe" --build <Vf>/x64 --config Release -j 8 -- /nodeReuse:false`
- `still_x64(<z>,<m>)`: `"<V>\x64\Release\PreyZoneCapture.exe" "<V>\corpus\zones\cretaceous<z>.zon" "<V>\stx" "<V>\corpus\catalog\Dino.cat" "<C>\fog178-terrain<z>-<m>.png" --scope "<V>\scope.txt" --fog-view <m>`
- `tst_x64`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir <Vf>/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
- **178** (`2026-12-16 18:56:04 -06:00`, `idle=23.69`, `ACQUIRED`/`RELEASED`, exit `0`, `4.41s`): `bld_x64` (temporary water-extent diagnostic probe, archived privately as `measure178.patch` and removed from source)
- **179** (`2026-12-16 18:56:20 -06:00`, `idle=23.94`, `ACQUIRED`/`RELEASED`, exit `0`, `1.76s`): `still_x64(13,interior)`
- **180** (`2026-12-16 18:56:49 -06:00`, `idle=24.45`, `ACQUIRED`/`RELEASED`, exit `0`, `0.93s`): `still_x64(13,edge)`
- **181** (`2026-12-16 18:56:56 -06:00`, `idle=24.57`, `ACQUIRED`/`RELEASED`, exit `0`, `0.94s`): `still_x64(24,interior)`
- **182** (`2026-12-16 18:57:03 -06:00`, `idle=24.69`, `ACQUIRED`/`RELEASED`, exit `0`, `0.93s`): `still_x64(24,edge)`
- **183** (`2026-12-16 18:57:15 -06:00`, `idle=24.89`, `ACQUIRED`/`RELEASED`, no exit): `bld_x64` (interrupted on gaming; empty `.err`)
- **184–188**: unused
- **189** (`2026-12-16 19:02:19 -06:00`, `idle=29.95`, `ACQUIRED`/`RELEASED`, exit `0`, `1.16s`): `bld_x64` (restored source build success)
- **190** (`2026-12-16 19:02:26 -06:00`, `idle=30.06`, `ACQUIRED`/`RELEASED`, exit `0`, `0.82s`): `tst_x64` (`52/52` passed in `0.73 sec` real, excluding `installed_assets`, incl. `11/11` WARP, empty `.err`)
- **Verified:** Release `x64` runs `178`–`182` (exit `0`), `183` (interrupted, no exit/elapsed, empty `.err`), and restored runs `189` (build exit `0`, `1.16s`) and `190` (CTest exit `0`, `52/52` passed in `0.73 sec` real excluding `installed_assets`, incl. `boundary_render_synthetic` `11/11` WARP, empty `.err`), all guarded (`NOT_GAMING`, `ACQUIRED`, `RELEASED`). Across `179`–`182` (`cretaceous13.zon` and `cretaceous24.zon` identical), `WATER_DIAG[TEMP]` reports `7240` water tris (`3728` kept / `3512` excluded) in two flat `y` bands (`y=72.31`: `5850` total / `2412` kept; `y=85.36`: `1390` total / `1316` kept), with `2275` kept exposed (`1222` in-wall / `1053` out-of-wall; `1453` buried) across `13` exposed components. Interior views (`179`/`181`) logged `kept_in_frustum=231`, `exp_in_frustum=45`; edge views (`180`/`182`) logged `0` across frustum fields. Per `audit190-result.txt`, `174`/`175` and `180`/`182` used different camera coordinates (`174`/`175` `measure173.patch` forced south-edge `eye=(471.18,96.44,113.05)`, `azim=180°`; `180`/`182` `measure178.patch`, applied independently on base `b8025b0`, used default NW-edge `eye=(76.32,175.22,785.33)`, `azim=300°` looking WNW while all water lies east at `x=[97.61,1414.46]`, kept `x=[194.88,1042.14]`), so the `0` frustum counts in `180`/`182` do **not** contradict the `174`/`175` water hits and `180`/`182` global stats corroborate `174`/`175` (`exp_comp[2/13]` at `y=85.36`, `186` tris, `32` out-of-wall). The four `fog178` PNGs match `fog167` by SHA-256; `measure178.patch` was archived privately and removed from source.
- **Not verified:** No production change; no original parity (visual, water, boundary, fog, sky, or runtime) or visual progress claims; no justified removal of faces/water; no game recreation or animation; no Win32, Debug, `installed_assets`, hardware GPU run, or viewer/game launch.
- **Assumptions:** Diagnostic-only offline still runs on the approximate terrain boundary (`poly_verts=341`, `visible=32900`, `excl_trans=7394`, `kept_water=3728`, `excl_water=3512`, identical across `174`/`175` and `179`–`182`); `fog178`=`fog167` equality is by SHA-256 without pixel-level parity claims.
- **Next:** Matched-camera diagnostic static stills.

---

## 2026-12-16 Checkpoint (Runs 173-177: Patch-Pixel Probe & Restored `f072fef` Rebuild, DIAGNOSTIC ONLY)
Logs: `H:\PP-scratch\native\verify-1215\{173-x64-build,174-x64-still,175-x64-still,176-x64-build,177-x64-test}.run` and `174`/`175-x64-still.out` (all `NOT_GAMING`, `ACQUIRED`, `RELEASED`); usage **91%** to **91%**. **DIAGNOSTIC ONLY** standalone static PNG rendering only (no production change, no game recreation, animation, original parity, or justified removal).
- **173** (`2026-12-16 18:44:24 -06:00`, `idle=12.03`, exit `0`, `4.46s`): `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false` (temporary measurement patch saved privately at `H:\PP-scratch\native\measure173.patch`)
- **174** (`2026-12-16 18:44:34 -06:00`, `idle=12.2`, exit `0`, `0.71s`): `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous13.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog173-terrain13-edge.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view edge`
- **175** (`2026-12-16 18:44:41 -06:00`, `idle=12.32`, exit `0`, `0.67s`): `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous24.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog173-terrain24-edge.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view edge`
- **176** (`2026-12-16 18:45:03 -06:00`, `idle=12.69`, exit `0`, `4.13s`): `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false` (restored `f072fef` source)
- **177** (`2026-12-16 18:45:13 -06:00`, `idle=12.84`, exit `0`, `0.91s`): `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
- **Verified:** Codex-verified Release `x64` runs `173`–`177` (all exit `0`, `NOT_GAMING`, `ACQUIRED`, `RELEASED`). Temporary measurement build (`173`, patch saved privately at `H:\PP-scratch\native\measure173.patch`) produced **DIAGNOSTIC ONLY** `fog173` stills (`174`/`175`, near-match `fog161` camera rounded XZ `eye=(471.18,96.44,113.05)`): `PATCH` probes in both `174`/`175-x64-still.out` hit `face=7863` (`code=7`, `y=86.47`, GPU `z=0.961770`) at center `(250,250)` vs `0096-water.stx` (`code=67`, `y=85.36`) at left `(150,250)` (`face=6004`, `gpu_z=0.966093`), right `(350,250)` (`face=6002`, `gpu_z=0.966093`), and below `(250,300)` (`face=6003`, `gpu_z=0.952437`), with sky above at `(250,210)` (`gpu_z=1.000000`, `vis_hits=0`). Restored `f072fef` source rebuilt cleanly (`176`, `4.13s`) and passed CTest `52/52` excluding `installed_assets` (`177`, `0.91s`).
- **Not verified:** No production change; no original parity (visual, water, boundary, fog, sky, or runtime) or justified removal of any faces/water; no full water-extent audit; no game recreation or animation; no Win32, Debug, `installed_assets`, hardware GPU run, or viewer/game launch.
- **Assumptions:** Recorded from `173`–`177` `.run` logs and `174`/`175-x64-still.out` `PATCH` lines without running commands, git, reading `173`/`176`/`177` `.out`/`.err`, reading `measure173.patch`, or inspecting PNG pixels; private `measure173.patch` archive, `fog161` rounded-XZ camera near-match, restored `f072fef` attribution, `52/52` CTest count, and `91%` to `91%` usage come from Codex handoff.
- **Next:** Inspect water extent.

---

## 2026-12-16 Checkpoint (Runs 167-172: Release x64 Edge Photo Composition, `f072fef`, DIAGNOSTIC ONLY)
Logs: `H:\PP-scratch\native\verify-1215\{167-x64-build,168-x64-test,169-x64-still,170-x64-still,171-x64-still,172-x64-still}.run` (all `NOT_GAMING`, `ACQUIRED`, `RELEASED`); usage **91%** to **91%**. **DIAGNOSTIC ONLY** standalone static PNG photography for `f072fef` (`zone_capture.cpp` edge photo composition; approximate boundary, illustrative ranges, distance `80.3094`; no game recreation, animation, or parity).
- **167** (`2026-12-16 18:26:33 -06:00`, `idle=20.39`, exit `0`, `7.19s`): `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
- **168** (`2026-12-16 18:26:46 -06:00`, `idle=20.62`, exit `0`, `0.8s`): `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
- **169** (`2026-12-16 18:26:53 -06:00`, `idle=20.73`, exit `0`, `0.75s`): `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous13.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog167-terrain13-interior.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view interior`
- **170** (`2026-12-16 18:27:00 -06:00`, `idle=20.84`, exit `0`, `0.67s`): `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous13.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog167-terrain13-edge.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view edge`
- **171** (`2026-12-16 18:27:07 -06:00`, `idle=20.96`, exit `0`, `0.73s`): `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous24.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog167-terrain24-interior.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view interior`
- **172** (`2026-12-16 18:27:13 -06:00`, `idle=21.07`, exit `0`, `0.7s`): `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous24.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog167-terrain24-edge.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view edge`
- **Verified:** Codex-verified Release `x64` runs `167`–`172` for `f072fef` (`zone_capture.cpp` edge photo composition, all exit `0`, `NOT_GAMING`, `ACQUIRED`, `RELEASED`): build passed (`167`, `7.19s`), CTest `52/52` excluding `installed_assets` (`168`, `0.8s`), and four **DIAGNOSTIC ONLY** standalone static PNG stills written to `H:\PP-scratch\native\captures\fog167-terrain{13,24}-{interior,edge}.png` (`169`–`172`). Interior PNGs (`13`/`24`) are SHA-256 identical to `fog161`; both edges (distance `80.3094`, approximate boundary, illustrative ranges) show textured ridges with fog in the gap, and the previous rectangular patch is out of view.
- **Not verified:** Root cause of the previous rectangular patch remains unresolved (out of view rather than isolated/fixed); approximate boundary and illustrative ranges only — no parity (visual, boundary, fog, sky, or runtime); no game recreation or animation; no Win32, Debug, `installed_assets`, hardware GPU run, or viewer/game launch.
- **Assumptions:** Recorded from `167-x64-build.run`, `168-x64-test.run`, and `169`–`172-x64-still.run` without running commands, git, reading `.out`/`.err`, opening `zone_capture.cpp`, or inspecting PNG pixels; `f072fef` attribution, `52/52` count, `fog161` interior SHA-256 identity, distance `80.3094`, edge visual observations (textured ridges, fog in gap, previous rectangle out of view, cause unresolved), approximate boundary / illustrative ranges scope, and `91%` to `91%` usage come from Codex handoff.
- **Next:** Isolate the prior rectangular patch under the same camera.

---

## 2026-12-16 Checkpoint (Runs 161-166: Release x64 Edge Still Framing 85% / 20°, DIAGNOSTIC ONLY)
Logs: `H:\PP-scratch\native\verify-1215\{161-x64-build,162-x64-test,163-x64-still,164-x64-still,165-x64-still,166-x64-still}.run` (all `NOT_GAMING`, `ACQUIRED`, `RELEASED`); usage **91%** to **91%**. **DIAGNOSTIC ONLY** standalone static PNG still photography (edge still framing `85%`, `20` degrees in `zone_capture.cpp`; no game recreation, animation, or parity).
- **161** (`2026-12-16 18:16:42 -06:00`, `idle=10.55`, exit `0`, `4.22s`): `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
- **162** (`2026-12-16 18:16:52 -06:00`, `idle=10.71`, exit `0`, `0.84s`): `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
- **163** (`2026-12-16 18:16:59 -06:00`, `idle=10.82`, exit `0`, `0.72s`): `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous13.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog161-terrain13-interior.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view interior`
- **164** (`2026-12-16 18:17:05 -06:00`, `idle=10.93`, exit `0`, `0.64s`): `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous13.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog161-terrain13-edge.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view edge`
- **165** (`2026-12-16 18:17:12 -06:00`, `idle=11.04`, exit `0`, `0.67s`): `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous24.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog161-terrain24-interior.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view interior`
- **166** (`2026-12-16 18:17:18 -06:00`, `idle=11.15`, exit `0`, `0.63s`): `"H:\PP-scratch\native\verify-1215\x64\Release\PreyZoneCapture.exe" "H:\PP-scratch\native\verify-1215\corpus\zones\cretaceous24.zon" "H:\PP-scratch\native\verify-1215\stx" "H:\PP-scratch\native\verify-1215\corpus\catalog\Dino.cat" "H:\PP-scratch\native\captures\fog161-terrain24-edge.png" --scope "H:\PP-scratch\native\verify-1215\scope.txt" --fog-view edge`
- **Verified:** Codex-verified Release `x64` runs `161`–`166` (all exit `0`, `NOT_GAMING`, `ACQUIRED`, `RELEASED`): build passed (`161`, `4.22s`), CTest `52/52` excluding `installed_assets` (`162`, `0.84s`), and four **DIAGNOSTIC ONLY** standalone static PNG stills written to `H:\PP-scratch\native\captures\fog161-terrain{13,24}-{interior,edge}.png` (`163`–`166`) for edge still framing `85%`, `20` degrees in `zone_capture.cpp`. Sampled Rec.709 stride-8 luma: `fog161` terrain `13`/`24` interiors `130.7`/`137.3` (matching `fog153` hash prefixes); edges both `192.5` vs `206.7` (`fog153`).
- **Not verified:** No claim that prior visual/edge artifacts (such as washout or the left rectangular patch) are fixed; no full-image visual inspection; no parity (visual, boundary, fog, sky, or runtime); no game recreation or animation; no Win32, Debug, `installed_assets`, hardware GPU run, or viewer/game launch.
- **Assumptions:** Recorded from `161-x64-build.run`, `162-x64-test.run`, and `163`–`166-x64-still.run` without running commands, git, reading `.out`/`.err`, opening `zone_capture.cpp`, or inspecting PNG pixels; `52/52` count, `zone_capture.cpp` `85%`/`20` degrees framing context, sampled Rec.709 stride-8 luma (`130.7`/`137.3`, `192.5` vs `206.7`), `fog153` hash-prefix match, and `91%` to `91%` usage come from Codex handoff.

---

## 2026-12-16 Checkpoint (Runs 159-160: Generic Standalone D3D11 Synthetic Fog Validation)
Logs: `H:\PP-scratch\native\verify-1215\159-x64-build.run`, `160-x64-test.run` (both `NOT_GAMING`, `ACQUIRED`, `RELEASED`); usage **91%**. Generic standalone D3D11 synthetic fog validation only (no game content or recreation).
- **159** (`2026-12-16 17:52:14 -06:00`, `NOT_GAMING`, `idle=11.56`, `ACQUIRED`, `RELEASED`, exit `0`, `0.8s`): `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release --target BoundaryRenderTests -j 8 -- /nodeReuse:false`
- **160** (`2026-12-16 17:52:21 -06:00`, `NOT_GAMING`, `idle=11.67`, `ACQUIRED`, `RELEASED`, exit `0`, `0.23s`): `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 1 -R "^boundary_render_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`
- **Verified:** Release `x64` targeted `BoundaryRenderTests` build (`159`, exit `0`, `0.8s`) and CTest `boundary_render_synthetic` `1/1` passed in `0.08 sec` (`160`, exit `0`, wrapper `0.23s`), both guarded (`NOT_GAMING`, `ACQUIRED`, `RELEASED`), for generic standalone D3D11 synthetic fog validation only.
- **Not verified:** No captures; no game content or recreation; no full CTest suite, Win32, Debug, `installed_assets`, hardware GPU run, or viewer/game launch; no visual or runtime parity claims.
- **Assumptions:** Recorded from `159-x64-build.run` and `160-x64-test.run` without running commands, git, or reading `.out`/`.err`; `1/1` passed in `0.08 sec` CTest result, standalone D3D11 synthetic fog scope, and `91%` usage come from Codex handoff.

---

## 2026-12-16 Checkpoint (Runs 153-158: Release x64 Camera Draft, DIAGNOSTIC ONLY)
Logs: `H:\PP-scratch\native\verify-1215\{153-x64-build,154-x64-test,155-x64-still,156-x64-still,157-x64-still,158-x64-still}.run` (all `NOT_GAMING`, `ACQUIRED`, `RELEASED`); usage **91%**. **DIAGNOSTIC ONLY** (fallback outline, illustrative parameters, no parity).
- **153** (`2026-12-16 17:46:57 -06:00`, `idle=6.28`, exit `0`, `4.34s`): `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
- **154** (`2026-12-16 17:47:08 -06:00`, `idle=6.46`, exit `0`, `1.28s`): `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
- **155–158** (`V` = `H:\PP-scratch\native\verify-1215`, `C` = `H:\PP-scratch\native\captures`): `"<V>\x64\Release\PreyZoneCapture.exe" "<V>\corpus\zones\cretaceous<z>.zon" "<V>\stx" "<V>\corpus\catalog\Dino.cat" "<C>\fog153-terrain<z>-<m>.png" --scope "<V>\scope.txt" --fog-view <m>`
  - **155** (`17:48:18 -06:00`, `idle=7.62`, exit `0`, `0.79s`): `<z>=13`, `<m>=interior`
  - **156** (`17:48:25 -06:00`, `idle=7.74`, exit `0`, `0.67s`): `<z>=13`, `<m>=edge`
  - **157** (`17:48:32 -06:00`, `idle=7.86`, exit `0`, `0.7s`): `<z>=24`, `<m>=interior`
  - **158** (`17:48:39 -06:00`, `idle=7.98`, exit `0`, `0.66s`): `<z>=24`, `<m>=edge`
- **Verified:** Codex-verified Release `x64` camera draft (`153`–`158`, all exit `0`, `RELEASED`): build passed (`153`, `4.34s`), CTest `52/52` excluding `installed_assets` (`154`, `1.28s`), and four **DIAGNOSTIC ONLY** stills written to `H:\PP-scratch\native\captures\fog153-terrain{13,24}-{interior,edge}.png` (`155`–`158`). Both interiors (`13`/`24`) are hash-identical to prior with brightness `130.58`/`137.25`. Both edges report distance `61.4131`, opacity `0.2352`, and brightness `206.58`, washed out with a left rectangular patch per Codex thumbnail review.
- **Not verified:** Fallback outline and illustrative parameters only — no original boundary, fog, sky, or visual/runtime parity; edge washout / left rectangular patch root cause is unverified; no Win32, Debug, `installed_assets`, hardware GPU test run, or viewer/game launch.
- **Assumptions:** Recorded from `153-x64-build.run`, `154-x64-test.run`, and `155`–`158-x64-still.run` without running commands, inspecting git, reading `.out`/`.err`, or inspecting PNG pixels; camera-draft scope, `52/52` count, interior hash equality, brightness/distance/opacity values (`130.58`/`137.25`, `61.4131`/`0.2352`/`206.58`), Codex thumbnail review, and `91%` usage come from Codex handoff.

---

## 2026-12-16 Checkpoint (Runs 151-152: `PSBoundaryScene` Fog-Saturation Early-Out, `0a3aa45`)
Logs: `H:\PP-scratch\native\verify-1215\151-x64-build.run`, `152-x64-test.run` (both `NOT_GAMING`, `ACQUIRED`, `RELEASED`); usage **91%**.
- **151** (`2026-12-16 17:31:02 -06:00`, `idle=32.22`, exit `0`, `2.2s`): `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
- **152** (`2026-12-16 17:31:09 -06:00`, `idle=32.34`, exit `0`, `0.83s`): `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
- **Verified:** Codex Release x64 runs for `0a3aa45` (`PSBoundaryScene` skips polygon scan when distance fog saturates): build `151` (exit `0`, `2.2s`) and CTest `152` `52/52` excluding `installed_assets` incl. `11/11` WARP (exit `0`, `0.83s`).
- **Not verified:** No timing benefit, translucent coverage, captures, or visual parity established; no Win32, Debug, `installed_assets`, hardware GPU, or viewer/game launch.
- **Assumptions:** Recorded from `151-x64-build.run` and `152-x64-test.run` without running commands, git, or reading `.out`/`.err`; `0a3aa45` summary, `52/52`/`11/11` counts, and `91%` usage come from Codex handoff.

---

## 2026-12-16 Checkpoint (Runs 147-150: Release Win32 & Debug x64 Verification, `54ffa29` at `b5f194e`)
Logs: `H:\PP-scratch\native\verify-1215\147-Win32-build.run`, `148-Win32-test.run`, `149-x64-build.run`, `150-x64-test.run` (all `NOT_GAMING`, `ACQUIRED`, `RELEASED`); usage **91%** start / **91%** end.
- **147** (`2026-12-16 17:25:15 -06:00`, `idle=26.44`, exit `0`, `2.16s`): `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/Win32 --config Release -j 8 -- /nodeReuse:false`
- **148** (`2026-12-16 17:25:22 -06:00`, `idle=26.56`, exit `0`, `1.19s`): `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/Win32 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`
- **149** (`2026-12-16 17:25:40 -06:00`, `idle=26.86`, exit `0`, `10.55s`): `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Debug --target BoundaryRenderTests -j 8 -- /nodeReuse:false`
- **150** (`2026-12-16 17:25:56 -06:00`, `idle=27.12`, exit `0`, `0.25s`): `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Debug -j 1 -R "^boundary_render_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`
- **Verified:** Codex verification of `54ffa29` at `b5f194e` (all `RELEASED`): `147`–`148` Release Win32 build and `50/50` CTest (excl. `installed_assets`, incl. `camera`, `scene_range`, `boundary_fog`; shader and WARP tests are `x64`-only); `149`–`150` Debug x64 `BoundaryRenderTests` build and `1/1` CTest (`11/11` WARP).
- **Not verified:** No Debug Win32, no full Debug x64 CTest, no `installed_assets`, no hardware GPU execution, no captures, no viewer or original game launch, and no game, visual, audio, or runtime parity claims.
- **Assumptions:** Recorded from the four `.run` logs without executing commands, inspecting git history, or reading `.out`/`.err` logs; `54ffa29`/`b5f194e` attribution, `50/50` / `1/1` / `11/11` counts, shader/WARP `x64`-only scope, and `91%` start/end usage reflect Codex handoff alongside the read `.run` logs.

---

## 2026-12-16 Checkpoint (Runs 145-146: Final x64 Verification After Renderer-Owned Shader Cleanup, `54ffa29`)

Final Release x64 verification for commit `54ffa29` after renderer-owned shader cleanup (generic D3D11 compatibility only). Logs: `H:\PP-scratch\native\verify-1215\{145-x64-build,146-x64-test}.run`.

Exact commands (`x64`, same as runs `143`–`144`):
- `bld_x64`: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
- `tst_x64`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`

| ID | Timestamp (-06:00) | Arch | Action | Command | Exit | Elapsed s | Guard | Notes |
| --- | --- | --- | --- | --- | ---: | ---: | --- | --- |
| 145 | 2026-12-16 17:22:36 | x64 | build | `bld_x64` | 0 | 6.35 | NOT_GAMING, idle=23.79, RELEASED | Final Release x64 build (`54ffa29`, post renderer-owned shader cleanup) |
| 146 | 2026-12-16 17:22:47 | x64 | test | `tst_x64` | 0 | 1.18 | NOT_GAMING, idle=23.98, RELEASED | Final Release x64 full CTest 52/52, WARP 11/11 (`54ffa29`) |

- **Verified:** Release `x64` runs `145` (build, exit `0`, `6.35s`) and `146` (full CTest excluding `installed_assets`, exit `0`, `1.18s`, `52/52`, WARP `11/11`) under host guard (`NOT_GAMING`, `ACQUIRED`, `RELEASED`) for `54ffa29` after renderer-owned shader cleanup.
- **Not verified:** No Win32 build or CTest (last Win32 full green remains run `97`, `48/48`), no `installed_assets`, no hardware GPU execution, no new PNG captures, no viewer or original game launch, and no visual, audio, or runtime parity against the original game (generic D3D11 compatibility only).
- **Assumptions:** Recorded from `H:\PP-scratch\native\verify-1215\{145-x64-build,146-x64-test}.run` without running commands, inspecting git history, or reading `.out`/`.err` logs; commit `54ffa29`, renderer-owned shader cleanup context, `52/52` / WARP `11/11` counts, and `91%` start/end usage reflect Codex handoff alongside the read `.run` logs.
- **Usage:** Weekly Codex usage **91%** start / **91%** end.

---

## 2026-12-16 Checkpoint (Runs 142-144: Full x64 CTest Regression & Intermediate Shader Split)

Historical Release x64 verification ledger for generic D3D11 compatibility only. Run `142` recorded a full x64 CTest regression check (`51/52`, failing `#15 scene_shader_compile`); runs `143`–`144` rebuilt and passed `52/52` on an intermediate shader split before lifetime cleanup. Logs: `H:\PP-scratch\native\verify-1215\{142-x64-test,143-x64-build,144-x64-test}.{run,out,err}`.

Exact commands (`x64`):
- `bld_x64`: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
- `tst_x64`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V`

| ID | Timestamp (-06:00) | Arch | Action | Command | Exit | Elapsed s | Guard | Notes |
| --- | --- | --- | --- | --- | ---: | ---: | --- | --- |
| 142 | 2026-12-16 17:14:03 | x64 | test | `tst_x64` | 8 | 1.17 | NOT_GAMING, idle=15.24, RELEASED | Full x64 CTest 51/52 (98%, real 1.08s); failed `#15 scene_shader_compile` (`expected 4 VS output parameters`); WARP 11/11 |
| 143 | 2026-12-16 17:20:17 | x64 | build | `bld_x64` | 0 | 2.33 | NOT_GAMING, idle=21.48, RELEASED | Release x64 build (`d3d11.cpp`, `shader_compile_tests.cpp` -> `PreyShaderCompileTests`, `PreyRendererD3D11`, `BoundaryRenderTests`, `PreyZoneCapture`) |
| 144 | 2026-12-16 17:20:25 | x64 | test | `tst_x64` | 0 | 0.85 | NOT_GAMING, idle=21.6, RELEASED | Intermediate shader split (pre-lifetime-cleanup) full x64 CTest 52/52 (100%, real 0.77s); `scene_shader_compile` passed (`vs_5_0` 13 instr, `ps_5_0` 24 instr, union 176B/5 vars); WARP 11/11 |

- **Verified:** Release `x64` runs `142`–`144` under host guard (`NOT_GAMING`, `ACQUIRED`, `RELEASED`): `142` passed `51/52` (`98%`, exit `8`, real `1.08s`) with `1` failure (`Test #15: scene_shader_compile`, `0.11s`, `expected 4 VS output parameters`); `143` built cleanly (exit `0`, `2.33s`, empty `.err`); `144` passed `52/52` (`100%`, exit `0`, real `0.77s`, empty `.err`) at the intermediate shader split prior to lifetime cleanup, including `Test #15: scene_shader_compile` (`0.13s`: `vs_5_0` `3` inputs, `4` outputs, `1` resource, `1` cbuffer, `176` cbuffer bytes, `2` used vars, `13` instructions; `ps_5_0` `4` inputs, `3` consumed inputs, `1` output, `3` resources, `1` cbuffer, `176` cbuffer bytes, `3` used vars, `24` instructions; union `176` cbuffer bytes, `5` used vars), `Test #52: boundary_render_synthetic` (`0.10s`, `11/11` synthetic WARP D3D11 checks), and all repeated offline parity/corpus totals (`oracle_compare` `68/68` x3, `start_height_compare` `256/256`, `motion_compare` `216/216`, `tick_compare` `144/144`, `world_batch_compare` `5/5`, `clocks_synthetic` `22` tests, `clock_sites` `26/26`, `rtti_coverage` `362` descriptors/`329` linked/`326` edges, `wave_decode_corpus` `118` files/`5,305,604` blocks, `stex_corpus` `307/307`, `texture_upload_corpus` `307/307` / `765` levels, `materials_corpus` `235/237` models / `0/40` zones, `scene_model_corpus` `113`/`28,162`/`411`, `scene_zone_corpus` `43,806`/`43,806`/`7,789` faces, `zone_corners_corpus` `657,309` corners, `camera_zone_corpus` `3`/`3`/`3`/`9`/`27`).
- **Not verified:** Run `144` verifies only the intermediate shader-split state before lifetime cleanup (not post-cleanup state); no Win32 build or CTest (last Win32 full green remains run `97`, `48/48`), no `installed_assets`, no hardware GPU execution, no new PNG captures, no viewer or original game launch, and no visual, audio, or runtime parity against the original game (generic D3D11 compatibility only).
- **Assumptions:** Recorded strictly from `H:\PP-scratch\native\verify-1215\{142-x64-test,143-x64-build,144-x64-test}.{run,out,err}` without executing commands, inspecting git history, or editing code; `.run`/`.out` logs do not print commit SHAs; intermediate shader-split / pre-lifetime-cleanup context and weekly `91%` usage reflect Codex handoff alongside the read logs.
- **Usage:** Weekly Codex usage **91%**.

---

## 2026-12-16 Checkpoint (Runs 126-141: Diagnostic Fog Stills & Terrain Outline Fallback, `fdee4e0`)

Release x64 verification by Codex for commit `fdee4e0` (`Native/renderer/still_boundary.hpp`, `Native/renderer/zone_capture.cpp`): 341-vertex terrain outline fallback (`boundary_source=still_approximation`), excluding `3512` water triangles by centroid and `7394` transparent triangles (`10906` excluded, `32900` visible), with illustrative scale-relative fog ranges only. Logs: `H:\PP-scratch\native\verify-1215\{126..141}-x64-{still,build,test}.run` (representative commands in `136-x64-build.run`, `137-x64-still.run`, `141-x64-test.run`).

Exact commands (`x64`; `V` = `H:\PP-scratch\native\verify-1215`, `Vf` = `H:/PP-scratch/native/verify-1215`, `C` = `H:\PP-scratch\native\captures`; `<z>` in `{13,24}`, `<m>` in `{interior,edge}`):
- `bld_x64`: `"C:\Program Files\CMake\bin\cmake.exe" --build <Vf>/x64 --config Release -j 8 -- /nodeReuse:false`
- `still_x64(<z>,<m>)`: `"<V>\x64\Release\PreyZoneCapture.exe" "<V>\corpus\zones\cretaceous<z>.zon" "<V>\stx" "<V>\corpus\catalog\Dino.cat" "<C>\fog-terrain<z>-<m>.png" --scope "<V>\scope.txt" --fog-view <m>`
- `br_tst`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir <Vf>/x64 -C Release -j 1 -R "^boundary_render_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`

| ID | Timestamp (-06:00) | Arch | Action | Command | Exit | Elapsed s | Guard | Notes |
| --- | --- | --- | --- | --- | ---: | ---: | --- | --- |
| 126 | 2026-12-16 15:51:33 | x64 | still | `still_x64(13,interior)` | 1 | 0.32 | NOT_GAMING, idle=21.82, RELEASED | Failed: missing closed wall loop |
| 127 | 2026-12-16 15:51:42 | x64 | still | `still_x64(24,interior)` | 1 | 0.28 | NOT_GAMING, idle=21.97, RELEASED | Failed: missing closed wall loop |
| 128 | 2026-12-16 15:56:06 | x64 | build | `bld_x64` | 0 | 3.81 | NOT_GAMING, idle=26.38, RELEASED | Release x64 build |
| 129 | 2026-12-16 15:56:21 | x64 | still | `still_x64(13,interior)` | 1 | 1.14 | NOT_GAMING, idle=26.63, RELEASED | Failed: missing closed wall loop |
| 130 | 2026-12-16 15:56:37 | x64 | still | `still_x64(24,interior)` | 1 | 1.14 | NOT_GAMING, idle=26.89, RELEASED | Failed: missing closed wall loop |
| 131 | 2026-12-16 16:03:25 | x64 | build | `bld_x64` | 0 | 4.13 | NOT_GAMING, idle=33.7, RELEASED | Release x64 build |
| 132 | 2026-12-16 16:03:38 | x64 | still | `still_x64(13,interior)` | 0 | 0.66 | NOT_GAMING, idle=33.91, RELEASED | First diagnostic still (`13` interior) |
| 133 | 2026-12-16 16:03:51 | x64 | still | `still_x64(13,edge)` | 0 | 0.64 | NOT_GAMING, idle=34.12, RELEASED | First diagnostic still (`13` edge) |
| 134 | 2026-12-16 16:03:58 | x64 | still | `still_x64(24,interior)` | 0 | 0.68 | NOT_GAMING, idle=34.23, RELEASED | First diagnostic still (`24` interior) |
| 135 | 2026-12-16 16:04:04 | x64 | still | `still_x64(24,edge)` | 0 | 0.64 | NOT_GAMING, idle=34.35, RELEASED | First diagnostic still (`24` edge) |
| 136 | 2026-12-16 17:04:32 | x64 | build | `bld_x64` | 0 | 4.38 | NOT_GAMING, idle=5.72, RELEASED | Release x64 rebuild (`fdee4e0`) |
| 137 | 2026-12-16 17:04:56 | x64 | still | `still_x64(13,interior)` | 0 | 0.77 | NOT_GAMING, idle=6.13, RELEASED | Improved still (`fdee4e0`), mean brightness 130.58 |
| 138 | 2026-12-16 17:05:04 | x64 | still | `still_x64(13,edge)` | 0 | 0.75 | NOT_GAMING, idle=6.26, RELEASED | Improved still (`fdee4e0`), mean brightness 173.50 |
| 139 | 2026-12-16 17:05:11 | x64 | still | `still_x64(24,interior)` | 0 | 0.72 | NOT_GAMING, idle=6.38, RELEASED | Improved still (`fdee4e0`), mean brightness 137.25 |
| 140 | 2026-12-16 17:05:19 | x64 | still | `still_x64(24,edge)` | 0 | 0.69 | NOT_GAMING, idle=6.5, RELEASED | Improved still (`fdee4e0`), mean brightness 173.57 |
| 141 | 2026-12-16 17:05:42 | x64 | test | `br_tst` | 0 | 0.24 | NOT_GAMING, idle=6.9, RELEASED | `boundary_render_synthetic` 1/1, WARP 11/11 (`fdee4e0`) |

- **Verified:** Codex-verified Release `x64` runs `126`–`141` (all `RELEASED`): `126`/`127`/`129`/`130` failed (exit `1`, missing closed wall loop), `128`/`131` builds passed, `132`–`135` first diagnostic stills passed, `136` rebuild passed (`fdee4e0`), `137`–`140` four improved PNG stills passed at `H:\PP-scratch\native\captures\fog-terrain{13,24}-{interior,edge}.png` with mean brightness `130.58`, `173.50`, `137.25`, `173.57` respectively (341-vertex terrain outline fallback, `32900` visible faces, `10906` excluded = `3512` water by centroid + `7394` transparent), and `141` passed `boundary_render_synthetic` `1/1`, WARP `11/11`.
- **Not verified:** No verified per-zone collision wall, no verified original fog values or sky parameters (illustrative scale-relative ranges only), no visual or runtime parity against the original game, no hardware GPU test run for `boundary_render_synthetic`, no Win32 build/test, no full CTest suite, and no viewer/game launch.
- **Assumptions:** `fdee4e0` commit/file metadata, missing-closed-wall-loop failure reason on `126`/`127`/`129`/`130`, `3512` water-by-centroid / `7394` transparent exclusion split (summing to logged `excluded_wall_faces=10906`), and `91%` start/end usage come from Codex handoff alongside read `.run` logs `126`–`141` and `.out` logs `137`–`141`; diagnostic stills remain illustrative approximations only.
- **Usage:** Weekly Codex usage **91%** start / **91%** end.
- **Next:** Original fog evidence.

### Runs 137-140 Evidence Audit (Brightness, Water Removal, Boundary Source)

Audit of existing text logs `H:\PP-scratch\native\verify-1215\{137..140}-x64-still.{run,out,err}` (with `126,127,129,130,132..135` still logs, `136-x64-build.out`, `141-x64-test.out`, and lane docs/tests for baseline context).

- **Verified:**
  - **Run completion:** All four runs exited `0` under `NOT_GAMING` / `ACQUIRED` / `RELEASED` (`137`–`140`: `0.77s`, `0.75s`, `0.72s`, `0.69s`) with `13/13` real STX bindings (`unresolved_diagnostic=0`) and output paths `H:\PP-scratch\native\captures\fog-terrain{13,24}-{interior,edge}.png`.
  - **Brightness (partial):** Full-frame `mean_brightness_all_255` matches the table above (`130.58`, `173.50`, `137.25`, `173.57`) and exceeds `132`–`135` (`110.22`, `160.32`, `115.65`, `164.81`). On interior views (`137` vs `132`, `139` vs `134`), camera pose, depth coverage (`63.94%`, `589244/921600`), and `active_range` are unchanged, substantiating a terrain-only brightness increase (`mean_brightness_terrain_255`: `78.19 -> 110.05` on `13`, `86.70 -> 120.47` on `24`; `min_brightness_terrain_255`: `37.91 -> 61.12` and `22.77 -> 38.13`; `max_brightness_terrain_255` unchanged at `216.97`).
  - **Water removal (counts only):** `137`–`140` `.err` directly logs `still_boundary_fallback method=outer_edges poly_verts=341 terrain_tris=29044 dom_tris=28920 visible=32900 excl_trans=7394 kept_water=3728 excl_water=3512` (so the `3512`/`7394` split is in `.err`, not only handoff). Arithmetic matches `.out` and `129`/`130` `.err` (`3512 + 3728 = 7240` `tex[1]` water tris; `7344 + 50 = 7394` `tex[3]`/`tex[4]` transparent tris; `3512 + 7394 = 10906` matching `excluded_wall_faces=10906`; `43806 - 10906 = 32900` visible faces; `scene_draw triangles_total=94751` equals `105657 - 10906`).
  - **Boundary source:** All four runs explicitly log fallback `boundary_source=still_approximation`, `range_source=illustrative_scale_relative`, `method=outer_edges`, `polygon_vertices=341`, `polygon_signed_area=988997.1894`, and `inradius=472.4081` after warning `exact closed vertical perimeter wall loop missing; using offline still-image boundary approximation (pp::estimateStillBoundary)`, consistent with `126`/`127`/`129`/`130` exit `1` (`129`/`130` `.err` showing only `42` vertical + `8` sloped faces in `tex[4]`).
- **Not verified:**
  - **Brightness (edge-view confound and quality/cause):** Edge-view full-frame increases (`138`: `160.32 -> 173.50`, `140`: `164.81 -> 173.57`) do **not** substantiate terrain brightening: compared to `133`/`135`, `138`/`140` moved the edge camera (`azim_deg` `0.00 -> 180.00`, `eye` `z` `944.73 -> 202.61`, `camera_boundary_dist` `85.0334 -> 150.9449`, `blend_factor` `0.2010 -> 0.6491`, `active_range` widened) and cut terrain `coverage_percent` from `79.18%` (`729688` px) to `47.39%` (`436719` px, leaving `52.61%` sky/background). On `138`, `mean_brightness_terrain_255` rose only `148.32 -> 151.37` while `min_brightness_terrain_255` fell `99.21 -> 62.62`; on `140`, `mean_brightness_terrain_255` **decreased** (`153.99 -> 151.51`) and `min_brightness_terrain_255` fell `87.72 -> 25.20`. Logs record no lighting/shader parameters (`zone_raw_vertex_rgb`, `fog_rgb`, `sky_zenith_rgb` unchanged), no PNG visual check, no `FrameCompare`/`ImageMetrics` diff (and `137`–`140` overwrote `132`–`135` PNG paths), and no parity with 1.0.0.1 lighting/albedo.
  - **Water removal (partial, unchanged, mechanism/spatial outcome unlogged):** Water was not fully removed (`kept_water=3728` remained visible; `slot[1]` `0096-water.stx` and `slot[2]` `0095-swamp_water.stx` remained bound; no per-slot post-filter draw counts logged). Neither `.out` nor `.err` substantiates a "by centroid" rule. Every face/water/transparent/batch/triangle count in `137`–`140` is identical to `132`–`135` (no water-removal change occurred in `137`–`140`). Logs do not confirm which spatial water triangles were removed vs kept, whether outer water sheets disappeared visually, or whether 1.0.0.1 excludes water faces vs hides them via clipping/fog/culling/face codes; `.out` also labels the `10906` excluded faces `excluded_wall_faces` even though `129`/`130` `.err` shows `7240` water and `7344` `tex[3]` transparent triangles are horizontal.
  - **Boundary source (heuristic, unvalidated geometry/visibility):** Logs do not substantiate an original or per-zone collision boundary (`still_approximation` only; `341`-vertex metrics are identical across `cretaceous13`, `cretaceous24`, and `132`–`135`). Polygon vertex coordinates, geometric accuracy against playable terrain, and whether the boundary fog wall was visibly rendered in edge stills are unlogged (`137`–`140` all log `camera_region=interior` and `wall_opacity_at_cam=0.0000`, with edge runs `138`/`140` at `camera_boundary_dist=150.9449 > wall_fade_width=94.4816` vs `133`/`135` at `85.0334` and `wall_opacity_at_cam=0.0086`). Synthetic tests (`boundary_render_synthetic` in `141-x64-test.out` and `boundary_fog_synthetic`) cover synthetic polygons only, not `still_boundary_fallback` or real `.zon` contours, and no original 1.0.0.1 fog/clip values are established (`RENDER-SPEC.md`).
- **Assumptions:**
  - Production C++ sources (`Native/renderer/still_boundary.hpp`, `Native/renderer/zone_capture.cpp`), git history (`fdee4e0`), and PNG pixels were not inspected under this text-log/doc audit scope, so the "by centroid" predicate, commit attribution, and exact cause of the `136-x64-build.out` (`zone_capture.cpp`-only recompile) brightness and edge-camera differences remain unverified from logs alone.
  - Cross-run comparisons (`129`–`130`, `132`–`135`, `137`–`140`) assume the `.run`/`.out`/`.err` text logs faithfully match the executed binaries and overwritten PNGs and that staged `.zon`, `.stx`, `Dino.cat`, and `scope.txt` inputs did not change between those runs (consistent with identical logged input counts).

---

## 2026-12-16 Checkpoint (Runs 124-125: Generic Mesh Boundary Extraction & Fog Views, `f02fc6c`)

Release x64 verification by Codex for commit `f02fc6c` (`Native/renderer/mesh_boundary.hpp`, `Native/renderer/zone_capture.cpp`; parallel Neon jobs `153951` extraction and `153954` opt-in `--fog-view interior|edge` fog views using explicitly illustrative scale-relative ranges). Logs: `H:\PP-scratch\native\verify-1215\{124-x64-build,125-x64-test}.run`.

Exact commands (`x64`):
- `bld_x64`: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release -j 8 -- /nodeReuse:false`
- `br_tst`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 1 -R "^boundary_render_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`

| ID | Timestamp (-06:00) | Arch | Action | Command | Exit | Elapsed s | Guard | Notes |
| --- | --- | --- | --- | --- | ---: | ---: | --- | --- |
| 124 | 2026-12-16 15:46:36 | x64 | build | `bld_x64` | 0 | 4 | NOT_GAMING, idle=16.87, RELEASED | Full Release x64 build including `PreyZoneCapture` (`f02fc6c`) |
| 125 | 2026-12-16 15:46:49 | x64 | test | `br_tst` | 0 | 0.18 | NOT_GAMING, idle=17.09, RELEASED | Existing `boundary_render_synthetic` 1/1, WARP 11/11 (`f02fc6c`) |

- **Verified:** Codex-verified Release `x64` runs `124`–`125` (both exit `0`, `RELEASED`): full Release `x64` build including `PreyZoneCapture` (`124`) and existing `boundary_render_synthetic` `1/1`, WARP `11/11` (`125`) for `f02fc6c` (Neon `153951` extraction, `153954` fog views).
- **Not verified:** New mesh-boundary extraction (`Native/renderer/mesh_boundary.hpp`) and fog-view camera paths (`--fog-view interior|edge` in `Native/renderer/zone_capture.cpp`) are compile-only; no captures, no runtime execution of `PreyZoneCapture`, no hardware GPU, no Win32 build/test, no full CTest suite, no viewer/game launch, and no visual or runtime parity.
- **Assumptions:** Generic geometry boundary extraction and explicitly illustrative scale-relative fog/sky ranges only; `f02fc6c` metadata, Neon `153951`/`153954` attribution, `1/1` / WARP `11/11` counts, and `91%` start/end usage come from Codex handoff alongside `.run` logs `124`–`125`.
- **Usage:** Weekly Codex usage **91%** start / **91%** end.
- **Next:** Runtime verification.

---

## 2026-12-16 Checkpoint (Runs 121-123: Generic D3D11 Renderer Horizon & Sky, `907ea8d`)

Targeted Release x64 verification by Codex for generic D3D11 renderer commit `907ea8d` (`Native/renderer/d3d11.cpp`, `Native/renderer/d3d11.hpp`, `Native/renderer/scene_shaders.hpp`, `Native/tests/boundary_render_tests.cpp`; viewport-centered horizon). Run `121` failed with MSVC `C4002` / `C3329` macro syntax; parallel Neon jobs `153544` (syntax-only fix) and `153547` (read-only sky review) ran before passing runs `122`–`123`. Logs: `H:\PP-scratch\native\verify-1215\{121-x64-build,122-x64-build,123-x64-test}.run`.

Exact commands (`x64`):
- `br_bld`: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release --target BoundaryRenderTests -j 8 -- /nodeReuse:false`
- `br_tst`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 1 -R "^boundary_render_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`

| ID | Timestamp (-06:00) | Arch | Action | Command | Exit | Elapsed s | Guard | Notes |
| --- | --- | --- | --- | --- | ---: | ---: | --- | --- |
| 121 | 2026-12-16 15:35:25 | x64 | build | `br_bld` | 1 | 3.14 | NOT_GAMING, idle=5.7, RELEASED | Failed MSVC `C4002` / `C3329` macro syntax before Neon `153544` fix |
| 122 | 2026-12-16 15:36:52 | x64 | build | `br_bld` | 0 | 2.34 | NOT_GAMING, idle=7.15, RELEASED | Release `BoundaryRenderTests` build (`907ea8d`, post Neon `153544` syntax-only fix) |
| 123 | 2026-12-16 15:37:04 | x64 | test | `br_tst` | 0 | 0.22 | NOT_GAMING, idle=7.34, RELEASED | Release `boundary_render_synthetic` 1/1, WARP 11/11 (`907ea8d`) |

- **Verified:** Codex-verified Release `x64` runs `121`–`123` (all `RELEASED`): `121` failed (`C4002` / `C3329` macro syntax), then after Neon `153544` syntax-only fix (with parallel read-only sky review `153547`), `122` passed `BoundaryRenderTests` build (exit `0`) and `123` passed `boundary_render_synthetic` `1/1`, WARP `11/11` (exit `0`) for `907ea8d`.
- **Not verified:** Synthetic WARP only — no game parity, no captures, no real maps, no hardware GPU, no Win32 build/test, no full CTest suite, and no viewer/game launch.
- **Assumptions:** Viewport-centered horizon in generic D3D11 renderer only; synthetic WARP checks do not establish game parity; `907ea8d` metadata, `C4002`/`C3329` failure cause, Neon `153544`/`153547` attribution, `1/1` / WARP `11/11` counts, and `91%` usage come from Codex handoff alongside `.run` logs `121`–`123`.
- **Usage:** Weekly Codex usage **91%** start / **91%** end.
- **Next:** Caller integration.

---

## 2026-12-16 Checkpoint (Runs 119-120: Boundary Render Transformed Geometry & Restore, `4ca61c1`)

Targeted Release x64 verification by Codex for `4ca61c1` (`Native/tests/boundary_render_tests.cpp`: transformed geometry and ordinary pass restore). Both parallel Neon jobs finished exit `0`: `143816` (tests) accepted in `4ca61c1`, and `143819` (production review) reported no demonstrable defect with no edits. Logs: `H:\PP-scratch\native\verify-1215\{119-x64-build,120-x64-test}.run`.

Exact commands (`x64`):
- `br_bld`: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release --target BoundaryRenderTests -j 8 -- /nodeReuse:false`
- `br_tst`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 1 -R "^boundary_render_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`

| ID | Timestamp (-06:00) | Arch | Action | Command | Exit | Elapsed s | Guard | Notes |
| --- | --- | --- | --- | --- | ---: | ---: | --- | --- |
| 119 | 2026-12-16 14:43:30 | x64 | build | `br_bld` | 0 | 2.23 | NOT_GAMING, idle=43.26, RELEASED | Release `BoundaryRenderTests` build (`4ca61c1`) |
| 120 | 2026-12-16 14:43:45 | x64 | test | `br_tst` | 0 | 0.2 | NOT_GAMING, idle=43.51, RELEASED | Release `boundary_render_synthetic` 1/1, WARP 8/8 (`4ca61c1`) |

- **Verified:** Codex-verified Release `x64` runs `119`–`120` (both exit `0`, `RELEASED`): `BoundaryRenderTests` build and `boundary_render_synthetic` `1/1` (`8/8` synthetic WARP checks) for `4ca61c1`.
- **Not verified:** Synthetic only — no captures, game parity, real maps, hardware GPU, Win32 build/test, full CTest suite, or viewer/game launch.
- **Assumptions:** Synthetic WARP D3D11 coverage cannot establish game parity (no original binaries or live viewer run).
- **Usage:** Weekly Codex usage **91%** start / **91%** end.
- **Next:** Verify horizon continuity.

---

## 2026-12-16 Checkpoint (Runs 116-118: Boundary Render, `88d5b49`)

Targeted Release x64 verification for per-pass optional caller polygon boundary rendering (max `4096`) and WARP tests committed in `88d5b49` (`Native/renderer/d3d11.cpp`, `Native/renderer/d3d11.hpp`, `Native/renderer/scene_shaders.hpp`, `Native/tests/boundary_render_tests.cpp`, `Native/CMakeLists.txt`; Neon `142650` renderer, Neon `142653` tests). Neon `142656` runner stays outside git. Logs live at `H:\PP-scratch\native\verify-1215\{116..118}-x64-{action}.run`.

Exact commands (`x64`):
- `br_cfg`: `"C:\Program Files\CMake\bin\cmake.exe" -S H:/PP-lanes/native/Native -B H:/PP-scratch/native/verify-1215/x64 -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=ON -DPREY_BUILD_VIEWER=ON -DPython3_EXECUTABLE="C:/Program Files/Python311/python.exe" -DPREY_ORACLE_IMAGE=H:/PP-scratch/native/original-1.0.0.1.bin -DPREY_SSS_ROOT=H:/PP-scratch/native/verify-1215/corpus/scripts -DPREY_WAVE_ROOT=H:/PP-scratch/native/verify-1215/corpus/audio -DPREY_CATALOG=H:/PP-scratch/native/verify-1215/corpus/catalog/Dino.cat -DPREY_ZONE_ROOT=H:/PP-scratch/native/verify-1215/corpus/zones -DPREY_MODEL_ROOT=H:/PP-scratch/native/verify-1215/corpus/models`
- `br_bld`: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/x64 --config Release --target BoundaryRenderTests -j 8 -- /nodeReuse:false`
- `br_tst`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/x64 -C Release -j 1 -R "^boundary_render_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`

| ID | Timestamp (-06:00) | Arch | Action | Command | Exit | Elapsed s | Guard | Notes |
| --- | --- | --- | --- | --- | ---: | ---: | --- | --- |
| 116 | 2026-12-16 14:33:32 | x64 | configure | `br_cfg` | 0 | 0.74 | NOT_GAMING, idle=33.31, RELEASED | CMake configure for `88d5b49` |
| 117 | 2026-12-16 14:33:37 | x64 | build | `br_bld` | 0 | 3.58 | NOT_GAMING, idle=33.39, RELEASED | Release `BoundaryRenderTests` build (`88d5b49`) |
| 118 | 2026-12-16 14:33:46 | x64 | test | `br_tst` | 0 | 0.18 | NOT_GAMING, idle=33.54, RELEASED | Release `boundary_render_synthetic` 1/1, 7/7 WARP checks (`88d5b49`) |

- **Verified:** Runs `116`–`118` configured, built Release `BoundaryRenderTests`, and passed CTest `boundary_render_synthetic` `1/1` (`7/7` WARP checks) on Release `x64` for `88d5b49` (`Native/renderer/d3d11.cpp`, `Native/renderer/d3d11.hpp`, `Native/renderer/scene_shaders.hpp`, `Native/tests/boundary_render_tests.cpp`, `Native/CMakeLists.txt`), all exit `0` and `RELEASED`, covering per-pass optional caller polygon (max `4096`).
- **Not verified:** No real maps, stock values, sky, hardware GPU, captures, or full CTest suite verified this turn; no viewer/game launch and no runtime parity claimed.
- **Assumptions:** Neon `142656` runner stays outside git; `88d5b49` commit/file metadata, Neon `142650` (renderer) / `142653` (tests) / `142656` (runner) attribution, per-pass optional caller polygon max `4096`, `1/1` CTest and `7/7` WARP check counts, and `91%` usage reflect Codex handoff alongside the read `.run` logs (`116`–`118`).
- **Usage:** Weekly Codex usage **91%** latest.
- **Next:** Verify caller integration on original scenes.

---

## 2026-12-16 Checkpoint (Runs 110-115: PNG Compare, `27d67a1`)

Targeted Release verification for the PNG compare utility and tests committed in `27d67a1` (`Native/tools/png_compare.cpp`, `Native/tools/png_compare.hpp`, `Native/CMakeLists.txt`, `Native/tests/png_compare_tests.cpp`; Neon `141831` utility, Neon `141834` tests). Neon `141837` runner stays outside git. Logs live at `H:\PP-scratch\native\verify-1215\{110..115}-{arch}-{action}.run`.

Exact command templates (`<arch>` in `{x64, Win32}`):
- `pc_cfg(<arch>)`: `"C:\Program Files\CMake\bin\cmake.exe" -S H:/PP-lanes/native/Native -B H:/PP-scratch/native/verify-1215/<arch> -G "Visual Studio 17 2022" -A <arch> -DBUILD_TESTING=ON -DPREY_BUILD_VIEWER=ON -DPython3_EXECUTABLE="C:/Program Files/Python311/python.exe" -DPREY_ORACLE_IMAGE=H:/PP-scratch/native/original-1.0.0.1.bin -DPREY_SSS_ROOT=H:/PP-scratch/native/verify-1215/corpus/scripts -DPREY_WAVE_ROOT=H:/PP-scratch/native/verify-1215/corpus/audio -DPREY_CATALOG=H:/PP-scratch/native/verify-1215/corpus/catalog/Dino.cat -DPREY_ZONE_ROOT=H:/PP-scratch/native/verify-1215/corpus/zones -DPREY_MODEL_ROOT=H:/PP-scratch/native/verify-1215/corpus/models`
- `pc_bld(<arch>)`: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/<arch> --config Release --target FrameCompare PngCompareTests -j 8 -- /nodeReuse:false`
- `pc_tst(<arch>)`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/<arch> -C Release -j 1 -R "^png_compare_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`

| ID | Timestamp (-06:00) | Arch | Action | Command | Exit | Elapsed s | Guard | Notes |
| --- | --- | --- | --- | --- | ---: | ---: | --- | --- |
| 110 | 2026-12-16 14:23:16 | x64 | configure | `pc_cfg(x64)` | 0 | 0.63 | NOT_GAMING, idle=23.03, RELEASED | CMake configure for `27d67a1` |
| 111 | 2026-12-16 14:23:20 | x64 | build | `pc_bld(x64)` | 0 | 3.17 | NOT_GAMING, idle=23.11, RELEASED | Release `FrameCompare` + `PngCompareTests` build (`27d67a1`) |
| 112 | 2026-12-16 14:23:29 | x64 | test | `pc_tst(x64)` | 0 | 0.21 | NOT_GAMING, idle=23.25, RELEASED | Release `png_compare_synthetic` 1/1 (`27d67a1`) |
| 113 | 2026-12-16 14:23:33 | Win32 | configure | `pc_cfg(Win32)` | 0 | 0.58 | NOT_GAMING, idle=23.32, RELEASED | CMake configure for `27d67a1` |
| 114 | 2026-12-16 14:23:38 | Win32 | build | `pc_bld(Win32)` | 0 | 2.9 | NOT_GAMING, idle=23.4, RELEASED | Release `FrameCompare` + `PngCompareTests` build (`27d67a1`) |
| 115 | 2026-12-16 14:23:46 | Win32 | test | `pc_tst(Win32)` | 0 | 0.2 | NOT_GAMING, idle=23.53, RELEASED | Release `png_compare_synthetic` 1/1 (`27d67a1`) |

- **Verified:** Runs `110`–`115` configured, built Release `FrameCompare` and `PngCompareTests`, and passed CTest `png_compare_synthetic` `1/1` on both Release `x64` and Release `Win32` for `27d67a1` (`Native/tools/png_compare.cpp`, `Native/tools/png_compare.hpp`, `Native/CMakeLists.txt`, `Native/tests/png_compare_tests.cpp`), all exit `0` and `RELEASED`.
- **Not verified:** `FrameCompare` CLI was built but not separately invoked; no real captures compared, no full CTest suite rerun, no viewer/game launch and no runtime parity this turn.
- **Assumptions:** Neon `141837` runner stays outside git; `27d67a1` commit/file metadata, Neon `141831` (utility) / `141834` (tests) / `141837` (runner) attribution, CTest `1/1` counts per arch and `91%` usage reflect Codex handoff alongside the read `.run` logs (`110`–`115`).
- **Usage:** Weekly Codex usage **91%** latest.
- **Next:** Compare independent PNG pair.

---

## 2026-12-16 Checkpoint (Runs 104-109: Image Metrics, `39df918`)

Targeted Release verification for image metrics committed in `39df918` (`Native/core/image_metrics.hpp`, `Native/tests/image_metrics_tests.cpp`, `Native/CMakeLists.txt`; Neon `140908` metrics, Neon `140911` tests). Neon `140923` private runner stays outside git. Logs live at `H:\PP-scratch\native\verify-1215\{104..109}-{arch}-{action}.run`.

Exact command templates (`<arch>` in `{x64, Win32}`):
- `im_cfg(<arch>)`: `"C:\Program Files\CMake\bin\cmake.exe" -S H:/PP-lanes/native/Native -B H:/PP-scratch/native/verify-1215/<arch> -G "Visual Studio 17 2022" -A <arch> -DBUILD_TESTING=ON -DPREY_BUILD_VIEWER=ON -DPython3_EXECUTABLE="C:/Program Files/Python311/python.exe" -DPREY_ORACLE_IMAGE=H:/PP-scratch/native/original-1.0.0.1.bin -DPREY_SSS_ROOT=H:/PP-scratch/native/verify-1215/corpus/scripts -DPREY_WAVE_ROOT=H:/PP-scratch/native/verify-1215/corpus/audio -DPREY_CATALOG=H:/PP-scratch/native/verify-1215/corpus/catalog/Dino.cat -DPREY_ZONE_ROOT=H:/PP-scratch/native/verify-1215/corpus/zones -DPREY_MODEL_ROOT=H:/PP-scratch/native/verify-1215/corpus/models`
- `im_bld(<arch>)`: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/<arch> --config Release --target ImageMetricsTests -j 8 -- /nodeReuse:false`
- `im_tst(<arch>)`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/<arch> -C Release -j 1 -R "^image_metrics_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`

| ID | Timestamp (-06:00) | Arch | Action | Command | Exit | Elapsed s | Guard | Notes |
| --- | --- | --- | --- | --- | ---: | ---: | --- | --- |
| 104 | 2026-12-16 14:14:38 | x64 | configure | `im_cfg(x64)` | 0 | 0.76 | NOT_GAMING, idle=14.4, RELEASED | CMake configure for `39df918` |
| 105 | 2026-12-16 14:14:44 | x64 | build | `im_bld(x64)` | 0 | 1.33 | NOT_GAMING, idle=14.49, RELEASED | Release `ImageMetricsTests` build (`39df918`) |
| 106 | 2026-12-16 14:14:51 | x64 | test | `im_tst(x64)` | 0 | 0.14 | NOT_GAMING, idle=14.61, RELEASED | Release `image_metrics_synthetic` 1/1 (`39df918`) |
| 107 | 2026-12-16 14:14:56 | Win32 | configure | `im_cfg(Win32)` | 0 | 0.73 | NOT_GAMING, idle=14.69, RELEASED | CMake configure for `39df918` |
| 108 | 2026-12-16 14:15:01 | Win32 | build | `im_bld(Win32)` | 0 | 1.28 | NOT_GAMING, idle=14.78, RELEASED | Release `ImageMetricsTests` build (`39df918`) |
| 109 | 2026-12-16 14:15:08 | Win32 | test | `im_tst(Win32)` | 0 | 0.16 | NOT_GAMING, idle=14.89, RELEASED | Release `image_metrics_synthetic` 1/1 (`39df918`) |

- **Verified:** Runs `104`–`109` configured, built Release `ImageMetricsTests`, and passed CTest `image_metrics_synthetic` `1/1` on both Release `x64` and Release `Win32` for `39df918` (`Native/core/image_metrics.hpp`, `Native/tests/image_metrics_tests.cpp`, `Native/CMakeLists.txt`), all exit `0` and `RELEASED`.
- **Not verified:** No full CTest suite rerun, no captures, no viewer/game launch and no runtime parity this turn.
- **Assumptions:** Neon `140923` private runner stays outside git; `39df918` commit/file metadata, Neon `140908` (metrics) / `140911` (tests) / `140923` (private runner) attribution, CTest `1/1` counts per arch and `90%` usage reflect Codex handoff alongside the read `.run` logs (`104`–`109`).
- **Usage:** Weekly Codex usage **90%** latest.
- **Next:** Independent frame comparison.

---

## 2026-12-16 Checkpoint (Runs 98-103: Generic Boundary Fog Tests, `b2bf9bc`)

Targeted Release verification for generic boundary fog test updates committed in `b2bf9bc` (`Native/core/boundary_fog.hpp` and `Native/tests/boundary_fog_tests.cpp`, from Neon `123147`). Runner `123144` is private only (outside git). Logs live at `H:\PP-scratch\native\verify-1215\{98..103}-{arch}-{action}.run`.

Exact commands (`A` in `{x64, Win32}`):
- `bf_bld(A)`: `"C:\Program Files\CMake\bin\cmake.exe" --build H:/PP-scratch/native/verify-1215/A --config Release --target PreyBoundaryFogTests -j 8 -- /nodeReuse:false`
- `bf_tst(A)`: `"C:\Program Files\CMake\bin\ctest.exe" --test-dir H:/PP-scratch/native/verify-1215/A -C Release -j 1 -R "^boundary_fog_synthetic$" -E "^installed_assets$" --no-tests=error --output-on-failure -V`

| ID | Timestamp (-06:00) | Arch | Action | Command | Exit | Elapsed s | Guard | Notes |
| --- | --- | --- | --- | --- | --- | ---: | --- | --- |
| 98 | 2026-12-16 12:38:43 | x64 | build | `bf_bld(x64)` | 0 | 0.48 | NOT_GAMING, idle=607.06, RELEASED | Baseline Release build before changes |
| 99 | 2026-12-16 12:38:49 | x64 | test | `bf_tst(x64)` | 0 | 0.09 | NOT_GAMING, idle=607.16, RELEASED | Baseline `boundary_fog_synthetic` 1/1 before changes |
| — | 2026-12-16 (pre-100) | x64 | prelaunch | — | — | — | GAMING blocked | Initial run 100 blocked pre-launch under `GAMING` |
| 100 | 2026-12-16 14:05:54 | x64 | build | `bf_bld(x64)` | 0 | 1.79 | NOT_GAMING, idle=5.67, RELEASED | Release build of `b2bf9bc` (`Neon 123147`) |
| 101 | 2026-12-16 14:06:02 | x64 | test | `bf_tst(x64)` | 0 | 0.14 | NOT_GAMING, idle=5.8, RELEASED | `boundary_fog_synthetic` 1/1 on `b2bf9bc` |
| 102 | 2026-12-16 14:06:07 | Win32 | build | `bf_bld(Win32)` | 0 | 1.58 | NOT_GAMING, idle=5.89, RELEASED | Release build of `b2bf9bc` (`Neon 123147`) |
| 103 | 2026-12-16 14:06:15 | Win32 | test | `bf_tst(Win32)` | 0 | 0.15 | NOT_GAMING, idle=6.02, RELEASED | `boundary_fog_synthetic` 1/1 on `b2bf9bc` |

- **Verified:** Runs `98`–`99` established the x64 Release baseline before changes; after `GAMING` blocked initial run `100` pre-launch, runs `100`–`103` built `PreyBoundaryFogTests` and passed CTest `boundary_fog_synthetic` `1/1` on both Release `x64` and Release `Win32` for `b2bf9bc` (`Native/core/boundary_fog.hpp`, `Native/tests/boundary_fog_tests.cpp` from Neon `123147`), all Release, exit `0` and `RELEASED`.
- **Not verified:** No full CTest suite rerun, no new captures, no D3D11 wiring, no viewer/game launch and no runtime parity this turn.
- **Assumptions:** Runner `123144` stays private only outside git; CTest `1/1` counts, `b2bf9bc` commit metadata, initial `100` pre-launch `GAMING` block, Neon `123147` attribution and `90%` usage reflect Codex handoff alongside the read `.run` logs (`98`–`103`).
- **Usage:** Weekly Codex usage **90%** latest.
- **Next:** Independent graphics verification.

---

## Prior 2026-12-16 Checkpoint (Through Run 97, Preserved)

Final 2026-12-16 checkpoint through run 97 plus nine locked x64 Release terrain capture runs (superseding the run 90 checkpoint in `7bd0ab8` and the run 93 checkpoint). All measured data below was supplied by Codex from gated headless runs with no Codex-authored program or doc edits since resume. All program VAs use preferred image base 00400000 and the hash-pinned private 1.0.0.1 image SHA-256 `4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278`. Full suites reached 38/38 green on both architectures in runs 60 and 62, exited 8 across runs 64 through 82 solely from one or two uncommitted draft fixture tests while all committed tests and `camera_zone_corpus` passed, returned to full green in runs 84 (x64 48/48) and 86 (Win32 47/47) after commit `89e174c` accepted the repaired fixtures and first terrain capture tool, stayed full green in runs 88 (x64 48/48) and 90 (Win32 47/47) after commits `436fc15` (capture composite and bounds fit) and `e944eb9` (shared STEX refactor with unchanged test hashes), stayed full green on x64 in run 93 (48/48, exit 0, 0.74s) after run 91 failed x64 build on C2665 at line 741 of `Native/renderer/zone_capture.cpp` and commit `ce4f45c` accepted the production correction from job `121116`, and reached full green on both architectures in runs 95 (x64 49/49, exit 0, 0.59s) and 97 (Win32 48/48, exit 0, 0.71s) after commit `7f81912` accepted parallel Gemini jobs `121830` and `121835` (`Native/core/boundary_fog.hpp`, `Native/tests/boundary_fog_tests.cpp`, `Native/CMakeLists.txt` and `Docs/native/RENDER-SPEC.md` evidence audit) with `boundary_fog_synthetic` exercising a synthetic CPU policy only, not wired to D3D11, no new PNG capture and no runtime parity.

## Verified

- Repository started clean on `lane/native` with local `main` `f9cdcef` already integrated, aside from the 7 recovered files integrated in `71e17db`. No remote exists and no fetch of `9133816` occurred.
- Every numbered run (01 through 97) executed under the host guard with `NOT_GAMING`, idle at least 5 minutes, `ACQUIRED`, hidden `BelowNormal` priority, `-j 8` for builds and tests, and `RELEASED` in `finally`. Consumed corpus and scratch image hashes were re-checked, with all 307 staged `.stx` files added to the pre-test check from run 68 onward. CTest always excluded `installed_assets` and never ran the viewer or any GPU capture. No captures, GPU activity, rendering or saved-data writes occurred in numbered runs 01 through 97. After the away window lifted the capture hold, nine locked x64 Release runs invoked `PreyZoneCapture.exe` outside CTest (including one placeholder failure, one piping error on `terrain13b` with unverified exit, four exit 0 runs covering `terrain13a` and three corrected `c` reruns after `436fc15`, and three exit 0 scoped `d` runs after `ce4f45c`), with no new PNG captures for `7f81912`, no original game launches, no viewer launches and no saved-data writes.
- [PARITY.md](PARITY.md) Release MSVC 19.44.35230.0 (Visual Studio 17 2022) Win32 and x64 CTest suites passed 14/14 on 2026-12-15 and reached 35/35 green in runs 56 and 58 (`29dcb42` verified all 58 prior rows against private logs) and 38/38 green in runs 60 and 62 (`5880e79`). From run 64 through run 82, full suites exited 8 solely on uncommitted draft fixtures (`scene_range_synthetic` from run 64 and `camera_synthetic` from run 72), reaching 46/48 x64 (run 80) and 45/47 Win32 (run 82) with every committed test and `camera_zone_corpus` passing. After commit `89e174c` accepted the authorized fixture repairs (retaining malformed rejection) and first terrain capture tool, full suites returned to green in runs 84 (x64 48/48, exit 0, 0.68s) and 86 (Win32 47/47, exit 0, 0.72s). After commits `436fc15` (capture composite and bounds fit) and `e944eb9` (shared STEX refactor with unchanged test hashes), full suites remained green in runs 88 (x64 48/48, exit 0, 1.12s) and 90 (Win32 47/47, exit 0, 1.50s), recorded in ledger commit `7bd0ab8`. Run 91 failed x64 build (exit 1, 1.77s, C2665 at line 741 of `Native/renderer/zone_capture.cpp` inserting optional ID) on the initial `120617` scope draft. After job `121116` production correction was accepted in `ce4f45c` (`Native/renderer/zone_capture.cpp` and `Docs/native/ZONE-CAPTURE.md`), x64 built clean in run 92 (exit 0, 3.23s) and passed 48/48 in run 93 (exit 0, 0.74s). After commit `7f81912` accepted parallel Gemini jobs `121830` and `121835` (`Native/core/boundary_fog.hpp`, `Native/tests/boundary_fog_tests.cpp`, `Native/CMakeLists.txt` and `Docs/native/RENDER-SPEC.md` evidence audit), Release x64 built in run 94 (exit 0, 2.89s) and passed 49/49 in run 95 (exit 0, 0.59s), and Release Win32 built in run 96 (exit 0, 2.79s) and passed 48/48 in run 97 (exit 0, 0.71s), all `RELEASED`, including `boundary_fog_synthetic`. All earlier bit-exact helper totals (68/68 each vector helper, 256/256 start height, 216/216 motion, 144/144 elapsed ticks, 5/5 world batch arguments), clocks, RTTI and corpus counts repeated unchanged through x64 run 95 and Win32 run 97.
- M0 parity evidence across both Release x64 and Win32 core builds and tests covers all three pure vector helpers bit-exact (68/68 each), start-height selection (256/256 bit-exact), post-conversion motion math (216/216 bit-exact), elapsed-tick clamping (144/144 bit-exact), 22 clock fixtures and 26/26 intact register clock sites, and static RTTI coverage of 362 descriptors across 329 linked tables with 33 documented exceptions, while keeping known remaining gaps open and making no external vtable or RNG completeness claims.
- [Vector helpers](PARITY.md) at `005BB470..005BB48B`, `005BB650..005BB66E` and `005BB840..005BB88D` exclusive (dispatch assignments `005BA02F`, `005BA043`, `005BA057`) matched 68/68 bit-exact cases per helper on both architectures in every passing suite, with 2026-12-15 `PPV1` SHA-256 `AFC06DB5D3AC59624BF600CB2DAE75955A61BC8988F6AF4EAAB7516281A3A5A5`. [Clock checks](DETERMINISM.md) passed 22 fixture checks and 26/26 intact register call sites on both architectures.
- [Model bounds and frame metadata](PARITY.md) committed in `71e17db` (`bounds_synthetic`, `frame_metadata_synthetic`, `bounds_corpus`, `frame_metadata_corpus` via `PREY_MODEL_ROOT`) passed on both architectures from runs 14 and 17 onward, measuring 113 models, 2,639 frames, 240 clips, 733,697 frame vertices, 2,919 keys, zero nonpositive durations and group bytes 284 zero / 6,920 one / 719 other with 15 models varying.
- [World batch trace](RENDER-SPEC.md) run 18 executed read-only Capstone over `004FED31`, `00500CBA`, `004FEC52` and `00500BEC` ranges and observed `004FED4E`/`004FED71` and `00500CDA`/`00500CFD` with no pass/fail count.
- [Static RTTI check](RTTI-CHECK.md) committed in `12b6da8` (`rtti_coverage`, Python 3.9 annotations updated in `fb429df`) passed on Release x64 and Win32 from runs 20 and 22 onward (reusing Release builds 13 and 16 on runs 19 through 22 because only a Python test was added). It confirmed [SYMBOLS.csv](SYMBOLS.csv) matches 362 descriptors across 329 linked tables, 326 immediate parent edges, 30 base-only types and 3 other types with no local table (`005ED3A0` exception, `005F1A48` `std::logic_error`, `005F1A68` `std::out_of_range`), with 9 pointer descriptors excluded. Module independence from the PowerShell exporter is static.
- [Start-height selection](ZON-SPEC.md) committed in `fb429df` (`start_height_synthetic`, `start_height_vectors`, `start_height_compare`) passed on Release x64 and Win32 in runs 24 and 26 (22/22) and re-passed in runs 29 and 31 (24/24). Both architectures reproduced `004050B8` first Y selection after `00405DB4` across 256/256 bit-exact XYZ results and write counts, with identical `PPS1` fixture SHA-256 `F4C7C63B54A81E254DB7B4BA2234AE0FAEC14AC8BF66F22471D8EEABDD749D92`.
- [Motion parity](PHYSICS.md) committed in `3b70b95` (`motion_vectors`, `motion_compare`) passed on Release x64 and Win32 in runs 29 and 31 (24/24 each) after repairing run 28's x64 `UC_ERR_EXCEPTION` via explicit stops before either verified branch successor with original instructions and unchanged C++ code, fixture and expectations. Both architectures produced identical `PPM1` fixtures with SHA-256 `9A1EC7F1EBEB93A488536B54BC8B53C0CA0670DF52E0371BF68DC3DA7EE64466` and matched 216/216 bit-exact post-conversion cases (`pair01=96`, `pair23=48`, `pair45=48`, `pair67=24`) across original decisions `0044E9DE`, `0044EAB4`, `0044EB22` and x87 math `0044EB92` through `0044EBB3` exclusive.
- [Sound reference join](AUDIO.md) committed in `38f12a9` (`sound_refs_synthetic`, `sound_refs_corpus`) passed on Release x64 and Win32 in runs 33 and 35 (26/26 each) and re-passed in all later passing suites. Both architectures reported identical counts across 72 fields in 14 scripts and 118 distinct WAV stems, with 28 footstep fields (26 direct, 2 none), 20 splash fields (18 direct, 2 none), 2 loop fields (1 direct, 1 empty) and all 22 numbered `Sound` fields unresolved under direct and exact catalogue lookups (45 direct unique, 4 none, 1 empty, 22 unresolved, zero ambiguous or catalogue-only resolutions). Catalogue joins measured 124 kind 2 records (121 WAV matched items across 117 distinct stems) and 148 kind 20 records (145 dependencies, 132 matched second labels across 106 stems). No runtime inference, missing-file claim or audio playback occurred.
- [World batch argument check](RENDER-SPEC.md) committed in `b06439e` (`world_batch_compare`) followed read-only Capstone trace run 36 (`45d4e7:88`, `533220:3b3`, `5335d3:1fa`, observing tick and type 20/21 loader spans with no pass/fail totals) and passed on Release x64 and Win32 in runs 38 and 40 (27/27 each) and all later passing suites. Each suite verified 5/5 synthetic batches across all 4 setup spans stopping before COM calls, confirming ESI source to EDI destination in `ProcessVertices` frames `004FED4E` and `00500CDA` (op `0405`, flags 0) and `DrawIndexedPrimitiveVB` at `004FED71` (vb EDI) and `00500CFD` (vb ESI) with primitive 4, start 0 and flags 0, leaving vertex buffer as the only differing draw argument. Neither GPU execution nor transforms, index contents or draw results were tested.
- [Elapsed-tick parity](DETERMINISM.md) committed in `4d531a2` (`tick_vectors`, `tick_compare`) passed on Release x64 and Win32 in runs 42 and 44 (29/29 each) and all later passing suites. Both architectures matched `0045D518..0045D53F` and `0045D54F..0045D559` exclusive across 144/144 bit-exact cases (84 pass-through with 12 wrapped and 72 unwrapped, 60 clamped with 30 wrapped and 30 unwrapped, 42 wrapped and 102 unwrapped total) including the 1000 and 1001 boundaries, with identical `PPT1` SHA-256 `FA58F2D63F69EF6B0B99D99BD7F5CA507B3B04BF6AB1A279FF3A5EF51B5C5F82`. No live initialization or time acquisition was tested.
- [Zone sections 20 and 21](ZON-SPEC.md) committed in `43f331d` (`zone_extra_synthetic`, `zone_extra_corpus`) passed on Release x64 and Win32 in runs 46 and 48 (31/31 each) and all later passing suites. Synthetic tests checked 4 valid layouts and 21 rejections, and corpus checks verified exact consumption across all three maps with section 20 measuring 573 bytes (8 records, 8 strings, 252 text bytes) in each map and section 21 measuring 98 bytes (2 records, 61 text bytes) in `cretaceous13.zon` and a 1-byte zero count in the other two maps. Scalar semantics and field types remain open.
- [Zone section 23 corners](ZON-SPEC.md) committed in `41d85f5` (`zone_corners_synthetic`, `zone_corners_corpus`) passed on Release x64 and Win32 in runs 50 and 52 (33/33 each) and all later passing suites. An independent raw offset walk verified 657,309 layer corners per suite, with each hunt measuring 43,806 faces, 0 zero-layer faces, 105,657 layers, 316,971 corners, 185,553 alpha below 255, 129,274 mid alpha, 316,389 UVs outside 0..1, 314,825 negative UVs, 2 color seam vertices and 14,778 attribute seam vertices, and the gallery measuring 7,789 faces, 0 zero-layer faces, 7,789 layers, 23,367 corners, 0 alpha below 255, 0 mid alpha, 10,601 UVs outside 0..1, 8,617 negative UVs, 195 color seam vertices and 3,298 attribute seam vertices. No RGB channel order, blend state, geometry visibility or renderer parity is claimed.
- [In-memory WAV decoder](AUDIO.md) integrated in `3995340` (`wave_decode_synthetic`, `wave_decode_corpus`) passed on Release x64 and Win32 in runs 56 and 58 (35/35 each, zero failures) after run 54 failed x64 `wave_decode_synthetic` on truncated RIFF alignment padding and was repaired in production code only with `Native/tests/wave_decode_tests.cpp` SHA-256 unchanged at `05D3B189754B6E539F4B3EC44623376AB84BD77B709BD9D6C738C4DE65F34C93`. Both architectures measured 118 files (106 ADPCM with 8,388,020 frames and 48,012 trimmed, 12 PCM with 307,413 frames at 22,050 Hz and 4,989,855 frames at 44,100 Hz, 5,305,604 blocks) with block versus full agreement only and no independent original audio comparison or listening.
- [M2 portable scene batches and x64 D3D11 renderer library](RENDER-SPEC.md) committed in `5880e79` (`scene_synthetic`, `scene_model_corpus`, `scene_zone_corpus`) passed 38/38 on both architectures in runs 60 and 62 and re-passed through runs 88 and 90, with x64 building `PreyRendererD3D11.lib` and Win32 building only the portable core. Both architectures measured 113 models frame zero only with 28,162 faces and 411 CPU batches, each hunt with 43,806 faces, 105,657 layers and 23 batches, the gallery with 7,789 faces, 7,789 layers and 13 batches, and 657,309 layer corners total. No D3D11 device runs in CTest, and no legacy batch ordering or pixel parity is claimed.
- [Offline CPU shader compile and portable camera production](RENDER-SPEC.md) committed in `d69fe86` (integrating production shader reflection, fog guards and renderer validation from `105342` plus portable camera production from `111916`, excluding unaccepted test drafts) passed x64 `scene_shader_compile` from run 64 through run 88 via CPU `D3DCompile` and `D3DReflect` with no renderer, device or GPU. Measured reflection counts were `vs_5_0` 3 inputs, 4 outputs, 1 resource, 1 cbuffer, 176 cbuffer bytes, 2 used vars and 13 instructions, `ps_5_0` 4 inputs, 3 consumed inputs, 1 output, 3 resources, 1 cbuffer, 176 cbuffer bytes, 3 used vars and 23 instructions, and union 176 cbuffer bytes with 5 used vars. [Camera tests](CAMERA.md) (`camera_synthetic`, `camera_zone_corpus`) and [scene range tests](RENDER-SPEC.md) (`scene_range_synthetic`) were repaired in job `114714` and accepted in `89e174c`, passing on both Release x64 (runs 84 and 88) and Win32 (runs 86 and 90) while retaining explicit parser rejection of malformed 3-byte 1-group SSMO frames. `camera_zone_corpus` verified 3 maps, 3 starts, 3 crossings, 9 chosen batches and 27 checked vertices with synthetic caller parameters.
- [Portable STEX v1 reader](STEX.md) committed in `5754892` (`stex_synthetic`, `stex_corpus`) and refactored to shared internal helpers in `e944eb9` (`Native/core/stex.cpp`, `Native/core/stex_detail.hpp`, `Native/core/texture_upload.cpp`, unchanged test hashes) passed on both architectures from runs 68 and 70 through 88 and 90 using 307 privately staged `.stx` files (303 distinct basenames preserved with ordinal prefixes). In-memory comparison against `pp::texture()` with no viewer launch measured 307/307 exact base matches after cutoff, formats 888=217, 8888=87, 555=1 and 5551=2, zero packed top bits, aggregate base alpha across 8888 and 5551 of 89 files (59 with zero, 88 nonbinary, 83 with 1..127, 71 with 128..254, 309,009 zero, 100,692 in 1..127, 150,762 in 128..254 and 122,609 at 255), 213 single-level and 94 multi-level files up to 7 levels, 458/458 valid lower mips with zero zero-offset, color-only, invalid or overlapping spans, 14,363,520 post-table bytes (10,777,040 base, 3,586,480 lower, 0 gap, 0 trailing, 307 exact full-mip files), 3,059 header tags, 117 regions and 3,002 descriptor tags.
- [Offline material resolver](MATERIALS.md) committed in `ce3b5e5` (`materials_synthetic`, `materials_corpus`) passed on both architectures from runs 76 and 78 through 88 and 90. Direct-label matching measured 307 STEX labels (303 distinct, 4 duplicate pairs covering 8 entries), 113 models with 237 refs (235 exact unique, 1 ambiguous, 1 not found across 2 models, 426/428 group skin refs bound), and 3 zone files with 0/40 direct matches and 0/219,103 layers bound, with identical counts when optional `.stx` matching was enabled. No silent fallback, runtime conclusion or missing-file claim is made.
- [CPU texture upload handoff and x64 adapter](TEXTURE-UPLOAD.md) committed in `6a79e08` (`texture_upload_synthetic`, `texture_upload_corpus`) and updated with shared STEX helpers in `e944eb9` (unchanged test hashes) passed on both architectures in runs 80 and 82 and re-passed through runs 88 and 90, with x64 building the `PreyRendererD3D11` adapter from run 79 onward. CPU comparison against `StexTexture::decodeLevel` measured 307 files with `base_ok=307`, `base_levels=307`, `base_pixels=3,366,032`, `base_bytes=13,464,128`, `full_ok=307`, `full_rejected_dim=0`, `full_levels=765`, `full_pixels=4,486,272`, `full_bytes=17,945,088`, `full_single_level=213`, `full_multi_level=94`, `full_partial_chain=307` and `full_complete_chain=0` across all supplied levels, with no chain reaching 1x1 and no extra mip generation.
- [Terrain capture tool](ZONE-CAPTURE.md) accepted in `89e174c` (`Native/renderer/zone_capture.cpp`, `Native/CMakeLists.txt`, `Docs/native/ZONE-CAPTURE.md`), updated with composite and bounds fit in `436fc15` (job `115612`, `Native/renderer/zone_capture.cpp`, `Docs/native/ZONE-CAPTURE.md`) and updated with scoped lookup in `ce4f45c` (integrating scope work from `120617` and production correction from `121116` after run 91 failed C2665 at line 741 inserting optional ID) built `PreyZoneCapture.exe` in Release x64 runs 83, 87 and 92. Private helper `H:\PP-scratch\native\verify-1215\Scope.ps1` (job `120621`) was accepted outside git with exact archived ground and water directories and SHA verification of two candidate files. After the away window lifted the capture hold, nine locked x64 Release runs executed outside CTest using `S=H:\PP-scratch\native`, `V=S\verify-1215` and the locked command pattern `V\x64\Release\PreyZoneCapture.exe V\corpus\zones\<zone>.zon V\stx V\corpus\catalog\Dino.cat S\captures\<output>.png` (plus `--scope V\scope.txt` for the `d` runs). Run 1 passed literal placeholders `${zone}` and `${tag}` and exited 1 with zone file not found. Run 2 (`cretaceous13` / `terrain13a`) exited 0 and wrote `S\captures\terrain13a.png` measuring 43,806 triangles, 105,657 layers, 0/13 real bindings, 14.07% coverage and luma 163.59. After `436fc15`, run 3 (`cretaceous13` / `terrain13b`) accidentally piped the process into an output filter in the launcher, priority assignment failed and the lock was released before exit confirmation, leaving `S\captures\terrain13b.png` written with no lingering process and an unverified exit code. Three corrected `c` reruns exited 0 with `RELEASED` (`cretaceous13` / `terrain13c` writing `S\captures\terrain13c.png` with 11/13 bindings, 69,497/105,657 real layers, luma 137.97 and coverage 49.68%, `cretaceous24` / `terrain24c` writing `S\captures\terrain24c.png` with 12/13 bindings, 98,417/105,657 real layers, luma 132.73 and coverage 49.68%, and `trophy_gallery` / `galleryc` writing `S\captures\galleryc.png` with 12/14 bindings, 6,529/7,789 real layers, luma 125.06 and coverage 51.08%). After `ce4f45c`, three scoped `d` runs appended `--scope V\scope.txt` and exited 0 with `RELEASED`, writing `S\captures\terrain13d.png` (13/13 resolved including 2 scoped, 105,657 real textured layer triangles, zero fallback, 49.68% coverage, mean whole 119.93 and terrain 75.95), `S\captures\terrain24d.png` (13/13 resolved including 1 scoped, 105,657 real textured layer triangles, zero fallback, 49.68% coverage, mean whole 121.72 and terrain 79.56) and `S\captures\galleryd.png` (14/14 resolved including 2 scoped, 7,789 real textured layer triangles, zero fallback, 51.08% coverage, mean whole 113.87 and terrain 66.50). All captures are elevated diagnostic overviews only, `terrain24d.png` shows purple walls and extended water geometry, and no verified live display, character models, original game launch, viewer launch or original visual parity is claimed.
- [Boundary fog CPU policy and render evidence audit](RENDER-SPEC.md) accepted in `7f81912` (parallel Gemini jobs `121830` and `121835`, `Native/core/boundary_fog.hpp`, `Native/tests/boundary_fog_tests.cpp`, `Native/CMakeLists.txt` and `Docs/native/RENDER-SPEC.md`) passed `boundary_fog_synthetic` on Release x64 (run 95, 49/49, exit 0, 0.59s) and Release Win32 (run 97, 48/48, exit 0, 0.71s), all `RELEASED`, with unchanged earlier helper totals (68/68 each vector helper, 256/256 start height, 216/216 motion, 144/144 elapsed ticks and 5/5 world batch arguments). This verifies a synthetic CPU policy only, is not wired to D3D11, produced no new PNG capture, leaves stock fog values and true per-zone collision wall unknown, and claims no runtime parity.

## Not verified

- Diagnostic terrain captures `terrain13a.png` (0/13 real bindings), `terrain13b.png` (unverified exit code after launcher piping error), `terrain13c.png` (11/13 bindings, 69,497/105,657 real layers), `terrain24c.png` (12/13 bindings, 98,417/105,657 real layers), `galleryc.png` (12/14 bindings, 6,529/7,789 real layers) and scoped captures `terrain13d.png` (13/13), `terrain24d.png` (13/13) and `galleryd.png` (14/14) are elevated diagnostic overviews only and establish no visual parity with original 1.0.0.1. `terrain24d.png` shows purple walls and extended water geometry, no verified live display or character models exist and no original reference frame ran.
- Boundary fog helper `Native/core/boundary_fog.hpp` and `boundary_fog_synthetic` (`7f81912`) test a synthetic CPU policy only. The policy is not wired to D3D11, no new PNG capture ran, stock fog values and true per-zone collision wall remain unknown, and no runtime parity is claimed.
- The original executable, public or private game builds, `PreyNative` viewer and `installed_assets` CTest remain unrun under hold.
- No CTest suite runs a live D3D11 device or GPU draw. No visual parity, verified live display, character models, unscoped runtime zone texture selection, per-format `5551` mask interpretation, legacy batch ordering, original live camera direction or eye height, gameplay, audio playback, independent original audio comparison, save writes, collision or unmeasured mappings are claimed. Draft code alone is never treated as verified.
- Open technical boundaries include external DLL vtables, stripped types, completeness of custom RNGs, model group-state interpretation, query layer generation at `004E84A0`, grounded and original `PlayerStart` camera parameters, motion `strtok` and `atof` tokenization, selector helper `00451350`, caller divisions by 100 (`00449E0F`, `00449F76`), live x87 runtime configuration, 53-bit double versus 64-bit extended rounding midpoints outside the synthetic motion matrix, `SClientPhysics` (`005C1694`), live time acquisition and first-update tick initialization (`0045D503` through `0045D516`), runtime resolution of the 22 numbered `Sound` entries and `none` slots, zone section 20 and 21 scalar semantics and types, section 23 RGB channel order, blend state and visibility, zone texture resolution and model selection rules, and D3D7-to-D3D11 GPU transforms, index contents, draw results and visual parity.
- M0 acceptance is bounded strictly to the measured core parity, static RTTI with 33 documented exceptions and dual-architecture Release builds above, with no claim of completeness beyond measured evidence.

## Assumptions

- The 2026-12-15 launch restriction was lifted for `pp-native` 2026-12-16 gated headless builds, CTest, Unicorn emulation, private `.stx` staging via `StxCorpus.ps1` and private scope preparation via `Scope.ps1`, and the away window lifted the capture hold for locked x64 Release `PreyZoneCapture.exe` runs writing diagnostic images under `H:\PP-scratch\native\captures`. All original game, `PreyNative` viewer and `installed_assets` launches remain under hold.
- No accessible plan Page was found by title in Pages, so the lane brief governs.
- Local `main` `f9cdcef` was already integrated and no remote or `9133816` comparison exists here.
- Private logs live at `H:\PP-scratch\native\verify-1215`, delegation logs live at `H:\PP-scratch\native\agy-runs` and diagnostic captures live at `H:\PP-scratch\native\captures`. All game data copies, captures and private staging scripts stay outside git.
- Antigravity workers never run tests, and delegation runs are authoring jobs rather than numbered verification runs. No Codex-authored program or doc edits occurred since resume.

## Commits made and files written

| Commit | Files written |
| --- | --- |
| `71e17db` | `Native/assets.cpp`, `Native/assets.hpp`, `Native/CMakeLists.txt`, `Native/README.md`, `Native/core/bounds.cpp`, `Native/core/bounds.hpp`, `Native/tests/bounds_tests.cpp`, `Native/tests/frame_metadata_tests.cpp`, `Docs/native/DETERMINISM.md` (integrates the 7 recovered 2026-12-15 files) |
| `12b6da8` | `Tools/native/check_rtti.py`, `Native/CMakeLists.txt`, `Docs/native/{RTTI-CHECK,AUDIO,CATALOG,PARITY,PHYSICS,SAVES,SSS-SPEC}.md` |
| `fb429df` | `Native/core/zone.{hpp,cpp}`, `Native/CMakeLists.txt`, `Native/tests/start_height_tests.cpp`, `Tools/native/check_{rtti,start_height}.py`, `Docs/native/ZON-SPEC.md` |
| `3b70b95` | `Native/CMakeLists.txt`, `Native/tests/motion_vectors.cpp`, `Tools/native/check_motion.py`, `Docs/native/PHYSICS.md` |
| `733e579` | `Docs/native/{STATUS,PARITY,RTTI-CHECK,PHYSICS,ZON-SPEC,RENDER-SPEC}.md`, `Native/README.md` |
| `38f12a9` | `Docs/native/AUDIO.md`, `Native/CMakeLists.txt`, `Native/core/sound_refs.{cpp,hpp}`, `Native/tests/sound_refs_tests.cpp` |
| `b06439e` | `Native/CMakeLists.txt`, `Docs/native/RENDER-SPEC.md`, `Tools/native/check_world_batch.py` |
| `4d531a2` | `Native/CMakeLists.txt`, `Native/tests/tick_vectors.cpp`, `Tools/native/check_ticks.py`, `Docs/native/DETERMINISM.md` |
| `43f331d` | `Native/CMakeLists.txt`, `Docs/native/ZON-SPEC.md`, `Native/core/zone.{cpp,hpp}`, `Native/tests/zone_extra_tests.cpp` |
| `41d85f5` | `Native/CMakeLists.txt`, `Docs/native/ZON-SPEC.md`, `Native/core/zone.{cpp,hpp}`, `Native/tests/zone_corner_tests.cpp` |
| `3995340` | `Native/CMakeLists.txt`, `Docs/native/AUDIO.md`, `Native/core/wave_decode.{hpp,cpp}`, `Native/tests/wave_decode_tests.cpp` (integrates `102643` and `103422`) |
| `29dcb42` | `Docs/native/{AUDIO,DETERMINISM,PARITY,RENDER-SPEC,STATUS,ZON-SPEC}.md`, `Native/README.md` (verified 58/58 ledger rows) |
| `5880e79` | `Native/CMakeLists.txt`, `Docs/native/RENDER-SPEC.md`, `Native/core/scene.{cpp,hpp}`, `Native/renderer/d3d11.{cpp,hpp}`, `Native/tests/scene_tests.cpp` |
| `5754892` | `Native/CMakeLists.txt` (STEX hunk only), `Docs/native/STEX.md`, `Native/core/stex.{cpp,hpp}`, `Native/tests/stex_tests.cpp` |
| `d69fe86` | `Native/CMakeLists.txt` (production camera and shader compile test registration only), `Native/core/camera.{hpp,cpp}`, `Native/core/scene.cpp`, `Native/renderer/{d3d11.cpp,scene_shaders.hpp}`, `Native/tests/shader_compile_tests.cpp` |
| `ce3b5e5` | `Native/CMakeLists.txt`, `Native/core/materials.{hpp,cpp}`, `Native/tests/material_tests.cpp` |
| `6a79e08` | `Native/CMakeLists.txt`, `Native/core/texture_upload.{hpp,cpp}`, `Native/renderer/texture_upload.{hpp,cpp}`, `Native/tests/texture_upload_tests.cpp` |
| `114723` docs checkpoint | `Docs/native/{CAMERA,MATERIALS,PARITY,RENDER-SPEC,STATUS,STEX,TEXTURE-UPLOAD}.md`, `Native/README.md` (run 82 ledger update, commit hash not listed in handoff) |
| `89e174c` | `Native/CMakeLists.txt`, `Native/renderer/zone_capture.cpp`, `Native/tests/camera_tests.cpp`, `Native/tests/scene_range_tests.cpp`, `Docs/native/ZONE-CAPTURE.md` (integrates `114714` and `114719`) |
| `115621` docs checkpoint | `Docs/native/{CAMERA,PARITY,RENDER-SPEC,STATUS}.md`, `Native/README.md` (accepted run 86 ledger and capture update, commit hash not listed in handoff) |
| `436fc15` | `Native/renderer/zone_capture.cpp`, `Docs/native/ZONE-CAPTURE.md` (integrates `115612` composite and bounds fit) |
| `e944eb9` | `Native/core/{stex.cpp,stex_detail.hpp,texture_upload.cpp}` (integrates `115617` shared STEX refactor with unchanged test hashes) |
| `7bd0ab8` | `Docs/native/{PARITY,STATUS}.md` (run 90 ledger and capture update, job `120626`) |
| `ce4f45c` | `Native/renderer/zone_capture.cpp`, `Docs/native/ZONE-CAPTURE.md` (integrates `120617` scope work and `121116` production correction) |
| Run 93 docs checkpoint | `Docs/native/{PARITY,STATUS}.md` (run 93 ledger and scoped `d` capture update, commit hash not listed in handoff) |
| `7f81912` | `Native/core/boundary_fog.hpp`, `Native/tests/boundary_fog_tests.cpp`, `Native/CMakeLists.txt`, `Docs/native/RENDER-SPEC.md` (integrates parallel Gemini jobs `121830` and `121835`, synthetic CPU boundary fog policy and evidence audit) |
| Upcoming docs update | `Docs/native/{PARITY,STATUS}.md` (final 2026-12-16 run 97 ledger update, hash pending commit) |

Both previously uncommitted test drafts (`Native/tests/scene_range_tests.cpp` and `Native/tests/camera_tests.cpp`) and their `Native/CMakeLists.txt` registrations were repaired in job `114714` (retaining explicit rejection of malformed 3-byte 1-group SSMO frames) and accepted in `89e174c`.

## Usage and captures

- Weekly Codex usage was **90% at intake (08:49:36 CT)**, **90% at 09:19:51 CT**, **90% at 09:49:45 CT**, **90% at 10:19:43 CT**, **90% at 10:49:57 CT (as of 10:49:21 CT)**, **90% at 11:20:06 CT (as of 11:19:43 CT)**, **90% at 11:46 CT**, **90% at 12:05:35 CT** and **90% at the start of the final 2026-12-16 checkpoint**.
- Numbered runs 01 through 97 produced no captures, no viewer or game launches and no saved-data writes. After the away window lifted the capture hold, nine locked x64 Release runs invoked `V\x64\Release\PreyZoneCapture.exe` with `S=H:\PP-scratch\native` and `V=S\verify-1215` using the locked command `V\x64\Release\PreyZoneCapture.exe V\corpus\zones\<zone>.zon V\stx V\corpus\catalog\Dino.cat S\captures\<output>.png` (with `--scope V\scope.txt` appended on the `d` runs). Run 1 passed literal placeholders `${zone}` and `${tag}` and exited 1 with zone file not found. Run 2 (`cretaceous13` / `terrain13a`) exited 0 and wrote `S\captures\terrain13a.png` outside git with 43,806 triangles, 105,657 layers, 0/13 real bindings, 14.07% coverage and luma 163.59. After `436fc15`, run 3 (`cretaceous13` / `terrain13b`) accidentally piped the process into an output filter in the launcher, causing priority assignment to fail and releasing the lock before exit confirmation, leaving `S\captures\terrain13b.png` produced with no lingering process and an unverified exit code. Three corrected `c` reruns exited 0 with `RELEASED` (`cretaceous13` / `terrain13c` writing `S\captures\terrain13c.png` with 11/13 bindings, 69,497/105,657 real layers, luma 137.97 and coverage 49.68%, `cretaceous24` / `terrain24c` writing `S\captures\terrain24c.png` with 12/13 bindings, 98,417/105,657 real layers, luma 132.73 and coverage 49.68%, and `trophy_gallery` / `galleryc` writing `S\captures\galleryc.png` with 12/14 bindings, 6,529/7,789 real layers, luma 125.06 and coverage 51.08%). After `ce4f45c` and private `V\Scope.ps1` acceptance, three scoped `d` runs appended `--scope V\scope.txt` and exited 0 with `RELEASED`, writing `S\captures\terrain13d.png` (13/13 resolved including 2 scoped, 105,657 real textured layer triangles, zero fallback, 49.68% coverage, mean whole 119.93 and terrain 75.95), `S\captures\terrain24d.png` (13/13 resolved including 1 scoped, 105,657 real textured layer triangles, zero fallback, 49.68% coverage, mean whole 121.72 and terrain 79.56) and `S\captures\galleryd.png` (14/14 resolved including 2 scoped, 7,789 real textured layer triangles, zero fallback, 51.08% coverage, mean whole 113.87 and terrain 66.50). No new PNG capture ran for `7f81912`. All captures are elevated diagnostic overviews only, `terrain24d.png` shows purple walls and extended water geometry, and no verified live display, character models, original game launch, viewer launch, saved-data write or original visual parity is claimed.

## Next steps

1. Establish stock fog values and true per-zone collision walls, investigate the purple walls and extended water geometry visible in `terrain24d.png` (zone visibility rules, section 23 channel order, blend state and water or wall surface flags), and hold off wiring `Native/core/boundary_fog.hpp` into D3D11 until those runtime rules are measured.
2. Address remaining M2 gaps beyond elevated terrain overviews (real original `PlayerStart` camera parameters, world and character model placement and selection, verified live display and same-camera frame parity evidence).
3. Keep `PreyNative`, `installed_assets` and original game builds unlaunched under hold while maintaining dual-architecture Release verification (x64 49/49 at run 95 and Win32 48/48 at run 97) on future changes.

## Antigravity blockers

- `agy-20261216-085441.jsonl` exited with code 1 on exact blocker `invalid model selection (--model gemini-4-neon-high --effort xhigh) conflicts with --effort=xhigh` and no output was accepted. Retried with high effort in `agy-20261216-085505.jsonl`.
- `agy-20261216-091818.jsonl` stalled after six reads and no edits. Codex stopped only its verified worker after about 16 minutes without progress, guard `RELEASED`, and accepted no output. A narrowed repair succeeded in `agy-20261216-093533.jsonl`.
- `agy-20261216-100052.jsonl` had its tick fixture and CMake changes accepted, while its instruction-by-instruction validation table was rejected before build under the private material restriction and replaced by `agy-20261216-100747.jsonl` with no instruction table committed.
- `agy-20261216-102643.jsonl` initial WAV decoder production code was rejected on validation run 54 (`wave_decode_synthetic` failed `"accepted truncated storage in full decode"`) and repaired in production code only by `agy-20261216-103422.jsonl` with unchanged test file SHA-256 `05D3B189754B6E539F4B3EC44623376AB84BD77B709BD9D6C738C4DE65F34C93`.
- `agy-20261216-105342.jsonl` draft `Native/tests/scene_range_tests.cpp` (SHA-256 `735CDE7AB58351FF0CD13A5218866D1116D57D5F5DD61471F026E94D8C9D9ACC`) failed runs 64 through 82 on `"material index"` because `makeMinimalModel` wrote 3 bytes for a 1-group SSMO frame against the validated 1-byte-per-group rule. Production changes and `shader_compile_tests.cpp` were accepted in `d69fe86`, while the fixture was repaired by `114714` (retaining malformed 3-byte 1-group SSMO rejection), accepted in `89e174c` and passed in runs 84 and 86.
- `agy-20261216-110402.jsonl` draft STEX acceptance was held for integration fixes, resolved in `agy-20261216-111132.jsonl` (`5754892`).
- `agy-20261216-111916.jsonl` draft `Native/tests/camera_tests.cpp` (SHA-256 `3AE6C9C414724076AED3664CCCD67139B59481A69CF1056ACFEB35F4F362FEA5`) failed runs 72 through 82 on `"material index"` for the same 3-byte 1-group SSMO fixture error. Production camera code was accepted in `d69fe86`, while the fixture was repaired by `114714` (retaining malformed 3-byte 1-group SSMO rejection), accepted in `89e174c` and passed in runs 84 and 86.
- `agy-20261216-114443.jsonl` terrain lookup job was interrupted by a new manager turn with no output.
- `agy-20261216-120617.jsonl` initial scope draft failed x64 Release build run 91 (exit 1, 1.77s, C2665 at line 741 of `Native/renderer/zone_capture.cpp` inserting optional ID). Production correction job `121116` fixed the compile error and was accepted in `ce4f45c` (`Native/renderer/zone_capture.cpp` and `Docs/native/ZONE-CAPTURE.md`), passing x64 build run 92 and 48/48 test run 93.
- Antigravity workers never run tests and these authoring jobs do not count as numbered verification runs. Recorded 2026-12-16 jobs from `094000` through `114443` ran Gemini 4 model `gemini-4-neon-high` via manager with full log paths `H:\PP-scratch\native\agy-runs\agy-20261216-HHMMSS.jsonl` (model name not stated in handoff for parallel jobs `114714`, `114719`, `114723`, `115612`, `115617`, `115621`, `120617`, `120621`, `120626` and `121116`, and parallel Gemini jobs `121830` and `121835` did not list an exact model string in handoff).

Delegation logs live under `H:\PP-scratch\native\agy-runs\`.

| Date | Model | Log | Outcome |
| --- | --- | --- | --- |
| 2026-12-15 | `gemini-4-neon-high` | `agy-20261215-175430.jsonl` | Bounds authoring reviewed, tested and integrated in `71e17db`. |
| 2026-12-15 | `gemini-4-neon-high` | `agy-20261215-175804.jsonl` | Metadata log ended mid-job. All 7 recovered files reviewed, tested and integrated in `71e17db`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-085041.jsonl` | Accepted CMake and test docs. Missing `PARITY.md` draft from wrong `.run` filenames, recovered via explicit commands next. |
| 2026-12-16 | `gemini-4-neon-high` (`--effort xhigh`) | `agy-20261216-085441.jsonl` | Exit 1 blocker `invalid model selection (--model gemini-4-neon-high --effort xhigh) conflicts with --effort=xhigh`. No output accepted. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-085505.jsonl` | Retried with high effort. Accepted RTTI checker and docs in `12b6da8` except wrong attribution of 90-degree angle to `zone_corpus`, reassigned to `core_synthetic`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-090615.jsonl` | Accepted start-height code and docs, corrected angle attribution and made `check_rtti.py` compatible with Python 3.9 in `fb429df`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-091203.jsonl` | Accepted motion C++ fixture, tests and authoring. Rejected first oracle runner on run 28 validation (`UC_ERR_EXCEPTION`). |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-091818.jsonl` | Stalled after six reads and no edits. Stopped after about 16 minutes, `RELEASED`, no output accepted. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-093533.jsonl` | Accepted narrowed motion oracle repair (explicit stop before either verified branch successor, unchanged C++ and fixture) in `3b70b95`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-094000.jsonl` | Accepted documentation checkpoint commit `733e579`, verified prior 01..31 command keys. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-094347.jsonl` | Accepted sound reference index, tests and docs in `38f12a9`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-095454.jsonl` | Accepted M2 offline world batch argument checker and docs in `b06439e`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-100052.jsonl` | Accepted tick fixture and CMake wiring. Rejected instruction-by-instruction validation table before build under private material restriction. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-100747.jsonl` | Accepted focused structural tick checker and docs replacing the rejected draft in `4d531a2` with no instruction table committed. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-101244.jsonl` | Accepted zone section 20 and 21 decoder, tests and docs in `43f331d`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-101955.jsonl` | Accepted terrain section 23 corner reader, tests and docs in `41d85f5`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-102643.jsonl` | WAV decoder draft. Initial production code rejected on run 54 (`wave_decode_synthetic` accepted truncated RIFF alignment byte), tests kept unchanged. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-103422.jsonl` | Accepted production-only WAV decoder repair checking whole RIFF span and padding with unchanged test SHA-256, integrated with `102643` in `3995340`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-103859.jsonl` | Accepted docs checkpoint `29dcb42`, verified 58/58 command expansions, elapsed, exit and guard rows in `STATUS.md` and `PARITY.md` against private logs. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-104352.jsonl` | Accepted M2 portable scene batches and compile-only x64 D3D11 library in `5880e79` (38/38 green runs 60 and 62). |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-105342.jsonl` | Production shader compile/reflection, renderer validation, fog guards and `shader_compile_tests.cpp` later committed in `d69fe86`. Draft `scene_range_tests.cpp` held after failing `"material index"` in runs 64 and 66. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-110402.jsonl` | Portable STEX v1 reader draft held for integration fixes before commit. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-111132.jsonl` | Accepted STEX type-name and span revalidation fixes plus private ordinal staging in `5754892`. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-111916.jsonl` | Production camera committed in `d69fe86`. Draft `camera_tests.cpp` held after `camera_synthetic` failed `"material index"` in runs 72 and 74 while `camera_zone_corpus` passed. |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-112715.jsonl` | Accepted offline material resolver and tests in `ce3b5e5` (`MATERIALS.md` queued for docs checkpoint). |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-113622.jsonl` | Accepted immutable texture upload plan, x64 D3D11 adapter and tests in `6a79e08` (`TEXTURE-UPLOAD.md` queued for docs checkpoint). |
| 2026-12-16 | `gemini-4-neon-high` | `agy-20261216-114443.jsonl` | Terrain lookup job interrupted by new manager turn with no output. |
| 2026-12-16 | not stated | `agy-20261216-114714.jsonl` | Simultaneous job. Authorized fixture corrections in `camera_tests.cpp` and `scene_range_tests.cpp` retaining malformed 3-byte 1-group SSMO rejection, accepted in `89e174c`. |
| 2026-12-16 | not stated | `agy-20261216-114719.jsonl` | Simultaneous job. First terrain capture tool (`Native/renderer/zone_capture.cpp`, `Native/CMakeLists.txt`, `Docs/native/ZONE-CAPTURE.md`), accepted in `89e174c`. |
| 2026-12-16 | not stated | `agy-20261216-114723.jsonl` | Simultaneous job. Documentation ledger update through run 82. |
| 2026-12-16 | not stated | `agy-20261216-115612.jsonl` | Parallel job. Composite and bounds fit in `Native/renderer/zone_capture.cpp` and `Docs/native/ZONE-CAPTURE.md`, accepted in `436fc15`. |
| 2026-12-16 | not stated | `agy-20261216-115617.jsonl` | Parallel job. Shared STEX refactor in `Native/core/{stex.cpp,stex_detail.hpp,texture_upload.cpp}` with unchanged test hashes, accepted in `e944eb9`. |
| 2026-12-16 | not stated | `agy-20261216-115621.jsonl` | Parallel job. Both ledgers (`STATUS.md`, `PARITY.md`), `CAMERA.md`, `RENDER-SPEC.md` and `Native/README.md` updated through run 86, accepted. |
| 2026-12-16 | not stated | `agy-20261216-120617.jsonl` | Parallel job. Scope addition initially failed x64 build run 91 (C2665 at line 741 of `Native/renderer/zone_capture.cpp` inserting optional ID), resolved by `121116` and accepted in `ce4f45c`. |
| 2026-12-16 | not stated | `agy-20261216-120621.jsonl` | Parallel job. Private `H:\PP-scratch\native\verify-1215\Scope.ps1` accepted outside git (exact archived ground and water directories and SHA verification of two candidate files). |
| 2026-12-16 | not stated | `agy-20261216-120626.jsonl` | Parallel job. Ledger update through run 90 (`STATUS.md`, `PARITY.md`) accepted in `7bd0ab8`. |
| 2026-12-16 | not stated | `agy-20261216-121116.jsonl` | Production correction accepted in `ce4f45c` (`Native/renderer/zone_capture.cpp`, `Docs/native/ZONE-CAPTURE.md`), passing x64 build run 92 and 48/48 test run 93. |
| 2026-12-16 | Gemini (exact string not stated) | `agy-20261216-121830.jsonl` | Parallel Gemini job paired with `121835`, accepted in `7f81912` (`Native/core/boundary_fog.hpp`, `Native/tests/boundary_fog_tests.cpp`, `Native/CMakeLists.txt` and `Docs/native/RENDER-SPEC.md` evidence audit, per-job split not stated in handoff). |
| 2026-12-16 | Gemini (exact string not stated) | `agy-20261216-121835.jsonl` | Parallel Gemini job paired with `121830`, accepted in `7f81912` (`Native/core/boundary_fog.hpp`, `Native/tests/boundary_fog_tests.cpp`, `Native/CMakeLists.txt` and `Docs/native/RENDER-SPEC.md` evidence audit, per-job split not stated in handoff). |

## Command key and run ledger

Shared command templates matching [PARITY.md](PARITY.md). Private logs live at `H:\PP-scratch\native\verify-1215\{id}-{arch}-{action}.{run,out,err}`. Starting with run 67, private script `H:\PP-scratch\native\verify-1215\StxCorpus.ps1` staged all 307 `.stx` files (303 distinct basenames preserved with ordinal prefixes) from the private Lab archive under the guard via `& "$v\StxCorpus.ps1" -Stage` with `$v=H:\PP-scratch\native\verify-1215` (data preparation only, no game or binary launch, nothing committed to git). Before every CTest from run 68 onward, `& "$v\StxCorpus.ps1"` rechecked all 307 staged `.stx` files against the archive and manifest in addition to the preexisting 249 files and pinned image. Builds and tests from run 67 onward set `$env:PREY_TEXTURE_ROOT="$v\stx"` in the shell so `bld` regenerated the CMake cache automatically.

| Variable | Literal value |
| --- | --- |
| `$CMAKE` | `"C:\Program Files\CMake\bin\cmake.exe"` |
| `$CTEST` | `"C:\Program Files\CMake\bin\ctest.exe"` |
| `$PY` | `"C:\Program Files\Python311\python.exe"` |
| `$PYF` | `"C:/Program Files/Python311/python.exe"` |
| `$SRC` | `H:/PP-lanes/native/Native` |
| `$DIR` | `H:/PP-scratch/native/verify-1215` |
| `$IMG` | `H:/PP-scratch/native/original-1.0.0.1.bin` |
| `$CORP` | `H:/PP-scratch/native/verify-1215/corpus` |

| Key | Expansion |
| --- | --- |
| `cfg15(A)` | `$CMAKE -S $SRC -B $DIR/A -G "Visual Studio 17 2022" -A A -DBUILD_TESTING=ON -DPREY_BUILD_VIEWER=ON -DPython3_EXECUTABLE=$PYF -DPREY_ORACLE_IMAGE=$IMG -DPREY_SSS_ROOT=$CORP/scripts -DPREY_WAVE_ROOT=$CORP/audio -DPREY_CATALOG=$CORP/catalog/Dino.cat -DPREY_ZONE_ROOT=$CORP/zones` |
| `cfg16(A)` | `cfg15(A) -DPREY_MODEL_ROOT=$CORP/models` |
| `bld(A)` | `$CMAKE --build $DIR/A --config Release -j 8 -- /nodeReuse:false` |
| `tst(A)` | `$CTEST --test-dir $DIR/A -C Release -j 8 -E "^installed_assets$" --no-tests=error --output-on-failure -V` |
| `trc(ARGS)` | `$PY -B $DIR/probe.py ARGS` |

| ID | Date | Arch | Action | Command | Exit | Elapsed s | Guard | Evidence |
| --- | --- | --- | --- | --- | --- | ---: | --- | --- |
| 01 | 2026-12-15 | x64 | configure | `cfg15(x64)` | empty | 2.78 | RELEASED | Generated tree, launcher lost exit code, retried as 02 |
| 02 | 2026-12-15 | x64 | configure | `cfg15(x64)` | 0 | 0.45 | RELEASED | Clean repeat configure |
| 03 | 2026-12-15 | x64 | build | `bld(x64)` | 0 | 7.86 | RELEASED | Release VS17 build, `PreyNative` not run |
| 04 | 2026-12-15 | x64 | test | `tst(x64)` | 0 | 1.19 | RELEASED | 14/14 passed, 68/68 x3, 22 clock fixtures, 26/26 sites |
| 05 | 2026-12-15 | Win32 | configure | `cfg15(Win32)` | 0 | 2.13 | RELEASED | Clean configure |
| 06 | 2026-12-15 | Win32 | build | `bld(Win32)` | 0 | 7.96 | RELEASED | Release VS17 build, `PreyNative` not run |
| 07 | 2026-12-15 | Win32 | test | `tst(Win32)` | 0 | 1.31 | RELEASED | 14/14 passed, 68/68 x3, 22 clock fixtures, 26/26 sites |
| 08 | 2026-12-15 | x64 | trace | `trc(47904f:f0 472c81:125)` | 0 | 0.16 | RELEASED | Capstone check, position caller, no count |
| 09 | 2026-12-15 | x64 | trace | `trc(405cd6:160 426f72:18a 451350:70 44eb92:48)` | 0 | 0.16 | RELEASED | Capstone check, selection calls, no count |
| 10 | 2026-12-15 | x64 | trace | `trc(419f80:28 44e875:33e 4050b8:3a0 403c99:2d2 405458:220)` | 0 | 0.16 | RELEASED | Capstone check, height branches and motion, no count |
| 11 | 2026-12-15 | x64 | trace | `trc(403140:88 403f6b:24 405165:3f 4e84a0:d0 59ad0e:6 472fdb:1e)` | 0 | 0.16 | RELEASED | Capstone check, getters and slot, no count |
| 12 | 2026-12-16 | x64 | configure | `cfg16(x64)` | 0 | 0.99 | RELEASED | Added `PREY_MODEL_ROOT` |
| 13 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 6.98 | RELEASED | Release build with `71e17db` model tests, `PreyNative` not run |
| 14 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.55 | RELEASED | 18/18 passed, 4 model checks, 68/68 x3, 26/26 clocks |
| 15 | 2026-12-16 | Win32 | configure | `cfg16(Win32)` | 0 | 0.44 | RELEASED | Added `PREY_MODEL_ROOT` |
| 16 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 7 | RELEASED | Release build with `71e17db` model tests, `PreyNative` not run |
| 17 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.78 | RELEASED | 18/18 passed, 4 model checks, 68/68 x3, 26/26 clocks |
| 18 | 2026-12-16 | x64 | trace | `trc(4fed31:52 500cba:51 4fec52:df 500bec:ee)` | 0 | 0.15 | RELEASED | Capstone check, observed 004FED4E/004FED71 and 00500CDA/00500CFD, no count |
| 19 | 2026-12-16 | x64 | configure | `cfg16(x64)` | 0 | 0.48 | RELEASED | Added `rtti_coverage` (`12b6da8`), reused build 13 |
| 20 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.57 | RELEASED | 19/19 passed, RTTI 362/329/326, 68/68 x3, 26/26 clocks |
| 21 | 2026-12-16 | Win32 | configure | `cfg16(Win32)` | 0 | 0.56 | RELEASED | Added `rtti_coverage` (`12b6da8`), reused build 16 |
| 22 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.63 | RELEASED | 19/19 passed, RTTI 362/329/326, 68/68 x3, 26/26 clocks |
| 23 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 3.59 | RELEASED | Release build with `fb429df` start-height targets |
| 24 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.74 | RELEASED | 22/22 passed, start height 256/256, 68/68 x3, 26/26 clocks, RTTI |
| 25 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 3.36 | RELEASED | Release build with `fb429df` start-height targets |
| 26 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 1.06 | RELEASED | 22/22 passed, start height 256/256, 68/68 x3, 26/26 clocks, RTTI |
| 27 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 2.03 | RELEASED | Release build with motion fixture target |
| 28 | 2026-12-16 | x64 | test | `tst(x64)` | 8 | 0.60 | RELEASED | 23/24 passed, 1 failed (`motion_compare` `UC_ERR_EXCEPTION`), Win32 not built |
| 29 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.47 | RELEASED | Retry after `3b70b95` Python repair, 24/24 passed, motion 216/216, height 256/256, 68/68 x3, clocks 26/26, RTTI |
| 30 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 2.23 | RELEASED | Release build with `3b70b95` motion fixture target |
| 31 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.49 | RELEASED | 24/24 passed, motion 216/216, height 256/256, 68/68 x3, clocks 26/26, RTTI |
| 32 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 4.49 | RELEASED | Release build with `38f12a9` sound reference targets, `PreyNative` not run |
| 33 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.59 | RELEASED | 26/26 passed, 0 failed, `sound_refs_synthetic` and `sound_refs_corpus` (72 fields, 118 stems, 45 direct, 4 none, 1 empty, 22 unresolved), prior checks unchanged |
| 34 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 4.41 | RELEASED | Release build with `38f12a9` sound reference targets, `PreyNative` not run |
| 35 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.96 | RELEASED | 26/26 passed, 0 failed, `sound_refs_synthetic` and `sound_refs_corpus` identical counts, prior checks unchanged |
| 36 | 2026-12-16 | x64 | trace | `trc(45d4e7:88 533220:3b3 5335d3:1fa)` | 0 | 0.15 | RELEASED | Read-only Capstone trace, tick and type 20/21 loader spans observed, no pass/fail totals |
| 37 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 1.48 | RELEASED | Release build with `b06439e` world batch check, `PreyNative` not run |
| 38 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.64 | RELEASED | 27/27 passed, 0 failed, `world_batch_compare` 5/5 batches x 4 setup spans before COM, prior checks unchanged |
| 39 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 1.74 | RELEASED | Release build with `b06439e` world batch check, `PreyNative` not run |
| 40 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.51 | RELEASED | 27/27 passed, 0 failed, `world_batch_compare` 5/5 batches x 4 setup spans before COM, prior checks unchanged |
| 41 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 2.2 | RELEASED | Release build with `4d531a2` tick fixture target, `PreyNative` not run |
| 42 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 1.41 | RELEASED | 29/29 passed, 0 failed, `tick_vectors` and `tick_compare` 144/144 bit-exact (84 pass-through, 60 clamped), prior checks unchanged |
| 43 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 1.92 | RELEASED | Release build with `4d531a2` tick fixture target, `PreyNative` not run |
| 44 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.61 | RELEASED | 29/29 passed, 0 failed, `tick_vectors` and `tick_compare` 144/144 bit-exact (84 pass-through, 60 clamped), prior checks unchanged |
| 45 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 4.03 | RELEASED | Release build with `43f331d` zone section 20/21 targets, `PreyNative` not run |
| 46 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.8 | RELEASED | 31/31 passed, 0 failed, `zone_extra_synthetic` (4 valid, 21 rejected) and `zone_extra_corpus`, prior checks unchanged |
| 47 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 4.01 | RELEASED | Release build with `43f331d` zone section 20/21 targets, `PreyNative` not run |
| 48 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 1.02 | RELEASED | 31/31 passed, 0 failed, `zone_extra_synthetic` (4 valid, 21 rejected) and `zone_extra_corpus`, prior checks unchanged |
| 49 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 6.54 | RELEASED | Release build with `41d85f5` zone corner targets, `PreyNative` not run |
| 50 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 1.91 | RELEASED | 33/33 passed, 0 failed, `zone_corners_synthetic` and `zone_corners_corpus` (657,309 corners), prior checks unchanged |
| 51 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 4.44 | RELEASED | Release build with `41d85f5` zone corner targets, `PreyNative` not run |
| 52 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 1.19 | RELEASED | 33/33 passed, 0 failed, `zone_corners_synthetic` and `zone_corners_corpus` (657,309 corners), prior checks unchanged |
| 53 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 3.71 | RELEASED | Release build with initial `102643` WAV decoder targets, `PreyNative` not run |
| 54 | 2026-12-16 | x64 | test | `tst(x64)` | 8 | 2.01 | RELEASED | 34/35 passed, 1 failed (`wave_decode_synthetic` accepted truncated storage in full decode), `wave_decode_corpus` and prior checks passed, Win32 not built |
| 55 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 3.12 | RELEASED | Release build with `3995340` production-only WAV decoder repair, `PreyNative` not run |
| 56 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.9 | RELEASED | 35/35 passed, 0 failed, `wave_decode_synthetic` and `wave_decode_corpus` (118 files, 5,305,604 blocks), prior checks unchanged |
| 57 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 3.82 | RELEASED | Release build with `3995340` WAV decoder targets, `PreyNative` not run |
| 58 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 1.55 | RELEASED | 35/35 passed, 0 failed, `wave_decode_synthetic` and `wave_decode_corpus` (118 files, 5,305,604 blocks), prior checks unchanged |
| 59 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 4.88 | RELEASED | Release build with `5880e79` scene batches and `PreyRendererD3D11.lib`, `PreyNative` not run |
| 60 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 1 | RELEASED | 38/38 passed, 0 failed, `scene_synthetic`, `scene_model_corpus` (113 models, 411 batches), `scene_zone_corpus` (657,309 corners), prior checks unchanged |
| 61 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 4.66 | RELEASED | Release build with `5880e79` portable core without renderer, `PreyNative` not run |
| 62 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 1.29 | RELEASED | 38/38 passed, 0 failed, `scene_synthetic`, `scene_model_corpus`, `scene_zone_corpus` identical counts, prior checks unchanged |
| 63 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 4.45 | RELEASED | Release build with `105342` shader compile/reflection, fog guards and draft `scene_range_tests.cpp`, `PreyNative` not run |
| 64 | 2026-12-16 | x64 | test | `tst(x64)` | 8 | 1.02 | RELEASED | 39/40 passed, 1 failed (`scene_range_synthetic` `"material index"`), `scene_shader_compile` passed (176-byte cbuffer, 13 VS / 23 PS instructions), prior checks passed |
| 65 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 4.4 | RELEASED | Release build with `105342` fog guards and draft `scene_range_tests.cpp`, no renderer or shader test, `PreyNative` not run |
| 66 | 2026-12-16 | Win32 | test | `tst(Win32)` | 8 | 1.18 | RELEASED | 38/39 passed, 1 failed (`scene_range_synthetic` `"material index"`), prior checks passed |
| 67 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 4.17 | RELEASED | Release build with `$env:PREY_TEXTURE_ROOT="$v\stx"` cache regen and `5754892` STEX targets, `PreyNative` not run |
| 68 | 2026-12-16 | x64 | test | `tst(x64)` | 8 | 0.95 | RELEASED | 41/42 passed, 1 failed (`scene_range_synthetic` `"material index"` unchanged), `stex_synthetic` and `stex_corpus` (307 files, 458 valid lower mips) and prior passing checks passed |
| 69 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 3.87 | RELEASED | Release build with `$env:PREY_TEXTURE_ROOT="$v\stx"` cache regen and `5754892` STEX targets, `PreyNative` not run |
| 70 | 2026-12-16 | Win32 | test | `tst(Win32)` | 8 | 1.43 | RELEASED | 40/41 passed, 1 failed (`scene_range_synthetic` `"material index"` unchanged), `stex_synthetic`, `stex_corpus` (307 files) and prior passing checks passed |
| 71 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 3.84 | RELEASED | Release build with `111916` camera production and draft `camera_tests.cpp`, `PreyNative` not run |
| 72 | 2026-12-16 | x64 | test | `tst(x64)` | 8 | 1.48 | RELEASED | 42/44 passed, 2 failed (`scene_range_synthetic` and `camera_synthetic`, both `"material index"`), `camera_zone_corpus` (3 maps, 9 batches, 27 vertices) and prior passing checks passed |
| 73 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 3.98 | RELEASED | Release build with `111916` camera production and draft `camera_tests.cpp`, `PreyNative` not run |
| 74 | 2026-12-16 | Win32 | test | `tst(Win32)` | 8 | 1.39 | RELEASED | 41/43 passed, 2 failed (`scene_range_synthetic` and `camera_synthetic`, both `"material index"`), `camera_zone_corpus` and prior passing checks passed |
| 75 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 4.43 | RELEASED | Release build with `ce3b5e5` material resolver targets, `PreyNative` not run |
| 76 | 2026-12-16 | x64 | test | `tst(x64)` | 8 | 1.10 | RELEASED | 44/46 passed, 2 failed (`scene_range_synthetic` and `camera_synthetic` `"material index"` unchanged), `materials_synthetic`, `materials_corpus` (235/237 model, 0/40 zone) and prior passing checks passed |
| 77 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 4.04 | RELEASED | Release build with `ce3b5e5` material resolver targets, `PreyNative` not run |
| 78 | 2026-12-16 | Win32 | test | `tst(Win32)` | 8 | 1.45 | RELEASED | 43/45 passed, 2 failed (`scene_range_synthetic` and `camera_synthetic` `"material index"` unchanged), `materials_synthetic`, `materials_corpus` and prior passing checks passed |
| 79 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 4.43 | RELEASED | Release build with `6a79e08` texture upload targets and compile-only x64 D3D11 adapter, `PreyNative` not run |
| 80 | 2026-12-16 | x64 | test | `tst(x64)` | 8 | 1.26 | RELEASED | 46/48 passed, 2 failed (`scene_range_synthetic` and `camera_synthetic` `"material index"` unchanged), `texture_upload_synthetic`, `texture_upload_corpus` (307 base/full ok, 765 levels) and prior passing checks passed |
| 81 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 4.06 | RELEASED | Release build with `6a79e08` portable texture upload targets, no renderer adapter, `PreyNative` not run |
| 82 | 2026-12-16 | Win32 | test | `tst(Win32)` | 8 | 1.72 | RELEASED | 45/47 passed, 2 failed (`scene_range_synthetic` and `camera_synthetic` `"material index"` unchanged), `texture_upload_synthetic`, `texture_upload_corpus` (307 base/full ok) and prior passing checks passed |
| 83 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 3.82 | RELEASED | Release build with `89e174c` repaired test fixtures and `PreyZoneCapture.exe`, `PreyNative` not run |
| 84 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.68 | RELEASED | 48/48 passed, 0 failed, `scene_range_synthetic`, `camera_synthetic` and `camera_zone_corpus` green, all earlier helpers identical (68/68 x3, 256/256, 216/216, 144/144, 5/5) |
| 85 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 2.61 | RELEASED | Release build with `89e174c` repaired portable test fixtures, `PreyNative` not run |
| 86 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.72 | RELEASED | 47/47 passed, 0 failed, `scene_range_synthetic`, `camera_synthetic` and `camera_zone_corpus` green, all earlier helpers identical (68/68 x3, 256/256, 216/216, 144/144, 5/5) |
| 87 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 6.49 | RELEASED | Release build with `436fc15` composite and bounds fit capture and `e944eb9` shared STEX refactor, `PreyNative` not run |
| 88 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 1.12 | RELEASED | 48/48 passed, 0 failed, unchanged test hashes on shared STEX refactor, all earlier helpers and totals unchanged (68/68 x3, 256/256, 216/216, 144/144, 5/5) |
| 89 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 3.87 | RELEASED | Release build with `e944eb9` shared STEX portable core refactor, `PreyNative` not run |
| 90 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 1.50 | RELEASED | 47/47 passed, 0 failed, unchanged test hashes on shared STEX refactor, all earlier helpers and totals unchanged (68/68 x3, 256/256, 216/216, 144/144, 5/5) |
| 91 | 2026-12-16 | x64 | build | `bld(x64)` | 1 | 1.77 | RELEASED | Failed C2665 at line 741 of `Native/renderer/zone_capture.cpp` inserting optional ID (`120617` scope draft), `PreyNative` not run |
| 92 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 3.23 | RELEASED | Release build with `ce4f45c` production correction (`121116`) in `Native/renderer/zone_capture.cpp`, `PreyNative` not run |
| 93 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.74 | RELEASED | 48/48 passed, 0 failed, all earlier helper totals identical (68/68 x3, 256/256, 216/216, 144/144, 5/5), Win32 last verified at run 90 (47/47) |
| 94 | 2026-12-16 | x64 | build | `bld(x64)` | 0 | 2.89 | RELEASED | Release build with `7f81912` boundary fog policy and test target, `PreyNative` not run |
| 95 | 2026-12-16 | x64 | test | `tst(x64)` | 0 | 0.59 | RELEASED | 49/49 passed, 0 failed, `boundary_fog_synthetic` passed (synthetic CPU policy only, not wired to D3D11), all earlier helper totals identical (68/68 x3, 256/256, 216/216, 144/144, 5/5) |
| 96 | 2026-12-16 | Win32 | build | `bld(Win32)` | 0 | 2.79 | RELEASED | Release build with `7f81912` portable boundary fog policy and test target, `PreyNative` not run |
| 97 | 2026-12-16 | Win32 | test | `tst(Win32)` | 0 | 0.71 | RELEASED | 48/48 passed, 0 failed, `boundary_fog_synthetic` passed (synthetic CPU policy only, not wired to D3D11), all earlier helper totals identical (68/68 x3, 256/256, 216/216, 144/144, 5/5) |

Locked x64 Release capture runs outside CTest (`S=H:\PP-scratch\native`, `V=S\verify-1215`, away window lifted capture hold, private `V\Scope.ps1` accepted outside git from job `120621` with exact archived ground and water directories and SHA verification of two candidate files)

- Capture run 1 invoked `V\x64\Release\PreyZoneCapture.exe` with literal placeholders `${zone}` and `${tag}` instead of `cretaceous13` and `terrain13a`, exiting 1 with zone file not found.
- Capture run 2 invoked `V\x64\Release\PreyZoneCapture.exe V\corpus\zones\cretaceous13.zon V\stx V\corpus\catalog\Dino.cat S\captures\terrain13a.png`, exiting 0 and writing diagnostic output `S\captures\terrain13a.png` measuring 43,806 triangles, 105,657 layers, 0/13 real bindings, 14.07% coverage and luma 163.59. No original launch or visual parity occurred.
- Capture run 3 invoked the same locked command for `cretaceous13` and `S\captures\terrain13b.png` after `436fc15`, but the launcher accidentally piped the process into an output filter, priority assignment failed and the lock was released before exit confirmation. `S\captures\terrain13b.png` was produced with no lingering process, and its exit code remains unverified.
- Capture run 4 (corrected rerun) invoked `V\x64\Release\PreyZoneCapture.exe V\corpus\zones\cretaceous13.zon V\stx V\corpus\catalog\Dino.cat S\captures\terrain13c.png`, exiting 0 with guard `RELEASED` and writing diagnostic output `S\captures\terrain13c.png` measuring 11/13 bindings, 69,497/105,657 real layers, luma 137.97 and coverage 49.68%. Pending ambiguous texture selection, no original parity.
- Capture run 5 (corrected rerun) invoked `V\x64\Release\PreyZoneCapture.exe V\corpus\zones\cretaceous24.zon V\stx V\corpus\catalog\Dino.cat S\captures\terrain24c.png`, exiting 0 with guard `RELEASED` and writing diagnostic output `S\captures\terrain24c.png` measuring 12/13 bindings, 98,417/105,657 real layers, luma 132.73 and coverage 49.68%. Pending ambiguous texture selection, no original parity.
- Capture run 6 (corrected rerun) invoked `V\x64\Release\PreyZoneCapture.exe V\corpus\zones\trophy_gallery.zon V\stx V\corpus\catalog\Dino.cat S\captures\galleryc.png`, exiting 0 with guard `RELEASED` and writing diagnostic output `S\captures\galleryc.png` measuring 12/14 bindings, 6,529/7,789 real layers, luma 125.06 and coverage 51.08%. Pending ambiguous texture selection, no original parity.
- Capture run 7 (scoped rerun) invoked `V\x64\Release\PreyZoneCapture.exe V\corpus\zones\cretaceous13.zon V\stx V\corpus\catalog\Dino.cat S\captures\terrain13d.png --scope V\scope.txt`, exiting 0 with guard `RELEASED` and writing elevated overview `S\captures\terrain13d.png` measuring 13/13 resolved bindings (including 2 scoped), 105,657 real textured layer triangles, zero fallback, 49.68% coverage, mean whole 119.93 and terrain 75.95. No verified live display, character models or original parity.
- Capture run 8 (scoped rerun) invoked `V\x64\Release\PreyZoneCapture.exe V\corpus\zones\cretaceous24.zon V\stx V\corpus\catalog\Dino.cat S\captures\terrain24d.png --scope V\scope.txt`, exiting 0 with guard `RELEASED` and writing elevated overview `S\captures\terrain24d.png` measuring 13/13 resolved bindings (including 1 scoped), 105,657 real textured layer triangles, zero fallback, 49.68% coverage, mean whole 121.72 and terrain 79.56. Output shows purple walls and extended water geometry, with no verified live display, character models or original parity.
- Capture run 9 (scoped rerun) invoked `V\x64\Release\PreyZoneCapture.exe V\corpus\zones\trophy_gallery.zon V\stx V\corpus\catalog\Dino.cat S\captures\galleryd.png --scope V\scope.txt`, exiting 0 with guard `RELEASED` and writing elevated overview `S\captures\galleryd.png` measuring 14/14 resolved bindings (including 2 scoped), 7,789 real textured layer triangles, zero fallback, 51.08% coverage, mean whole 113.87 and terrain 66.50. No verified live display, character models or original parity.

Pre-launch blocks and retries

- On 2026-12-15 run 01 lost its exit code and was retried as run 02. Preflight for the first x64 CTest blocked before launch because the guard script parsed multiple CMake configs, after which the private runner was corrected and run 04 launched safely. A later proposed 2026-12-15 probe was blocked pre-launch by fresh input.
- On 2026-12-16 run 28 failed `motion_compare` with exit 8 and was retried cleanly as run 29 after the Python-only repair in `3b70b95`.
- On 2026-12-16 run 54 failed `wave_decode_synthetic` with exit 8 (`34/35` passed, `1` failed) because the initial `102643` decoder checked only the data span when a trailing RIFF alignment byte was truncated. Win32 was not built until production-only repair `103422` (`3995340`, unchanged test file SHA-256), after which runs 55 through 58 passed `35/35` on both architectures.
- On 2026-12-16 runs 64, 66, 68 and 70 exited 8 with 1 failure (`scene_range_synthetic` `"material index"`), and runs 72, 74, 76, 78, 80 and 82 exited 8 with 2 failures (`scene_range_synthetic` and `camera_synthetic`, both `"material index"`). Both failing tests were uncommitted working-tree drafts with invalid 3-byte 1-group SSMO fixtures that remained on disk unmodified and unskipped through run 82 while all committed tests and `camera_zone_corpus` passed. Job `114714` repaired both fixtures while retaining malformed 3-byte 1-group SSMO rejection, accepted in `89e174c`, and runs 83 through 86 restored 48/48 x64 and 47/47 Win32 green (repeated in runs 87 through 90 after `436fc15` and `e944eb9`).
- On 2026-12-16 run 91 failed `bld(x64)` with exit 1 in 1.77s (`C2665` at line 741 of `Native/renderer/zone_capture.cpp` inserting optional ID) on the initial `120617` scope draft. Job `121116` supplied the production correction accepted in `ce4f45c`, after which x64 built clean in run 92 (3.23s) and passed 48/48 in run 93 (0.74s).
- Capture run 1 exited 1 on literal `${zone}` and `${tag}` placeholders before run 2 succeeded on `terrain13a`. Capture run 3 (`cretaceous13` / `terrain13b`) accidentally piped the process into an output filter in the launcher, causing priority assignment to fail and releasing the lock before exit confirmation (PNG written, no lingering process, exit unverified), and was superseded by corrected exit 0 `RELEASED` reruns `terrain13c`, `terrain24c` and `galleryc` and scoped exit 0 `RELEASED` reruns `terrain13d`, `terrain24d` and `galleryd`. Only numbered launches 01 through 97 count in the verification ledger, with the nine locked x64 Release capture runs tracked separately above.

## Earlier history at a956849

Earlier 2026-12-15 static checkpoints and commit lists (including the preceding `4bdebfc` summary and earlier 2026-12-15 delegation runs) are preserved in git history at commit `a956849`. Key static baselines established there and still current include [Test-NativeLane.ps1](../../Tools/native/Test-NativeLane.ps1) passing all 7 groups on 2026-12-15 (329 vtable pairs, 362 class/struct descriptors, 433 labels, 162 literal references, 259 clock/RNG rows, 123 direct `GetTickCount` IAT `005C0084` sites, 48 D3D7 render-state and 19 texture-stage sites in [D3D7-STATES.csv](D3D7-STATES.csv), 14 SSS scripts with 83 objects and 1,851 fields, 118 WAV entries with 106 ADPCM / 48,012 excess frames and 12 PCM, 83,523-byte catalogue with 1,018 objects, 3 zone maps with 12 sections each and `PlayerStart` zero-Y builder at `00478F11`/`00478F20`, 15 archived save copies and 840 PowerShell motion arithmetic checks).
