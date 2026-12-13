# Preserved settings against original.zip

## Verified

Compared the archive members directly with the files in `Lab/incidents/20261213-161014`. The archive hashes below match `Lab/manifest.json`. The only byte changes in `config.cfg` are the values on **10 of 71** setting lines. The other 61 settings, all 37 bindings, comments, order, whitespace and line endings agree. All 81 wrapper assignments agree, including the global version. Empty wrapper values are shown as *empty*.

| File | Source | Bytes | SHA-256 |
| --- | --- | ---: | --- |
| `config.cfg` | Archive | 2981 | `F64C3F15BCB2503ED21259EEFBFBC86206E1CF63DF994194E20BFA29205CCAC9` |
| `config.cfg` | Incident | 2983 | `9F579000C9C5DEE10189A96F3348E8F3A973FDA17ED72DC7BFF12663A45C94C7` |
| `dgVoodoo.conf` | Archive | 15629 | `4F627692A1B9766FC640A5E016C68BE12A211967C5088ABFB7FADF27090830FB` |
| `dgVoodoo.conf` | Incident | 15629 | `4F627692A1B9766FC640A5E016C68BE12A211967C5088ABFB7FADF27090830FB` |
| `trophies.txt` | Archive | 73 | `3819FA90E300EF33377C602E3623733E5446A8BBC4934E6A1BB366D314AF62C0` |
| `trophies.txt` | Incident | 75 | `95C7A3206CC78C76328BC07D4444435AEF3AAC5483C6F367E26180AF40AC6799` |

The incident trophy file has the entire original as a prefix and two additional bytes. Keep that state constant. The archive also contains a byte-identical backup of its own config in `config.bak`.

### config.cfg settings

| Line | Key | Original | Incident | Changed |
| ---: | --- | --- | --- | --- |
| 41 | `inp_aiming` | `"1"` | `"1"` | No |
| 42 | `inp_aiming_nload` | `"1"` | `"1"` | No |
| 43 | `inp_invertx` | `"0"` | `"0"` | No |
| 44 | `inp_inverty` | `"1"` | `"1"` | No |
| 45 | `inp_joystick` | `"0"` | `"0"` | No |
| 46 | `inp_lightgun` | `"0"` | `"0"` | No |
| 47 | `inp_calibratelightgun` | `"0"` | `"0"` | No |
| 48 | `inp_ffeedback` | `"0"` | `"0"` | No |
| 49 | `inp_msmoothing` | `"0"` | `"0"` | No |
| 50 | `inp_msensitivity` | `"77"` | `"77"` | No |
| 51 | `inp_jsensitivity` | `"127"` | `"127"` | No |
| 52 | `inp_jdeadz_x` | `"0"` | `"0"` | No |
| 53 | `inp_jdeadz_y` | `"0"` | `"0"` | No |
| 54 | `inp_slope` | `"1.000000"` | `"1.000000"` | No |
| 58 | `sys_data` | `"home"` | `"home"` | No |
| 59 | `sys_exec` | `"prefs\\dinoprefs.txt"` | `"prefs\\dinoprefs.txt"` | No |
| 60 | `last_episode` | `"1"` | `"1"` | No |
| 61 | `last_mission` | `"1"` | `"2"` | **Yes** |
| 62 | `last_hunter` | `"Dino Hunter"` | `"Dino Hunter"` | No |
| 63 | `ambient_animals` | `"0"` | `"1"` | **Yes** |
| 64 | `game_res_width` | `"640"` | `"1152"` | **Yes** |
| 65 | `game_res_height` | `"480"` | `"864"` | **Yes** |
| 66 | `game_default_quality` | `"0"` | `"0"` | No |
| 67 | `game_mouse_sensitivity` | `"1"` | `"1"` | No |
| 71 | `gfx_fullscreen` | `"1"` | `"1"` | No |
| 72 | `gfx_treedensity` | `"1"` | `"3"` | **Yes** |
| 73 | `gfx_treepop` | `"20"` | `"46"` | **Yes** |
| 74 | `gfx_landpop` | `"8"` | `"18"` | **Yes** |
| 75 | `gfx_wallpop` | `"250"` | `"250"` | No |
| 76 | `gfx_treesmipmapped` | `"1"` | `"1"` | No |
| 77 | `gfx_landmipmapped` | `"1"` | `"1"` | No |
| 78 | `gfx_texturequality` | `"2"` | `"2"` | No |
| 79 | `gfx_overlaypersistence` | `"4000"` | `"4000"` | No |
| 80 | `gfx_spriteperspective` | `"0"` | `"0"` | No |
| 81 | `gfx_backgroundquality` | `"2"` | `"2"` | No |
| 82 | `gfx_animationquality` | `"1"` | `"1"` | No |
| 83 | `gfx_wbuffering` | `"1"` | `"1"` | No |
| 84 | `gfx_depthbuffer16bit` | `"0"` | `"0"` | No |
| 85 | `gfx_alphasprites` | `"1"` | `"1"` | No |
| 86 | `gfx_softsprites` | `"1"` | `"1"` | No |
| 87 | `gfx_fog` | `"1"` | `"1"` | No |
| 88 | `gfx_software` | `"0"` | `"0"` | No |
| 89 | `gfx_wireframe` | `"0"` | `"0"` | No |
| 90 | `gfx_texdetail` | `"0"` | `"1"` | **Yes** |
| 91 | `gfx_colorkeying` | `"0"` | `"0"` | No |
| 92 | `gfx_softwarelight` | `"1"` | `"1"` | No |
| 93 | `gfx_fastscopes` | `"0"` | `"0"` | No |
| 94 | `gfx_amountofdetail` | `"100"` | `"100"` | No |
| 95 | `gfx_skysprites` | `"0"` | `"0"` | No |
| 96 | `gfx_cloudlayers` | `"0"` | `"0"` | No |
| 97 | `gfx_bitdepth` | `"16"` | `"16"` | No |
| 98 | `gfx_treelod` | `"40"` | `"40"` | No |
| 99 | `gfx_shadowstatics` | `"0"` | `"0"` | No |
| 100 | `gfx_shadowactors` | `"0"` | `"1"` | **Yes** |
| 101 | `gfx_shadowtree` | `"0"` | `"0"` | No |
| 102 | `gfx_shadowquality` | `"1"` | `"1"` | No |
| 103 | `gfx_terrainblending` | `"0"` | `"1"` | **Yes** |
| 104 | `gfx_driver_guid` | `"00000000000000000000000000000000"` | `"00000000000000000000000000000000"` | No |
| 105 | `gfx_res` | `"640 480"` | `"640 480"` | No |
| 106 | `gfx_filter` | `"Trilinear"` | `"Trilinear"` | No |
| 110 | `snd_enabled` | `"1"` | `"1"` | No |
| 111 | `snd_3denabled` | `"1"` | `"1"` | No |
| 112 | `snd_music` | `"1"` | `"1"` | No |
| 113 | `snd_voice` | `"0"` | `"0"` | No |
| 114 | `snd_3dsoftware` | `"1"` | `"1"` | No |
| 115 | `snd_8bitquality` | `"0"` | `"0"` | No |
| 116 | `snd_3dresolution` | `"50"` | `"50"` | No |
| 117 | `snd_maxsamebuffers` | `"4"` | `"4"` | No |
| 118 | `snd_idleremovetime` | `"0"` | `"0"` | No |
| 119 | `snd_driver` | `""` | `""` | No |
| 123 | `cfg_sysprofile` | `"-1"` | `"-1"` | No |

