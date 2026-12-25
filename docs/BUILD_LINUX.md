# Building DarkSouls3DS on Linux

This guide builds the game for an Old Nintendo 3DS from your own copy of **Dark Souls Remastered**
on Ubuntu 22.04 or 24.04 (other x86-64 distributions and WSL2 work the same way). No game file is
downloaded or published: the build reads your installed game and writes everything into `dist/`.

The build never changes the game folder and never writes to an SD card. Copying to the SD card is
a separate step you do yourself ([INSTALL.md](INSTALL.md)).

## 1. What you need

| What | Size | Why |
|---|---|---|
| Dark Souls Remastered (Steam, PC), installed | 8 GB | the source of every model, texture, animation and sound |
| devkitPro with the `3ds-dev` group | 1.5 GB | compiler and 3DS tools (devkitARM, libctru, citro3d, tex3ds) |
| makerom | 2 MB | packs the `.cia` |
| uv | 30 MB | installs Python 3.13 and the converter's packages by itself |
| CMake, make, a C++ compiler, git | | system packages |
| Free disk space | about 28 GB | conversion cache, intermediate files and the result |

## 2. Install the tools (once)

System packages:

```bash
sudo apt update && sudo apt install -y build-essential cmake git unzip curl
```

devkitPro (official installer; it adds `dkp-pacman`):

```bash
wget https://apt.devkitpro.org/install-devkitpro-pacman && chmod +x install-devkitpro-pacman && sudo ./install-devkitpro-pacman
```

```bash
sudo dkp-pacman -S --needed 3ds-dev
```

Open a new terminal afterwards so that `DEVKITPRO=/opt/devkitpro` is set.

The renderer needs **citro3d 1.7.1-2** exactly. If the dependency check reports a different version,
see [TROUBLESHOOTING.md](TROUBLESHOOTING.md#citro3d-version).

makerom: download `makerom-v0.18.4-ubuntu_x86_64.zip` from
<https://github.com/3DSGuy/Project_CTR/releases>, unpack it and either put `makerom` on your `PATH`
or pass `--makerom /path/to/makerom` to the build.

uv (it provides Python 3.13; nothing is installed system-wide):

```bash
curl -LsSf https://astral.sh/uv/install.sh | sh
```

## 3. Get the source

```bash
git clone https://github.com/bukovinianforest/DarkSouls3DS.git && cd DarkSouls3DS
```

## 4. Check that everything is found

```bash
./build.sh --check-dependencies "$HOME/.steam/steam/steamapps/common/DARK SOULS REMASTERED"
```

Every line should say `ok`. A `FAIL` line names what is missing and how to install it. `warn` lines
are informational (for example a devkitPro package that differs from the production build).

### Where is the game folder?

The folder that contains `DarkSoulsRemastered.exe`. In Steam: right-click the game → *Manage* →
*Browse local files*. Common places:

- `~/.steam/steam/steamapps/common/DARK SOULS REMASTERED`
- `~/.local/share/Steam/steamapps/common/DARK SOULS REMASTERED`
- another Steam library: `<library>/steamapps/common/DARK SOULS REMASTERED`

## 5. Build

```bash
./build.sh "$HOME/.steam/steam/steamapps/common/DARK SOULS REMASTERED"
```

The first run creates the Python environment in `build/venv-py313/`, converts all maps and
shared resources (a few hours), compiles the runtime, packs the CIA and the SD bundle, validates everything,
and only then replaces `dist/`. Progress is printed as `[n/12]` stages; the complete log is in
`build/release/logs/`.

Useful options (identical on Windows):

| Option | Effect |
|---|---|
| `--jobs N` | parallel jobs (default: by CPU count and memory, about 1.5 GB per job) |
| `--output PATH` | where the result goes (default `dist/`) |
| `--resume` | continue an interrupted build, reusing finished steps whose inputs did not change |
| `--clean` | delete intermediate files and caches first |
| `--runtime-only` | only the CIA and 3DSX (no game folder needed) |
| `--assets-only` | only the SD asset bundle |
| `--check-dependencies` | report missing tools and stop |
| `--devkitpro PATH`, `--makerom PATH` | use tools from a non-default place |
| `--banner FILE` | put a HOME Menu banner (`.bnr`) into the CIA; without it the HOME Menu shows only the icon |

## 6. Result

```
dist/
  DarkSouls3DS.cia                 install with FBI (contains no game data)
  DarkSouls3DS.3dsx                for the Homebrew Launcher
  DarkSouls3DS-AssetBundle.zip     unpack to the SD card root
  sdmc/                            the same bundle, unpacked
  INSTALL.md                       installation steps
  SHA256SUMS                       checksums of every file above
  build-info.json                  source revision, tools, settings, validation results
  asset-manifest.json              every resource with size and SHA-256
  debug/                           DarkSouls3DS.elf and .smdh (for crash reports)
```

Check a finished build (or a copied SD card) at any time:

```bash
python3 tools/build_system/verify_dist.py dist
```

```bash
python3 tools/build_system/verify_dist.py --sd /media/$USER/SDCARD
```

Continue with [INSTALL.md](INSTALL.md).

## WSL2

Clone the repository inside the Linux file system (`~/DarkSouls3DS`, not `/mnt/c/...`, which is many
times slower) and pass the game folder through `/mnt`:

```bash
./build.sh "/mnt/c/Program Files (x86)/Steam/steamapps/common/DARK SOULS REMASTERED"
```
