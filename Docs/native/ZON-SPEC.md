# SMAP 02 02 | sequential zone reader

## What the archive check established

[Test-NativeZones.ps1](../../Tools/native/Test-NativeZones.ps1) verified each archived zone against the Lab manifest, checked the loader dispatch entries in the pinned 1.0.0.1 image and walked the sections from header to trailer without fixed map offsets. Each file ended exactly one byte after its final face record. The trailer value was 2 in each case. Types 20 and 21 are structurally decoded from their loader handlers (`00533220` and `005335D3`), while scalar/dword semantic roles and float-versus-integer interpretations remain unassigned.

| Map | Bytes | Grid | Step | Vertices | Triangles | Cell links | Layers |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| cretaceous13.zon | 5,255,823 | 64 × 64 | 16 | 22,598 | 43,806 | 94,337 | 105,657 |
| cretaceous24.zon | 5,255,738 | 64 × 64 | 16 | 22,598 | 43,806 | 94,337 | 105,657 |
| trophy_gallery.ZON | 646,592 | 32 × 32 | 4 | 4,889 | 7,789 | 17,670 | 7,789 |

The surface is an indexed triangle mesh with per-cell face lists. A cell can contain multiple intersections at the same horizontal coordinate. The [prior mesh study](../graphics/HUNT_MESH.md) records the independent overlap test. The current reader starts earlier in the file and uses section counts instead of the earlier fixed type 15 and 16 locations.

## Spawn and axes

The loader table starts at VA 00534904, indexed by type minus one. Type 5 enters at 00531C14. The first three 32-bit stores after the actor name at 00531CC7, 00531CF0 and 00531D19 target stack offsets +B0, +B8 and +B4 respectively. This ordering supports reading the three file values as X, Z, Y. The vertex records use X, Y, Z. The original header-only Zone.start retains file order. Zone.terrainStart() and ZoneMap.actors use terrain order.

The probe divides horizontal X and Z by the header step, visits the corresponding cell and interpolates triangle Y using barycentric weights in XZ. All three reordered starts have exactly one intersection, with face code 7. The table reports stored spawn Y minus interpolated terrain Y in unscaled file units. The control column instead treats the second file value as Y.

| Map | Cell X, Z | Zero-based face | Height gap | Control gap, nearest | Adjacent faces |
| --- | --- | ---: | ---: | ---: | --- |
| Both hunts | 45, 16 | 12808 | 3.143102 | 192.445335 | 12803, 12809, 12815 |
| Gallery | 22, 12 | 2308 | 10.357649 | 42.556194 | 2192, 2228, 2302 |

All nine tested edge midpoints have two adjoining code-7 faces, each within 1e-7 of the interpolated endpoint height. Each neighbor shares exactly two indices with its spawn face. This check is local to the spawn triangles. The stored starts are **above the terrain**. Keep the stored height separate from the initial gameplay position.

All three map origins are zero. The [setup trace](../graphics/HUNT_SETUP.md) identifies 005C2A18 and 00513920 as the source and setter of a 16.0 scale and 004F3975 through 004F3A95 as the grid spacing setup. The probe works entirely in file units. No physical meter conversion is assumed.

## PlayerStart construction

[Test-PlayerStart.ps1](../../Tools/native/Test-PlayerStart.ps1) compares the following operands in the pinned image. [Test-NativeZones.ps1](../../Tools/native/Test-NativeZones.ps1) runs it along with the archive check. Field offsets below are hex. The six numbers after each type 5 name follow this path.

| File displacement after name | Loader store | Stack field | Parser field | Copy pair begins |
| --- | --- | --- | --- | --- |
| +00 | 00531CC7 | +B0 | +04 | 004F3D35 |
| +04 | 00531CF0 | +B8 | +0C | 004F3D41 |
| +08 | 00531D19 | +B4 | +08 | 004F3D3B |
| +0C | 00531D42 | +BC | +10 | 004F3D47 |
| +10 | 00531D6B | +C0 | +14 | 004F3D4D |
| +14 | 00531D94 | +C4 | +18 | 004F3D53 |

