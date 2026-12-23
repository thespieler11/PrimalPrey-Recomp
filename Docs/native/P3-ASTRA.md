# P3 gameplay evidence

Base edd46d30. Addresses below are image VAs. The playtest PrimalPrey.exe
(SHA-256 ca9615baccdb46cd553a1d9a8737570ff45c073c0525676a290740a31660cc4a)
differs from the private 1.0.0.1 oracle
(4fe6aeb880f424ba67b0a06dfe65e13bc359b21d5f4b3f549cfb9642bb1b6278).
Compared the relevant code read-only. The scale lookup, weapon constants and
charge logic, deployments, scent and initial wind writes agree.

## 1. Hit materials

SDinosaur initializes 1.0 at 0x44B933, queries 0x404320 by material and UV
at 0x44B9BB, parses the result and multiplies the projectile amount at
0x44BA0B..14. The per-part values live in STEX region tags. These are all
DamageScale tags across the 73 staged animal STX files, in file order.
Region numbers start at zero.

| File | Regions | Values |
| --- | --- | --- |
| gas_m_body.stx | 0, 1 | 0, 0.25 |
| gas_m_shell.stx and gas_m_shell_a.stx | 0 in each | 0 |
| sty_m.stx | 1 through 8 | 5, 5, 2, 1.5, 0.1, 0, 0, 0.1 |

The existing actor bounding box selects a candidate. The incoming pellet
segment intersects the last drawn pose to recover the nearest triangle UV.
Missing tags or no triangle intersection use 1.0. The collision envelope and
the existing midpoint projectile roll remain approximations. See
actor_damage.hpp, field_runtime_tests.cpp and menus_saves_tests.cpp.
Damage and sleep use the scaled amount. The type 3 and 4 paths do not
read it (0x44BD74..44BE79). Shrink uses the scaled amount in the numerator
and the material scale in the denominator (0x44BF87..44BF9F).

## 2. Ammo

SDWBase sets +180 to zero at 0x45ED91. Foam calls it at 0x463766 and
writes interval 0.7 s, reload duration 4.5 s, capacity/current 10/10,
mode 1 at 0x463872..A6. Zero spares means no reload (0x460218..1F).
The energy guns start full at 1, have no usable clip or reserve, and do
not use manual clip reload. Zero intervals are explicit.

| Weapon | Constructor writes | Seconds to full | Start cost | Drain per second | Interval in seconds |
| --- | --- | ---: | ---: | ---: | ---: |
| Electron | 0x462C9C..2D1E | 10 | 0.1 | 0.1 | 0 |
| Rail | 0x463C66..B4 | 12 | 1 | 0 | 0 |
| Shrink | 0x46564C..B4 | 15 | 0.2 | 0.15 | 0 |
| Sonic | 0x4660FF..614D | 18 | 0.15 | 0 | 0.75 |
| Stasis | 0x466342..90 | 20 | 1 | 0 | 0.5 |

Charge adds dt / [+128] capped at 1 outside active fire (0x46012B..19B).
The start gate is at 0x461ED6, subtraction at 0x462A09, continuous drain
at 0x460AE0..B3D and the 0.2 s Electron/Shrink pulse at 0x460D1D..85.
field_runtime_tests.cpp exercises the five charge profiles and Foam exhaustion.

## 3. Equipment

Bait and mine project 5 units and scatter each horizontal component by
up to 2 before probing terrain (0x441B1B..1C75 and 0x442E3E..2F63,
symmetric jitter at 0x42C8E0). Inventory starts at three bait and one mine.
SMineItem has a 5 s arming countdown (0x4431DD..326B), compares a self-dot
product against 250.0 (0x4437AC..CB, double at 0x5C1D68), and delivers type 3,
amount 0.5 (0x44388B..BD). Cover Scent sets the player scent profile to zero
from 0.1 (0x4B6D26..43). The hunt uses SWeather's initial +Z vector of
length 7 (0x4D5230..4F). Dynamic wind changes are outside this pass.

The original bait decision rule remains unresolved. Idle and wandering
animals follow the nearest bait within their species scent range using
the existing walking AI. Threats can interrupt pursuit. The session tests
cover placement limits, attraction, masking, blast timing and reset.

## 4 and 5. Extraction and trophy

Smoke exercises the live renderer and mission adapter offscreen. The
harness positions the hunter for aim, inspection and return, and injects
controller and claim inputs internally. The mission must stay active
through downing and claim. The claimed animal leaves rendering, radar,
simulation and shot targets. The profile must gain a single matching
trophy and the advertised payout only upon returning to the spawn portal.
The old test dropped sex when filtering targets, then substituted a
12,000 lb T-Rex when Mission12 failed. It now fails on missing completion.

