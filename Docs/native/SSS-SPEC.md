# SSS text | archived 1.0.0.1 corpus

## Measured grammar

[Test-NativeCorpus.ps1](../../Tools/native/Test-NativeCorpus.ps1) checked all 14 SSS entries in the private Lab ZIP against their per-entry manifest hashes before parsing. The independent line reader consumed 125,494 bytes, all ASCII with CRLF endings. It found 83 object blocks, 1,851 set lines, 500 distinct case-insensitive keys and 43 quoted pairs of decimal integers separated by a colon. The test did not run the C++ reader.

| File | Objects | Assignments | Distinct keys in file |
| --- | ---: | ---: | ---: |
| Dinosaurs.sss | 12 | 697 | 272 |
| Equip.sss | 9 | 108 | 12 |
| Missions.sss | 34 | 405 | 82 |
| Projectiles.sss | 15 | 459 | 81 |
| weather.sss | 4 | 61 | 27 |
| alpha.sss | 1 | 15 | 15 |
| bark.sss | 1 | 16 | 16 |
| branches.sss | 1 | 15 | 15 |
| crosshair.sss | 1 | 21 | 21 |
| crosshair_add.sss | 1 | 11 | 11 |
| crosshair_multiply.sss | 1 | 11 | 11 |
| no_fog.sss | 1 | 1 | 1 |
| todite.sss | 1 | 15 | 15 |
| tsu.sss | 1 | 16 | 16 |

Both Object and object occur. Names can include a colon. Each declaration is followed by an opening brace, zero or more assignments and a closing brace. In this corpus braces occupy separate lines. Each assignment has a set keyword, a key that may include digits or hyphens, and one quoted or bare token. Commentary starts with two slashes outside a quoted token. Blanks, tabs and comments must survive reassembly.

## Exceptions the reader must preserve

| File and line | Observation | Native policy |
| --- | --- | --- |
| Dinosaurs.sss 929, 931 | Size repeats in one object | Keep both in order and report the second |
| Missions.sss 533, 565 | numneed repeats in one object | Keep both in order and report the second |
| Missions.sss 703 | need7 has an opening quote without a closing quote | Warn and resume at the next line, retain the original spelling |

The original interpreter's choice of duplicate value and recovery behavior remain unverified. No corpus file was corrected.

## Native representation

[The reader](../../Native/core/sss.cpp) keeps an ordered, read-only view of objects and fields with source lines and quoting flags. A second sequence preserves the lexical pieces for lossless reconstruction. Integer, decimal, boolean, two-integer pair and string are lexical types. In particular, 10 HerdSize and 33 timeofday entries share a colon shape. The reader keeps their two integers without assigning units. Strings with several colons retain their text. Backslashes have no special meaning in this initial grammar.

The initial key inventory covers 25 names, including numbered footstep, splash and event names. The other 475 names account for 1,692 assignments. They remain parsed and are reported with occurrence counts. Inventory membership establishes no gameplay semantics. Use the local report to enlarge the schema with evidence, without copying game values into Git.

## Reproduction and remaining checks

From the lane root, run `Tools/native/Test-NativeCorpus.ps1 -Archive <private Lab ZIP> -Manifest <matching JSON> -ReportUnknown` for the static census and unknown-key list. It reads only SSS and WAV entry bodies. No extraction is necessary.

On a cleared build host, `sss_synthetic` covers duplicate keys, mixed line endings, empty strings, comment markers inside quotes, numeric forms, quote recovery and invalid structure. For `sss_corpus`, configure CMake with `PREY_SSS_ROOT` pointing to a private directory with only the 14 hash-checked SSS copies. The test compares every reconstructed byte, all totals and the three expected diagnostics. Both `sss_synthetic` and `sss_corpus` passed in the 14/14 Release Win32 and x64 CTest runs on 2026-12-15 using manifest-verified private files, recorded in [PARITY.md](PARITY.md). These are reader results only.
