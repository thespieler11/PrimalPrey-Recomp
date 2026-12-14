# December crash · Play-Test cards for Clint

## Verified

**Only Phase 1 is scheduled.** Clint launches [Play-Test.cmd](../../Play-Test.cmd) from `H:\Primal Prey Recomp`. The A and B choices use the same pinned incident settings and trophy data. They select routes. Neither choice selects a settings variant. The [current card](../../PHASE-1.md) takes precedence if the launcher changes.

The [dump analysis](../../TRIAGE.md) ties the invalid read to a saved triangle index in the game's edge clipper. The surrounding calls suggest shadow texture generation. [Ten stored game values](SETTINGS.md) changed, including actor shadows. The wrapper config and bindings agree byte for byte.

## Not verified

No attempt or settings variant was run by this lane. The active mission, elapsed gameplay and trigger in December are unknown. Even a full 90 seconds may miss an intermittent crash. The process ran about 191 seconds including startup and menus. The original incident has no reliable gameplay clock.

## Assumptions

### Clint · first two attempts

- [ ] Leave blank Notepad open for both. Keep the launcher console open. Leave every option alone. Never open the test EXE directly.
- [ ] Choose **A**. Note the run ID. Select **Styracosaurus Rodeo**. Start the clock when movement becomes possible. Stop and report if the launcher fails or the hunt is unavailable.
- [ ] Walk straight forward with W from 0–10 s. Release it and keep facing forward. Stay in game at 30 s. Back up with S from 60–70 s. Release it. At 90 s exit the hunt and quit normally.
- [ ] **Only after A closes cleanly**, choose **B** in a fresh launch. Repeat the same route. At 30 s Alt+Tab once to Notepad. Return with Alt+Tab at 35 s. Keep the clock running. Note picture, input and sound on return.
- [ ] Stop on a crash, freeze, failed return or unexpected interruption. Report the attempt before any retry. Never count menu time. No file upload needed.

For each run send the lead these three lines.

```text
Verified — run ID, A/B, card, mission seen, seconds in play, last action, picture/input/sound, outcome
Not verified — anything missed, including uncertain timing or whether the intended change took effect
Assumptions — suspected cause if any, kept separate from observations
```

### Lead · choose a route before changing settings

1. Match the run to `Lab/runs/<ID>/session.json`, `before.json`, `pre-launch.zip`, `after.json`, `faults.json` and any warnings. Check build, expected input hashes and post-run rewrites. Match application error by process, path and time. Deduplicate WER by report ID. A missing event, launcher failure, interrupted run, unexpected switch or settings drift needs review. Never score these as clean controls.
2. Count **December matches** only for this build, `C0000005`, `PrimalPrey.exe+00128DCA`. Compare access direction, failing address and frames when available. Another index could produce another address. Keep `D3DIM700.DLL+0000884F`, hangs, black screens, lost audio and other sites in separate records.
3. **A matches or a match occurs before switching** — after review request another A. A repeated A match gives a route without an intentional switch. **Only B matches after switching** — after review repeat B then A at the incident settings. Prefer B for later comparisons if the pattern repeats. Report observed timing to main. Main owns focus analysis.
4. **Neither matches** — keep the incident settings. After approval repeat the pair in reverse order. If still clean, propose changing only duration to 210 s for a fresh pair, holding position from 90–210 s and moving normal exit to 210 s. Log exit-only faults separately. If still clean, collect the original scenario from Clint before trying more settings. Do not start a settings sweep without a repeatable match.

### Clint · later cards only when the lead supplies one

- [ ] Confirm the lead's named card, route and timer. If the expected profile is unavailable, stop. Never edit settings in the menu to simulate a card.
- [ ] Use the same Play-Test steps above for the assigned route, same mission and same duration. Note visible actors, shadows, scenery and the moment anything changes. Keep viewpoint and movement fixed. On S9, record the initial mission highlight before selecting the same hunt manually.
- [ ] Report the three lines above. Stop on failure. Wait for review before relaunching. A lower setting is temporary diagnostic evidence and never a release recommendation.

