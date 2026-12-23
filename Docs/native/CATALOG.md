# Dino.cat | structural read of the 1.0.0.1 Lab archive

[Test-NativeCatalog.ps1](../../Tools/native/Test-NativeCatalog.ps1) checked the archived catalogue against its manifest SHA-256, then parsed all 83,523 bytes in order. The root list has 643 distinct item IDs. The stream declares 5 classes, constructs 1,018 objects and contains 213 catalogue dependencies. Every dependency resolves to a root. Three items are first constructed inside another item before the root list refers back to them.

## Addressing and serialization

Offsets here are decimal file positions, not executable addresses. Integers are little endian. A short string is a one-byte length and that many single-byte characters. All observed characters were printable ASCII. A list is a u16 count and that many elements. In the header, four uninterpreted bytes precede a u32 value of 2, a zero byte, three short strings and a zero u16. The root count at 80 precedes the first class declaration at 82.

Object lists share one index starting at 1. A u16 tag of 65535 declares a class with a u16 schema, u16 name length and name. The class occupies one index, and the new instance takes the next. A tag with the high bit set reuses the lower 15 bits as a class ID and allocates a new object. A positive tag with the high bit clear refers to an earlier instance and consumes no body. The reader checks the supplied class at each occurrence. This short-tag rule suffices for this stream.

| Class | First tag offset | Class ID | Schema | Instances | Per-instance content |
| --- | ---: | ---: | ---: | ---: | --- |
| SCatalogItem | 82 | 1 | 3 | 643 | Common part, variant, dependencies |
| STextureData | 170 | 3 | 1 | 185 | Short string, 16 opaque bytes |
| SFileFinder | 318 | 6 | 1 | 132 | Two short strings, 12 opaque bytes |
| SModelFrame | 4,038 | 58 | 1 | 56 | Two short strings, 22 opaque bytes |
| SFrame | 66,505 | 812 | 3 | 2 | Four opaque bytes, short string, 51 opaque bytes |

## Item variants

Each item begins with zero u32, kind u32, three short strings and 14 zero bytes. Kinds 3, 19, 20, 22 and 24 have an additional u32 value of 1. Each variant below is followed by a list of SCatalogItem dependencies, even when empty. Opaque lengths are measurements of this corpus. They can include empty variable fields.

| Kind | Count | Body after common part | Dependencies |
| ---: | ---: | --- | --- |
| 1 | 140 | 2 bytes | None |
| 2 | 124 | 2 bytes | None |
| 3 | 2 | Short string, 32 bytes, SFrame list | 1 to kind 1 |
| 17 | 11 | Short string, 6 bytes | 11 to kind 1 |
| 19 | 56 | Short string, 19 bytes, SModelFrame list | 56 to kind 22 |
| 20 | 148 | 44 bytes, 2 binary32 values, short-string list, 2 bytes | 145 to kind 2 |
| 22 | 9 | 4 bytes, SFileFinder list, 2 bytes | None |
| 24 | 153 | STextureData list, u32 flag, 6 + 16 × flag bytes | None |

Kind 24 has 145 single-texture and eight five-texture lists. Its suffix flag is zero in 86 cases and one in 67. Kind 20 has 145 one-string lists and three empty lists. All 145 dependency strings contain the first two names of their referenced kind 2 item when compared without case. No path from the stream was opened.

## Meaning still open

121 kind 2 second strings match 117 distinct WAV stems. 132 kind 20 second strings match 106 distinct stems. The final float pair of kind 20 takes ten distinct values across all entries. The most frequent pair is 5 and 200, seen 97 times. These may be sound attenuation parameters. The consuming routine and units remain unverified. No assumption is made about the other opaque bytes, the semantics of the 14 zero bytes, full MFC compatibility or write support.

## Verification

Run `Tools/native/Test-NativeCatalog.ps1 -Archive <Lab ZIP> -Manifest <matching JSON>` for the independent sequential check. It reads only the catalogue entry and the WAV directory names. The [C++ reader](../../Native/core/catalog.cpp) preserves opaque ranges as input offsets and lengths. Its synthetic test covers inline construction, later references, wrong object types, forward references, truncation and surplus bytes. Configure `PREY_CATALOG` with a hash-checked private copy for the optional `catalog_corpus` CTest. On 2026-12-15 `catalog_corpus` passed in the 14/14 Release Win32 and x64 CTest runs using the manifest-verified private copy, recorded in [PARITY.md](PARITY.md). These are structural reader results only.
