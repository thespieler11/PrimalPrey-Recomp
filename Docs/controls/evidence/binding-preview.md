# Controller remap preview diagnostic

## Verified

The original `canSwap()` returned true immediately after opening the first binding, even though the selected action was already assigned to that button. The [menu](../../../Native/input/controls_menu.cpp) now checks whether the proposed action has exactly one other source. The preview and confirmation use the same calculation. No preview changes a profile or writes a file.

- [Menu tests](../../../Native/input/menu_tests.cpp) matched the preview to every changed draft from the default assignments, covering 320 shares, 320 swaps and 26 unbinds with swapped stick clicks. Undo restored each original assignment. Removing one of two Crouch bindings kept Crouch available. Restoring a missing action and swapping from an unbound position also passed.
- The [virtual SDL host](../../../Native/input/host_tests.cpp) kept the highlighted swap pending across Select+Start with Confirm held. Only a separate Confirm changed the draft. The active profile remained unchanged.
- Windows x64 Release passed 25 default and 27 SDL CTest cases. The other two SDL suites ran separately with individual launch checks. Both timing tests and all seven virtual recording tests passed.
- Archived and rebuilt offline reviews each passed 18 trials and 1,552 paired samples. The 18 completed CSV hashes matched across builds. Select alone produced Mission on release. Each Select+Start order produced one Pause on each backend. The staged layout retained separate assignments.

### Local captures

These diagnostic paths are relative to the ignored `Native/input/build/` folder.

| Run | Path |
| --- | --- |
| Before | `eve-default/binding-preview-before-bcd8d42a325f4c5f858b37e8fd0adaba.txt` |
| Default | `eve-default/binding-preview-after-f7ae11f821d04a53ad3780669a714581.txt` |
| SDL | `eve-sdl/binding-preview-after-4ece88a3c035468f9efb6d114054261e.txt` |
| Timing | `eve-sdl/binding-preview-timing-ceaa773ec77742d3b6efad02a793021c.txt` |
| Virtual recording | `eve-sdl/binding-preview-recording-ed07f6b042014e1e833f16a22d9a55cc.txt` |
| Archive | `eve-sdl/replay-b15c4fb3071344b780c6f3eac2c903eb.md` |
| Rebuilt | `eve-sdl/timed recordings fosz0yjd/diagnostic.md` |

## Not verified

No rendered menu, physical controller, live Steam routing, keyboard visibility or gameplay effect was tested. The preview supplies data for a future renderer. No visual capture was taken.

## Assumptions

An action remains available if at least one of the 26 editable controller positions provides it. Fixed controls and desktop assignments stay outside this count. Leave deliberate unbinding available and show the consequences before confirmation.