### Lead · ordered single-variable comparisons

After Clint approves a card, use the [staged deltas and rollback instructions](../../staged/stability/README.md). Keep the same launcher, machine, wrapper and DLLs, game build, incident trophies, bindings, other settings, environment, timing and route for every comparison. Hold `gfx_fullscreen=1`, `gfx_res="640 480"`, static and tree shadows off and shadow quality 1. Return to a fresh incident control for each row. No rows accumulate.

**Only S1 directly tests whether the actor-shadow switch is necessary.** A repeat of the same clipper failure with the switch demonstrably off would rule out that requirement for this route. Check visible shadows and pre/post values. If the setting was ignored or rewritten, the result is inconclusive. A repeat in another shadow pass could still implicate shared projection code. Clean off runs bracketed by matching on runs support a dependency, without identifying the bad writer. A [native flip failure](WER_CORRELATION.md) counts separately.

Use rank order below. Staged IDs and hashes stay unchanged. The [producer trace](VERTEX_PRODUCER.md) favors testing the projected actor population before general scenery and texture cost.

| Rank | Card | Sole change from incident | Why this comparison |
| ---: | --- | --- | --- |
| 1 | S1 | `gfx_shadowactors` 1 → 0 | With statics already off, the [decoded gate](SHADOW_QUEUE.md) would admit neither type if the change reached it. |
| 2 | S2 | `ambient_animals` 1 → 0 | With shadows restored, vary the potential caster population. Record encounters. A match rules out needing ambient animals if the change took effect. |
| 3 | S3 | `game_res_width` and `game_res_height` 1152×864 → 640×480 | Test screen-size dependence against the separate 64 × 64 target hypothesis. One 4:3 request. Never mix dimensions. Check rewrites. Bounds alone cannot prove internal size. |
| 4 | S6 | `gfx_treedensity` 3 → 1 | Change scene population with animal settings fixed. A contrast could reflect visibility or workload. Tree shadows remain off. |
| 5 | S7 | `gfx_treepop` 46 → 20 | Test distance-dependent scene turnover at fixed density. Record changes in what enters view. |
| 6 | S8 | `gfx_landpop` 18 → 8 | Broader visibility control. More scene differences make a shadow-specific inference weaker. |
| 7 | S4 | `gfx_terrainblending` 1 → 0 | Test surface rendering cost. No direct connection to the indexed face gather was found. |
| 8 | S5 | `gfx_texdetail` 1 → 0 | Broad texture workload control. The shadow surface uses a separate size table. |
| 9 | S9 | `last_mission` 2 → 1 | Saved selection only. If selecting the same hunt normalizes the value, mark the gameplay contrast unconfirmed. |

**Decision rule.** For a row, compare incident → variant, then variant → incident in fresh copies. Each arrow denotes a separate attempt subject to the stop and review rule. Record matches per valid attempt, actual seconds to fault or clean exit, and any other outcome. Compare like exposure. Two matching controls and two clean variants justify a candidate for more repeats. Pause the sweep and repeat that contrast before attributing causality. A matching variant weakens necessity. If controls stop reproducing, pause and re-establish the route. Mixed results remain inconclusive.

**If a single setting does not separate the runs**, test an interaction only after a new proposal and approval. For example, compare shadows on vs off at a fixed ambient setting, then repeat at the other ambient setting. Walk the four combinations in order (1,1) → (0,1) → (0,0) → (1,0) → (1,1), changing one value at a time. Compare adjacent runs, reverse the order and restore the incident control. Keep other variables fixed. Do not combine unrelated quality changes.

**Exit criterion.** A diagnostic bypass cannot close the issue. Any future correction must repeat the reproducer with incident visuals restored, preserve the route's image quality and progress, and pass separate regression checks for both signatures. Record actual counts and remaining uncertainty.
