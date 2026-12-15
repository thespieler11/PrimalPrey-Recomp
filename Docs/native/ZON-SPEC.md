# SMAP 02 02 | sequential zone reader

## What the archive check established

[Test-NativeZones.ps1](../../Tools/native/Test-NativeZones.ps1) verified each archived zone against the Lab manifest, checked the loader dispatch entries in the pinned 1.0.0.1 image and walked the sections from header to trailer without fixed map offsets. Each file ended exactly one byte after its final face record. The trailer value was 2 in each case. Types 20 and 21 are still opaque inside their measured spans.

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

Both calls use 00408BF0. The factor equals 180 divided by pi rounded to float. The second vector is interpreted as angles. Each archive has one matching actor. For all three, the stored Y is nonzero, parser field +14 is zero and its neighbor +18 is nonzero. Substituting the neighboring value would change the result. A nonzero synthetic angle checks the distinction in the queued C++ tests.

Selection at 00472C81 calls 00478F8D. There is a rand fallback at 00478FEA through 005C07B0. Calls at 0047902D and 00479043 return destinations at +28 and +4C through 00408E10 and 004168E0. Calls 00479034 and 0047904A use 00408C60 to copy the two vectors.

The C++ `ZoneMap::playerStarts()` returns all matching initial vectors in actor order without consuming RNG. `Zone::terrainStart()` still returns the stored actor position in terrain order. The later floor query, collision response, camera offset and runtime reachability still need comparison.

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
| 20 | 00533220 | Opaque 573-byte payload in all three maps. |
| 21 | 005335D3 | Opaque 98-byte payload in the first hunt and one byte in the other two maps. |
| 22 | 005337CD | Declares zero, consumes a zero u32 count. |
| 23 | 00533AE3 | u32 face count, then 28 fixed bytes per triangle and 29 per layer. Declared length exceeds the payload by exactly two bytes per layer. |

For type 23, each triangle has two leading bytes, u32 corner count of three, three pairs of u32 vertex ID and three opaque bytes, then a u8 layer count. A layer is u16 texture ID and 27 opaque bytes. The excess is 211,314 bytes per hunt and 15,578 bytes in the gallery. Using the recorded length directly would mark all three files as truncated. The final one-byte trailer falls outside this calculation.

## Remaining work

[The C++ reader](../../Native/core/zone.cpp) retains section and record offsets, reads the common counts, checks indices and exposes all surface crossings. Its tests are pending. The static check did not launch a viewer or reproduce rendering. The type 5 tails, type 7 and 10 semantics, placement selection, vertex extras, types 20 and 21, face color and layer data remain partly or wholly opaque. See [the placement notes](../../staged/graphics/hunt_placements.py) for earlier type 12 and 13 analysis.

For static reproduction, use `Tools/native/Test-NativeZones.ps1 -Archive <private Lab ZIP> -Manifest <matching JSON> -ScratchImage <pinned .bin>`. On a cleared host, configure `PREY_ZONE_ROOT` with a directory of the three private, hash-checked zone copies for the `zone_corpus` CTest.
