# Recovery with newer controller settings

## Verified

Two failures reproduced in private Windows build folders. When a reserved generation became a checksummed version 5 file, the recovery menu accepted a stale choice because the skipped count and last verified generation stayed the same. An explicit save also succeeded above a version 6 file followed by an incomplete reservation. Such a save would make the older format the first one discovered on restart.

The [profile store](../../../Native/input/profile_store.cpp) now records the generation, version and checksum of the highest recognized newer file encountered before the first supported profile. Recovery compares that information again on confirmation. A changed scan invalidates a stale save. A fresh scan with a protected generation prevents publication before the store reserves a directory.

| Offline case | Observed result |
| --- | --- |
| Version 5 appeared during recovery | Confirmation refreshed the choices and returned to Cancel. Select+Start left the host paused. An explicit Last Verified choice loaded the prior Walk setting. |
| Two Apply attempts after recovery | The active movement deadzone stayed at .20. The draft stayed at .21 with Undo available. Cancel returned to Pause. The two source files remained available and no third generation was created. |
| Version 6 at generation 4, incomplete generation 7 | The scan exposed version 6 even without a supported profile. Direct and revision-checked saves both stopped. No generation 8 appeared. |
| Supported settings and damaged copies | All six format 1–3 migrations to format 4 passed across synthetic XInput and virtual SDL, including restart on the other backend. Ordinary incomplete and stale-checksum cases retained their existing recovery behavior. |

All 24 default and 26 targeted SDL Release checks passed. Archived and fresh offline reviews each passed 18 trials with 1,552 matching pairs of samples. All 18 CSV hashes matched across builds. Each Select+Start order emitted one Pause per simulated session. The staged controller template retained separate Select and Start outputs.

### Local diagnostic logs

Paths are relative to the ignored `Native/input/build/` directory.

- Initial failures in `eve-default/recovery_prompt-af3cdb0ec50b4a9e90f35068f4802e8f.txt` and `eve-default/profile_storage-20f8465fad7c47408930c001f3f7ca2a.txt`
- Passing cases in `eve-default/recovery_prompt-cb00411c776e4166a2849aaeb614d6eb.txt` and `eve-default/profile_storage-137afde3cc404facb9914327f21d2cca.txt`
- `eve-default/upgrade-regression-dd50f2c6c3604c568e42c9171b991066.txt` and `eve-sdl/upgrade-regression-74e50a1857f74e5e870a508c3968c14e.txt`
- `eve-sdl/migration-kozeyf1q/diagnostic.txt` and `eve-sdl/upgrade-replay-b893747afa1e4c7db760fa7879ca8325/diagnostic.md`

## Not verified

No real version 5 or 6 product file, rendered warning, game save, live controller, Steam overlay or keyboard visibility was tested. The two SDL CTest wrappers that launch subprocesses were omitted from the targeted run. The native timing fixture and migration diagnostic ran separately. No visual capture was taken.

## Assumptions

The test files model a later version that keeps the current `PP-Controller` header, line endings, 4,096-byte limit and FNV1a footer. The guard recognizes those features without interpreting unknown settings. Malformed, oversized or differently encoded files still follow the unreadable-file path. This is an application-level restriction on publishing settings. File permissions and Steam settings remain unchanged.
