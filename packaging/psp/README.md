# PSP engine test

A test build that measures the engine on a real PSP. It is not a playable port: there is no sound, music or video, and menus are not laid out for the PSP screen.

## Build

Needs the [pspdev](https://github.com/pspdev/pspdev) toolchain, with `PSPDEV` set and `$PSPDEV/bin` on `PATH`. From the repository root:

```sh
cmake -B build-psp -DCMAKE_TOOLCHAIN_FILE="$PSPDEV/psp/share/pspdev.cmake" \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DPLATFORM_BACKEND=null -DSOUND_BACKEND=null \
  -DMVIDEO_BACKEND=null -DGPURENDERER=OFF -DENABLE_ASM=OFF -DLBA2_BUILD_TESTS=OFF \
  -DLBA2_BUILD_ASM_EQUIV_TESTS=OFF -DLBA2_LINK_STATIC=ON -DLBA2_GAMEPAD_STICK_LAYOUT=ON
cmake --build build-psp -j
```

The program is `build-psp/SOURCES/EBOOT.PBP`.

## Install

1. Make a folder `PSP/GAME/LBA2ENG` on the PSP.
2. Copy `EBOOT.PBP` and the `.cfg` and `.txt` files from this folder into it.
3. Make a folder `LBA2ENG/data` and put the disc image (`.bin` and `.cue`) from your own copy of the game in it. The extracted `.HQR`, `.ILE` and `.OBL` files also work. Game files are not included here and must never be committed.

## Run

- Cross: timing test. It walks through fixed scenes by itself and needs no buttons.
- Square: walk around with the original camera, at 640x480 shrunk to the screen.
- Circle: the same at 480x272, which is faster. Menus are not laid out for this size.
- Triangle: walk around with the follow camera at 480x272. It is still slow.

HOME quits. Results are written to `engine-test.txt` in the same folder.

## Pushing to `main`

If GitHub Actions is enabled, `.github/workflows/release-latest.yml` publishes a public pre-release for the desktop, mobile and console targets on every push to `main`. Put `[skip ci]` in the last commit message of a push to avoid that.