### config.cfg bindings

| Line | Key | Original | Incident | Changed |
| ---: | --- | --- | --- | --- |
| 4 | `w` | `"forward" ""` | `"forward" ""` | No |
| 5 | `s` | `"back" ""` | `"back" ""` | No |
| 6 | `a` | `"left" ""` | `"left" ""` | No |
| 7 | `d` | `"right" ""` | `"right" ""` | No |
| 8 | `left` | `"tleft" ""` | `"tleft" ""` | No |
| 9 | `right` | `"tright" ""` | `"tright" ""` | No |
| 10 | `down` | `"ldown" ""` | `"ldown" ""` | No |
| 11 | `up` | `"lup" ""` | `"lup" ""` | No |
| 12 | `lshift` | `"walktoggle" ""` | `"walktoggle" ""` | No |
| 13 | `return` | `"use" "Use Item"` | `"use" "Use Item"` | No |
| 14 | `mouse1` | `"use" "Use Item"` | `"use" "Use Item"` | No |
| 15 | `mouse2` | `"use2" "scopenext"` | `"use2" "scopenext"` | No |
| 16 | `lctrl` | `"crouch" ""` | `"crouch" ""` | No |
| 17 | `esc` | `"exit" ""` | `"exit" ""` | No |
| 18 | `tab` | `"showmission" ""` | `"showmission" ""` | No |
| 19 | `f1` | `"showhelp" ""` | `"showhelp" ""` | No |
| 20 | `r` | `"reload" ""` | `"reload" ""` | No |
| 21 | `q` | `"claim" ""` | `"claim" ""` | No |
| 22 | `f` | `"scopenext" ""` | `"scopenext" ""` | No |
| 23 | `e` | `"weapnext" ""` | `"weapnext" ""` | No |
| 24 | `1` | `"set weapon TrankPistol" ""` | `"set weapon TrankPistol" ""` | No |
| 25 | `2` | `"set weapon Shotgun" ""` | `"set weapon Shotgun" ""` | No |
| 26 | `3` | `"set weapon sonicgun" ""` | `"set weapon sonicgun" ""` | No |
| 27 | `4` | `"set weapon ElectronGun" ""` | `"set weapon ElectronGun" ""` | No |
| 28 | `5` | `"set weapon TrankRifle" ""` | `"set weapon TrankRifle" ""` | No |
| 29 | `6` | `"set weapon ShrinkRay" ""` | `"set weapon ShrinkRay" ""` | No |
| 30 | `7` | `"set weapon Highpowerrifle" ""` | `"set weapon Highpowerrifle" ""` | No |
| 31 | `8` | `"set weapon FoamGun" ""` | `"set weapon FoamGun" ""` | No |
| 32 | `9` | `"set weapon stasisgun" ""` | `"set weapon stasisgun" ""` | No |
| 33 | `0` | `"set weapon railgun" ""` | `"set weapon railgun" ""` | No |
| 34 | `m` | `"set weapon TSU" ""` | `"set weapon TSU" ""` | No |
| 35 | `c` | `"set weapon callbox" ""` | `"set weapon callbox" ""` | No |
| 36 | `x` | `"set weapon bait" ""` | `"set weapon bait" ""` | No |
| 37 | `i` | `"set weapon StasisMine" ""` | `"set weapon StasisMine" ""` | No |
| 38 | `b` | `"usebinoculars" ""` | `"usebinoculars" ""` | No |
| 39 | `t` | `"usethermal" ""` | `"usethermal" ""` | No |
| 40 | `n` | `"usenightvision" ""` | `"usenightvision" ""` | No |