00531E95 reserves 0x30 bytes for the outgoing record. The six loads from 00531EBC through 00531EEE use the adjusted stack offsets. Calls 00531F39 and 004F3D85 both target 00514250. The parser copy loop calls 00514330 at 004F3D1D. SD3D6Parser vtable 005C4AE4 points to 004DF710 at +144 and 004DF720 at +148. The former reads the count at +100. The latter addresses records with stride 0x30 from +FC.

The call at 0047AFE5 enters 00478E06. The loop uses the two slots at 00478E5A and 00478E9A. It pushes the name at 005F5CB0 at 00478EB6 and calls 00573EC0 at 00478EBE. That helper uses strstr through IAT 005C08F4 at 00573EE1. The match is case-sensitive and may occur inside a longer label. The constructor call at 00478EE6 targets 004791A0, whose vtable assignment at 004791EF names SPlayerStart via 005C2928.

| Builder call | Destination | Values in setter order |
| --- | --- | --- |
| 00478F20 | SPlayerStart +04 | Parser +04, literal zero at 00478F11, parser +0C |
| 00478F3F | SPlayerStart +10 | Zero, parser +14 multiplied by the single at 005C2920, zero |

Both calls use 00408BF0. The factor equals 180 divided by pi rounded to float. The second vector is interpreted as angles. Each archive has one matching actor. For all three, the stored Y is nonzero, parser field +14 is zero and its neighbor +18 is nonzero. Substituting the neighboring value would change the result. The C++ `zone_corpus` test checks the zero angles in the three archived maps, while `core_synthetic` in `Native/tests/core_tests.cpp` checks a nonzero synthetic 90-degree angle.

Selection at 00472C81 calls 00478F8D. There is a rand fallback at 00478FEA through 005C07B0. Calls at 0047902D and 00479043 return destinations at +28 and +4C through 00408E10 and 004168E0. Calls 00479034 and 0047904A use 00408C60 to copy the two vectors.

The C++ `ZoneMap::playerStarts()` returns all matching initial vectors in actor order without consuming RNG. `Zone::terrainStart()` still returns the stored actor position in terrain order. The later floor query, collision response, camera offset and runtime reachability still need comparison.

## First start height selection

After selection at 00472C81 and the copy at 00479034, the position stored at +28 starts with literal zero Y. The caller fetches that position via 00472CAC to 00408E10 and calls 00405CD6 at 00472CB2. Inside 00405CD6, the call at 00405D9E to 00403C99 populates a local query. On the in-range path, 00403E27 invokes parser vtable slot +1E4 (`SD3D6Parser` vtable 005C4AE4 + 1E4 maps to 004E84A0), 00403E37 stores the returned flags at `query+80`, and 00403E5E through 00403E6D divide four doubles by parser field +A4. This trace does not establish which map layer or surface `004E84A0` places in each query slot.

At 00405DB4 the function calls `004050B8(position*, query*, 0, 1, 0)`. For this call shape only bits 0 and 1 of `query+80` govern Y assignment.

| Step | Call site | Target | Role |
| --- | --- | --- | --- |
| Primary flag test | 0040513E | 00403F4D | Tests bit 0 of `query+80` |
| Primary value read | 0040514F | 00403EEF | Reads double at `query+00` |
| Primary Y write | 0040515E | 00403140 | Writes binary32 at `position+4` (store at 00403154) |
| Fallback flag test | 0040516E | 00403F6B | Tests bit 1 of `query+80` when bit 0 is clear |
| Fallback value read | 0040517F | 00403EC0 | Reads double at `query+08` |
| Fallback Y write | 0040518E | 00403140 | Writes binary32 at `position+4` (store at 00403154) |

If neither bit 0 nor bit 1 is set, the position stays unchanged. The C++ helper `pp::applyStartHeight(Point&, const StartHeightQuery&)` in `Native/core/zone.{hpp,cpp}` implements only this isolated selection rule, returning `true` when Y was assigned and preserving X, Z and the unset case. Production code does not feed guesses from `ZoneMap::surfaces()` into `applyStartHeight`, and no full query construction or physics behavior is claimed.

