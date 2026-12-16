# STEX v1 reader and CPU texture path

`Native/core/stex.hpp` and `Native/core/stex.cpp` implement a portable C++17 STEX v1 parser and in-memory CPU texture decoder in `PreyCore`. No pixels are written to disk, no assets are exported, and no graphics or Windows headers are included. The existing viewer `texture` function in `Native/assets.cpp` remains unchanged for independent comparison. Builds and test runs are pending gated validation.

## Parsed layout

The parser accepts little-endian STEX version 1 buffers starting at byte offset 0 and validates header bounds (`1` to `4096` for width and height, `1` to `16` for mip levels).

| Offset or section | Size | Verified role |
| --- | --- | --- |
| 0 | 4 bytes | First signature `STEX` |
| 4 | 4 bytes | Version integer, must equal `1` |
| 8 | 8 bytes | Opaque header prefix, preserved as an offset span |
| 16 | 4 bytes | Base texture width |
| 20 | 4 bytes | Base texture height |
| 24 | 4 bytes | Declared mip level count |
| 28 | 4 bytes | Opaque header field, preserved as an offset span |
| 32 | 4 bytes | Header tag pair count |
| 36 | 4 bytes | Region record count |
| 40 | 4 bytes | Second signature `STEX` |
| Header tags | Variable | Key and value short strings with 16-bit byte lengths |
| Regions | Variable | 2 opaque bytes, point count, tag count, `8 * pointCount` opaque bytes, and key-value string pairs |
| Format string | Variable | Short string matching `888`, `8888`, `555`, or `5551` |
| Descriptor dimensions | 8 bytes | Width and height, must match base header dimensions |
| Descriptor payload | 1104 bytes | Opaque descriptor bytes, preserved as an offset span |
| Descriptor tags | Variable | 16-bit count followed by key-value string pairs |
| Mip table | `36 * levels` bytes | Per-level width, height, row stride, 16 opaque bytes, color offset, and alpha offset |

Opaque fields outside the verified fields are preserved as `StexByteSpan` values (`offset` and `size`) inside `StexOpaqueLayout`, `StexRegion`, and `StexMipEntry` rather than interpreted.

## Non-destructive decoding and alpha semantics

`StexTexture` decodes a chosen mip level in memory via `decodeLevel` into `StexImage` with tightly packed straight RGBA8 bytes (`rgbaRowPitch` equals `width * 4`) and no upscaling.

- Formats `888` and `8888` read 3-byte BGR pixels per row using the level's `rowStride`.
- Formats `555` and `5551` read little-endian 16-bit words (`R` in bits 10 to 14, `G` in bits 5 to 9, `B` in bits 0 to 4). Each 5-bit channel expands with `(c5 * 255) / 31` to match the existing viewer base decode, while the exact 16-bit words are retained in `packedColor` along with a count of pixels carrying bit 15 (`packedTopBitCount`).
- Base RGB values are never cleared when alpha is zero or below a threshold.
- Formats `888` and `555` use `StexAlphaSemantics` value `Opaque`, set output alpha to `255`, and leave `alphaMask` empty.
- Formats `8888` and `5551` preserve the separate 1-byte-per-pixel mask plane verbatim (`0` through `255`) in both `rgba` and `alphaMask`, with distinct `MaskByte8888` and `MaskByte5551` semantics so non-binary alpha values are not collapsed.
- `toViewerSkin` applies the legacy viewer cutoff (`alpha < 128` for `8888`, `alpha < 1` for `5551`, zeroing transparent pixels) strictly as a separate comparison helper against `texture`.

## Mip validation and coverage accounting

During parsing, level 0 is strictly checked for header dimension equality, minimum row stride (`rowStride >= width * colorBytesPerPixel`), in-bounds color span at or after the mip table end, and non-overlapping in-bounds alpha span when the format carries an alpha plane.

Lower mip entries (`level >= 1`) are parsed without guessing whether lower payloads exist or how padding is laid out. Because `StexTexture` exposes public metadata and `rawBytes`, both `decodeLevel` and `summarizeCoverage` re-run the same checked validation logic at time of use before any buffer resize, subtraction, or indexing. Time-of-use validation checks version, header bounds (`1` to `4096` width/height, `1` to `16` mip levels, and `size_t` output-buffer overflow bounds for 32-bit x86), consistency across `formatString`, `format`, and `alphaSemantics`, `layout` spans against current `rawBytes.size()`, post-mip-table color and alpha spans, color/alpha non-overlap for `8888` and `5551` only (never inferring alpha from `alphaOffset` on `888` or `555`), and exact agreement between cached `StexMipEntry` flags/sizes and recomputed facts.

Validation limits cover structural header/layout consistency, span bounds, non-overlap, and cached-flag agreement. Opaque header, region, descriptor, and mip-entry bytes are preserved as spans without semantic validation, and pixel bytes inside valid post-table spans are decoded as raw color/mask values without checking image content.

`summarizeCoverage` partitions all bytes after the mip table into base coverage, additional valid lower-mip coverage, inter-span gaps, and trailing opaque remainder while counting zero-offset, color-only, invalid, and overlapping lower mip entries without inferring validity.

## Test targets

`Native/CMakeLists.txt` appends a self-contained STEX block at the end of the file that adds `core/stex.cpp` to `PreyCore` and builds `PreyStexTests` without the viewer.

- `stex_synthetic` is always registered when `BUILD_TESTING` is enabled. It uses synthetic in-memory fixtures with no game data to check `core/wave.hpp` header coexistence (`StexByteSpan` vs `ByteSpan`), pixel byte order, 5-bit packed endpoints, bit 15 preservation, independent alpha masks (`0`, `1`, `127`, `128`, `254`, `255`), opaque formats ignoring nonzero `alphaOffset`, multi-mip decoding with padded row strides, opaque offset preservation, coverage accounting, malformed input buffers, and rejection of mutated in-memory `StexTexture` metadata and storage.
- `stex_corpus` is registered only when the `PREY_TEXTURE_ROOT` cache variable is set (defaulting from the `PREY_TEXTURE_ROOT` environment variable when present, otherwise empty). It requires a flat, non-symlink private directory of 307 `.stx` files using flat private ordinal names (such as `0001-...stx`), checks exact base-level agreement between `toViewerSkin` and `texture`, and prints only aggregate counts and byte coverage totals with no filenames or asset data.

## Known unknowns

- The purpose of the 8-byte header prefix at offset 8, the 4-byte field at offset 28, the 2-byte region headers, the 8-byte region point records, the 1104-byte descriptor block, and the 16 opaque bytes inside each 36-byte mip entry is unverified.
- Actual lower-mip population, row stride alignment, alpha plane presence, inter-span padding, and trailing remainder bytes across the 307 private `.stx` files remain unmeasured until `stex_corpus` runs.
- Whether any real `555` or `5551` files set bit 15 in the 16-bit color word or store non-binary values in the `5551` mask plane remains unmeasured until `stex_corpus` runs.
- Exact 1.0.0.1 Direct3D 7 texture upload format, 5-bit channel bit replication, alpha test threshold, and blend state for `8888` and `5551` surfaces remain unverified and separate from the legacy viewer cutoff.
