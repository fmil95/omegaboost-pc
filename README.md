# Omega Boost, PC port

A native Windows build of the PlayStation game (USA, SCUS-94449), made from its
[decompilation](https://github.com/fmil95/omegaboost-decomp). The game's own C
is compiled for x86 and linked to a new implementation of the PlayStation
libraries. There is no PS1 CPU, GPU, GTE or memory map underneath.

You need your own disc image (`.cue` with its `.bin`): put it in the `disk` folder next
to the launcher, with any names. Nothing from the game is
included here.

## What there is

- A software renderer and a Direct3D 11 one that draws at high resolutions, with antialiasing.
- The original 30 frames a second, or 60: the game goes on in the same steps, with a picture
  in between every two (`port/src/psx/tween.c`).
- Hor+: the levels fill a wide screen, with more to see at the sides. Menus stay in 4:3.
- Up to 99 continues.
- Fullscreen, borderless or in a window, in 4:3 (`pillarbox=0` in `omegaboost.ini` stretches
  it), from the launcher, which also has the controls
  (keyboard, mouse buttons and XInput controllers). The mouse can pilot too.
- F12 saves a screenshot, a PNG as large as the window shows the game, in the `screenshots` folder next to it.
- Bilinear scaling, and with Direct3D 11 bilinear filtering of the textures. Both are off at first.
- Stable 3D, with Direct3D 11: models do not wobble and textures do not bend, as each corner keeps
  the exact place that the PS1 rounds (`port/src/psx/exact.c`). Off at first.

Two parts of the PlayStation are still emulated, each behind an interface of its own, to be
replaced: the sound chip (`port/src/psx/spu.h`) and the memory card (`port/src/psx/card.c`).

## Building

Visual Studio 2022 (C++ desktop workload), CMake and Python 3. The decompilation
is a submodule in `decomp/`, on its `pc-port` branch, which has the port's changes.

    git clone https://github.com/fmil95/omegaboost-pc
    cd omegaboost-pc
    git submodule update --init
    cmake -S . -B build -A Win32
    cmake --build build --config Release

This gives `launcher.exe`, `omegaboost.exe` and `psx.dll` in `build/bin/Release`.
Move your disc image to the empty `disk` folder there and start the launcher: it sets
the video options and starts the game. If there is no image in `disk`, it lets you
choose one elsewhere (`disc=` in `omegaboost.ini`, a file or a folder). It is a 32-bit program because the game keeps pointers in
32-bit fields.

There are two builds:

| | |
| --- | --- |
| `--config Release` | optimized (`/O2`): the one to play |
| `--config Debug` | not optimized at all (`/Od`, what `-O0` is elsewhere), in `build/bin/Debug`: for stepping through the code |

Only Debug comes with `.pdb` and `.map` files, so only its crash reports in
`omegaboost.log` have the names of the functions. The first line of the log says
which build ran. Both need the same C runtime.
