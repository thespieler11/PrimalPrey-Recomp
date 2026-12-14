# Local launcher package diagnostic

## Verified

The [read-only check](../../../Native/input/check_package.py) matched the staged local launcher draft, 37 original input routes and seven per-game sources. The separate pair inspection reported 16 binding properties, separate Select and Start assignments and zero suspect text matches.

All six [package tests](../../../Native/input/test_package.py) passed. Synthetic ZIPs used the staged draft and inert byte strings. Both package shapes passed with LF and CRLF records. Tests rejected a changed program, fixed source path, extra keyboard argument and duplicate launch key even with matching checksums. They also covered changed payloads, unexpected or missing members, repeated names, links, directory flags, ZIP comments and references to the known private executable and configuration digests. Failed checks emitted no passing summary. No original files were used.

Both Release configurations passed six targeted CTest cases each. These were `launcher_package`, `steam_layout`, `binding_inventory`, `staged_routes`, `controller_trials` and `monitor_pairs`. CTest listed 25 default and 29 SDL cases overall. The archived offline replay passed 18 trials with 1,552 paired samples. Select alone produced Mission on release. All three Select+Start orders produced one Pause on each backend.

Local diagnostic logs under ignored `Native/input/build/eve-sdl/` are `package-9fe00319a59d48df93fbb5c4671e0984.txt` and `replay-9c589b4345874cda869a121952ac3102.md`.

## Not verified

No real candidate ZIP, executable behavior, runtime dependencies, listing, private data clearance or distribution approval. The check compares names and bytes with a supplied record. It cannot establish the provenance of that record or identify arbitrary private content inside approved files. Physical input, live Steam routing and on-screen keyboard visibility remain unobserved.

## Assumptions

The lead keeps a separately reviewed inventory. The [local rehearsal](../PACKAGING_PLAN.md#offline-package-check) uses a flat archive with optional SDL3. Its names are a proposal for the development build. Production packaging may require different files.
