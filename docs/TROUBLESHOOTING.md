# Troubleshooting the build

Every build writes a complete log to `build/release/logs/build-<date>.log`. When a step fails, the
console shows the last 40 lines of that step; the log has everything. Start with:

```bash
./build.sh --check-dependencies "<game folder>"
```

(`build.bat` / `.\build.ps1` on Windows.) It lists every tool with `ok`, `FAIL` or `warn` and the
command that fixes a `FAIL`.

## Tools

**`neither uv nor Python 3.10+ was found`**: install uv (see the build guide for your system) and
open a new terminal. On Windows the `python` command that opens the Microsoft Store does not count.

**`devkitPro with 3ds-dev was not found`**: install devkitPro with the 3DS group. Linux:
`sudo dkp-pacman -S --needed 3ds-dev`. Windows: rerun the devkitPro installer and tick
*3DS Development*. A non-standard folder can be passed with `--devkitpro PATH`.

<a id="citro3d-version"></a>
**`The renderer requires citro3d 1.7.1-2 exactly`**: the renderer depends on the exact uniform
layout of citro3d 1.7.1-2, and CMake checks the library's hash. If devkitPro installed a newer
citro3d, download `citro3d-1.7.1-2-any.pkg.tar.zst` from devkitPro's package archive
(<https://pkg.devkitpro.org/packages/>) and install that file:
Linux `sudo dkp-pacman -U citro3d-1.7.1-2-any.pkg.tar.zst`; Windows, in the devkitPro MSYS2 window,
`pacman -U citro3d-1.7.1-2-any.pkg.tar.zst`. The archive may refuse downloads by scripts; use a
browser.

**`SDK equals production r4: warn`**: another devkitARM/libctru version still builds a working
program, but its bytes differ from the reference build. Only citro3d must match exactly.

**`makerom was not found`**: download makerom 0.18.4 for your system from
<https://github.com/3DSGuy/Project_CTR/releases> and pass `--makerom PATH`, or put it into
`<devkitPro>/tools/bin/`.

**`CMake + make in MSYS2: FAIL`** (Windows): open *devkitPro → MSYS2* from the Start menu and run
`pacman -S --needed cmake make`.

**`C++ compiler (meshoptimizer): FAIL`**: the converter's meshoptimizer package is compiled from
source the first time. Windows: install *Build Tools for Visual Studio* with *Desktop development
with C++*. Linux: `sudo apt install build-essential`.

**`path length: FAIL`** (Windows): clone into a short folder such as `C:\DS3DS`, or enable long
paths (*Local Group Policy → Computer Configuration → Administrative Templates → System →
Filesystem → Enable Win32 long paths*) and reboot.

## Game folder

**`DarkSoulsRemastered.exe is not in this folder`**: pass the folder that contains the `.exe`, not
the Steam library or the `steamapps` folder. With spaces, put the whole path in double quotes.

**`choose the DATA subfolder`**: you passed the folder above the game; use the one the message names.

**`this is Prepare to Die Edition`**: only Dark Souls Remastered is supported.

**`the game files are packed`**: the build needs the game as Steam installs it (loose `map/`,
`chr/`, `param/` … folders). Verify the game files in Steam (*Properties → Installed Files →
Verify integrity*).

**`NOT the version production was converted from`** (a note, not an error): your
`DarkSoulsRemastered.exe` is another game update than the reference build used. The conversion
still runs; `build-info.json` records it.

## During the build

**Out of memory / the PC becomes unresponsive**: use fewer parallel jobs, for example `--jobs 2`.
Each converter job needs up to about 1.5 GB of RAM.

**`not enough free space`**: the build needs about 15 GB free on the drive of the checkout. Free
space or use `--work-dir` / `--output` on another drive.

**The build was interrupted**: run the same command again with `--resume`. Steps that completed
with identical inputs are reused; the unfinished one starts again. `--clean` starts from scratch.

**`… exists and was not created by this build system; refusing to replace it`**: `--output` points at
a folder with other files. The build only replaces folders it created; choose another `--output`.

**A step fails with Python errors**: run `./build.sh --check-dependencies` (it also checks the
converter packages); a damaged environment is repaired by deleting `build/venv-py313/` and
building again.

**Windows: very slow conversion**: exclude the checkout folder from the antivirus' real-time scan.

## On the 3DS

**The program starts but shows an error about missing resources**: the SD card must contain
`3ds/DarkSouls3DS/maps/`. Unpack the ZIP into the card's root, not into a subfolder, and check with
`verify_dist.py --sd <card>` ([INSTALL.md](INSTALL.md)).

**It worked before an update and now crashes on loading**: the CIA and the resources come from
different builds. Install both from the same `dist/`.

**Where are my saves?** `sdmc:/3ds/af02/saves/`. Back this folder up before updating.

## Reporting a problem

Attach `build-info.json`, the log from `build/release/logs/` and, for crashes on the console, the
log files from `sdmc:/3ds/af02/logs/`. They contain file names and tool versions, not game data;
check them for private folder names before posting.
