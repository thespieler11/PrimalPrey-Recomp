# Reset and Undo diagnostic

## Verified

Selecting Defaults twice used to overwrite the custom draft held by Undo. Selecting Defaults on an untouched default profile also offered an Undo that changed nothing. The [Controls menu](../../../Native/input/controls_menu.cpp) now compares all 40 editable rows before resetting. A reset that changes nothing keeps the previous Undo point.

The [menu tests](../../../Native/input/menu_tests.cpp) checked 14 tuning and accessibility rows and 26 binding rows individually. Each edit marked only its own row. Defaults cleared that change, a second Defaults preserved the Undo point, Undo restored the edit and Discard returned to the applied profile. Tests also covered a one-step floating-point difference from the default deadzone, a manual return to defaults, a combined draft with three edits and clearing pending changes on Apply.

In the [virtual SDL host](../../../Native/input/host_tests.cpp), a face-button swap marked both affected bindings. After Defaults, Select+Start with Confirm left Undo available. A second Defaults followed by Undo restored both bindings to the draft. The applied profile stayed unchanged and no generation was saved.

The default and SDL Release builds passed 25 and 27 CTest cases respectively. Two timing and seven virtual recording tests also passed. Archived and fresh offline reviews each matched 18 trials and 1,552 paired samples. All 18 fresh CSVs matched the archived hashes. Each Select+Start order produced one Pause per backend. The staged controller layout scan found separate Select and Start outputs and zero suspect text matches across 16 bindings.

### Local diagnostic logs

Paths are relative to the ignored `Native/input/build/` directory on EVE.

| Run | Path |
| --- | --- |
| Before | `eve-default/reset-undo-before-746aaaf432d948649d5f44ecf59cca66.txt` |
| Default | `eve-default/reset-undo-after-b0821751e85746c78a92ed1dda90e862.txt` |
| SDL | `eve-sdl/reset-undo-after-b588dc86ca7543b8a77ffe720d18080b.txt` |
| Timing | `eve-sdl/reset-undo-timing-b3d8b628dd7d40d6999007b18be9100e.txt` |
| Recording | `eve-sdl/reset-undo-recording-04dadcb94e994aba8255777706dda34d.txt` |
| Archived replay | `eve-sdl/replay-6d9ccc4856f44b289dd075cfd2271b29.md` |
| Fresh replay | `eve-sdl/timed recordings xzi9hiam/diagnostic.md` |

## Not verified

Physical gestures, Steam keyboard visibility, game integration and rendering of changed rows remain untested. No visual capture. Steam and the installed game were untouched.

## Assumptions

Compare the draft to the applied profile while the editor is open. A binding candidate becomes a draft change only after confirmation. Stick swap changes its own setting while logical binding rows retain their identities. Explicit Apply remains available for a first save or migration even when the draft matches the active settings.
