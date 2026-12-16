# Offline material resolution

`Native/core/materials.hpp` and `Native/core/materials.cpp` add a portable C++17 in-memory material index and binding helper inside `PreyCore` (committed in `ce3b5e5`). The resolver performs no filesystem I/O, follows no recorded paths, creates no asset files, and includes no graphics or Windows headers. Both `materials_synthetic` and `materials_corpus` passed on Release x64 and Win32 in runs 76 and 78 and re-passed in runs 80 and 82 (full suites exited 8 only from unrelated uncommitted draft tests recorded in [STATUS.md](STATUS.md) and [PARITY.md](PARITY.md)).

## Index model and normalization

`pp::MaterialIndex` maps caller-provided texture labels to caller-provided unique opaque `std::uint32_t` IDs. Ordinals are never treated as game identifiers.

- `add` validates each supplied texture label before indexing it. Labels must be relative, non-empty, distinct from `none`, free of embedded NUL bytes, free of ASCII control bytes, free of traversal segments (`.` and `..`), free of scheme prefixes, and free of leading or trailing separators. Duplicate opaque IDs are rejected. Duplicate labels with distinct IDs are retained so ambiguity is reported instead of hidden.
- `resolve` normalizes ASCII uppercase letters to lowercase, converts backslashes to forward slashes, and collapses repeated internal slashes.
- An explicit `file;` prefix (matched ASCII case-insensitively) is stripped before path normalization. Other semicolon schemes, colon schemes, URI schemes, and nested schemes are recorded under `UnsupportedScheme` with the lowercased scheme name preserved.
- Empty strings, space-only strings, and `none` (with or without `file;`) return `EmptyOrNone`. Embedded NUL bytes return `EmbeddedNul`. Any `.` or `..` path segment returns `TraversalSegment`. Trailing separators, control characters, drive-relative paths without a separator, and colons outside a leading drive root return `InvalidPath`.
- Recorded absolute or drive-rooted metadata references are normalized purely as in-memory strings and never passed to any filesystem API. They cannot exact-match relative catalog labels and only resolve through `UniqueBasename` when the basename is unique.

## Confidence classes and ambiguity

Resolution uses three distinct confidence classes in `pp::MaterialMatchConfidence` without fuzzy matching, extension rewriting, or arbitrary fallback.

| Confidence class | Condition |
| --- | --- |
| `ExactLabel` | Exactly one catalog entry matches the full normalized reference key |
| `UniqueBasename` | No exact match exists, `allowUniqueBasename` is enabled, and exactly one catalog entry shares the normalized basename |
| `UnqualifiedStxExtension` | No exact or basename match exists, `allowUnqualifiedStxExtension` is enabled, the reference is unqualified without `.stx`, and appending `.stx` identifies a unique catalog entry |

Multiple catalog entries sharing the same exact normalized label return `AmbiguousExactLabel` with sorted candidate IDs. Multiple entries sharing a basename return `AmbiguousBasename` with sorted candidate IDs. Duplicates are never resolved silently even if underlying asset bytes might match.

## Model and zone helpers

`pp::resolveModelMaterials` reads `Model::textures` and `pp::resolveZoneMaterials` reads `ZoneMap::textures`. Both delegate to `MaterialIndex::resolveAll` and return `pp::MaterialResolutionReport`, which contains per-index `entries`, aligned `bindings` (`std::vector<std::optional<pp::MaterialBinding>>`), and aggregate `counts`.

- `bindings.size()` always equals the source texture table length so indices align directly with `ModelSceneOptions::materialBindings` and `ZoneSceneOptions::textureBindings`.
- A `pp::MaterialBinding` is emitted only when the reference resolves AND the caller supplied a validated `pp::DrawState` via `perMaterialStates` or `defaultState`.
- If no `pp::DrawState` is selected for a resolved material, `bindings[i]` remains `std::nullopt` and the entry records `missingDrawState` rather than inventing a default state.
- Shaders, group visibility, skin choice, missing-material policy, and GPU uploads remain with the caller.

## Test targets

`Native/CMakeLists.txt` appends an isolated block at the end of the file adding `core/materials.cpp` to `PreyCore` and building `PreyMaterialTests`.

- `materials_synthetic` runs with in-memory string lists and never builds SSMO or ZoneMap byte buffers. It checks path normalization, explicit `file;` stripping, all three confidence classes, exact scoped disambiguation, ambiguous basenames across folders, duplicated exact labels, invalid names, unsupported schemes, material index alignment, and missing caller states.
- `materials_corpus` is registered only when `PREY_MODEL_ROOT`, `PREY_ZONE_ROOT`, and `PREY_TEXTURE_ROOT` are all set. It enumerates regular non-symlink files directly under the three flat private directories, strips only the `dddd-` prefix from the 307 STEX copies (303 distinct case-insensitive basenames) into distinct opaque IDs, resolves all 113 SSM models and 3 ZON maps, checks binding index alignment and absence of aliased resolution for ambiguous basenames, and prints numeric aggregates only.

## Measured corpus evidence

Release x64 and Win32 runs 76 through 82 measured identical direct-label totals across the 307 staged `.stx` labels, 113 SSM models and 3 ZON maps with no silent fallback.

- The staged STEX index contained 307 labels across 303 distinct names, with 4 duplicate pairs (8 entries).
- Across 113 models and 237 texture references, 235 resolved as exact unique matches, 1 was ambiguous and 1 was not found across 2 models, binding 426 of 428 group skin references.
- Across 3 zone files, 0 of 40 texture references matched directly and 0 of 219,103 layers bound.
- Enabling optional `.stx` extension matching produced identical counts for both models and zones.
- These are direct-label counts only and establish no runtime resolution behavior or claim of missing game files.

## Open items

- How the original 1.0.0.1 engine resolves zone texture table entries (0/40 direct matches) as well as the 1 ambiguous and 1 unmatched model reference remains open pending engine traces.
- Per-material `DrawState` rules (addressing, filtering, alpha test, alpha blend, culling, and vertex color mode) remain unverified and caller-owned.
