# Windows controller profile migration diagnostic

## Verified

The Release build on EVE passed six migrations and six fresh-process reloads. Each row ran from synthetic XInput to virtual SDL and from virtual SDL to synthetic XInput. A separate process reloaded each upgraded copy on the original backend.

| Input format | Settings carried into version 4 | Migrations | Reloads |
| --- | --- | --- | --- |
| 1 | Face-button swap and distinct yaw speeds of 215 and 245 degrees per second | 2/2 | 2/2 |
| 2 | Same settings plus a 70% left trigger press threshold | 2/2 | 2/2 |
| 3 | Same settings plus movement curve 2 | 2/2 | 2/2 |

Both drivers started with Walk and Crouch on Hold. The simulated player changed Crouch to Toggle and chose Apply. The original generation stayed byte-identical. Generation 2 matched the expected version 4 bytes, including defaults for fields absent from older formats. Select+Start paused without forwarding gameplay input. A simulated interruption discarded a pending menu edit.

With an empty generation 2 directory, truncated generation 3 and checksummed version 5 in generation 4, both backends required a recovery choice. Each reported three skipped generations and reopened generation 1 on explicit request. With only the three bad generations, the settings loader rejected LastVerified and accepted explicit defaults. The diagnostic compared the recovery directories before and after, including the empty directory.

## Not verified

No physical controller, Steam keyboard, live game, rendered menu, competing writer or power failure was observed. The [18 offline trials](windows-offline.md) cover the timing of the reserved buttons separately.

## Assumptions

The [diagnostic](../../../Native/input/replay_migration.py) reconstructs earlier formats from fresh menu saves. It assumes one writer per settings directory. All fixtures stay under the ignored build tree.

To repeat on EVE, use the SDL-enabled Release build of `host_route_audit` under `Native/input/build/eve-sdl`. Run the lock check first and stop unless it returns `NOT_GAMING`.

```powershell
$state = powershell -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check -Lane controls
if ($LASTEXITCODE -eq 0 -and $state -eq 'NOT_GAMING') {
    python Native/input/replay_migration.py
}
```

The script checks the lock again before each native launch. It prints the path to `migration-*/diagnostic.txt` after the final file comparison.
