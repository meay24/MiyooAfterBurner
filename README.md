# MiyooAfterBurner

A lightweight performance overlay for the **Miyoo Mini / Mini Plus** running **OnionOS**: FPS, 1% lows, CPU, RAM and battery,
drawn straight into the framebuffer. It works in games, on the home screen and in apps, and has a settings app so you can
style it however you like.

![settings](docs/settings.png)
![overlay styles](docs/overlay-styles.png)

> **Status:** not yet tested on real hardware by the author. It was tested on a PC with a fake display / framebuffer, the ARM
> binaries were run under emulation, and the installer was tested on a copy of Onion's `runtime.sh`. Bug reports are very welcome.

## Features

- **Stats:** FPS, 1% low, CPU, RAM, battery (each can be shown or hidden)
- **Layout:** stacked, or side by side
- **Per-stat colours** (RGB sliders + 16 presets)
- **Nine screen positions**
- **Optional history graphs** (last 40 s) per stat
- **Fonts:** retro pixel font or a modern sans-serif (Inter)
- **Configurable shortcut** to show/hide it (default `MENU + DOWN`)
- Live preview in the settings app, drawn by the same code as the real overlay
- No GPU stat: the SSD202D exposes no GPU counter, so there is no honest number to show

## Install

1. Copy `App/MiyooAfterBurner` to `/mnt/SDCARD/App/` on the SD card.
2. Open **MiyooAfterBurner** from the Apps list once. It installs three small hooks into Onion's `runtime.sh`
   (a backup is saved as `runtime.sh.afterburner.bak`) and opens the settings.
3. Restart the console once so games load the overlay too.

Full guide: [docs/USER-GUIDE.txt](docs/USER-GUIDE.txt). Uninstall: delete the app folder.

## How it works

- `afterburner.so` is loaded into games with `LD_PRELOAD`; it watches the framebuffer page flip, times each frame and
  copies a pre-rendered box into the page about to be shown (no flicker, no per-frame allocation, no framebuffer reads).
- `afterburnd` is a tiny background program that paints the overlay in menus and apps, the way Onion draws its volume
  and brightness bars, and handles the shortcut everywhere.
- `abconfig` is the settings app. Settings live in `afterburner.conf` and are picked up within a second.
- `src/abrender.h` holds the config parser and the renderer shared by all three.

## Build

Needs the community Miyoo Mini toolchain (e.g. [union-miyoomini-toolchain](https://github.com/shauninman/union-miyoomini-toolchain))
and the device's `libSDL-1.2.so.0`:

```sh
TC=/path/to/miyoomini-toolchain SDKLIB=/path/to/device/libs sh src/build.sh
```

PC preview of the overlay renderer: `gcc -o render_preview tests/render_preview.c && ./render_preview font=modern > out.ppm`
(any `key=value` from `afterburner.conf` can be passed as an argument).

## Credits and licenses

- Code: GPL-3.0-or-later, see [LICENSE](LICENSE).
- The "Modern" font data in `src/abfont_modern.h` was pre-rendered from [Inter](https://github.com/rsms/inter)
  (SIL Open Font License 1.1), see [licenses/Inter-copyright.txt](licenses/Inter-copyright.txt). Regenerate with `src/tools/gen_font.py`.
- Built for [OnionOS](https://github.com/OnionUI/Onion).
