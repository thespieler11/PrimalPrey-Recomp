# Audio inventory | archived 1.0.0.1 corpus

[Test-NativeCorpus.ps1](../../Tools/native/Test-NativeCorpus.ps1) verified 118 WAV entry hashes against the Lab manifest and checked each RIFF boundary, word-aligned chunk walk, format length and data block alignment. Every file is mono. Format tags follow Windows SDK 10.0.26100.0 shared/mmreg.h. The sample totals below use the fact count for compressed sound and the block count for PCM.

| Format | Hz | Bits | Files | Data bytes | Sample frames |
| --- | ---: | ---: | ---: | ---: | ---: |
| Microsoft ADPCM, tag 2 | 22,050 | 4 | 106 | 4,268,032 | 8,388,020 |
| PCM, tag 1 | 22,050 | 16 | 9 | 614,826 | 307,413 |
| PCM, tag 1 | 44,100 | 16 | 3 | 9,979,710 | 4,989,855 |

## Container boundaries

- All PCM format chunks are 16 bytes with two-byte blocks. All ADPCM format chunks are 50 bytes with 32 extension bytes, 512-byte blocks, 1,012 samples per block and seven coefficient pairs.
- For all 106 compressed entries, block capacity exceeds the fact count by 5 to 1,002 frames. Using block capacity as playback length would add 48,012 frames across the corpus. A decoder should trim the final block to fact and read the coefficient table from the file.
- 97 files have LIST/INFO metadata. Three have a 24-byte acid chunk. No top-level cue, smpl or other chunk types appeared beyond fmt, data, fact, LIST and acid. Loop semantics of the acid metadata are unknown. All RIFF walks end at the stated file length.

## Reader and independent checks

The nested LIST walk counted 291 INFO fields. All 194 odd-sized fields include a pad byte inside their LIST. No field borrows the parent pad. All compressed files declare 11,155 bytes per second. These measurements come from the independent archive check.

The [C++ reader](../../Native/core/wave.hpp) consumes a single RIFF record from the current cursor. The caller retains the input bytes. Sample counts use 64-bit arithmetic. A compressed last block contributes `samplesPerBlock - excessFrames`. Empty data, partial blocks, duplicate known chunks, missing in-list padding and impossible fact lengths are rejected. Data, INFO entries and optional metadata remain spans. The reader does not decompress samples or open an audio device.

The [synthetic tests](../../Native/tests/wave_tests.cpp) cover back-to-back records, every truncated prefix of a PCM record, invalid chunk lengths, mixed padding, optional metadata and final-block trimming. Setting `PREY_WAVE_ROOT` adds the private `wave_corpus` test. Both `wave_synthetic` and `wave_corpus` passed in the 14/14 Release Win32 and x64 CTest runs on 2026-12-15 using manifest-verified private files, recorded in [PARITY.md](PARITY.md). These are container reader results only.

## Sound references

The archive has 118 distinct WAV basenames. Dinosaurs.sss uses 28 FootSound and 20 SplashSound slots. Case-insensitive basename matching resolves 44 assignments to 10 distinct names. The remaining four at lines 675 through 678 contain the same token, none. Treating that token as silence is provisional.

One nonempty LoopSound in weather.sss matches a WAV basename after its colon, and the other is empty. Both LoopMinVolume entries are bare integers. A direct basename match on the final component of the 22 numbered Sound entries fails in all 22 cases. A catalogue lookup or another transformation may be needed. No missing asset is established by that failure.

[The vtable inventory](VTABLES.md) links SDXSound to 005C7B24 and SSoundEmitter to 005C7C68. These are starting points for tracing volume, distance, rolloff and position units. None of those 3D parameters or audible playback has been verified. The current inventory reads metadata only.

## Offline reference join

The in-memory index in [sound_refs.hpp](../../Native/core/sound_refs.hpp) and [sound_refs.cpp](../../Native/core/sound_refs.cpp) joins parsed SSS sound fields to known WAV basenames and sound catalogue records without touching audio hardware, waveform decoding or recorded paths.

- Scope covers numbered Sound, FootSound and SplashSound keys plus unnumbered LoopSound fields, keeping each source line, object name and key.
- Normalization folds ASCII letters to lower case and strips a single terminal `.wav` suffix consistently. No fuzzy filename matching is used, and no recorded path string is ever opened.
- Empty strings and explicit `none` tokens stay distinct from unresolved references. Multiple colliding WAV basenames or multiple matching catalogue records remain ambiguous instead of guessing a winner.
- Catalogue evidence covers kind 2 and kind 20 records with exact matches against first strings, second strings, their colon pair and kind 20 to kind 2 dependencies. Broad lookups using only a category prefix are excluded. Kind 20 float pairs are kept as raw catalogue values without interpreting units.
- The [reference tests](../../Native/tests/sound_refs_tests.cpp) add `sound_refs_synthetic` and an optional `sound_refs_corpus` CTest when `PREY_WAVE_ROOT`, `PREY_CATALOG` and `PREY_SSS_ROOT` are all supplied. Validation results are not recorded here until the corpus run completes.

Known unknowns remain open. Runtime handling of `none` as silence is still provisional, precedence between kind 20 and kind 2 catalogue records when identifiers overlap is unverified, numbered Sound event resolution in the executable is not yet traced, and kind 20 float units, playback and 3D sound behavior are not implemented or claimed.
