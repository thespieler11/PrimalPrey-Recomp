# Controller profile restart diagnostic · EVE

## Verified

Windows x64 Release with MSVC 19.44. The [replay script](../../../Native/input/replay_profiles.ps1) launched separate save, reload and recovery processes in each build. Every process selected a synthetic or virtual device through the driver. No Steam or game process participated.

| Build and source | Save | Restart | Recovery with generation 2 partial |
| --- | --- | --- | --- |
| Default · synthetic XInput | 1 saved | 1 restored | 1 restored, 1 skipped |
| SDL · synthetic XInput | 1 saved | 1 restored | 1 restored, 1 skipped |
| SDL · virtual SDL3 | 1 saved | 1 restored | 1 restored, 1 skipped |

All three profile files had SHA-256 `404C3E26365D92513436FEAD5001F716FB84AD8E9233E9CD94F51C9581EC7658` after save, reload and recovery. Generation 2 remained unpublished. No third generation appeared.

The [host diagnostic](../../../Native/input/host_route_audit.cpp) swapped south and east through the conflict menu and enabled Crouch toggle. In each phase it checked the remap, held Confirm across Resume, latched Crouch, held Select and Start together and resumed from Pause without a stale action. Simulated overlay and focus loss overlapped during an unsaved edit. Clearing just one interruption kept input blocked. The edit was discarded and a fresh Resume was required.

## Not verified

No physical device, Steam keyboard observation, gameplay, rendered controls UI, or actual crash or power loss. The second generation was deliberately incomplete. This exercise checks startup and host behavior only.

## Assumptions

One writer owns a private per-player directory. The recovery diagnostic chooses the last verified profile after checking that automatic selection stopped and explicit defaults were available. The eventual interface must present that choice to the player.
