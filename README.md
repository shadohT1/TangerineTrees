# TangerineTrees

A graphics remaster plugin for Starsiege: Tribes 1.40 (AfterHope 1.41 `Tribes.exe`, OpenGL only). Its companion [MarmaladeSkies](https://github.com/shadohT1/MarmaladeSkies) does the sky.

| Stock | TangerineTrees |
|---|---|
| ![A hall inside the Raindance base in stock Tribes](https://shadoht1.github.io/TangerineTrees/img/rpgwater-hall_stock.webp) | ![The same hall with TangerineTrees](https://shadoht1.github.io/TangerineTrees/img/rpgwater-hall_new.webp) |

The [comparison page](https://shadoht1.github.io/TangerineTrees/) has more. Its pictures use the `quality` preset with stronger bloom, light bounce and reflections and a cool colour grade.

- **Terrain:** every classic tile redrawn at 512×512, with relief, close-up detail and fog in the colour of the sky.
- **Buildings and players:** new textures with relief, all 40 team armours and the flags.
- **Light:** glowing lamps and weapon effects, light bounce, reflections, ambient occlusion and shadows.
- **Weather:** rain that stays out of buildings, wets the ground and leaves puddles, and snow that settles.

It changes only how the game looks. The shape of the terrain and how far you can see stay the same, and grass, sand and paths stay easy to tell apart, so you still know how a grenade will bounce. `TangerineTrees::Disable();` goes back to the untouched stock picture at once.

## Requirements

- Tribes 1.40 with the AfterHope 1.41 `Tribes.exe`, in OpenGL mode.
- 1.5 GB of free disk space, and as much again for the ZIP until you delete it.
- A graphics card with OpenGL 3.3, or 4.3 for reflections. Bloom and reflections also need a driver that gives the game's picture an alpha channel.

So far it has been tested on one graphics card only, an AMD Radeon RX 7800 XT. If you run it on an NVIDIA or Intel card, please [say how it went](https://github.com/shadohT1/TangerineTrees/issues).

## Install

1. Download `TangerineTrees-v1.0.1.zip` from [Releases](https://github.com/shadohT1/TangerineTrees/releases), which also list what is new in each version. To upgrade from v0.7.0 or later, the small `TangerineTrees-v1.0.1-update.zip` is enough. From before v0.7.3, also save [`hud.cs`](https://github.com/shadohT1/TangerineTrees/raw/v1.0.1/config/libs/std.hud/hud.cs) over the one in `config\libs\std.hud\`.
2. Close Tribes. Extract `TangerineTrees.dll` and the `TangerineTrees\` folder into the game's `plugins\` folder.
3. Optional: copy the ZIP's `config\` contents into the game's `config\` folder for the menu, and its `base\sound\` folder into `base\` for the new rain and snow sounds.
4. Start Tribes in OpenGL mode. The remaster is already on.

### Settings

`Alt+T` opens the menu, which works with the mouse or the arrow keys. You see each change at once, and closing the menu saves it. It needs a config with LastHope's `Core\Hud.cs`.

Start with **Terrain → Preset**: `balanced` is the default, `quality` looks best and costs the most, and `fast` is for slow graphics cards. In the console, that is `TangerineTrees::Preset("quality");` and then `TangerineTrees::Save();`.

[REFERENCE.md](REFERENCE.md) lists every setting, console command and file.

### Recommended: xLoader

Tribes 1.40 sometimes crashes while starting, with or without TangerineTrees, most likely because its own plugin loader (`rasadhlp.dll`) works while the game is still starting up. In our tests that happened in 21 of 580 starts with TangerineTrees and in 3 of 280 without. Smokey's [xLoader](https://tr1bes.us/plugins/3) avoids this. Follow its readme: it replaces `Tribes.exe` (keep a copy of yours) and needs `rasadhlp.dll` removed. Without it, just start the game again after a crash.

### If something is wrong

- **`TangerineTrees::Info();` in the console is an unknown command.** The plugin is not running. `TangerineTrees.dll` must be directly in `plugins\`, and `Tribes.exe` must be the AfterHope 1.41 one. With any other, the plugin only says so in `plugins\TangerineTrees_error.txt`.
- **The ground or the buildings are as blurry as in the stock game.** Textures are missing. `plugins\TangerineTrees\` must hold the `textures\`, `detail\` and `buildings\` folders of the full ZIP. The console names the empty ones when the game starts.
- **With `quality`, lamps do not glow or metal does not reflect.** Run `TangerineTrees::SetBloomDebug(1);` in a room with lamps. If the view is black all over, your driver gives the game no alpha channel, and both effects stay off. `TangerineTrees::SetBloomDebug(0);` goes back.
- **It is slow.** Use the `balanced` or `fast` preset, or keep `quality` and turn off the most costly effects first: `TangerineTrees::SetBounce(0);`, `SetAo(0)`, `SetReflect(0)`, `SetFxaa(0)`, `SetSunShadow(0)`. If the game stutters as buildings and players come into view, try `TangerineTrees::SetTexturePacking(1);`, which more than halves the memory their textures take. On a card with 4 GB or less that is already on.

Still stuck? Open an [issue](https://github.com/shadohT1/TangerineTrees/issues) with what `TangerineTrees::Info();` prints.

### Uninstall

Close Tribes and delete everything in `plugins\` whose name starts with `TangerineTrees`, `config\Modules\TerrainPicker.acs.cs`, and `rain.ogg`, `rain_indoor.ogg` and `snow.ogg` in `base\sound\`. Other scripts may need `config\libs\`, so leave it if you use any.

## Build

With the Visual Studio C++ tools installed, `build.cmd` builds `TangerineTrees.dll`. `build.cmd check` builds it in `Release\` and also runs the tests.

## License

MIT, see [`LICENSE`](LICENSE). Copyright (c) 2026 shadohT1. This covers the source, the tools and everything under `assets/`, including the textures, except the parts below.

The menu's window comes from [t1-script-libs](https://github.com/tr1bes/t1-script-libs), with two changes. Its MIT licence is in `config/libs/`.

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