The inspection uses screens.scr lines 550-555 and the executable's sex,
species, integer weight, optional reward and button wording at
0x450A03..450B06. The original exit and completion prompts are at
screens.scr lines 452-465. The animated time portal uses the stock
time portal.SSM and its loop and open clips. The claim effect is pitched
-90 degrees, raised 2 units (0x4253C8..425421) and scaled by species
(0x425577..4256F1). Troodon uses 0.5, Gastonia 1, Utahraptor and
Styracosaurus 1.5, Iguanodon and Quetzalcoatlus 2, Triceratops,
Lambeosaurus and TRex 3. The spawn portal yaw is 90 degrees at 0x4CD1BF.
STimePortal checks squared distance <400 for the nearby dialog and <16
for entry (0x4CD39B..4CD456, constants 0x5C1634 and 0x5C4370). Native
entry requires the objectives to be claimed. Initial spawn inside the
portal suppresses the exit prompt.

## 6. Keys

The command names are at 0x5F746C (claim), 0x5F7458 (weapnext) and
0x5F7494 (crouch). The playtest config.cfg gives the physical bindings
on lines 13-17, 26, 30 and 44-49. Q claims, E cycles weapons, Return
uses the active item, Left Ctrl crouches, C selects Call Box, X selects
bait and I selects the mine. Use spends one item. Native restores the
equipped gun on release. Only the keyboard defaults are addressed here.

## Files and checks

All paths in this table are relative to Native.

| Item | Implementation | Verification |
| --- | --- | --- |
| Damage | renderer/actor_damage.hpp, core/shot_trace.hpp, core/wildlife.hpp, core/field_session.hpp, main.cpp | tests/field_runtime_tests.cpp, tests/menus_saves_tests.cpp, live material binding in smoke |
| Ammo | core/field_weapon.hpp, main.cpp | tests/field_runtime_tests.cpp |
| Gear | core/field_session.hpp, renderer/field_runtime.hpp, renderer/game_loop.hpp, renderer/live_subsystem_hooks.hpp, main.cpp | tests/field_session_tests.cpp, smoke selection, hold and release |
| Claim and return | core/field_session.hpp, renderer/field_runtime.hpp, renderer/game_loop.hpp, renderer/actor_playback.hpp, renderer/live_subsystem_hooks.hpp, renderer/authentic_ui_hud.hpp, audio/live_audio_hud_integration.cpp, main.cpp | tests/field_session_tests.cpp, offscreen smoke |
| Caption | ui/live_menu_integration.cpp, main.cpp | smoke compares the saved species, individual weight and mission against inspection |
| Keys | app/app_settings.hpp, app/input_controls.hpp, app/win32_input.hpp, renderer/walk_device.hpp, renderer/authentic_ui_hud.hpp, main.cpp | tests/app_shell_tests.cpp, config.cfg, Options capture |

The scratch x64 cache points to another lane. Creating an isolated build
under it was denied. MSVC Release used Native/build/x64 in the Astra
worktree with PREY_VERIFY_HOME set to H:\PP-playtest-unified\Home and a
writable TEMP under Native/build. The lock reported NOT_GAMING before
each build, CTest and hidden smoke invocation. No desktop input was sent.

### Final verification

* The Release build passed. Existing warnings C4244 and C4715 remain.
* CTest ran all 91 tests. 83 passed. Eight Python oracle checks failed at
  import, two missing pefile and six missing capstone. The failed tests
  were clocks_synthetic, clock_sites, rtti_coverage, oracle_compare,
  start_height_compare, motion_compare, tick_compare and world_batch_compare.
* Hidden --smoke exited 0. The spawn audit passed 32/32. The held Use test
  left two bait, zero mines, Cover Scent active and the gun magazine unchanged.
  Each world model had one batch.
* Styracosaurus Rodeo took three tranquilizer hits. Sleep reached 496.286
  with health still 1324. Inspection showed male Styracosaurus, 5425 lbs
  and $500. After claim the portal was 373.842 units away. The claim and
  return portals each submitted one batch. At 12.1407 units the hunt was
  still active. Entry produced one trophy and increased credits from 0 to
  500. The Trophy Room caption matched the claim. The stock background
  remains static. This does not migrate previously saved trophy records.

Local logs are release.log, ctest-p3.log and smoke-stderr.log in the
Astra build folder. The p3-verify folder contains 05a_inspection.bmp,
05b_claim.bmp, 05c_return.bmp, 05b_post_hunt.bmp, 06_trophy_room.bmp
and 07_options.bmp. These are local verification outputs.
