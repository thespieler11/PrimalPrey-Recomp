# Primal Prey · staged Steam Gamepad layout

## Verified

[PrimalPrey_Gamepad.vdf](PrimalPrey_Gamepad.vdf) is a per-game Xbox One family template. It uses version 3 KeyValues and seven active sources. Sticks remain sticks, triggers are analog, and clicks, shoulders, D-pad and face buttons use ordinary gamepad outputs. **Select/View sends Select. Start/Menu sends Start.** The prototype session waits for Select release to open Mission and gives Start priority during overlap. No chord, extra activator, keyboard, pointer, Guide action or Show Keyboard command is defined. Neither order of the pair has an additional assignment.

[bindings.csv](bindings.csv) follows all 37 original inputs in file order. Its first column is a reference for the lead, never a list of keys for Steam to emit. Sixteen rows have a corresponding native mapper path. The [controller session](../../../Docs/controls/CONTROLLER_SESSION.md) adds six direct and fifteen radial routes for the remaining rows. A session route emits an opaque binding ID. The game meaning still needs verification. Two original inputs share RT. Mouse2's second quoted field is preserved only in the original and its exact semantics remain open. The native host separately reserves D-pad down for Settings. The VDF alone cannot implement these game actions.

[check_layout.py](../../../Native/input/check_layout.py) compares the staged groups and regular outputs against the installed stock Xbox One Gamepad template, SHA-256 `A69A66F77FFE18813EFE4705F52F59EB450EEBE2A58564CECE731EB9DA06F88A`. It checks source order against the original config and rejected test variants containing Show Keyboard, a key or a mouse button. It reads local files only.

```powershell
python Native/input/check_layout.py 'H:\Primal Prey Recomp\Primal Prey\config.cfg' 'C:\Program Files (x86)\Steam\controller_base\templates\controller_xboxone_gamepad_joystick.vdf'
```

### Mac offline check

Run these from the lane root with Python 3.9 or newer. No Steam installation or game files are needed.

```sh
python3 Native/input/check_layout.py
python3 Native/input/test_layout.py -v
```

The ledger's `session_output` column records the expected signed movement or look direction, or the exact Action name. [staged_routes](../../../Native/input/route_tests.cpp) drove all 37 intents through the compiled controller session with synthetic input on Mac. A changed expectation of Pause on the Select row failed with Mission received. Keep the table in simple unquoted CSV form.

The checker uses a fixed list of the seven sources, their modes, individual outputs, trigger sides and 37 input names. The tests exercise malformed layouts, duplicate commands, unexpected layers, Guide, Show Keyboard, keyboard and mouse assignments. The two-path command above additionally requires the reviewed config and stock file hashes. Recheck any new Steam version against the original before updating the contract.

### Optional read-only per-game comparison

The Mac checker accepted a copy of the staged file and a synthetic version with a renamed preset and changed group numbers. It rejected a substituted Show Keyboard binding and reported its line. The [tests](../../../Native/input/test_layout.py) also reject duplicate commands, unreferenced groups, inactive switches, repeated sources and Select redirected to Start.

### Locating commands in a separate layout

[inspect_chords.py](../../../Native/input/inspect_chords.py) counted 16 binding properties and zero suspect text matches in the staged layout. A synthetic second command on Select was reported at line 134 under `button_menu`, `full_press`, `SHOW_KEYBOARD`. The strict candidate validator rejected that same file. Tests covered long presses on the two menu buttons and X, repeated binding properties, private names, malformed groups and a UTF-8 BOM.

The optional `--pair` scan reported Start at line 124 and Select at line 134 in the staged layout. A synthetic extra command with no listed keyboard or pointer token still triggered review on line 134. Tests also covered duplicate regular commands, an unknown activator and an extra Select output on X. The output withheld private command arguments. Four more synthetic variants initially escaped the pair trace. It now flags a nested long-press SHOW_KEYBOARD command, an alternate chord property, an empty repeated activator and a numbered property assigning Start. An inactive switch also fails the per-game check.

A plain scan originally missed eight synthetic command locations in quoted layouts. It now reports tokens used as a key, an empty block name or a command in a separate settings or layer block. The tests check the key's own line when the value starts on another line. No private argument appeared in those results.

The plain scanner also caught 24 synthetic keyboard and mouse strings on Select, Start and a stick mode that previously returned zero. The candidate checker already refused those layouts. Its error now includes the matching line. Tests found no private arguments in either diagnostic.

## Not verified

