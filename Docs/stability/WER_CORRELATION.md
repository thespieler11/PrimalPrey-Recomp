# Five WER sessions and two fault sites

## Verified

**The four earlier crashes map to a surface flip notification.** The December fault is inside a game-side triangle clipper. The [normalized field matrix](WER_FIELDS.csv) accounts for all 1,156 fields across the five archived Report.wer files. [TRIAGE](../../TRIAGE.md) lists report IDs, local times and hashed buckets. The columns are chronological within each date.

| 2026 Central | PID* | Start* | WER EventTime | Age at WER* | UploadTime | Archive write | Fields / modules |
| --- | ---: | --- | --- | ---: | --- | --- | ---: |
| Mar 06 CST | 30208 | 22:47:57.393 | 22:56:15.377 | 497.983 s | 22:56:15.647 | 22:56:16.178 | 231 / 88 |
| Mar 06 CST | 10844 | 22:56:25.181 | 22:56:42.794 | 17.612 s | 22:56:43.053 | 22:56:43.927 | 231 / 88 |
| May 16 CDT | 45552 | 19:58:33.270 | 19:58:56.829 | 23.560 s | 19:58:57.147 | 19:58:57.885 | 231 / 88 |
| May 16 CDT | 22160 | 19:59:06.581 | 19:59:31.749 | 25.169 s | 19:59:32.031 | 19:59:32.663 | 227 / 84 |
| Dec 13 CST | 160164 | 16:07:03.369 | 16:10:15.049 | 191.680 s | 16:10:15.815 | 16:10:17.326 | 236 / 92 |

\* Derived from session IDs. The first four bytes of the Windows GUID layout decode as the PID and the last eight as a little-endian FILETIME in the December report. Both match the saved event 1000 exactly, including process creation time `01DD8B4E48A88D32`. Applying the same interpretation to the older IDs yields **estimates**. Age is the difference to WER EventTime. Times are truncated to milliseconds. December's application error was logged at 16:10:14, before WER. No report gives a gameplay clock or explicit machine uptime. BootId is 4294967295 in all five. Do not use it to group boots.

### What changed across the sessions

- All five share fatal APPCRASH, game 1.0.0.1 / 3B33887F, original filename DinoHunter.EXE, the same WER ApplicationIdentity, x86 guest on x64 host and C0000005. All four older runs use the same GameVault path, DLL 10.0.26100.5074 / B546C162, offset 0000884F and legacy bucket 2217882870425403065. December uses the Lab profile, EXE offset 00128DCA and legacy bucket 379984381.
- The first three sessions have identical sets of normalized module names. The last May session lacks four codec modules (`imaadp32.acm`, `msg711.acm`, `msgsm32.acm`, `l3codeca.acm`) and still fails at the same site. All four list system DDRAW, D3DIM700 at module index 63 and NVIDIA nvd3dum. December lists local DDRAW and D3DImm plus system ddraw, D3D11, D3DCompiler_47 and nvwgf2um. D3DIM700 is absent. All five include nvspcap and a DisplayFusion AppHook32 module. The hook filename changes by December. A loaded module alone cannot establish participation.
- WER reports OS build 26200 throughout. The OS version strings use 26100 with servicing revisions 7922, 8246 and 9974 respectively. NVIDIA DriverStore package directory suffixes are `adf52f3aa9d98326`, `fe1c50c690e00e9a` and `da51e5796702c926`. The old signature persisted across the March to May servicing and driver package changes. WER reports no exact driver version for those modules.

### Old fault instruction

The local x86 image in `%WINDIR%\SysWOW64\D3DIM700.DLL` matches both historical DLL version and PE timestamp. Its SHA-256 is `9928CF574F86F25525DE9692F5866A7CA9A0166222D9C3E24A1C50A67C42ED47`. DUMPBIN exports ordinal 18, **SurfaceFlipNotify**, at RVA 8840. Its preferred base is 10000000. At RVA 884C the function loads its first stack argument into EAX. At 884F, bytes `8B 40 08` read a 32-bit word at EAX+8. The next instruction at 8852 follows another pointer. The historical offset selects the first of these two reads. This mapping is conditional on matching code. There is no historical register value from which to recover the address.

### Reproduction and coverage

Run `python -B Docs/stability/wer_inventory.py` locally with read access to ReportArchive. It prints CSV to stdout without changing files. The [matrix](WER_FIELDS.csv) includes all present keys. Blank cells mean absent fields. Module rows retain the WER list index, including zero, grouped by origin and lowercased basename. There are 100 distinct rows and 80 shared by all five. The app, system and driver origins remain separate. Paths, identity fields, UI text, feature staging and long experiment lists are represented by 16 hex digits of SHA-256 over the original UTF-8 value. The six derived rows are outside the source counts. Retain raw WER and dumps locally.

## Not verified

Each matching archive directory contained only Report.wer. ReportQueue had no matching entry. The default CrashDumps directory held only the December game dump. The oldest retained Application and System events started on 19 November and 28 August respectively, after both earlier pairs. No earlier dump, active route, focus timeline, setting snapshot, exact DLL hash, pointer, stack or machine uptime was recovered. A short process age cannot establish startup, gameplay or exit phase.

## Assumptions

**Treat the signatures as separate regressions.** A common immediate defect is unlikely. The native runtime reads a field from a flip argument, while the game reads a saved triangle counter as a pointer during CPU clipping. A shared upstream state change remains plausible only in a broad sense. Neither the common exception code nor the shared overlays tie the two together. The shorter three sessions and the 498-second session also argue against a single fixed elapsed-time trigger.

To connect them, obtain a matching older dump or a future naturally occurring native-path incident with the exact DLL version, register context, game caller frames, surface identity and lifecycle observations. A shared cause would need evidence that the same earlier bad object or state transition feeds both paths on comparable routes. A native flip with an invalid surface argument and ordinary projection data, plus a repeatable bad indexed triangle on an uninterrupted wrapped route, would favor independent causes. Preserve the wrapper for the settings comparisons. No historical configuration is reconstructed or applied here.
