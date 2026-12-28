# PSP port

For a PSP with custom firmware and 64 MB of memory. Tested on a PSP Go with firmware 6.61. Sound effects, music and voices play. Saving, loading, the options menus and the movies work.

## Build

Needs the [pspdev](https://github.com/pspdev/pspdev) toolchain, with `PSPDEV` set and `$PSPDEV/bin` on `PATH`. From the repository root:

```sh
cmake -B build-psp -DCMAKE_TOOLCHAIN_FILE="$PSPDEV/psp/share/pspdev.cmake" \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DPLATFORM_BACKEND=null -DSOUND_BACKEND=psp \
  -DMVIDEO_BACKEND=smacker -DGPURENDERER=OFF -DENABLE_ASM=OFF -DLBA2_BUILD_TESTS=OFF \
  -DLBA2_BUILD_ASM_EQUIV_TESTS=OFF -DLBA2_LINK_STATIC=ON -DLBA2_GAMEPAD_STICK_LAYOUT=ON
cmake --build build-psp -j
```

The program is `build-psp/SOURCES/EBOOT.PBP`.

## Package

A download for other people leaves out the menu's LBA 2 logo, which is 2.21's (see [assets/logo/README.md](../../assets/logo/README.md)), and the test menu's files. Configure with the options above plus `-DLBA2_TITLE_LOGO=OFF`, build, then:

```sh
packaging/psp/package.sh build-psp lba2-psp.zip
```

`-DLBA2_PSP_VERSION` sets the version the log and the package's help give. `ICON0.PNG` is drawn by `make_icon.py` and holds nothing from the game.

## Install

1. Make a folder `PSP/GAME/LBA2ENG` on the PSP.
2. Copy `EBOOT.PBP` into it. For the test menu, copy the `.cfg` and `.txt` files from this folder too.
3. Make a folder `LBA2ENG/data` and put the disc image (`.bin` and `.cue`) from your own copy of the game in it. The extracted `.HQR`, `.ILE` and `.OBL` files also work, with `MUSIC`, `VOX` and `VIDEO` folders beside them for music, voices and movies. A disc image whose cue names a separate `LBA2.OGG` needs that file too, for one of the music tracks; without it that track is silent. Game files are not included here and must never be committed.

## Play

The game starts at its own title menu, in widescreen. In the menus, Cross confirms and Circle goes back.

| Button | In the game |
|---|---|
| Analog stick or d-pad | walk |
| Cross | talk, search |
| Square | the current behaviour's action |
| Triangle | inventory |
| Circle | dodge |
| L (tap) | recentre the camera behind Twinsen |
| L (hold) | choose a behaviour; let go once you have picked |
| R | throw the weapon |
| Start | menu, with saving and loading |
| Select | holomap, once Twinsen has it |

- Widescreen (848x480, shrunk to fill the screen) or the original 4:3 shape (640x480, with black bars): Options Menu, Display, Resolution.
- Follow camera: Options Menu, Advanced options, Camera. It is off by default and still too slow to play with.
- Buttons can be changed in Options Menu, Controls. A button that is already in use has to be cleared first.

HOME quits and keeps the settings. A save needs the game's own Save Game. Saves, settings and the log are in `LBA2ENG/user`, which an update never replaces.

## Test menu

With this folder's `.cfg` and `.txt` files installed, hold R while the game starts:

- Cross: timing test, without sound. It walks through fixed scenes by itself and needs no buttons.
- Square: walk around the town in widescreen.
- Circle: the same in the original 4:3 shape.
- Triangle: walk around with the follow camera at 480x272.

These runs keep their own settings and saves in `LBA2ENG/test-user`, apart from the game's. Results are written to `engine-test.txt` in the same folder, with the processor time sound used on the last line.

## Pushing to `main`

If GitHub Actions is enabled, `.github/workflows/release-latest.yml` publishes a public pre-release for the desktop, mobile and console targets on every push to `main`. Put `[skip ci]` in the last commit message of a push to avoid that.
