# Lionheart_Amiga_Recomp

Static recompilation of **Lionheart** (Amiga 500, Thalion Software 1992) to a native Windows program, with the Amiga
custom chips reimplemented in C and a **real 16:9 mode**: the level is wider, with real enemies and scenery at the
sides, not stretched pixels.

![First level in 16:9](media/level_1_1.png)

**No game files are included.** You need your own copy of the game (see [Supported disks](#supported-disks)).
Download the latest build from [Releases](https://github.com/SirL0LL0/Lionheart_Amiga_Recomp/releases).

## Quick start

1. Unzip the release anywhere you can write: settings and save states stay inside that folder.
2. Put your four `.ipf` disk images together in one folder (an `originals` folder next to the program is found
   automatically).
3. Start `LionheartRecomp.exe`, choose disk 1 in the launcher if it is not found, and play.

For widescreen, set **Screen format** to 16:9 in the launcher settings (the first start uses the original 4:3).

To jump with a button, choose **Joystick: 2 Buttons** in the game's options.

## Supported disks

The four original disks as IPF images (SPS). They are recognised by their CRC32, so the file names do not matter.

| Disk | Size | CRC32 | SHA1 |
|---|---|---|---|
| 1 | 1049612 | `1376CFEB` | `5c015693d184cc7899db3bd755aa1e0c5e2ff90c` |
| 2 | 1049612 | `0FAA47CB` | `55db6f81adc82d82408441a4d44769f109a00fe8` |
| 3 | 1049612 | `C10BDC56` | `1ca41f1ab58a720b70f178ce8e6c1639e5cd67df` |
| 4 | 1049612 | `13C799A3` | `af9ecf143b89cace51a22ee31e5c3631f3868f31` |

ADF images and cracked versions are not supported.

## What is improved over the original

- **Widescreen 16:9**: the levels show 344 pixels instead of 280. Menus, intro and story screens stay 4:3, centred.
  4:3 is still there, in the launcher or in the pause menu (a change applies from the next level or life).
- **Zoom out**: 1.25x or 1.5x from the pause menu, in 4:3 and 16:9, to see more of the level. In some boss fights the
  view closes back to the normal size.
- **Jump button**: the game's own two-button mode works with any key or gamepad button.
- **Music and sound effects together**: on the Amiga every effect silences one voice of the music; here the effects
  have channels of their own.
- **24-bit skies**: smooth gradients instead of the original flickering ones, and smooth clouds in the dragon flight
  (can be turned off).
- **Dragon flight at 50 fps**: the original updates this level 25 times per second; here an in-between frame is drawn,
  at the same game speed (can be turned off).
- **Save states**: F5 / F9, during play.
- **Catapults re-arm as soon as they are off screen**: in the original, firing one without standing on the boulder
  can leave you stuck until you lose a life.
- **Bugs of the original fixed**: a crash when a leaping enemy is wounded in mid-air, a platform on a chain that could
  vanish in the rising water shaft, chain platforms that jumped back to their start, and wrong colours in the last boss
  room.
- **Cheats** in the pause menu: infinite energy, lives and continues, invulnerability, thalion, hearts, sword, free
  flight, level select.
- **No disk swapping**: the four disks are read directly from the IPF files, in memory.
- **Launcher**: key and gamepad remapping, screen models (sharp or smooth pixels, Commodore 1084S, CRT,
  scanlines, xBR, FSR 1), pixel shape,
  window scale, fullscreen, vsync, English and Italian.

![The ride in 16:9](media/level_ride.png)

![16:9 with 1.5x zoom out](media/level_zoom.png)

## Accuracy

The picture is drawn line by line in step with the CPU, so mid-screen palette, scroll and sprite changes work as on a
real A500. Copper, blitter and interlace timing were checked against an emulated A500. The game was played from start
to finish on this port.

## Controls

| | Keyboard | Gamepad |
|---|---|---|
| Move | arrow keys | d-pad or left stick |
| Fire / sword | Left Ctrl | A |
| Second button (jump) | Left Alt | B |
| Pause menu | Esc or Pause | Start |
| Save / load state | F5 / F9 | pause menu |

Everything except the pause menu and the save state keys can be remapped in the launcher.

## Requirements

64-bit Windows 10 (1903 or later) or Windows 11, with OpenGL 3.3.

The program is not signed, so Windows SmartScreen may show a warning the first time.

## Building

You need clang (mingw target), CMake, Ninja, Python 3, Git and the SDL2 development package. Put your four IPF images in
`originals/` (never committed): the C code is generated from them.

```
git clone --recursive https://github.com/SirL0LL0/Lionheart_Amiga_Recomp
cd Lionheart_Amiga_Recomp
cmake -S . -B build/cmake -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release -DLIONHEART_SDL2_DIR=<SDL2 folder>
cmake --build build/cmake
```

If disk 1 is somewhere else, add `-DLIONHEART_DISK1=<path>`. The first configure applies a small patch
(`tools/m68k-recomp-core.patch`) to the `external/m68k-recomp-core` submodule.

The source comments are in Italian.

## Credits

Lionheart is © Thalion Software 1992. This is an unofficial fan project, not affiliated with the rights holders.

PC port by SirL0LL0, with Claude. It uses m68k-recomp-core, recomp-ui, Musashi (Karl Stenerud), SDL2 and other
components: see [THIRD_PARTY.md](THIRD_PARTY.md) for their licenses. m68k-recomp-core is licensed for noncommercial use
only.