Regression coverage splits into standalone C++ tests and an offline x86 comparison against the pinned 1.0.0.1 image. `start_height_synthetic` (`Native/tests/start_height_tests.cpp`) checks 256 synthetic combinations (16 low masks, 2 high flag settings, 2 initial Y values and 4 distinct unequal double pairs covering signed zero, negatives and half-ULP ties to even). When `PREY_ORACLE_IMAGE` is configured, `start_height_vectors` writes the synthetic little-endian `PPS1` fixture in the CTest working directory and `start_height_compare` runs `Tools/native/check_start_height.py` with `python -B`. The comparator maps only the five isolated code spans (`004050B8..00405198` stopping before the external `__chkesp` call at `00405198`, `00403140..0040315D`, `004031A0..004031B8`, `00403EC0..00403F1E` and `00403F4D..00403F8F`) with no imports or patches, validates exact XYZ bytes and guard bytes, and counts actual 4-byte writes at `position+4` via a Unicorn memory write hook. On 2026-12-16 `start_height_synthetic`, `start_height_vectors` and `start_height_compare` passed on Release x64 and Win32 in runs 24 and 26 (22/22 suites) and re-passed in runs 29 and 31 (24/24 suites, recorded in [PARITY.md](PARITY.md)). Both architectures produced identical `PPS1` fixtures with SHA-256 `F4C7C63B54A81E254DB7B4BA2234AE0FAEC14AC8BF66F22471D8EEABDD749D92` and matched 256/256 bit-exact XYZ results and write counts. Query layer generation at `004E84A0` remains unknown, and no grounded or camera height is claimed.

## Section grammar

Below, offsets and byte counts are decimal. The section dispatch addresses are preferred x86 VAs at base 00400000. All multibyte fields are little endian. A string is u16 byte count followed by bytes. Each metadata pair stores both u16 lengths before the two strings. The header has signature and version at 0, u32 grid dimensions at 6 and 10, binary32 step at 14, three origin floats at 18, 14 opaque bytes at 30 and a u32 metadata count at 44.

Each block starts with u8 type, zero u8 and a u32 declared length. The relation between that length and the bytes consumed is type-specific.

| Type | Loader VA | Observed payload and length rule |
| ---: | --- | --- |
| 5 | 00531C14 | u32 count, then a name and 53 bytes per actor. The count itself is excluded from the declared length. Each map has 28 records, beginning with PlayerStart. Six finite floats follow each name. The first three hold the position. The reader skips 29 bytes after the six fields. |
| 7 | 00531F64 | u32 count. Per record, four bytes, string, 40 bytes. Actual payload exceeds the declaration by 11 × count. There are 17 entries per hunt and none in the gallery. |
| 10 | 005322CF | u32 count. Each record holds a string, u16 metadata count, metadata pairs, eight bytes, u16 point count and eight bytes per point. Each hunt has 51 entries and 1,157 points. The gallery has none. |
| 12 | 00532678 | Two placement tables. Each starts with a u32 count followed by strings. |
| 13 | 005327A8 | u32 count. Each 97-byte prefix has u16 request count at +0, ten choice IDs at +17 and u16 point count at +95. Eight bytes per point follow. Choices are bounded by the combined type 12 tables. There are 41 definitions and 1,873 points per hunt, 18 and 703 in the gallery. |
| 15 | 00532C56 | u16 texture count and strings. The declared length exceeds the payload by two. The hunts have 13 names each and the gallery has 14. |
| 16 | 00532CF7 | u32 vertex count, six binary32 values per vertex. The last three have no assigned semantics yet. |
| 18 | 0053310B | u32 cell count, then X outer and Z inner. Each list has a u16 count and u32 face IDs. In memory the list index is Z × width + X. |
| 20 | 00533220 | u8 record count, then per record a 19-byte prefix (u8, u16, three 4-byte fields, three u8, u8 string count), u16-length-prefixed byte strings with no stored terminator, and a 19-byte tail (three 4-byte fields, three u8, one 4-byte field). Observed length is 573 bytes in all three maps. |
| 21 | 005335D3 | u8 record count, then per record a 4-byte field, a u16-length-prefixed byte string with no stored terminator, and three 4-byte tail fields. Observed length is 98 bytes in the first hunt and one byte (zero count) in the other two maps. |
| 22 | 005337CD | Declares zero, consumes a zero u32 count. |
| 23 | 00533AE3 | u32 face count, then 28 fixed bytes per triangle and 29 per layer. Declared length exceeds the payload by exactly two bytes per layer. |

