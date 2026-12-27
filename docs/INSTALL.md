# Installing DarkSouls3DS on an Old Nintendo 3DS

You need the files from your own build (`dist/` after [BUILD_WINDOWS.md](BUILD_WINDOWS.md) or
[BUILD_LINUX.md](BUILD_LINUX.md)), a 3DS with custom firmware (for the `.cia`) or the Homebrew
Launcher (for the `.3dsx`), and about **2 GB free** on the SD card.

| File | What it is |
|---|---|
| `DarkSouls3DS-AssetBundle.zip` | all game resources converted from your copy, plus `config.ini` and the `.3dsx` |
| `DarkSouls3DS.cia` | the program for the HOME Menu (contains no game data) |
| `DarkSouls3DS.3dsx` | the same program for the Homebrew Launcher |

Both programs read the resources from `sdmc:/3ds/DarkSouls3DS/`. Saves are kept separately in
`sdmc:/3ds/af02/saves/`, logs in `sdmc:/3ds/af02/logs/`.

## 1. Copy the resources to the SD card

1. Power off the 3DS and put its SD card into your PC.
2. If the card already has a `3ds/DarkSouls3DS` folder from an older build, rename it to
   `DarkSouls3DS.old` first (see *Updating* below). Do not unpack over an old folder.
3. Unpack `DarkSouls3DS-AssetBundle.zip` **into the root of the SD card**. Afterwards the card must
   contain `3ds/DarkSouls3DS/maps/`, `3ds/DarkSouls3DS/config.ini` and
   `3ds/DarkSouls3DS/DarkSouls3DS.3dsx`.
   - Windows: right-click the ZIP → *Extract All…* → choose the SD card drive (for example `E:\`).
   - Linux: `unzip DarkSouls3DS-AssetBundle.zip -d /media/$USER/SDCARD`
   - Instead of the ZIP you can copy the contents of `dist/sdmc/` to the SD root; it is the same.
4. Optional check before ejecting:
   `python tools/build_system/verify_dist.py --sd E:\` (Windows) or
   `python3 tools/build_system/verify_dist.py --sd /media/$USER/SDCARD` (Linux) must print `PASS`.
5. Eject the card safely.

## 2a. Install the CIA (HOME Menu icon)

1. Copy `DarkSouls3DS.cia` anywhere on the SD card, for example to `cias/`.
2. On the 3DS open **FBI** → *SD* → the folder → `DarkSouls3DS.cia` → *Install CIA*.
3. Start *DarkSouls3DS* from the HOME Menu. The `.cia` file can be deleted after installing.

## 2b. Or run the 3DSX

Open the **Homebrew Launcher** and start *DarkSouls3DS*. The `.3dsx` is already in
`3ds/DarkSouls3DS/` from step 1.

## Updating to a newer build

Your progress is in `3ds/af02/saves/`, which the bundle never contains, so updating the resources
does not touch it. To be safe:

1. Copy `3ds/af02/saves/` from the SD card to your PC.
2. Rename `3ds/DarkSouls3DS` to `3ds/DarkSouls3DS.old`.
3. Unpack the new ZIP as in step 1, and install the new CIA over the old one with FBI.
4. If you had changed settings in `3ds/DarkSouls3DS/config.ini`, copy those lines from
   `DarkSouls3DS.old/config.ini` into the new file.
5. When the new build runs fine, delete `3ds/DarkSouls3DS.old`.

Always use the CIA and the resources from the **same build** (`build-info.json` names both).
A program from one build with resources from another may fail to load maps or crash.

## Settings

`3ds/DarkSouls3DS/config.ini` on the SD card is read at start and replaces the settings built into
the CIA completely (the CIA falls back to its built-in copy when the file is missing; the 3DSX needs
the file). The shipped values are the production Old 3DS profile: 30 FPS target, 32 m draw
distance, full enemy roster, diagnostic logs off. A CIA that carries the resources inside
(`scripts/build_cia.sh --romfs-data`) uses only its built-in settings and ignores this file.