### dgVoodoo.conf by section

| Line | Key | Original | Incident | Changed |
| ---: | --- | --- | --- | --- |
| 7 | `Global.Version` | `0x270` | `0x270` | No |
| 20 | `General.OutputAPI` | `bestavailable` | `bestavailable` | No |
| 21 | `General.Adapters` | `all` | `all` | No |
| 22 | `General.FullScreenOutput` | `default` | `default` | No |
| 23 | `General.FullScreenMode` | `true` | `true` | No |
| 24 | `General.ScalingMode` | `unspecified` | `unspecified` | No |
| 25 | `General.ProgressiveScanlineOrder` | `false` | `false` | No |
| 26 | `General.EnumerateRefreshRates` | `false` | `false` | No |
| 28 | `General.Brightness` | `100` | `100` | No |
| 29 | `General.Color` | `100` | `100` | No |
| 30 | `General.Contrast` | `100` | `100` | No |
| 31 | `General.InheritColorProfileInFullScreenMode` | `false` | `false` | No |
| 33 | `General.KeepWindowAspectRatio` | `true` | `true` | No |
| 34 | `General.CaptureMouse` | `false` | `false` | No |
| 35 | `General.CenterAppWindow` | `false` | `false` | No |
| 86 | `GeneralExt.DesktopResolution` | *empty* | *empty* | No |
| 87 | `GeneralExt.DesktopBitDepth` | *empty* | *empty* | No |
| 88 | `GeneralExt.DeframerSize` | `1` | `1` | No |
| 89 | `GeneralExt.ImageScaleFactor` | `1` | `1` | No |
| 90 | `GeneralExt.DisplayROI` | *empty* | *empty* | No |
| 91 | `GeneralExt.Resampling` | `bilinear` | `bilinear` | No |
| 92 | `GeneralExt.FreeMouse` | `false` | `false` | No |
| 93 | `GeneralExt.WindowedAttributes` | *empty* | *empty* | No |
| 94 | `GeneralExt.Environment` | *empty* | *empty* | No |
| 95 | `GeneralExt.EnableGDIHooking` | `false` | `false` | No |
| 116 | `Glide.VideoCard` | `voodoo_banshee` | `voodoo_banshee` | No |
| 117 | `Glide.OnboardRAM` | `16` | `16` | No |
| 118 | `Glide.MemorySizeOfTMU` | `4096` | `4096` | No |
| 119 | `Glide.NumberOfTMUs` | `1` | `1` | No |
| 120 | `Glide.TMUFiltering` | `appdriven` | `appdriven` | No |
| 121 | `Glide.DisableMipmapping` | `false` | `false` | No |
| 122 | `Glide.Resolution` | `unforced` | `unforced` | No |
| 123 | `Glide.Antialiasing` | `appdriven` | `appdriven` | No |
| 125 | `Glide.EnableGlideGammaRamp` | `true` | `true` | No |
| 126 | `Glide.ForceVerticalSync` | `true` | `true` | No |
| 127 | `Glide.ForceEmulatingTruePCIAccess` | `false` | `false` | No |
| 128 | `Glide.16BitDepthBuffer` | `false` | `false` | No |
| 129 | `Glide.3DfxWatermark` | `false` | `false` | No |
| 130 | `Glide.3DfxSplashScreen` | `false` | `false` | No |
| 131 | `Glide.PointcastPalette` | `false` | `false` | No |
| 132 | `Glide.EnableInactiveAppState` | `false` | `false` | No |
| 145 | `GlideExt.DitheringEffect` | `pure32bit` | `pure32bit` | No |
| 146 | `GlideExt.Dithering` | `forcealways` | `forcealways` | No |
| 147 | `GlideExt.DitherOrderedMatrixSizeScale` | `0` | `0` | No |
| 159 | `DirectX.DisableAndPassThru` | `false` | `false` | No |
| 161 | `DirectX.VideoCard` | `geforce_fx_5700_ultra` | `geforce_fx_5700_ultra` | No |
| 162 | `DirectX.VRAM` | `128` | `128` | No |
| 163 | `DirectX.Filtering` | `appdriven` | `appdriven` | No |
| 164 | `DirectX.DisableMipmapping` | `false` | `false` | No |
| 165 | `DirectX.Resolution` | `unforced` | `unforced` | No |
| 166 | `DirectX.Antialiasing` | `appdriven` | `appdriven` | No |
| 168 | `DirectX.AppControlledScreenMode` | `true` | `true` | No |
| 169 | `DirectX.DisableAltEnterToToggleScreenMode` | `true` | `true` | No |
| 171 | `DirectX.BilinearBlitStretch` | `false` | `false` | No |
| 172 | `DirectX.PhongShadingWhenPossible` | `false` | `false` | No |
| 173 | `DirectX.ForceVerticalSync` | `true` | `true` | No |
| 174 | `DirectX.dgVoodooWatermark` | `false` | `false` | No |
| 175 | `DirectX.FastVideoMemoryAccess` | `false` | `false` | No |
| 239 | `DirectXExt.AdapterIDType` | *empty* | *empty* | No |
| 240 | `DirectXExt.VendorID` | *empty* | *empty* | No |
| 241 | `DirectXExt.DeviceID` | *empty* | *empty* | No |
| 242 | `DirectXExt.SubsystemID` | *empty* | *empty* | No |
| 243 | `DirectXExt.RevisionID` | *empty* | *empty* | No |
| 245 | `DirectXExt.DefaultEnumeratedResolutions` | `all` | `all` | No |
| 246 | `DirectXExt.ExtraEnumeratedResolutions` | *empty* | *empty* | No |
| 247 | `DirectXExt.EnumeratedResolutionBitdepths` | `all` | `all` | No |
| 249 | `DirectXExt.DitheringEffect` | `pure32bit` | `pure32bit` | No |
| 250 | `DirectXExt.Dithering` | `forcealways` | `forcealways` | No |
| 251 | `DirectXExt.DitherOrderedMatrixSizeScale` | `0` | `0` | No |
| 252 | `DirectXExt.DepthBuffersBitDepth` | `appdriven` | `appdriven` | No |
| 254 | `DirectXExt.MaxVSConstRegisters` | `256` | `256` | No |
| 256 | `DirectXExt.MSD3DDeviceNames` | `false` | `false` | No |
| 257 | `DirectXExt.RTTexturesForceScaleAndMSAA` | `true` | `true` | No |
| 258 | `DirectXExt.SmoothedDepthSampling` | `true` | `true` | No |
| 259 | `DirectXExt.DeferredScreenModeSwitch` | `false` | `false` | No |
| 260 | `DirectXExt.PrimarySurfaceBatchedUpdate` | `false` | `false` | No |
| 282 | `Debug.Info` | `enable` | `enable` | No |
| 283 | `Debug.Warning` | `enable` | `enable` | No |
| 284 | `Debug.Error` | `enable` | `enable` | No |
| 285 | `Debug.MaxTraceLevel` | `0` | `0` | No |
| 287 | `Debug.LogToFile` | `false` | `false` | No |

## Not verified

The incident folder has no independent copy of `config.bak` or `Prefs/`. No comparison of those historical files is possible here. Persisted strings alone cannot show the runtime values, selected hunt, effective display mode or when a value was last rewritten.

## Assumptions

Use this snapshot as the common starting point for the [bisect](BISECT_PLAN.md). Treat resolution as one width and height pair. Hold `gfx_res` fixed. Treat `last_mission` as saved selection until observed in play.
