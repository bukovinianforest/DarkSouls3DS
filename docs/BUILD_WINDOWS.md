# Building DarkSouls3DS on Windows 10/11 (x64)

This guide builds the game for an Old Nintendo 3DS from your own copy of **Dark Souls Remastered**,
natively on Windows: no WSL, Docker or virtual machine. devkitPro's own MSYS2 (installed with
devkitPro) is used only to run the 3DS compiler; you never have to open it after step 2.

The build reads your installed game and writes everything into `dist\`. It never changes the game
folder and never writes to an SD card ([INSTALL.md](INSTALL.md) explains the copy step).

> The Windows path uses the same pipeline as Linux, but the full game conversion has not yet been
> verified on a Windows PC. If it fails, keep the log from `build\release\logs\` and see
> [TROUBLESHOOTING.md](TROUBLESHOOTING.md).

## 1. What you need

| What | Why |
|---|---|
| Dark Souls Remastered (Steam, PC), installed | the source of every model, texture, animation and sound |
| devkitPro (Windows installer) with *3DS Development* | compiler and 3DS tools; brings its own MSYS2 |
| makerom (Windows build) | packs the `.cia` |
| uv | installs Python 3.13 and the converter's packages |
| Build Tools for Visual Studio, *Desktop development with C++* | compiles one converter package (meshoptimizer) the first time |
| Git for Windows | downloads the source |
| about 15 GB free disk space | conversion cache, intermediate files and the result |

Administrator rights are needed only to install these programs, not to build.

## 2. Install the tools (once)

1. **devkitPro**: download `devkitProUpdater-*.exe` from
   <https://github.com/devkitPro/installer/releases>, run it and tick **3DS Development**. Keep the
   default folder `C:\devkitPro`.
2. **CMake and make inside devkitPro's MSYS2**: start *devkitPro → MSYS2* from the Start menu and run

   ```bash
   pacman -S --needed cmake make
   ```

   Close that window afterwards.
3. **makerom**: download `makerom-v0.18.4-win_x86_64.zip` from
   <https://github.com/3DSGuy/Project_CTR/releases> and unpack `makerom.exe`, for example to
   `C:\devkitPro\tools\bin\` (the build looks there automatically).
4. **uv**: in PowerShell

   ```powershell
   powershell -ExecutionPolicy ByPass -c "irm https://astral.sh/uv/install.ps1 | iex"
   ```

5. **Build Tools for Visual Studio**: <https://visualstudio.microsoft.com/visual-cpp-build-tools/>,
   workload *Desktop development with C++*.
6. **Git**: <https://git-scm.com/download/win>.

Open a **new** PowerShell window after installing so that `uv`, `git` and `DEVKITPRO` are found.

## 3. Get the source

Use a short folder without special characters, for example `C:\DS3DS` (Windows limits path length
unless *Win32 long paths* is enabled):

```powershell
git clone https://github.com/bukovinianforest/DarkSouls3DS.git C:\DS3DS
```

```powershell
cd C:\DS3DS
```

## 4. Check that everything is found

```powershell
.\build.ps1 --check-dependencies "C:\Program Files (x86)\Steam\steamapps\common\DARK SOULS REMASTERED"
```

Every line should say `ok`. A `FAIL` line names what is missing and how to fix it.

If PowerShell refuses to run the script ("running scripts is disabled on this system"), use
`build.bat` instead with the same arguments; it starts the same script with a one-time policy bypass.

### Where is the game folder?

The folder that contains `DarkSoulsRemastered.exe`. In Steam: right-click the game → *Manage* →
*Browse local files*, then copy the address bar. Usually
`C:\Program Files (x86)\Steam\steamapps\common\DARK SOULS REMASTERED`, or
`<drive>:\SteamLibrary\steamapps\common\DARK SOULS REMASTERED` for another library.

## 5. Build

PowerShell:

```powershell
.\build.ps1 "C:\Program Files (x86)\Steam\steamapps\common\DARK SOULS REMASTERED"
```

Command Prompt:

```bat
build.bat "C:\Program Files (x86)\Steam\steamapps\common\DARK SOULS REMASTERED"
```

Always put the game folder in double quotes. The options are the same as on Linux
(`--jobs N`, `--output PATH`, `--resume`, `--clean`, `--runtime-only`, `--assets-only`,
`--check-dependencies`, `--devkitpro PATH`, `--makerom PATH`, `--banner FILE`; `.\build.ps1 --help`
lists them).

If the build is interrupted (Ctrl+C, closed window, power loss), run the same command with
`--resume`: finished steps whose inputs did not change are reused.

## 6. Result

The same files as on Linux, in `dist\`: `DarkSouls3DS.cia`, `DarkSouls3DS.3dsx`,
`DarkSouls3DS-AssetBundle.zip`, `sdmc\`, `INSTALL.md`, `SHA256SUMS`, `build-info.json`,
`asset-manifest.json` and `debug\`.

Check a finished build or a copied SD card (drive `E:` in this example):

```powershell
uv run --no-project --python 3.13 -- python tools\build_system\verify_dist.py dist
```

```powershell
uv run --no-project --python 3.13 -- python tools\build_system\verify_dist.py --sd E:\
```

Continue with [INSTALL.md](INSTALL.md).

## Notes

- Antivirus programs can slow the conversion a lot (many small files). Excluding the checkout folder
  from real-time scanning helps; it is optional.
- The game folder may be on another drive or contain spaces or non-Latin characters.
- The checkout must be on a local drive (network `\\server\share` paths are not supported by the
  3DS tools).
