# Graphics candidates · lead integration notes

## Verified

[The INI](candidates.ini) holds complete, independent overlays on the **incident** settings. It is input for [profiles.py](profiles.py), never a replacement dgVoodoo.conf. Each key targets the named wrapper section except `game.*`, which targets one quoted setting in config.cfg. G0 reproduces the incident pair. The old “windowed” profile, **legacy-fullscreen-request**, requests fullscreen in both files.

| ID | Compare with | Request and only differences from comparison |
|---|---|---|
| G0 | Incident | Identical bytes, fullscreen requested, scaling unspecified |
| G1 | G0 | Fullscreen, `General.ScalingMode = stretched_ar` for proportional fit |
| G2 | G1 | One coordinated borderless window request. Game fullscreen 0, wrapper fullscreen and app control false, centered window, `borderless, fullscreensize` |
| G3 | G1 | DirectX resolution multiplier 2× |
| G4 | G1 | DirectX 4× MSAA |
| G5 | G1 | DirectX anisotropic filtering level 8 |

All keep VSync forced, mipmaps enabled, the incident detail, blending, fog and shadows, and the original wrapper binaries. No change to Glide. No combined quality preset yet.

### Offline verification from the graphics root

The [held Q2 shadow comparison](SHADOW_Q2.md) has its own in-memory builder and approval checklist. The six entries above and their hash file remain unchanged.

```powershell
python -B staged/graphics/test_offline.py -v
python -B staged/graphics/profiles.py 'H:\Primal Prey Recomp\Lab\incidents\20261213-161014'
```

Python 3.11 standard library only. The first command tests profile settings, bad hashes and synthetic STX layouts. The second checks all three input pins from [diagnose.py](../../diagnose.py), resolves edits in memory and checks both output hashes for every ID. [expected.sha256](expected.sha256) columns are ID, config.cfg SHA-256 and dgVoodoo.conf SHA-256. Preserve CRLF and trailing spaces. The tool has no file writer or launch function.

## Not verified

These are requests. No wrapper parse, actual display mode, sample count, internal dimensions, frame pacing or gameplay result has been observed. Today's Play-Test.cmd offers A/B only. Neither loads these candidates.

## Assumptions

### Apply only by Home Lab AI after Clint approves a specific comparison

1. Keep the installed game, Lab sources, archive, profiles, historical trials and A/B unchanged. Integrate a separate Play-Test Graphics route as [proposed](../../AGENT_COMMS/lanes/graphics-proposals.md). Never point it at an existing trial.
2. Reuse the launcher's verified restore into a **fresh** disposable folder per run. Construct the same incident input set, including incident trophies.txt and the unmodified baseline config.bak. Verify the entire initial inventory against the manifest plus incident pins before any graphics edit. Abort on drift.
3. In that route call `profiles.render(id, inputs)` with the three incident file byte strings keyed by filename. Use only an approved literal ID. Write only returned **changed** bytes into the fresh trial. Never edit by search across sections or run the wrapper control panel. Verify the entire inventory again against the incident set with only the two reviewed output hashes substituted. Abort on mismatch.
4. Retain the pre-launch archive, profile ID, requested mode, hashes, module paths, post-exit inventory and run ID with the graphics route. Only Clint starts a session using the [card](PLAY_TEST.md). Keep graphics results separate from Phase 1.

### Roll back

Stop selecting the candidate. Retain the trial and evidence. The next reference run starts from a fresh restore with G0 hashes and incident trophy hash. Compare its whole pre-launch inventory with the pinned incident set and verify the installed manifest is unchanged. If drift appears, stop and report it to the lead. Disable the Graphics choice to withdraw the experiment. No in-place restore or deletion is necessary.
