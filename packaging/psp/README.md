# PSP port (in progress)

A test build for a real PSP. Sound effects, music and voices play. There is no video yet, menus are not laid out for the PSP screen, and it starts from a test menu.

## Build

Needs the [pspdev](https://github.com/pspdev/pspdev) toolchain, with `PSPDEV` set and `$PSPDEV/bin` on `PATH`. From the repository root:

```sh
cmake -B build-psp -DCMAKE_TOOLCHAIN_FILE="$PSPDEV/psp/share/pspdev.cmake" \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DPLATFORM_BACKEND=null -DSOUND_BACKEND=psp \
  -DMVIDEO_BACKEND=null -DGPURENDERER=OFF -DENABLE_ASM=OFF -DLBA2_BUILD_TESTS=OFF \
  -DLBA2_BUILD_ASM_EQUIV_TESTS=OFF -DLBA2_LINK_STATIC=ON -DLBA2_GAMEPAD_STICK_LAYOUT=ON
cmake --build build-psp -j
```

The program is `build-psp/SOURCES/EBOOT.PBP`.

## Install

1. Make a folder `PSP/GAME/LBA2ENG` on the PSP.
2. Copy `EBOOT.PBP` and the `.cfg` and `.txt` files from this folder into it.
3. Make a folder `LBA2ENG/data` and put the disc image (`.bin` and `.cue`) from your own copy of the game in it. The extracted `.HQR`, `.ILE` and `.OBL` files also work, with `MUSIC` and `VOX` folders beside them for music and voices. A disc image whose cue names a separate `LBA2.OGG` needs that file too, for one of the music tracks; without it that track is silent. Game files are not included here and must never be committed.

## Run

- Cross: timing test, without sound. It walks through fixed scenes by itself and needs no buttons.
- Square: walk around in widescreen: the original camera at 848x480, shrunk to fill the screen.
- Circle: the same in the original 4:3 shape, at 640x480 with black bars.
- Triangle: walk around with the follow camera at 480x272. It is still slow.

HOME quits. Results are written to `engine-test.txt` in the same folder, with the processor time sound used on the last line.

## Pushing to `main`

If GitHub Actions is enabled, `.github/workflows/release-latest.yml` publishes a public pre-release for the desktop, mobile and console targets on every push to `main`. Put `[skip ci]` in the last commit message of a push to avoid that.
