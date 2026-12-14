# Desktop input diagnostic on EVE

## Verified

The standalone [desktop session](../../../Native/input/desktop_input.hpp) and [SDL adapter](../../../Native/input/sdl_desktop.hpp) were exercised with [synthetic values](../../../Native/input/tests.cpp). No window opened, no key or mouse event was posted and no physical input was needed. Both Windows Release builds passed the desktop checks in `synthetic_input`.

| Scenario | Observed result |
| --- | --- |
| One second of right and up arrows with eight horizontal and six vertical mouse counts | At 30, 60, 120 and 240 steps per second, the total was 182 degrees right and 117 degrees up. The fixture used 180/120 degrees per second, .25/.5 degrees per count and inverted mouse pitch. |
| Four fractional SDL movements | Four packets of .25 right and .5 up produced .08 and .16 degrees at default sensitivity. The next update added no rotation. A packet containing infinity was discarded. |
| Opposing arrows and a long simulation step | Opposing keys canceled. After releasing right and up, a one-second step applied the existing 50 ms ceiling, giving 9 degrees left and 6 down. |
| Quick taps and shared buttons | Mission, Help and Secondary survived a complete press and release between updates. Return, keypad Enter and left click shared one Primary edge while overlapping. |
| Entry, interruption and pause | Held controls blocked arming. Stop discarded queued taps, motion and toggles. Esc paused without leaking gameplay input. A test-only F1 remap requested Settings. Esc could not be unbound. |
| Input isolation | Another window's events, controller buttons, stale repeats and mouse events marked as touch or pen were ignored. Releasing one Ctrl while the other was held kept entry blocked. |

All 24 default and 26 targeted SDL checks passed. The native timing fixture ran directly. The reviewer passed the archived and fresh 18-trial sets. All 18 CSV hashes and both reports matched across the change. Both simulated backends emitted one Pause for Select first, Start first and simultaneous overlap. The staged gamepad template still assigned the buttons separately, with zero text matches in 16 binding properties.

### Local diagnostic logs

The following files are in the ignored `Native/input/build/` directory.

- `eve-default/desktop-regression-8c2fd0b0c5ac4a169404a9cb1a88f741.txt`
- `eve-sdl/desktop-regression-af7dd126bf4343fa952eb8c0ffd170e1.txt`
- `eve-sdl/replay-1fbf8c75b46d4a7e915eb76a12c79ba1.md`
- `eve-sdl/desktop-replay-e6c9977329134261bfb4417bbc0bf5fb/diagnostic.md`

## Not verified

No live keyboard, mouse, controller, Steam overlay, game integration or user-facing settings screen was tested. The two SDL CTest wrappers that launch subprocesses were skipped. The fixture exercised in-memory SDL events only. It cannot establish whether the active Steam layout opens the keyboard. No visual capture was taken.

## Assumptions

Keep Clint's controller profile on the controller host with gamepad output throughout. Desktop input is a separate opt-in path for a future native host. The adapter assumes one logical keyboard and mouse. A keyboard event synthesized upstream can resemble a physical one. Keep controller-to-key mappings disabled.

1. For desktop gameplay only, construct `SDLDesktopSession` with the game window ID. Supply the currently held scancodes and mouse mask to `begin` after deliberate entry or Resume. Wait for a neutral update before dispatch.
2. Forward gameplay events through `handleEvent`. The host owns relative mouse capture. SDL positive Y points down and the adapter converts it once. Direct users of `DesktopSession::motion` supply positive Y up. Mouse pitch inherits horizontal sensitivity unless overridden.
3. Call `update` once per simulation step. Action edges coalesce per step. Movement and arrow look use held state. Walk defaults to toggle and Crouch to hold. Settings requires an explicit binding. F1 defaults to Help.
4. On a pause request, open the requested menu and release relative capture. For an external interruption, stop the session immediately and discard pending window events before a new entry. The host owns pause and explicit Resume.
