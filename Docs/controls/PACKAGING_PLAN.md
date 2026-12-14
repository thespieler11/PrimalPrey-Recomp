# Packaging and launcher plan

**Recommendation for Home Lab AI** — Ship the future native remaster as a portable Windows x64 folder. Keep the user's original installation read-only. One program should offer a controller-friendly profile picker and a direct Play path. Keep diagnostic copies and the historical executable outside this package.

## Verified

- The [backup record](../../BACKUP.md) documents 1,063 files compared to `Lab/manifest.json` and `Lab/original.zip` on H:. This lane checked the installed executable and two settings hashes against the recorded values. It did not repeat the full archive check.
- [baseline.py](../../baseline.py) checks the expected executable digest and archived entries. Its restore helper creates a new target and checks the inventory before optional profile edits. The script's entry point can create files. This lane did not run it.
- [Play-Test.cmd](../../Play-Test.cmd) offers A/B through the existing diagnostic path. [Phase 1](../../PHASE-1.md) describes Clint's eyes-on route. The updated main-tree lane rules allow automated Play-Test captures when the gaming lock permits. [Native](../../Native/main.cpp) currently locates Home by traversing parent directories. It is a model viewer. Its directory search and test modes are unsuitable as the packaged launch contract.
- The [staged local manifest](../../staged/controls/recomplauncher.json) passed PowerShell Test-Json against the [upstream schema](https://github.com/elripalda/RecompLauncher/blob/main/docs/recomplauncher.schema.json) downloaded 13 December 2026, SHA-256 `475D28C99BF72580C8CD6D4904D338587FEA9CCE3F8D2EF1670E4E02CE47916F`. The schema permits a named local build without a repository. [Apply and rollback notes](../../staged/controls/README.md) accompany it.

- The [offline package check](evidence/launcher-package.md) matched the staged local launcher draft, 37 controller routes and seven Steam sources. The package tests used inert bytes in memory.

## Not verified

No installed remaster, profile picker, launch executable, validated release ZIP, live RecompLauncher entry, Steam shortcut, independent recovery copy or restored save. The listing draft passes structural checks only. Its future program and arguments do not exist. No public repository, distribution permission, listing eligibility or approval to publish is assumed. No upload or submission has occurred.

## Assumptions

### Player flow and package layout

1. Extract a versioned `PrimalPreyRecomp-vX.Y.Z-Windows-x64.zip` into a new, writable directory outside the original and Lab. The ZIP contains `PrimalPreyRecomp.exe`, its required runtime libraries with notices, release checksums, a short guide, immutable defaults and the approved manifest at the root. Include SDL3 only in builds that use it. Exclude original executables, wrappers, media, copied scripts, personal state, Lab, previews, dumps, build tools and generated data. Check the final inventory against a release allowlist.
2. Open the remaster to choose the original directory containing `PrimalPrey.exe` and `Home`. Validate the supported build using the [reference SHA-256](INPUT_PLAN.md), confirm required content is readable, and check a versioned inventory of immutable assets. Handle changed user settings separately. On a missing file, wrong build, unreadable path or insufficient space, show the exact reason and offer Locate again or Cancel. Never replace an unknown build, search unrelated drives or silently fall back to another installation.
3. Choose a profile, inspect controller, save location, build and visual preset, then select Play. Use the same process to enter the native game. A single program keeps controller routing consistent across launcher and game. Resolve resources from the executable and validated game directory regardless of working directory. Use Unicode paths and separate arguments, including paths with spaces. Never execute anything from the source folder.
4. On exit, return to the caller and record a local summary of build, profile ID, backend, outcome and elapsed time. Keep raw input, original data, personal paths and dumps out of shareable reports. No auto-start, forced activation, global hotkeys or input emulation.

| Proposed profile | Behavior | Availability |
| --- | --- | --- |
| Native · Controller | Selected XInput slot, pad-first prompts and optional real keyboard/mouse. Steam Gamepad uses this path. | Default candidate after controller-only play passes. |
| Native · SDL | Same settings, one selected SDL3 gamepad instead. | Show only with the SDL backend present. |
| Native · Desktop | Keyboard and mouse, controller reads disabled. | Recovery route for drift and a comparison baseline. |
| Reference / Phase 1 | Explain the approved Play-Test procedure. | Lab only. No automatic launch, setting edits or shortcuts to the original. |
| Native viewer | Development tool with separate asset assumptions. | Excluded from player builds. |

Use the same approved visuals and content for all three native profiles. Never lower resolution, detail, shadows, filtering or effects to accommodate a controller, power state, startup error or fallback. Profile changes must show a field-level diff. Only controls, accessibility and explicitly chosen save slots may vary here. Preserve the last known good profile after a failed update. Keep diagnostic progress separate from every player profile.

### Offline package check

From the lane root after the gaming check, run `python Native/input/check_package.py` for the staged files alone. It checks the local manifest against the reviewed draft with line endings normalized. Keep the separate schema review for any new draft. Running the check never updates the expected digest.

For a future private candidate, use `python Native/input/check_package.py --package <candidate.zip> --checksums <independent-SHA256SUMS>` with both paths supplied as separate arguments. The lead reviews the build outputs and keeps the hash record outside the ZIP before packaging. Never derive the reference from the ZIP under review.

The first local rehearsal assumes these root filenames. Revise the prototype inventory with the lead when the native runtime dependencies are known.

- `PrimalPreyRecomp.exe`, `recomplauncher.json`, `README.txt`, `THIRD-PARTY-NOTICES.txt` and `defaults.json`
- `SDL3.dll` only for the SDL variant
- `SHA256SUMS`, an exact copy of the external record. Each line contains a 64-digit SHA-256, two spaces and a root filename. List every other payload once. Use plain ASCII and keep the record within 4 KiB.

Use ordinary nonempty stored or deflated files without comments. Keep individual profiles, original files and the staged Steam layout outside the archive. The checker reads each member without extracting it. A failure leaves the candidate untouched. Retain it for diagnosis and prepare a separate corrected build. A pass still requires review of the actual payloads, notices, version, controller defaults and runtime behavior.

### State, updates and recovery

The native [controller profile check](evidence/newer-profile.md) now reports newer settings formats during startup and recovery. A downgraded package should offer a compatible build or read-only controls and keep the same visual preset. This check only covers controller settings. The launcher's registry and game saves still need independent version checks.

- Store a versioned profile registry with stable IDs, active selection, backend, device preference, action bindings, accessibility, save slot and schema version. Standalone builds use a per-user local data directory. When managed, use the launcher's `RECOMPLAUNCHER_DATA` for **all** generated state. Separate `profiles/`, `saves/`, `recovery/` and `logs/`. Never bundle a live registry or `recompdata`. Keep original paths local. Resolve canonical roots, reject overlaps with original or Lab and reject path traversal, unexpected links and duplicate destinations.
- Prevent concurrent writes to one profile. Stage the next generation in a new directory, flush, reopen, validate schema and checksums, then switch the active pointer atomically. Interrupted writes leave the previous generation selected. Show a recovery choice on invalid data and keep failed generations for diagnosis. Reject a newer unknown schema without rewriting it. Separate program version from save format.
- For a standalone upgrade, extract beside the prior version. Snapshot user state, migrate a copy and confirm launch and reload before selecting it. To roll back, select the prior executable and its compatible pre-migration generation. Keep newer progress available for inspection. Managed updates belong to RecompLauncher. Disable the application's updater when managed. Export an independent private copy before uninstall or downgrade.

### Backup and restore of originals

1. **Before any experiment**, the lead verifies the local manifest, build, archive entries and installed inventory while the game is closed. Preserve the verified archive unchanged even if the current installation differs. Separate source changes from expected progress changes. Record divergent files and stop for review. The player's release must work without this private Lab archive. Offer a separate opt-in snapshot to an empty private destination with its own manifest, outside install and managed data.
2. **Protect progress separately.** Preserve config.cfg, config.bak, trophies.txt, Prefs and any additional confirmed state together in a timestamped generation. Account for user-profile and registry writes only after their locations and restore semantics are known. No automatic import or export of unrelated data. The existing archive on H: shares a failure domain with the installation. Follow [BACKUP.md](../../BACKUP.md) for independent encrypted copies with separate approval.
3. **Restore to an empty private destination.** Check the archive against the expected manifest before extraction. Reject absolute paths, escaping components, links, case collisions, duplicate names and unexpected members. Verify every restored relative name and SHA-256 again and require the exact expected file count. A missing or mismatched file blocks promotion. Preserve incomplete output without switching paths.
4. **Recover by selection.** Point a new disposable profile at the verified copy. Keep the previous selection and its state. Test progress restoration separately on another copy only after round-trip validation. If a check fails, reselect the previous generation and report the discrepancy. Never overwrite the installed game, verified backup or primary save. A settings snapshot cannot resume a hunt.

### RecompLauncher listing

This plan targets [elripalda/RecompLauncher](https://github.com/elripalda/RecompLauncher) and its [developer guide](https://github.com/elripalda/RecompLauncher/blob/main/docs/DEVELOPERS.md). Treat the original Windows title's catalog eligibility as an open question. The standalone package remains useful independently.

| Listing field | Proposed value |
| --- | --- |
| Name and category | Primal Prey Recomp · Windows PC native reconstruction · experimental |
| Public description | An independently built Windows remaster for owners of Primal Prey 1.0.0.1. Select your installed game folder to supply the original data. |
| Platform and requirements | Windows x64. User-supplied supported installation. Publish tested controller and OS combinations only. |
| Entry | `PrimalPreyRecomp.exe --game-dir <selected folder> --play`. Folder existence check in the manifest, full build and content checks in the application. |
| Project, release and media | Leave unpublished until the owner supplies an approved project URL, public build, notices, original or cleared artwork and a tested feature list. No local paths, assets or invented repository ID. |

**Local path first.** With approval, use Developer tools → Add a build on a fresh approved package and inspect the Developer tab. Verify the folder prompt and argument boundaries. Easy Setup passes the game folder to direct Play. Without arguments or when setup is skipped, show the standalone picker. Honor `RECOMPLAUNCHER_MODE=bigpicture` with controller navigation and skip a second launcher screen when configured. Treat `RECOMPLAUNCHER_PAD` as a glyph hint. Never enable a second input backend from it. Keep the approved visual preset. Do not declare save or cloud integration until paths, privacy and recovery are verified.

**Public path deferred.** The [catalog workflow](https://github.com/elripalda/RecompLauncher#readme) offers Request a Recomp. Only after separate owner authorization, confirm eligibility, add the actual repository identity, revalidate the manifest, test a portable release and request the listing through the supported channel. Avoid a playable or full-controller label until evidence warrants it. Catalog acceptance is independent of manifest validity.

### Clint's packaging Play-Test card · future approved build

For Clint's eyes-on runs, the lead prepares isolated fixtures first. The present Phase 1 card stays unchanged. Use an empty test profile and stop on any crash, progress discrepancy or visual downgrade.

1. **First use** — Try a deliberately incomplete fixture, then a supported read-only copy in a path with spaces. Expect a clear refusal first, then a profile screen with no source writes.
2. **Controller-only route** — With a configured source, select a profile, navigate settings, cancel, start play and return using only the pad. Repeat through approved RecompLauncher Big Picture and Steam controller mode separately. Require one selection per press and no second launcher blocking play.
3. **Persistence** — Change one input preference. Reopen that profile, then another. Confirm isolation, original visuals and untouched normal progress. Compare the source inventory before and after.
4. **Recovery** — Use a lead-prepared interrupted migration fixture and a separately verified restored copy. Expect selection of the last valid generation, readable prior settings and no silent overwrite. Verify a previous build can still select its own compatible state.

Record run ID, build/hash, entry route, backend, profile, result, observed warnings and inventory differences. Record actual gameplay seconds separately from setup and menu time. Repeat [the controls card](INPUT_PLAN.md) before any compatibility claim.