No Steam import, save, shortcut change, gameplay binding or live keyboard-overlay check. The Xbox One family is a template choice. Clint's physical device model was not established. The installed stock `controller_base/chord_xboxone.vdf` associates SHOW_KEYBOARD with button_x in a separate chord layout. It does not identify Clint's effective custom mappings. An app layout cannot guarantee suppression of a desktop, global Guide chord or third-party shortcut. [Original input decision](../../../Docs/controls/ORIGINAL_INPUT.md) explains why the unchanged original may ignore controller output.

## Assumptions

Use the [short EVE checklist](../../../Docs/controls/EVE_CHECKLIST.md) for the eight isolated runs and recovery on each backend. Use a new [nine-row observation sheet](trials.csv) for each set. Fill in both keyboard visibility and controller routing. The combined review rejects a reported popup, mode change or duplicate response even on an unfinished run.

**Apply only by Home Lab AI after Clint approves.**

If investigating a popup, stop live testing. For a separate local copy of a chord or desktop layout in quoted `controller_mappings` format, use the read-only command below. Keep private files on EVE.

```powershell
python Native/input/inspect_chords.py 'H:\Controls Trials\chord-copy.vdf'
```

The scanner prints a digest and locations of selected keyboard, pointer and Guide tokens in quoted keys, block names and values. It skips top-level title, description and game values and the preset name. It keeps repeated commands and prints only recognized source and activator names. Exit 2 indicates matches, 1 a read or format error, and 0 no searched tokens. In the staged Xbox layout `button_menu` sends Select and `button_escape` sends Start. Check the actual source and activator in Steam. The scan also flags the words `keyboard` and `mouse` inside longer names, including settings that might be inactive or unrelated. Inspect the reported lines locally. An empty scan cannot rule out other commands, files, global actions or external mappers. Keep global layouts untouched and use the strict per-game comparison separately.

For a private per-game copy in the same quoted Xbox One version 3 format, the lead can compare its routing before a live trial. The path below is an example. Keep the original private. The command only reads the supplied copy and staged files.

```powershell
python Native/input/inspect_chords.py --pair 'H:\Controls Trials\private-copy.vdf'
python Native/input/check_layout.py --candidate 'H:\Controls Trials\private-copy.vdf'
```

Use `--pair` for a per-game Xbox copy. It lists properties under both menu inputs, looks for Select or Start output tokens on other sources and checks the same bytes against the seven-source per-game contract. A missing, repeated, redirected or nonstandard assignment, suspect text match or unsupported per-game structure returns 2 after a successful parse. A separate global chord layout may have neither menu button, so use the plain scanner above for that layout. Pair tracing cannot resolve active layers, alternate syntax or hidden commands. The separate candidate command also checks the staged files and ledger and can help diagnose a mismatch.

Record the candidate SHA-256 with the trial. The check pairs groups by active physical source, allows a personal preset name and checks each source against the same fixed outputs. A mismatch may include line numbers for suspicious text such as SHOW_KEYBOARD. Review those lines locally. Text matches by themselves cannot establish an active binding. An unsupported format, additional metadata or another device family needs manual review. Do not strip fields to make the file pass. This tool cannot find the active layout, inspect Steam globals or establish that a shortcut loaded this copy.

1. Record the prior per-game layout name and Steam Input override. Save a private copy of that layout. Use an isolated controller-monitor shortcut first. Do not overwrite Steam stock files, userdata, other games' layouts or the installed game.
2. In that shortcut's Steam controller layout editor, choose the Gamepad template for the actual controller. Use the staged VDF as the specification. Keep regular controller bindings only. Verify that the two stick outputs and trigger sides match. Keep Select and Start separate. Inspect extra, long, double and chorded commands on both inputs and remove any keyboard or Guide command from the proposed local layout. Save as a new personal per-game layout. Avoid direct writes to Steam's managed files.
3. Have Clint check **Select alone, Start alone, Select then Start, Start then Select, and both together**, releasing fully after each. Repeat a held pair. Check that no on-screen keyboard opens and no extra action repeats. Verify the gamepad layout remains active through any launcher transition. If the keyboard appears, stop and identify the active per-game, global or external mapping before making a separate proposal. Never switch to keyboard/mouse mode.
4. Only after passing the monitor check, repeat on an approved isolated game entry. Preserve the visual profile. Never treat the controller monitor as proof of legacy support.

**Rollback** — Reselect the saved per-game layout and prior override, retain the trial layout and evidence, then verify the prior behavior. No global Steam change, game config restore or file deletion is required.
