# TangerineTrees

OpenGL terrain inspection and remaster plugin for Starsiege: Tribes 1.40 (AfterHope 1.41 `Tribes.exe`, OpenGL only). Companion project to [MarmaladeSkies](https://github.com/shadohT1/MarmaladeSkies).

| Stock | TangerineTrees |
|---|---|
| ![A hall inside the Raindance base in stock Tribes](https://shadoht1.github.io/TangerineTrees/img/rpgwater-hall_stock.webp) | ![The same hall with TangerineTrees](https://shadoht1.github.io/TangerineTrees/img/rpgwater-hall_new.webp) |

The [comparison page](https://shadoht1.github.io/TangerineTrees/) has more. Its pictures use the `quality` preset with stronger bloom, light bounce and reflections and a cool colour grade. The plugin starts in the lighter `balanced` preset.

## Requirements

- Tribes 1.40 with the AfterHope 1.41 `Tribes.exe`, in OpenGL mode.
- 1.5 GB of free disk space for the textures, and as much again for the ZIP until you delete it.
- A graphics card with OpenGL 3.3. Reflections need OpenGL 4.3. Bloom and reflections also need a driver that gives the game's picture an alpha channel.

So far it has been tested on one graphics card only, an AMD Radeon RX 7800 XT. If you run it on an NVIDIA or Intel card, please [say how it went](https://github.com/shadohT1/TangerineTrees/issues).

## Install

1. Download `TangerineTrees-v1.0.0.zip` from [Releases](https://github.com/shadohT1/TangerineTrees/releases). A first install needs this full ZIP. Use it too when upgrading from v0.6.5 to get the new building textures, colour grades and menu. From v0.7.0 or later the small `TangerineTrees-v1.0.0-update.zip` is enough: it holds the DLL, the changed files of `buildings\`, the menu script and the weather sounds, and goes in the same places. From before v0.7.3, also save [`hud.cs`](https://github.com/shadohT1/TangerineTrees/raw/v1.0.0/config/libs/std.hud/hud.cs) over the one in `config\libs\std.hud\`.
2. With Tribes closed, extract `TangerineTrees.dll` and the `TangerineTrees\` folder (`textures\`, `detail\`, `buildings\` and `luts\`) into your Tribes `plugins\` folder. For the optional menu, copy the ZIP's `config\` contents into the game's `config\` folder. For the new rain and snow sounds, copy the ZIP's `base\sound\` folder into the game's `base\` folder; delete those three files to get the game's own sounds back.
3. Start Tribes 1.40 in OpenGL mode — remastered terrain starts enabled automatically (`Mode 5`, `balanced` preset). Use `TangerineTrees::NextPreset();` to switch presets, `TangerineTrees::Save();` to persist, or `TangerineTrees::Disable();` to return to stock.

### In-game menu

For the highest visual quality, choose **Terrain → Preset → quality (8 of 9)** or run `TangerineTrees::Preset("quality");`. Close the menu or run `TangerineTrees::Save();` to keep it. The startup default remains `balanced`.

Quality uses full-resolution textures, up to 16× anisotropic filtering, building and shape lighting, FXAA, 60% ambient occlusion, 40% sun and hill shadows, 100% light bounce, 75% reflections, and a 20% tone curve. These effects can cost frame time. Your colour grade, soft particles and per-effect bloom settings stay intact. Cycling out of Quality restores the shared lighting and post-processing settings from before you selected it in that session.

Copy `config\Modules\TerrainPicker.acs.cs` into your Tribes `config\Modules\` folder, and the `config\libs\` folder into `config\libs\`. It needs a config with LastHope's `Core\Hud.cs`.

- `Alt+T` opens or closes the menu. Closing it saves your settings.
- Up and down choose a line; left and right change it while you watch the terrain behind it.
- Under the binds in Options you can set your own keys for **Terrain menu**, **Terrain remaster on/off** and **Next terrain preset**. Once you use your own **Terrain menu** key, Alt+T stops opening the menu.

With the zip's `config\libs\` folder copied to your Tribes `config\libs\`, the menu is a window with tabs that also works with the mouse: click a tab, the `<` `>` arrows or a `[x]` box, or drag a slider. The line under the settings explains the selected one. To set an exact value, type it in the units the line shows (75 for 75 percent) and press Enter; while the menu is open the number keys go to it. That folder holds the parts of [t1-script-libs](https://github.com/tr1bes/t1-script-libs) the window uses (MIT licence, in the folder), with two changes: its sliders cost nothing while the menu is closed, and they can still be dragged after you leave a game and load another map. A full t1-script-libs install from December 2026 or later works too (an older one gives the plain list), but until it includes [the slider fix](https://github.com/tr1bes/t1-script-libs/pull/2), its sliders cannot be dragged after you leave a game, until you restart Tribes. Without it, the menu is a plain list worked by the arrow keys.

| Tab | Settings |
|---|---|
| Terrain | remaster on/off, preset, picmip, saturation, shadow lift, anisotropy |
| Ground | ground detail, normal maps, lighting, valley shading, sky fill, hill shadows, ground drop |
| Lines | slope facets, fold lines, square grid |
| Fog | sky colour fog, near mist, haze bank, fog follows sky, old horizon clamp, rain and snow |
| Buildings | building remaster, relief, shine, lamp highlights, sunlit relief, anti-tiling, detail range, shape lighting, shape sky fill, shape sheen, shape rim light |
| Screen | bloom, bloom per effect, building glow, smoothing (FXAA), sharpen, ambient occlusion and its radius, sun shadows, sun shafts, soft particles, AO, bloom and building debug views |
| Colour | tone curve, colour grade (a look from `plugins\TangerineTrees\luts`), grade strength, light bounce, reflections, and a debug view of each |

**Bloom per effect** on the Screen tab opens a screen of sliders, one section at a time (the **Show** line steps through them):

| Section | What it holds |
|---|---|
| Seen this game | the glowing effects drawn since the game started, newest first: fire a weapon, then open it to find what that weapon drew |
| Weapons | one slider per weapon (disc launcher, plasma gun, grenade launcher, mortar, blaster, chaingun, laser rifle, ELF gun, repair gun, turrets, object explosions, shield hits) that sets all of its glowing parts together |
| Jets | the jet flames of light, medium and heavy armour |
| Each effect part | every projectile, explosion, beam and trail on its own, such as "Disc: explosion", and the force fields (doors and walls; walls stay off on MirageLT, which stacks too many) |
| Building lights | the lamps on stations, antennas, packs, weapons and vehicles, such as `blaster_window` or `vehicle_flame` |
| Screens and textures | glowing building textures: screens, panels, painted lights |

Each line shows its value and any differing default, such as `60 percent  (default 100)`. "Parts differ" means a weapon's parts were set individually. **Defaults** resets the current section. Changes take effect immediately and are saved to your own `plugins\TangerineTrees_bloom.csv`. This file overrides `TangerineTrees\buildings\bloom.csv` and survives upgrades.

The keyboard-only menu also supports **Bloom per effect**. Select it on the Screen tab and press Right. Use **Show** to switch sections, **Page** for longer lists and **Back** to return to Screen. Only one of the terrain and sky menus opens at a time because both use the arrow keys.

### Recommended: xLoader

Tribes 1.40 can sometimes crash while starting, most likely because the stock plugin loader (`rasadhlp.dll`) loads plugins on a second thread while the game is still running its own startup scripts. This can happen with or without TangerineTrees: in our test launches with that loader, the game crashed in 21 of 580 with TangerineTrees and in 3 of 280 without. Smokey's [xLoader](https://tr1bes.us/plugins/3) loads plugins on the game's own thread instead, so we recommend it. Follow its readme: it replaces `Tribes.exe` (keep a copy of yours) and needs `rasadhlp.dll` removed. Without xLoader, TangerineTrees still works; if the game crashes while starting, start it again.

### If something is wrong

- **`TangerineTrees::Info();` in the console is an unknown command.** The plugin is not running. `TangerineTrees.dll` must be directly in `plugins\`, and `Tribes.exe` must be the AfterHope 1.41 one: with any other the plugin does nothing but say so in `plugins\TangerineTrees_error.txt`.
- **The ground or the buildings are as blurry as in the stock game.** Their textures are missing. `plugins\TangerineTrees\` must hold the `textures\`, `detail\` and `buildings\` folders of the full ZIP; the update ZIP has only the building files that changed. The console names the empty folders when the game starts.
- **With the `quality` preset, lamps do not glow or metal does not reflect.** Run `TangerineTrees::SetBloomDebug(1);` in a room with lamps. The view turns black, with the glowing lights in white. If it is black all over, your graphics driver gives the game no alpha channel, and both effects stay off. `TangerineTrees::SetBloomDebug(0);` goes back.
- **It is slow.** `TangerineTrees::Preset("balanced");`, the default, leaves out the effects that cost a graphics card the most. For an old or built-in one, `TangerineTrees::Preset("fast");` keeps the remastered textures, packed and the largest at half size, and leaves out every effect. To keep part of `quality`, turn them off one by one instead, the most costly first: `TangerineTrees::SetBounce(0);`, `SetAo(0)`, `SetReflect(0)`, `SetFxaa(0)`, `SetSunShadow(0)`. If the game stutters as buildings and players come into view, the card may be short of memory: `TangerineTrees::SetTexturePacking(1);` more than halves what their textures take. On a card with 4 GB or less that is already on.
- **Tribes crashes while starting.** See [xLoader](#recommended-xloader) above.

Still stuck? Open an [issue](https://github.com/shadohT1/TangerineTrees/issues) with what `TangerineTrees::Info();` prints.

### Uninstall

Close Tribes and delete everything in `plugins\` whose name starts with `TangerineTrees`, `config\Modules\TerrainPicker.acs.cs`, and `rain.ogg`, `rain_indoor.ogg` and `snow.ogg` in `base\sound\`. Leave `config\libs\` in place if you use other scripts, which may need it.

## Goals & constraints

1. **Preserve material identity and placement.** Grass stays grass, dirt stays dirt, sand stays sand, and paths stay recognizable so gameplay properties (such as grenade bounce) remain predictable at speed.
2. **Keep classic-map geometry unchanged.** Reuses 100% of Tribes 1.40's live `TerrainRenderState` (`*0x00753d1c`) geomorphed vertices, edge subdivision tree, haze values, and terrain transform (`SimTerrain::RenderImage + 0xc4`).
3. **Instant return to stock.** Starts enabled in `Mode 5` (`balanced` preset) automatically, and returns immediately to untouched stock rendering whenever disabled (`Mode 0` / `TangerineTrees::Disable()`).

## Current status (`v1.0.0`)

v1.0.0 needs much less memory and less time for each frame. In a simulated evening on a full server, seven maps with 32 computer players fighting, v0.9.0 ran out of memory and crashed at the fifth map; v1.0.0 gets through it with about half of the game's 2 GB to spare. With 32 players in view it reaches up to twice the frame rate, and textures that load while you play cause far fewer hitches. The new `fast` preset is for slow graphics cards, and cards with 4 GB of memory or less get packed textures by themselves. All 40 team armours are remastered now, without the black squares that v0.9.0 had on them, and so are the flags of all eight teams, the Blood Eagle and Diamond Sword doors and the blue monitor. A broken install says what is wrong.

v0.9.0 redraws rain and snow. Nothing falls inside buildings any more, rain wets the ground, floors and roofs and leaves puddles that mirror what is around them, and snow settles. The sound follows what is around you, with new recordings. Window glass now reflects, walls no longer change their look at the point in a base where the game stops drawing terrain, 53 building textures and the `cold_ft` floor are redrawn, and 10 more team armours are remastered, which makes 29 of the 40.

v0.8.2 adds remasters for 19 of the armours a server can give its teams (blue, green, orange, purple, Blood Eagle, Children of Phoenix, Diamond Sword and Starwolf); the other team armours stay stock for now. The plugin also uses much less of the 2 GB of memory Tribes can address, and the `metal_ft` floor and `warm_wt` wall are redrawn.

v0.8.1 makes more lamps and the force field walls bloom, sets the default bloom of most effects, lamps and glowing textures one by one, and reviews which building textures reflect: 21 more bare metal ones do, and 7 no longer do.

v0.8.0 adds light bounce, where lit surfaces tint what is near them, and reflections on bare metal in buildings. The `quality` preset turns both on. Ambient occlusion now stays on deep inside bases, and lamp highlights no longer leave a bright sliver at some metal wall edges.

v0.7.3 makes the menu's sliders drag again after you leave a game and load another map, and opens the menu where you last put it.

v0.7.2 lets hills block those sun shadows, stops them under every roof and bridge, on screen or not, and keeps them whole on a wall right in front of you and with a close chase camera.

v0.7.1 gives players, vehicles and objects whole sun shadows from any height that stop at the first roof or floor, and shows your own in first person. They need sun shadows on, as in the `quality` preset.

v0.7.0 added remastered buildings, hill shadows, lighting for players and vehicles, soft particles, sun shafts and colour grading. The seven-tab menu includes individual bloom controls. MarmaladeSkies can supply live sky lighting when available.

All core terrain remaster stages (Steps 1–5) are implemented and live-verified on **DangerousCrossing** (`lush.dml`, `1280×720`, `AMD Radeon RX 7800 XT`):

- **Step 1 — Diagnostic & Stock Inspection:**
  - Verified pixel-exact silhouette/grid/haze alignment (`0.054 ms` pass time) alongside `MarmaladeSkies 0.5.1`.
  - Documented live `DangerousCrossing` material usage (`42 / 184` `lush.dml` entries across 4 physical types: `SoftEarth`, `Sand`, `PackedEarth`, `Concrete`) and stock transition behavior (`lPath*` 8×8 m `PackedEarth` swath, `lNNFF` `PackedEarth`, `lCCFF` `SoftEarth`, `lCNFF` `Sand`).
- **Step 2 — GPU `GL_TEXTURE_2D_ARRAY` Remaster Pipeline & Balanced Direct-Albedo Tiles (`Mode 5`):**
  - Verified Mode 5 stock parity at **`0.235 / 255` terrain MAE** (`99.9% <= 2/255`) with continuous oriented `textureGrad` (all 8 `flags & 7` orientations matching `0x00576a40`), `GL_CLAMP_TO_EDGE`, `1x..16x` anisotropic filtering, and exact `256×256` `RGB444` lightmap decoding (`0x00426720`, display-space modulate).
  - Synthesized **all 777 unique `512×512` classic terrain tiles (1,554 albedo + `_nrm.png` maps)** across **all 6 classic Tribes 1.40 palettes**:
    - **Lush (`lush.dml`, 146/146 tiles)** via `tools/synthesize_lush_tiles.py` — 7 calibrated seamless archetypes (`grass`, `loam`, `sand`, `path`, `concrete`, `mud`, `hardpan`) plus crisp weathered `lLogo1..10` concrete emblems (DangerousCrossing, Raindance, Broadside, Blastside, Scarabrae, HammerDown, Peekaboo, TripleThreat, etc.).
    - **Ice (`ice.dml`, 102/102 tiles)** via `tools/synthesize_ice_tiles.py` — 4 calibrated seamless archetypes (`snow_drift`, `snow_packed`, `glacial_ice`, `alpine_rock`) with translucent turquoise subsurface ice fissures and frost-dusted snow-over-scree trails (IceRidge, Snowblind, BloodRunsCold, Valhalla, ADishBestServedCold, SeekAndDestroy, etc.).
    - **Desert (`desert.dml`, 152/152 tiles)** via `tools/synthesize_desert_tiles.py` — 6 calibrated seamless archetypes (`sand_fine`, `sand_tan`, `sand_terracotta`, `desert_scree`, `desert_rock`, `desert_concrete`) with recessed expansion-joint concrete roads (`droad*`), weathered oxidized lane stripes, and wind-blown sand drifts across base pads (`dyyyy*`) (Desert_Of_Death, SandStorm, Fallen, TempleOfDoom, PeakPerformance, NoMan'sLand, 5_CTF).
    - **Mars (`mars.dml`, 135/135 tiles)** via `tools/synthesize_mars_tiles.py` — 6 calibrated seamless archetypes (`mars_silt`, `mars_regolith`, `mars_red_sand`, `mars_cracked_clay`, `mars_basalt_scree`, `mars_bedrock`) with polygonal sun-baked cracked clay hardpan (`xllll*`), mottled iron-brown basalt scree (`xcccc*`), and stratified dark Martian canyon bedrock (`xrrrr*`) (Rollercoaster, StrungOut, TheRedSands, CrissCross, Siege, BloodyVengeance, 7_Retrieval).
    - **Alien (`alien.dml`, 100/100 tiles)** via `tools/synthesize_alien_tiles.py` — 5 calibrated seamless archetypes (`alien_sand_gold`, `alien_sand_cream`, `alien_hardpan`, `alien_moss`, `alien_path_ochre`) with cracked pale alkali hardpan (`adddd*`), mossy olive turf (`agggg*`), and golden sand trails (`apath*`, `aspath*`) (AntHill, Citadels, DeathKnell, FreeForAll, NoQuarter).
    - **Mud (`mud.dml`, 142/142 tiles)** via `tools/synthesize_mud_tiles.py` — 5 calibrated seamless archetypes (`mud_flat`, `mud_gravel`, `mud_litter`, `mud_sludge`, `mud_stone`) covering damp marsh flats, rust-orange marsh litter, glossy clumpy bog sludge (`fType=11`), and damp siltstone (KingUnderTheHill, Mudslide, 2_Weapons).
  - Optimized map upload to skip unused DML slices (`counts[i] == 0`), precompute linear-light mip chains cached in CPU RAM across Alt-Tab context recreations, and upload native-resolution overrides zero-copy.
- **Step 3 — Multiscale World-Space Micro-Detail:**
  - Loads 6 seamless `512×512` RGBA8 micro-detail slices (`plugins\TangerineTrees\detail\detail_{grass,sand,path,concrete,snow,ice}.png`) sampled in continuous world XY (`2.22 m` repeat, incommensurate with the 8 m tile grid) with linear-light modulation and smooth distance fade (`6–55 m`) so close-range ski slopes stay sharp without far-distance shimmer or brightness rings.
- **Step 4 — Per-Material Normal Maps, Roughness, Micro-AO & Stock-Anchored Lighting:**
  - Loads pixel-aligned `512×512` `<stem>_nrm.png` maps (`R=nx, G=ny, B=roughness, A=microAO`) into a second `GL_TEXTURE_2D_ARRAY` with exact inverse-Jacobian orientation rotation across all 8 `flags & 7` orientations.
  - Computes smooth area-weighted classic heightfield vertex normals directly from the live `TerrainRenderState` triangles (`computeSmoothNormals`, zero geometry change).
  - Applies zero-mean differential micro-relief (`ndlMicro - ndlMacro`) anchored to the stock lightmap + sun direction (`(-0.612, 0.354, 0.707)` fitted to `DangerousCrossing.ted`), per-pixel roughness specular (matte velvet grass vs. soft sunlit mineral highlights on sand & compacted dirt), and micro-AO.
- **Step 5 — Two-Layer Sky-Blended Fog, Macro Terrain Occlusion & Live Sky Integration:**
  - Captures a fast GPU-only `256×128` (~125 Hz) mipmapped snapshot of the live rendered sky (stock or any `MarmaladeSkies` shader) right before stock terrain draws, with zero coupling to `MarmaladeSkies.dll`.
  - Evaluates a two-layer per-pixel sky-blended fog against Tribes' live `[hazeDistance, visibleDistance]`: map-scaled Layer 1 horizon-anchored valley mist (`SetAtmoFog`) plus a smooth C1 Hermite 2D-horizontal Layer 2 far dissolve (`SetSkyBlend`) sampling the exact screen-space sky (`screenUv.y`) behind each ridge with dark-sky luminance adaptation and no bright gray fog floor.
  - Adds per-vertex macro concavity/ridge terrain occlusion, chroma-limited sky-hemisphere shadow fill, and pitch- & FOV-aware below-horizon world/structure fog sync (`GFXSurface::setHazeColor`, `0x004207c0`, `32×16` async PBO at ~40 Hz) so distant bases, bridges, and mountains unify under both `MarmaladeSkies` and stock skies.
  - Draws a soft haze bank at the map's own visible distance (`SetMist`) that far hills emerge from, and recolours building/bridge fog per pixel to match what is behind it (`InteriorShape::RenderImage::render` hook). Terrain is never clearer than the map's own haze, nothing past `visibleDistance` is drawn or hinted at, and culling and scoping are untouched.
- **Step 6 — Polish, Zero-Stall Streaming, C1 Seam Feathering & Audit Hardening:**
  - Linear-light sRGB mipmaps + linear-energy world detail + zero-mean tangent-plane micro-relief + roughness-gated warm mineral specular + C1 cross-cell natural-terrain seam feathering eliminate close-range brightness rings, grass hue shifts, and cell-edge discontinuities across all 6 palettes and presets.
  - Background Win32 WIC decode + linear-mip worker thread, dense used-only `GL_TEXTURE_2D_ARRAY` slicing (42 slices instead of 184 on DangerousCrossing), incremental 4-slice/frame GPU streaming, bounded `256 MB` LRU CPU RAM cache, reserved high GL texture IDs (`0x54540001+`), and double-buffered async PBO sky haze readback eliminate first-frame terrain stalls, Alt-Tab freezes, and GPU pipeline flushes.
  - Hardened against every applicable `MarmaladeSkies` audit class: DLL pinning (`GET_MODULE_HANDLE_EX_FLAG_PIN`), PE bounds & `VirtualQuery` executable validation, failed-context latching, reused `HGLRC` handle detection, complete GL state isolation (`GL_PIXEL_UNPACK_BUFFER`, separate RGB/alpha blend factors & equations, samplers, FBO read/draw targets, color mask, stencil, logic op), strict finite console parsing, atomic triangle emission, and GLSL spec compliance.
  - Scale-invariant macro terrain concavity occlusion eliminates LOD boundary darkening shifts.
  - Added Preset 6 (`hyper`) with analytic world-space box-filtered `8×8 m` competitive square borders over full crisp `512×512` remastered terrain detail, and Preset 7 (`picmip`) with Quake-style linear-mip simplification (`SetPicmip`), desaturation (`SetSaturation`), and shadow lift (`SetShadowLift`).
  - Added `TangerineTrees::Bench([frames], [label])` recording wall-clock avg FPS, P50/P95/P99 frame times, max spike, and avg/P99 terrain pass times.
  - Measured steady-state terrain pass on **DangerousCrossing** (`1280×720`, `16x` aniso, all 4 GPU pipelines active): **`0.16–0.20 ms` avg / `0.25 ms` P99** (~`3,482` Level-0 tris on RX 7800 XT).

## Build & test

Run from a Visual Studio C++ x86 environment (or directly via `build.cmd`, which locates VS automatically):

```cmd
build.cmd check   :: builds Release\TangerineTrees.dll and runs hidden OpenGL smoke tests
build.cmd         :: builds TangerineTrees.dll
```

### Deployment layout

```text
<Tribes>\plugins\
  TangerineTrees.dll
  TangerineTrees\
    textures\
      <stem>.png        :: optional hi-res albedo override (e.g. lcccc.png, lffff.png, lpath1.png)
      <stem>_nrm.png    :: optional matched RGBA8 normal (RG) + roughness (B) + micro-AO (A)
    detail\
      detail_grass.png
      detail_sand.png
      detail_path.png
      detail_concrete.png
      detail_snow.png
      detail_ice.png
    buildings\         :: building textures, recognition references and material settings
    luts\              :: colour grades
<Tribes>\config\Modules\
  TerrainPicker.acs.cs  :: optional in-game menu (Alt+T)
<Tribes>\config\libs\  :: optional: makes the menu a window with tabs (t1-script-libs parts, MIT)
```

Reload textures live in-game at any time with `TangerineTrees::Reload();`.

## Console commands

| Command | Effect |
|---|---|
| `TangerineTrees::SetHillShadow(0..1);` | Hill shadow strength (default 0.3) |
| `TangerineTrees::SetShapeLight(0\|1);` | Per-pixel lighting on players, turrets and vehicles (default on) |
| `TangerineTrees::SetShapeSkyFill(0..3);` | Sky and ground fill on shapes (default 1) |
| `TangerineTrees::SetShapeSpec(0..3);` | Metal and painted armour sheen (default 1) |
| `TangerineTrees::SetShapeRim(0..1);` | Rim light on shapes (default off) |
| `TangerineTrees::SetSunShafts(0..1);` | Sun shaft strength (default 0.25) |
| `TangerineTrees::SetWeather(0..2);` | Redrawn rain and snow on maps that have them, and how much: `1` is the map's own amount, `0` the game's own drawing (default `0.5`). Nothing falls through roofs or bridges, it takes the light and the fog of the map, and rain splashes where it lands. Rain wets the ground and the floors and roofs of buildings: darker, with puddles that mirror the sky, hills and buildings. Snow settles on them and on bare ground. What is under a roof stays dry. If there is a `rain_indoor.ogg` in `base/sound`, it plays under a roof instead of the game's rain sound. "Show Weather" in the game's options still turns all of it off |
| `TangerineTrees::SetWeatherDebug(0/1);` | `1` draws in red the rain and snow that a roof stops, and the ground and floors it keeps dry. Not saved (default `0`) |
| `TangerineTrees::SetSoftParticles(0..3);` | Fade distance in metres at particle intersections (default 0.75, zero disables it) |
| `TangerineTrees::Mode(0..5);` | `0` = Stock, `1` = Physical Material, `2` = Grenade Elasticity, `3` = LOD Tier, `4` = Orientation & Transitions, `5` = Remaster |
| `TangerineTrees::Enable();` / `Disable();` / `Toggle();` | Toggle active mode vs. untouched Stock (`0`) |
| `TangerineTrees::NextMode();` | Cycle through modes `0..5` |
| `TangerineTrees::SetAlpha(0..1);` | Diagnostic overlay opacity (default `0.55`; Mode 5 is always opaque) |
| `TangerineTrees::SetGrid(0\|1);` | Toggle anti-aliased 8 m physical square grid in diagnostic modes (default `1`) |
| `TangerineTrees::SetAniso(1..16);` | Set anisotropic filtering level for Mode 5 albedo array (default `8x`; normals/detail capped at `4x`) |
| `TangerineTrees::Preset(nameOrIndex);` | Apply a visual preset (`1`/`balanced`, `2`/`punchy`, `3`/`competitive`, `4`/`classic`, `5`/`atmospheric`, `6`/`hyper`, `7`/`picmip`, `8`/`quality`, `9`/`fast`) and enable Mode 5 |
| `TangerineTrees::NextPreset();` | Cycle through the nine visual presets (ideal for a keybind) |
| `TangerineTrees::ListPresets();` | Print all nine built-in presets and mark the active one |
| `TangerineTrees::Save();` / `SavePrefs();` | Save active mode, preset, and custom tweaks to `plugins\TangerineTrees.ini` |
| `TangerineTrees::Load();` / `LoadPrefs();` | Reload `plugins\TangerineTrees.ini` live |
| `TangerineTrees::ResetPrefs();` | Reset runtime settings to built-in defaults (`Mode 5`, `balanced`) |
| `TangerineTrees::SetDetail(0..2);` | World-space close-range micro-detail strength (default `0.85`) |
| `TangerineTrees::SetNormals(0..2);` | Tangent normal-map & micro-relief strength (default `0.95`) |
| `TangerineTrees::SetLighting(0..2);` | Roughness specular & micro-AO strength (default `0.85`) |
| `TangerineTrees::SetSunDir(x, y, z);` | Override terrain-local sun direction vector |
| `TangerineTrees::SetSkyBlend(0..1);` | Live sky-to-horizon far-dissolve & world haze blend (`0` = stock haze, default `0.85` in `balanced`) |
| `TangerineTrees::SetAtmoFog(0..2);` | Layer 1 horizon-anchored atmospheric & valley height mist strength (default `1.00` in `balanced`) |
| `TangerineTrees::SetSkyClamp(0\|1);` | Toggle legacy horizon-clamped far sky sample (`0` = exact `screenUv.y` default, `1` = legacy `safeY`) |
| `TangerineTrees::SetOcclusion(0..2);` | Macro terrain concavity/ridge occlusion strength (default `0.90`) |
| `TangerineTrees::SetSkyAmbient(0..1);` | Restrained sky-hemisphere shadow fill strength (default `0.38`) |
| `TangerineTrees::SetWorldHaze(0\|1);` | Sync Tribes' global world/building fog color with live sky haze (default `1`) |
| `TangerineTrees::SetMist(0\|1);` | Haze bank at the map's own visible distance, so far hills emerge from haze instead of open sky. Shows no terrain past that distance (default `1`) |
| `TangerineTrees::SetFxaa(0\|1);` | FXAA: smooths jagged polygon edges of the 3D view; the HUD stays sharp (default `1`) |
| `TangerineTrees::SetBloom(0..4);` | Bloom: the lights painted into the remastered building textures, the screens on display stands, force fields, and weapon effects (beams, lightning, trails, tracers, explosions, energy projectiles, jet flames) spill a soft glow over what is around them on screen (default `1`, `0` = off). `buildings\bloom.csv` (`name,strength`, `0..1`) lowers it for single building textures, such as ceilings made of light panels, and for effects by model name (`lflame`, `mflame`, `hflame` for jet flames, `plasmabolt`, `discb`, `mortarex` and the other explosion and projectile models) or as `beam` (laser rifle and targeting laser), `repair`, `lightning`, `trail`, `tracer`, `forcefield` (doors) and `forcefield_wall`; `0` turns one off. These are the defaults, read when the game starts; your own values from the menu's Bloom per effect screen and the commands below go to `plugins\TangerineTrees_bloom.csv` and are laid over them. Needs a frame with an alpha channel; where the graphics driver gives none, nothing changes |
| `TangerineTrees::ListBloomItems();` | List the Bloom per effect sections in the console: each line's label, key and strength |
| `TangerineTrees::SetBloomItem(key, 0..1);` | Set one bloom strength at once and save it to `plugins\TangerineTrees_bloom.csv`. The key is a name from `bloom.csv` (`plasmabolt`, `lflame`, a light or texture) or a weapon, which sets all its parts: `#disc`, `#plasma`, `#grenade`, `#mortar`, `#blaster`, `#chaingun`, `#laser`, `#elf`, `#repair`, `#turrets`, `#explosions`, `#shields` |
| `TangerineTrees::ResetBloomItem(key);` | Put one key (or a weapon's parts) back to its default and save |
| `TangerineTrees::GetBloomItem(key);` | Return one strength (a weapon: its first part's; `1` when not listed) |
| `TangerineTrees::BloomSection(s);`, `BloomEntry(s, i);`, `BloomEntryLabel(key);`, `BloomItemText(key);` | For the menu: section `s`'s name, its line `i`'s key (empty past the end), a key's label, and its value with the default when changed |
| `TangerineTrees::SetBloomDebug(0..2);` | Debug view: `1` shows the lights that bloom (white on black), `2` the bloom alone (default `0`) |
| `TangerineTrees::SetAo(0..2);` | Ambient occlusion (horizon based, from the depth buffer): soft shadow in corners, under ledges and bridges, and where buildings, objects and players meet the ground. It fades out with the haze and leaves the sky alone; smoke, force fields and other see-through effects show the shading of what is behind them. Costs about 0.5 ms a frame at 1920x1080 (default `0` = off) |
| `TangerineTrees::SetAoRadius(0.25..5);` | How far, in metres, a surface shades what is beside it (default `1.5`) |
| `TangerineTrees::SetSunShadow(0..1);` | Sun shadows from the players, vehicles and objects on screen, within about 100 m of the camera, on maps whose sun casts shadows (default `0` = off) |
| `TangerineTrees::SetShapeShadow(0/1);` | `1`: the `SetSunShadow` shadows show the whole object, from any height, and stop at the first roof, floor or hill; under a roof nothing casts one. `0`: the older short ones, up to 5 m from each object. Not saved. Other objects off screen cast none; in first person your own body, weapon and pack do. Needs `SetContactMask(2)` (default `1`) |
| `TangerineTrees::SetContactMask(0..2);` | What casts the `SetSunShadow` shadows: `2` players and objects only (the map already has its own building and terrain shadows), `1` terrain too, `0` terrain and buildings too. Not saved. Below OpenGL 4.3 or 8 stencil bits everything casts (default `2`) |
| `TangerineTrees::SetAoDebug(0..2);` | `1` shows the occlusion alone (white is none), `2` the surface facing it rebuilds from depth (default `0`) |
| `TangerineTrees::SetAoBias(0..0.9);` | The sine of the smallest rise that shades (default `0.5`, 30 degrees, so the terrain mesh's gentle folds between triangles do not show as lines) |
| `TangerineTrees::SetBounce(0..2);` | Light bounce: lit surfaces tint what is within 3 m of them, players and weapons included, from what is on screen. It shifts colour only and keeps each pixel's brightness, so dark places stay dark. It fades out with the haze; smoke, force fields and other see-through effects give no light and take none (default `0` = off) |
| `TangerineTrees::SetBounceDebug(0/1);` | `1` shows the light bounce's tint alone, on plain grey (default `0`) |
| `TangerineTrees::SetReflect(0..2);` | Reflections: remastered bare metal in buildings softly mirrors what is on screen, players and weapons included. What is off screen or hidden is not reflected and fades out. No metal pixel gets more than 1.4 times its own brightness, so dark places stay dark, and it fades out with the haze. Glass reflects too, more at a glancing angle: the white parts of `buildings\<name>_glass.png`, so the frame around a pane does not (needs building relief or glow on) (Mode 5; needs OpenGL 4.3; default `0` = off) |
| `TangerineTrees::SetReflectDebug(0/1);` | `1` shows what the reflections change, alone on black (default `0`) |
| `TangerineTrees::SetToneCurve(0..1);` | An S-shaped tone curve on brightness: darker darks and brighter lights, colours kept (default `0` = off; `0.3` is gentle) |
| `TangerineTrees::SetGrade(n or "name");` | A colour grade for the whole 3D view (not the HUD), applied last: `0` or `"off"`, or a file in `plugins\TangerineTrees\luts` by number (name order) or name, such as `"warm_film"`, `"cool_clear"`, `"vivid"` or `"bleach_bypass"`. Any 1024x32 or 256x16 look-up strip works, the layout ReShade uses, so you can add your own (default off) |
| `TangerineTrees::SetGradeStrength(0..1);` | How much of the colour grade is mixed in (default `1`) |
| `TangerineTrees::SetSharpen(0..1);` | Contrast-adaptive sharpening of the 3D view after FXAA (AMD FidelityFX CAS's kernel): restores texture detail without halos on strong edges; the HUD is untouched (default `0.3`, `0` = off) |
| `TangerineTrees::SetTerrainDrop(0..0.5);` | Lowers the ground by this many metres while it is drawn, so a building floor that the ground rises slightly through, as at the Raindance bridge's south end (14 cm), stops flickering against it. Things standing on the ground are drawn that much above it (default `0.15`, `0` = stock) |
| `TangerineTrees::SetAntiTile(0\|1);` | Breaks up the visible repeat of the remastered building textures listed in `buildings\antitile.csv` (default `1`) |
| `TangerineTrees::SetFacets(0..2);` | Flat per-triangle polygon face shading contrast without blurring textures (default `0.0`, `0.35` in `hyper`) |
| `TangerineTrees::SetEdges(0..2);` | Optional inner triangle-fold diagonal crease lines (`0` = off by default) |
| `TangerineTrees::SetPolyGrid(0..2);` | Analytic world-space `8 m` competitive square grid borders over full remastered terrain (`0` = off, `1.0` in `hyper`) |
| `TangerineTrees::SetPicmip(0..9);` | Quake-style minimum mip LOD clamp (`0` = crisp 512px, `4.5` in `picmip`, `9` = flat single-color tiles) |
| `TangerineTrees::SetSaturation(0..2);` | Terrain albedo saturation (`1.0` = normal, `0.52` in `picmip`, `0.0` = monochrome) |
| `TangerineTrees::SetShadowLift(0..1);` | Shadow lift & gentle matte terrain fade for high-contrast player/projectile visibility (`0.0` = stock, `0.45` in `picmip`) |
| `TangerineTrees::SetBuildings(0\|1);` | The remastered textures of `buildings\` on buildings, objects, players and effects; `0` puts the game's own back (default `1`) |
| `TangerineTrees::SetBuildingRelief(0..4);` | Strength of the relief on the remastered building textures (default `1`, `0` = off) |
| `TangerineTrees::SetBuildingGlow(0..4);` | Strength of the painted lights' glow on those textures (default `1`, `0` = off) |
| `TangerineTrees::SetBuildingDetail(1..64);` | Keeps each building detail level to `k` times its stock range, so a base's lighting does not flip as you move or turn near it (`1` = stock, default `6`) |
| `TangerineTrees::SetBuildingNormals(0\|1);` | Lights the remastered building textures' relief by the map's own sun and the sky, through each wall's facing; `0` lights it from the texture's top left as before (default `1`) |
| `TangerineTrees::SetBuildingShine(0..4);` | Strength of the sun highlights and sky reflections on the remastered building textures listed in `buildings\materials.csv` (`name,metal,roughness`, each `0..1`) (default `0.2`, `0` = off) |
| `TangerineTrees::SetBuildingLamps(0\|1);` | Indoor highlights on those textures from the lamp each wall's lightmap brightens towards, where the sun does not reach; follows `SetBuildingShine` (default `1`) |
| `TangerineTrees::SetTexturePacking(0\|1);` | Packs the remastered building, object and player textures (BC7) to a quarter of their graphics memory; a texture that would lose visibly by it stays unpacked. Until you set it, it is on for graphics cards with 4 GB of memory or less and off for others |
| `TangerineTrees::SetHoldParts(0\|1);` | Keeps the parts of players, items and turrets on the graphics card instead of sending them anew in every frame, a fifth of the frame time or more in a crowd; `0` only to compare. Not saved (default `1`) |
| `TangerineTrees::SetBuildingDebug(0..3);` | Debug view: `1` tints remastered building textures green and the original ones magenta; `2` shows only the relief's light in grey (mid grey = unchanged); `3` shows only the shine (black = none) (default `0`) |
| `TangerineTrees::Bench([frames], [label]);` | Profile wall-clock FPS, P50/P95/P99/max frame time, and terrain pass time over `N` frames (default `240`) |
| `TangerineTrees::Reload();` | Re-scan `textures\` and `detail\` and rebuild GPU arrays live |
| `TangerineTrees::DumpMaterials();` | Dump live map material usage & physics table to console and `TangerineTrees_materials.txt` |
| `TangerineTrees::DumpTextures();` | Write every texture the game has loaded to `plugins\TangerineTrees\census\` as TGA files with an `index.csv`, for making new ones |
| `TangerineTrees::Get(name);` | Return a setting for scripts. Use the setting name in lowercase, such as `hillshadow`, `shapelight`, `shapeskyfill`, `shapespec`, `shaperim`, `sunshafts`, `weather` or `softparticles`. The menu also uses `enabled`, `preset`, `presetname`, `presetcount`, `aniso`, `detail`, `normals`, `lighting`, `occlusion`, `skyblend`, `atmofog`, `mist`, `fxaa`, `sharpen`, `bloom`, `bloomdebug`, `ao`, `aoradius`, `sunshadow`, `aodebug`, `bounce`, `bouncedebug`, `reflect`, `reflectdebug`, `tonecurve`, `grade`, `gradename`, `gradecount`, `gradestrength`, `antitile`, `terraindrop`, `facets`, `edges`, `polygrid`, `picmip`, `saturation`, `shadowlift`, `skyambient`, `worldhaze`, `skyclamp`, `buildings`, `buildingrelief`, `buildingglow`, `buildingshine`, `buildinglamps`, `buildingnormals`, `buildingdetail` and `buildingdebug` |
| `TangerineTrees::Info();` | Show GL version, active mode/tunables, array status, triangle/LOD counts, and pass timing |

## Saving settings (`plugins\TangerineTrees.ini`)

Tune your preset or knobs in-game and run `TangerineTrees::Save();` to save them to `plugins\TangerineTrees.ini` (auto-loaded on startup). You can also edit `plugins\TangerineTrees.ini` directly and apply changes live with `TangerineTrees::Load();`:

```ini
[Settings]
Enabled=true
Mode=5
Preset=picmip
```

Only custom overrides that differ from the chosen preset are written to the file.

## Mode 1 color legend (Physical Material `fType`)

- **Green** — `SoftEarth` (`fType 13`, friction `1.4`, grenade elasticity `0.60`)
- **Yellow-Orange** — `Sand` (`fType 10`, friction `2.0`, grenade elasticity `0.20`)
- **Magenta** — `PackedEarth` (`fType 14`, friction `1.0`, grenade elasticity `0.90`)
- **Cyan** — `Concrete` (`fType 1`, friction `1.3`, grenade elasticity `0.80`)
- Diagonal striping flags corner-transition tiles (`lCCFF`, `lNNFF`, `lCFFF`, etc.).

## License

MIT, see [`LICENSE`](LICENSE). Copyright (c) 2026 shadohT1. This covers the source, the tools and everything under `assets/`, including the textures, except the parts below.

The weather sounds in `base/sound/` are cut from recordings on [freesound.org](https://freesound.org), all CC0 (public domain): `rain.ogg` from Victormaa (671409), `rain_indoor.ogg` from richwise (584945) and `snow.ogg` from cobratronik (117136).

`assets/buildings/*.ref.png` and `*.ref2.png` are original Starsiege: Tribes textures, kept for recognition and not covered by the MIT licence.

The sharpening shader (`kSharpFS` in `TangerineTrees.cpp`) is adapted from the kernel in `ffx_cas.h` of
[AMD FidelityFX CAS](https://github.com/GPUOpen-Effects/FidelityFX-CAS), under its MIT licence:

> Copyright (c) 2017-2019 Advanced Micro Devices, Inc. All rights reserved.
>
> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation
> files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy,
> modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the
> Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
> Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
> WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
> COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
> ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