For type 23, each triangle has an unassigned leading byte, a u8 face code, a u32 corner count of three, three 7-byte corner entries (u32 vertex ID and three file-order color bytes), then a u8 layer count. Each 29-byte layer holds a u16 texture ID followed by three 9-byte corner mappings (two IEEE-754 binary32 UV floats and a u8 alpha byte). The declared-length excess is 211,314 bytes per hunt and 15,578 bytes in the gallery. Using the recorded length directly would mark all three files as truncated. The final one-byte trailer falls outside this calculation.

## Sections 20 and 21 structure

Loader spans `00533220..005335D3` (type 20) and `005335D3..005337CD` (type 21) establish the record counts, byte widths, string layouts and in-memory container targets. Both handlers copy 32-bit fields through integer registers without floating-point instructions, so the C++ reader stores them as raw `uint32_t` with recorded file offsets rather than assuming float or integer roles.

### Type 20 (`00533220..005335D3`)

At entry (`00533220..00533229`), the handler resets the array at `this + 0x40120` via `00535CD0`. It then reads a single `u8` record count (`00533249`, masked with `0xFF` at `0053325D`) and exits immediately when zero (`00533262`). Before the loop, `00533268` zeroes in-memory struct offset `+0x10`, which is not read from the file. Each iteration reads a 19-byte fixed prefix, a `u8`-counted array of `u16`-prefixed strings and a 19-byte fixed tail (minimum 38 bytes per record), then grows `[ebx + 0x40120]` via `00535CD0` (`005335A1`) and copies 48 (`0x30`) bytes (`005335BC..005335C2`).

| File displacement | Width | Loader struct offset | Loader evidence (VA) |
| --- | --- | --- | --- |
| prefix +0 | u8 | +00 | `0053328F..00533295` |
| prefix +1 | u16 | +02 | `005332B6..005332BF` |
| prefix +3, +7, +11 | 3 × 4 bytes | +04, +08, +0C | `005332E1..0053333B` |
| (not in file) | 4 bytes | +10 | zeroed once at `00533268` |
| prefix +15, +16, +17 | 3 × u8 | +14, +15, +16 | `0053335A..005333AA` |
| prefix +18 | u8 string count `M` | +17 | `005333C9..005333DD` |
| prefix +19 | `M` strings (`u16` len + bytes) | +18 (`char**`) | allocates `M*4` at `005333F2`; per string reads `u16` at `0053342C`, allocates `len+1` at `0053343F`, reads bytes via `00533459`, writes NUL at `00533469` |
| tail +0, +4, +8 | 3 × 4 bytes | +1C, +20, +24 | `00533494..005334EE` |
| tail +12, +13, +14 | 3 × u8 | +28, +29, +2A | `0053350D..0053355D` |
| tail +15 | 4 bytes | +2C | `0053357E..00533594` (stored after `push -1` at `00533587`) |

In the file, section 20 strings are `u16`-length-prefixed byte strings with no terminator stored on disk. Separately, the original loader allocates `len + 1` bytes and appends a NUL byte at `buf[len]` (`00533469`) for C-style handling, so our `ZoneMap` reader rejects embedded NUL bytes inside section 20 strings and limits every read to the declared section length. Determining whether the seven 4-byte fields are binary32 floats or integers and assigning semantic roles requires callers reading `[ebx + 0x40120]` and helper `00535CD0`.

### Type 21 (`005335D3..005337CD`)

