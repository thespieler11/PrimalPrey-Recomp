# Windows controller save conflict diagnostic

## Verified

The [offline diagnostic](../../../Native/input/profile_conflict_tests.cpp) passed in both MSVC x64 Release builds on EVE. It fed menu events directly to a paused session in fresh build directories.

| Condition | Observed result |
| --- | --- |
| Two editors opened empty storage | One saved Walk. The other retained its Crouch draft, Undo, pause state and unchanged active profile through two rejected attempts. |
| The first editor applied another change | Generation 2 reopened with Walk and inverted look. |
| A partial generation 7 appeared after opening | The old draft could no longer save. |
| Generation 7 became readable during recovery | Both LastVerified and Defaults drafts became stale. Neither created generation 8. |
| Incomplete generation 13 followed a gap | Explicit recovery kept the partial file and saved the edited profile in generation 14. |
| Two threads used the same generation 14 scan | Exactly one published generation 15. The other received `ProfileConflict`. The reopened settings matched the winner. |
| A second directory had a different valid generation 15 | The mismatched scan blocked rollback. A fresh review allowed generation 2 to be restored as 16, preserving 15. |

The separate [migration replay](profile-migration.md) also passed six migrations and six reloads with the save checks enabled.

## Not verified

No process was killed and no real power loss was induced. The two writers shared a process. The test gives no cross-process locking guarantee. It did not involve physical inputs, Steam, a rendered menu or the game.

## Assumptions

Use a private local directory and one writing process. The mutex serializes saves within the process. Each Apply reserves exactly the successor of the checked generation. A conflicting reservation fails without trying a higher number.

For an offline repeat, check EVE's gaming lock separately before each build and test. Stop unless it reports `NOT_GAMING`. Build the Release target `profile_conflict_tests` in each configured tree. Run `ctest --test-dir Native/input/build/eve-default -C Release -R "^profile_conflicts$" -V --no-tests=error` and repeat for `eve-sdl`. The verbose output identifies the fresh fixture directory.
