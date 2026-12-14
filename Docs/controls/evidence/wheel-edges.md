# Radial selection diagnostic

## Verified

The native controller session used to choose the nearest sector independently on every poll. A one-degree change across a boundary on shoulder release could select a different action from the last preview. The session now remembers the highlighted sector for the duration of that shoulder hold. It applies the same angular margin to both preview and release.

[Route tests](../../../Native/input/route_tests.cpp) approach all ten LB and five RB boundaries from both sides using the default profile and a swapped-stick profile with reversed wheel bindings. Each test starts five degrees inside a sector and alternates one degree across the edge four times. Half of the trials then cross five degrees into the adjacent sector. The release sample wobbles one degree back across the edge in each case.

| Diagnostic | Wrong previews out of 480 | Wrong releases out of 120 |
| --- | ---: | ---: |
| Synthetic XInput before | 240 | 120 |
| Virtual SDL before | 240 | 120 |
| Synthetic XInput after | 0 | 0 |
| Virtual SDL after | 0 | 0 |

Every trial deliberately put the release on the far side of a boundary. These counts measure that specific condition. They do not estimate failure rates during ordinary play.

[Session tests](../../../Native/input/controller_tests.cpp) also cover a deliberate turn on release, centering, a raised look deadzone, East cancellation and Select+Start while the wheel is open. The pair produced only Pause. After neutral and Resume the next wheel started with a fresh choice.

Both Release builds passed their checks (25 default and 27 SDL CTest cases, plus two timing and seven recording tests). All 37 staged routes and 74 default and remapped prompts still matched on each backend. The offline reviewer passed 18 trials and 1,552 sample pairs before and after the change. All 18 fresh CSVs matched the archived hashes. Select-first, Start-first and simultaneous overlap each produced one Pause per backend.

### Local diagnostic captures

Paths are relative to `Native/input/build/` on EVE. The logs are ignored by Git.

| Run | Path |
| --- | --- |
| Before | `eve-sdl/wheel-edges-before-777cae7982784ec4a84495897a6d2f40.txt` |
| Default | `eve-default/wheel-edges-after-7c009a46fcb140ecbece4585608fee73.txt` |
| SDL | `eve-sdl/wheel-edges-after-ce57f0d8efd44d98b092caf62b96bcd6.txt` |
| Timing | `eve-sdl/wheel-edges-timing-6eaa10f686674ba182106fe4f9a52f99.txt` |
| Recording | `eve-sdl/wheel-edges-recording-38ff66fbb467489ea7c0039801c3dbfe.txt` |
| Archived replay | `eve-sdl/replay-8ed85076fbd94c2abfe6cf5200b4ffde.md` |
| Fresh replay | `eve-sdl/timed recordings o72liyei/diagnostic.md` |

## Not verified

No physical controller, live Steam Input routing, keyboard visibility or rendered wheel was tested. The staged gamepad layout passed the offline scan with 16 binding properties, separate Select and Start outputs and zero suspect text matches. Steam and the game installation were untouched.

## Assumptions

The three-degree margin is provisional. It leaves most of each 36-degree or 72-degree sector available for a deliberate turn. The initial choice uses the nearest sector. The existing 0.55 activation radius and configured look deadzone still apply on every poll.