At entry (`005335D3..005335DE`), the handler resets the array at `this + 0x40134` via `00535E40`. It reads a single `u8` record count (`005335FE`, masked with `0xFF` at `00533612`) and exits when zero (`00533617`), consuming exactly one byte (matching the 1-byte declared span in `cretaceous24.zon` and `trophy_gallery.ZON`). Each iteration constructs a local string (`00533628` -> `005735A0`), reads a 4-byte prefix, a `u16`-prefixed string (minimum 18 bytes per record) and three 4-byte tail fields, zero-initializes outgoing struct fields `+0x14` and `+0x18` (`0053374B`, `00533756`), passes the 28-byte (`0x1C`) record by value to `00535300` (`005337A0`) and destroys the local string (`005337B4` -> `005737F0`).

| File displacement | Width | Loader struct offset | Loader evidence (VA) |
| --- | --- | --- | --- |
| prefix +0 | 4 bytes | +00 | `0053364F..00533657`, copied at `00533725..00533765` |
| prefix +4 | `u16` len + bytes | +04 | `00533678..005336B1` (reads into `[esp+0x2EC]` via `00533695`, NUL-terminates at `005336A1`, assigns via `const char*` setter `005741D0`, copy-constructs via `005735B0` at `00533767`) |
| tail +0, +4, +8 | 3 × 4 bytes | +08, +0C, +10 | `005336D0..00533787` |
| (not in file) | 2 × 4 bytes | +14, +18 | zeroed at `0053374B..0053379D` |

In the file, each section 21 string is a `u16`-length-prefixed byte string with no terminator stored on disk. Separately, the original loader NUL-terminates its stack copy at `005336A1..005336B1` and passes `const char*` to `005741D0`, so our `ZoneMap` reader rejects embedded NUL bytes inside section 21 strings and bounds every read to the declared section length without using a fixed stack buffer. The exact capacity of the original stack buffer at `[esp + 0x2EC]` is not established by this span alone. Assigning float-versus-integer types and roles to the four 4-byte fields requires consumer sites reading `[ebx + 0x40134]` and helpers `00535E40` and `00535300`.

On 2026-12-16 in commit `43f331d`, `zone_extra_synthetic` and `zone_extra_corpus` passed on Release x64 and Win32 in runs 46 and 48 (31/31 suites, recorded in [PARITY.md](PARITY.md)) and re-passed through runs 56 and 58 (35/35 suites). `zone_extra_synthetic` verified 4 valid layouts and 21 rejections, and `zone_extra_corpus` verified exact section consumption on all three maps. Section 20 measured 573 bytes with 8 records and 8 strings totaling 252 text bytes in each map. Section 21 measured 98 bytes with 2 records and 61 text bytes in `cretaceous13.zon`, while `cretaceous24.zon` and `trophy_gallery.ZON` had only the 1-byte count at zero. Scalar semantics and field types remain unconfirmed.

## Section 23 corner and layer attributes

Type 23 loads at `00533AE3`. The prior mode 2 conversion study in [HUNT_CONVERSION.md](../graphics/HUNT_CONVERSION.md) and `layer_records` in [hunt_conversion.py](../../staged/graphics/hunt_conversion.py) establish the per-corner color and per-layer UV/alpha layout. At `00538730..00538854` the converter copies face code, UV coordinates and packed corner colors, and at `0053769E..005379E7` it builds a 56-byte layer record matching corners on all six source vertex floats, both UV floats and all four color bytes, so attribute seams can separate corners sharing a vertex position.

| Record part | Offset (decimal) | Width | Field |
| --- | --- | --- | --- |
| Face header | +0 | u8 | Unassigned leading byte |
| Face header | +1 | u8 | Face code |
| Face header | +2 | u32 | Corner count (must be 3) |
| Face corner `j` (`0..2`) | `+6 + 7*j` | u32 | Vertex ID (`< vertices.size()`) |
| Face corner `j` (`0..2`) | `+10 + 7*j` | 3 × u8 | Per-corner color bytes in file order |
| Face header | +27 | u8 | Layer count `L` |
| Layer `k` (`0..L-1`) | `+28 + 29*k` | u16 | Texture ID (`< textures.size()`) |
| Layer `k`, corner `j` (`0..2`) | `+30 + 29*k + 9*j` | 2 × binary32 + u8 | Finite `u`, finite `v`, and `u8` alpha |

