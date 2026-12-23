# Read-only save formats | 1.0.0.1

[Test-NativeSaves.ps1](../../Tools/native/Test-NativeSaves.ps1) opens a private Lab ZIP read-only, compares each selected entry to the manifest by SHA-256, then parses in memory. It requires all 15 entries. It never extracts a file or logs field values. It also compares selected literals against the hash-pinned scratch image at preferred base 00400000. All addresses below are virtual. A matching push and string are file evidence only. They do not identify a runtime caller or prove how the game interprets the data.

The [C++ API](../../Native/core/saves.hpp) accepts bytes already held in memory and returns owned values. There is no file opener, command execution, serializer or save writer. The inputs below came from a single archived snapshot. No live saves were opened.

## Command files

| Entry | Bytes | Physical lines | Measured structure |
| --- | ---: | ---: | --- |
| config.cfg | 2,981 | 123 | 71 set, 37 bind, 5 comments, 10 blank |
| Prefs/DinoPrefs.txt | 68 | 2 | 1 set, 1 layout |

- The config filename is referenced at 00446EE0, literal 005F2628. No comparable full preference filename reference has been established.
- `set` takes a key and one value. The config quotes its values. 64 match the signed-decimal grammar. The remaining seven are kept as text. The preferences value is an unquoted integer. Preserve spelling even when the value also fits an int32.
- `bind` takes a key and two action strings. The second action is empty in 34 entries and nonempty in three. Keep both positions. The event that triggers each action is unknown.
- `layout` takes a key and two unquoted arguments, each with a colon. The parts, order of application and precedence are opaque.
- A leading `--` after horizontal whitespace marks a comment. The reader preserves argument order, duplicates, quote flags, unknown commands and one-based line numbers. It treats backslashes literally. Only the observed lowercase commands are classified.

## Episode files

The filename format at 005F4830 is referenced at 00469695. The twelve filenames cover the Cartesian product of a first digit 1 through 4 and a second digit 1 through 3. Each file has seven bytes. The five ASCII letters before CRLF match the same program literal at 005F4840, referenced at 00469709. The reader keeps both digits and the text separately. No completion, access or difficulty meaning has been established. Only the basename is accepted.

## Trophy file

Two filename pushes occur at 004CED24 and 004CEFF2, referring to 005FC558 and 005FC568. The 73-byte archived document has six CRLF-terminated lines.

| Line | Measured fields | What the reader exposes |
| --- | --- | --- |
| 1 | Three integers | Header positions 0 through 2 |
| 2 | Integer, two words, nine integers | Prefix, two independent strings, values 0 through 8 |
| 3 and 5 | One word with a trailing space on each line | Raw lines. The words match the literals at 005FC540 and 005FC54C pushed at 004CEAD4 and 004CEB2B respectively. |
| 4 and 6 | Empty | Retained in place |

No header count, word meaning, score, unit, list boundary or field relationship is established. The exact observed shape is typed. Other text layouts return `unsupported` with all physical lines retained, including trailing spaces. This is important for populated records whose boundaries are unknown.

## Input policy and test status

All 15 archived entries use printable ASCII and CRLF. The reader also accepts LF, an unterminated final line where unambiguous, tabs and opaque high bytes. It rejects bare CR, embedded NUL, unsupported control bytes and inputs over 1 MiB. Malformed known directives and unterminated quoted arguments raise an error. Original error handling is unknown.

The independent archive and literal check passed. [saves_synthetic](../../Native/tests/save_tests.cpp) covers the four file families with invented data only, both int32 boundaries, overflow, quote errors, all twelve digit pairs and unknown trophy layouts. It passed in the 14/14 Release Win32 and x64 CTest runs on 2026-12-15, recorded in [PARITY.md](PARITY.md). These are reader results only, with no save writes or gameplay tested.
