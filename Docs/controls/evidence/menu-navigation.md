# Menu navigation diagnostic

## Verified

The native menu used to discard elapsed time beyond each repeat deadline. A three-second hold could give different repeat counts even at steady polling rates. The menu now carries that time into the next interval. Each hold starts with one immediate step. The first repeat is due at 350 ms and the rest every 100 ms. A poll longer than 100 ms that crosses a deadline emits one step and starts a fresh interval.

The synthetic Down test checks the first poll at or after each deadline. Counts exclude the immediate step. The before run used the same assertions against the previous implementation.

| Poll rate (Hz) | Repeats before | Wrong polls before | Repeats after | Wrong polls after |
| ---: | ---: | ---: | ---: | ---: |
| 30 | 27 | 0 | 27 | 0 |
| 60 | 23 | 42 | 27 | 0 |
| 90 | 24 | 45 | 27 | 0 |
| 120 | 25 | 46 | 27 | 0 |
| 144 | 26 | 47 | 27 | 0 |
| 165 | 26 | 49 | 27 | 0 |
| 240 | 27 | 54 | 27 | 0 |

An in-memory Left arrow test used 11, 19, 25 and 13 ms intervals for 40 cycles. All deadlines matched. A two-second stall produced one step without a backlog. Zero, negative and infinite time steps did not advance a held repeat.

The stick test alternated near the activation threshold and near a diagonal for 40 polls over 200 ms. Each stick assignment produced 20 extra events before the change and zero after. The test also checked deliberate turns, reversal and opposing D-pad directions.

In the paused host, synthetic XInput followed all 180 expected row positions at 60 Hz. A virtual SDL stick oscillating around 60% travel changed the draft deadzone once, from 20% to 21%. Both hosts blocked further navigation for 60 held polls after Select+Start. Returning to neutral allowed the next step. Discarding the SDL draft restored 20%.

Both Release builds passed their targeted CTest runs (25 default, 27 SDL). The guarded SDL timing and recording suites passed another two and seven tests respectively. The offline reviewer passed all 18 trials and 1,552 paired samples on both archived and fresh recordings. All 18 fresh CSVs matched their archived SHA-256 hashes. Select alone produced Mission on release. Start alone and each of the three Select+Start orders produced one Pause per trial.

### Local diagnostic logs

Paths are relative to the ignored `Native/input/build/` directory on EVE.

| Run | Path |
| --- | --- |
| Before | `eve-default/menu-navigation-before-f33b5ef3343d479dad66c23f41240d32.txt` |
| Default | `eve-default/menu-navigation-after-410adcbca0e34025a7b724a4a25c0ed1.txt` |
| SDL | `eve-sdl/menu-navigation-after-be4ec05b18264081bc188bd7043ea112.txt` |
| Timing | `eve-sdl/menu-navigation-timing-9cc803f3ebcd4e2fab431ced14c1628c.txt` |
| Recording | `eve-sdl/menu-navigation-recording-707449ed534c43efb173d514c02d19e0.txt` |
| Archived review | `eve-sdl/replay-d5928e2db6c6426480e0db98211a5ce4.md` |
| Fresh review | `eve-sdl/timed recordings qc0ohok5/diagnostic.md` |

## Not verified

No physical input, live Steam overlay, game launch or visual capture. These tests cannot establish whether Steam intercepts Select+Start or opens its keyboard. The staged controller layout remains unapplied.

## Assumptions

The menu uses linear stick values after deadzone processing. A component reaches 0.50 to start navigation. It can fall to 0.40 while held. In that range a competing axis must lead by 0.10 to take over. These margins are provisional until hands-on testing. They only affect menu navigation.