`ZoneMap` retains per-corner file-order color bytes in `Triangle::colors`, preserves `Triangle::layers` (texture IDs) and original triangle index order, stores per-layer `(u, v, alpha)` triples in the flat `ZoneMap::layerAttributes` array indexed by `Triangle::firstLayer`, checks extents and index bounds before decoding, rejects non-finite UVs, and preserves signed/out-of-unit UVs, alpha gradations, attribute seams and zero-layer triangles. `ZoneMap::layerCorner(faceIndex, layerIndex, cornerIndex)` validates all indices and yields a typed `ZoneMap::LayerCorner` with file attributes independently of any rendering API. The reader makes no inference about RGB versus BGR channel ordering, blend or transparency state, texture routing or the leading byte at face `+0`.

On 2026-12-16 in commit `41d85f5`, `zone_corners_synthetic` and `zone_corners_corpus` passed on Release x64 and Win32 in runs 50 and 52 (33/33 suites, recorded in [PARITY.md](PARITY.md)) and re-passed through runs 56 and 58 (35/35 suites). An independent raw offset walk verified 657,309 layer corners in each suite with no RGB channel order, blend, geometry visibility or renderer parity claim.

| Map | Faces | Zero-layer faces | Layers | Corners | Alpha < 255 | Mid alpha | UV outside 0..1 | Negative UV | Color seam verts | Attr seam verts |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Each hunt (`cretaceous13.zon`, `cretaceous24.zon`) | 43,806 | 0 | 105,657 | 316,971 | 185,553 | 129,274 | 316,389 | 314,825 | 2 | 14,778 |
| `trophy_gallery.ZON` | 7,789 | 0 | 7,789 | 23,367 | 0 | 0 | 10,601 | 8,617 | 195 | 3,298 |

## Remaining work

[The C++ reader](../../Native/core/zone.cpp) retains section and record offsets, reads the common counts, decodes sections 20 and 21 into `ZoneMap::records20` and `ZoneMap::records21` with strict section-length bounds, decodes section 23 corner RGB bytes and per-layer UV/alpha attributes with checked access via `ZoneMap::layerCorner`, checks indices and exposes all surface crossings. On 2026-12-15 `zone_corpus` passed across all 3 maps in the 14/14 Release Win32 and x64 CTest runs using manifest-verified private files, and on 2026-12-16 `zone_extra_synthetic`, `zone_extra_corpus`, `zone_corners_synthetic` and `zone_corners_corpus` passed on Release x64 and Win32 from runs 46/48 and 50/52 onward through runs 56 and 58 (35/35 suites, recorded in [PARITY.md](PARITY.md)). These are reader results only, and neither the static check nor CTest launched a viewer or checked visual output, ground height or collision. The type 5 tails, type 7 and 10 semantics, placement selection, vertex extras, type 20 and 21 scalar/dword field roles, type 23 leading face byte, rendering channel order, transparency state and texture routing remain unassigned. See [the placement notes](../../staged/graphics/hunt_placements.py) for earlier type 12 and 13 analysis.

For static reproduction, use `Tools/native/Test-NativeZones.ps1 -Archive <private Lab ZIP> -Manifest <matching JSON> -ScratchImage <pinned .bin>`. Under the host guard (`NOT_GAMING`, idle at least 5 minutes, `ACQUIRED`, hidden `BelowNormal` priority, `-j 8`, `RELEASED` in `finally`), configure `PREY_ZONE_ROOT` with a directory of the three private, hash-checked zone copies for `zone_corpus`, `zone_extra_corpus` and `zone_corners_corpus` while keeping `installed_assets` excluded. To verify the isolated start-height selection, build `PreyStartHeightTests` and run `ctest --test-dir <build> -C Release -R "^start_height_" --output-on-failure` (configuring `-DPREY_ORACLE_IMAGE=<pinned .bin>` to enable `start_height_vectors` and `start_height_compare`).
