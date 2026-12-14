# Original input route · 13 December 2026

**Decision** — Stage Steam Input in Gamepad mode. Keep the original binary, its DLLs and its settings intact. Use one controller backend in the native host. Establish whether the original can consume that gamepad on a separately approved disposable copy before offering legacy controller play. If it cannot, continue with native actions and leave the legacy route unavailable.

## Verified

The installed x86 `PrimalPrey.exe` still hashes to `4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278`. Read the PE import table with the installed MSVC 14.44 tool from a developer shell, without running the game.

```powershell
dumpbin /nologo /imports "H:\Primal Prey Recomp\Primal Prey\PrimalPrey.exe"
```

| Static observation | What it supports |
| --- | --- |
| DINPUT.dll imports DirectInputCreateA. No direct DINPUT8.dll, DirectInput8Create or XInput DLL import. | The original has a legacy DirectInput entry point. A replacement named dinput8.dll does not match this import. |
| Executable text includes SDXInput::EnumAttachedJoysticks, SDXJoystick::Acquire and Update, SDXKeyboard::Acquire and Update, SDXMouse::SetBufferedInput and Update, joy1 through joy32. | Separate joystick, keyboard and buffered mouse paths are plausible. These labels alone cannot tell which devices are active. |
| USER32.dll imports GetAsyncKeyState, GetKeyState, GetCursorPos, ClipCursor, ReleaseCapture and mouse_event. | The binary can query key and pointer state. mouse_event generates events. It provides no evidence that generated input would reach gameplay. |
| USER32.dll imports WaitMessage, PeekMessageA, GetMessageA, TranslateMessage, DispatchMessageA, DefWindowProcA and SendMessageA. MFC42.DLL is present. | A Win32 message loop is available. This does not identify a WM_KEYDOWN, WM_INPUT or mouse movement handler for a hunt. |
| KERNEL32.dll imports LoadLibraryA and GetProcAddress. | A static import list cannot rule out runtime resolution or behavior in other modules. |

The [original settings analysis](INPUT_PLAN.md) and [layout checker](../../Native/input/check_layout.py) establish 37 bind lines in order, `inp_joystick 0` and no joy bindings. The named input slots in the executable do not establish the correspondence between a Steam virtual controller and joy numbers. The [monitor captures](MONITOR.md) exercise our code independently.

## Not verified

No original device acquisition trace, effective joystick axes, legacy menu navigation, trigger independence, in-game Steam overlay or active controller presses in the live samples. The presence of a Win32 message loop does not establish that sending messages can replace polled input. No focus audit, crash attribution, game run or compatibility fix here.

## Assumptions

| Route | Assessment |
| --- | --- |
| Steam Gamepad plus existing DirectInput | Best reversible experiment for the original. [Valve documents Xbox gamepad emulation on Windows](https://partner.steamgames.com/doc/features/steam_controller/steam_input_gamepad_emulation_bestpractices). Check actual device visibility on the game process. [Microsoft documents a shared trigger axis under legacy DirectInput](https://learn.microsoft.com/en-us/windows/win32/api/xinput/nf-xinput-xinputgetstate). Independent analog triggers cannot be promised. |
| DInput8 proxy | Reject for this build. Mismatched imported module, extra code loaded into a stability-sensitive process and no evidence of a suitable entry point. |
| XInput to keyboard/mouse bridge or Steam desktop layout | Reject. Output violates controller-only mode, collapses analog movement to digital steps and risks duplicate actions or input reaching the wrong window. |
| Native XInput or SDL3 | Preferred remaster route. Select one source. Translate into game actions within the native process, keeping physical keyboard and mouse available independently. |

**Next controlled comparison.** After the lead approves a disposable legacy experiment with Clint, keep the existing Phase 1 trials untouched. Compare the same build and visuals with controller-only Steam output and the baseline input settings, then change only joystick enablement in a new test profile. Record what the game's own configuration UI recognizes, including each axis and simultaneous triggers. Keep both keys and numeric joy assignments unmodified until there is evidence of the mapping. Stop if the game ignores the pad, the wrong device responds, menus require emulation, a chord opens the keyboard or triggers cancel. Do not distribute a legacy preset without a controller-only route through menus and play.
