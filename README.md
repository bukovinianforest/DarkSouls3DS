# DarkSouls3DS

Native Old Nintendo 3DS runtime with a custom citro3d/PICA200 renderer, streaming, collision,
animation, gameplay and dual-screen UI. Its converter reads a locally installed
**Dark Souls Remastered**. Gameplay and map support are under development; this is not a
complete port of the game.

Models, textures, animations, map geometry and audio are generated locally from your own PC
installation. Original and converted game asset packs are excluded from the source release; the
one exception is the pre-rendered cutscene video `data/cinematics/s100100.dsv`.
Gameplay JSON, source tables, converter code and tests remain included.

## Demo

[<img src="[[docs/demo-bell-gargoyles.jpg](https://preview.redd.it/dark-souls-demake-for-nintendo-3ds-completely-cooked-v0-e26p31psl5ai1.png?width=1080&crop=smart&auto=webp&s=db948fa68280f920561d9cdd00cf1c157f3fc980)](https://preview.redd.it/dark-souls-demake-for-nintendo-3ds-completely-cooked-v0-e26p31psl5ai1.png?width=1080&crop=smart&auto=webp&s=db948fa68280f920561d9cdd00cf1c157f3fc980)" alt="Demo video: Bell Gargoyles fight on the Undead Parish rooftop" width="640">]

Bell Gargoyles, the bell tower and the first bell cutscene ([video, 2:22](docs/demo-bell-gargoyles.mp4)).

## Support development

If you enjoy the project and would like to support its development, you can [donate to my itch,io account](https://bukovinianforest.itch.io/dark-souls-demake). Thank you!

## One-command build (Windows and Linux)

`build.sh` (Linux, WSL2), `build.ps1` (PowerShell) and `build.bat` (Command Prompt) run the same
Python pipeline in `tools/build_system/`: dependency checks, conversion of your installed game,
runtime build, CIA/3DSX packaging, validation and a manifest with SHA-256 of every file.

```bash
./build.sh --check-dependencies
./build.sh "/path/to/DARK SOULS REMASTERED"          # result in dist/
./build.sh --runtime-only                            # CIA + 3DSX only, no game data needed
```

Step-by-step guides for non-programmers: [Windows](docs/BUILD_WINDOWS.md) ·
[Linux](docs/BUILD_LINUX.md) · [Installing on the 3DS](docs/INSTALL.md) ·
[Troubleshooting](docs/TROUBLESHOOTING.md). The CIA contains no game data; the converted
resources are written only to your own `dist/` folder and are never part of a release.

## Requirements

| What | Why | Notes |
|---|---|---|
| Dark Souls Remastered (PC), unpacked as installed | source data | PTDE is detected but not supported yet |
| devkitPro with `3ds-dev` (devkitARM, libctru, citro3d, picasso, tex3ds, 3dsxtool, smdhtool) | build + texture encoding | `DEVKITPRO` env var, `/opt/devkitpro`, or a symlink at `third_party/devkitpro` |
| CMake ≥ 3.13, make | build | |
| Python 3.13 via [uv](https://docs.astral.sh/uv/) | converter (Soulstruct 2.6 needs 3.13) | `scripts/setup_tools.sh` creates `tools/.venv` |
| makerom (optional) | `.cia` packaging | auto-detected next to devkitPro or via `MAKEROM=` |

## Build and convert a minimal scene

The commands below convert a basic scene; `scripts/convert_gameplay_assets.sh` adds the gameplay
data. `install_sd.sh` copies maps and the executable, not the full shared UI, dialogue and AI resources.

```bash
./scripts/setup_tools.sh                                   # once: Python environment
./scripts/convert_assets.sh "/path/to/DARK SOULS REMASTERED" low
./scripts/build.sh                                         # dist/DarkSouls3DS.3dsx (+ .elf, .smdh)
./scripts/install_sd.sh /media/$USER/SDCARD low            # maps + .3dsx to sdmc:/3ds/DarkSouls3DS/
```

The converter is also usable directly:

```bash
tools/.venv/bin/python tools/asset_converter/convert.py --game-dir "/path/to/DARK SOULS REMASTERED" \
    --map undead_asylum --target old3ds --quality low
```

It checks the inputs, detects the edition, finds the map's MSB/FLVER/TPF/HKX/NVM files, converts
geometry, textures, collision and placement, skinned characters (`--characters c2500`, skeleton,
HKX animations, TAE events, NpcParam weapon masks; `--char-anims` selects animation ids), validates the result and writes
`assets/generated/<quality>/reports/<map>.report.{json,md}`. Re-running with unchanged inputs is a
no-op; converted textures are cached in `build/convert-cache/`. The game folder is only read.

Quality profiles: `ultra_low`, `low` (Old 3DS baseline), `balanced`, `high` (comparisons). They set
texel density (px/m), texture caps, simplification error, LOD distance — see
`tools/asset_converter/dsconv/profiles.py`.

Optional CIA (contains no game data): `./scripts/build_cia.sh` → `dist/DarkSouls3DS.cia`.

## What's new (2026-12-26, most of the journey)

- **Areas:** the way from the Undead Asylum now goes through 16 areas: Firelink Shrine, the Undead Burg and
  Parish, the lower Burg, the Depths, Blighttown, the Great Hollow and Ash Lake, Darkroot, Sen's Fortress,
  Anor Londo, the Painted World, New Londo with the Abyss, the Catacombs, the Tomb of the Giants, the
  Duke's Archives, the Demon Ruins with Lost Izalith, the Kiln with both endings, the second visit to the Asylum and the
  Artorias of the Abyss areas. The new maps run from the game's own event scripts, placements and tables.
- **Bosses:** 26 fights, from the Asylum Demon to Gwyn, Artorias, Kalameet and Manus among them.
- **Systems:** nearly all weapons and armour with upgrades, wear and repair; 52 spells; bows, crossbows and
  whips; people with talks, shops and covenants; chests, mimics, traps, lifts, warping; reactions to blows
  by strength and side.
- **Cutscenes:** the scenes a single player sees run in the engine, from the game's own files. The second bell's
  scene leaves out the cuts that show another area.
- **Not there yet:** the credits film; two rings and three consumables have no effect.
- **Convert your game again:** older SD data does not work with this version. `build.sh` with your game
  folder makes the whole bundle; expect a few hours, about 28 GB of free space on the PC and 3 GB on the
  SD card. Saves of older versions open, but not the other way round: back up `3ds/af02/saves`.

Checked with host tests and in an emulator. The new areas have not been played on a console yet, and nobody
has walked the whole way in one go.

## What's new (2026-12-27, player feedback)

- **Death on another map:** "You died" no longer stays on the screen, and the lower screen answers again, when the last
  bonfire is on another map.
- **Buttons of the Remastered version** on a New 3DS (`controls=auto`); an Old 3DS keeps its layout. System > Controls
  switches it for the session. A button at the top right of the lower screen changes between one and two hands.
- **Attacks are not lost:** an attack pressed during a roll, a hit or another swing waits for the moment the original lets
  it begin, so a roll goes into its own attack.
- **Falls and landings:** the character falls and lands with the original's clips, by height and equipment load.
- **Smooth changes** from one clip to the next, over the time the original's data give each clip.
- **Walls:** a weapon that meets a wall near its hilt bounces off and wears.
- **Camera speed** goes up to 500 %. **Bars:** HP and stamina have the original's lengths to each other.

The falls need the new `chars/c0000/wp_a242.dsa`: convert again, or keep the old pose in the air. None of this has been
tested on a console yet.

## What's new (2026-12-16, player feedback)

- **Movement:** the Circle Pad speed now follows the tilt in every direction, so diagonals and worn
  pads no longer drop into a slow walk; a full tilt runs.
- **Slopes and stairs:** walking and running keep their flat speed along the surface instead of
  climbing faster than on flat ground.
- **Buttons:** evade / run / jump moved to A, interact to B (menus still confirm with A and go back
  with B). On a New 3DS or with the Circle Pad Pro, ZR is a heavy attack and ZL a parry.
- **Camera speed:** System > Camera speed (50–200 %) scales the C-Stick; `camera_sensitivity` in
  `config.ini` sets the start value.
- **HUD:** the HP and stamina bars grow with the character's maximum HP and stamina.
- **Getting unstuck:** the Darksign (already in the starting inventory) can be used from the quick
  slot to return to the last bonfire, at the cost of all souls and Humanity, as in the original.
  A fall deeper than 30 m or 8 s without ground under the feet kills the character.
- **Character creation:** name, class and gift. The face and hair pages are gone (their preview
  was blurred and only one male head exists); the defaults are kept.
- **New 3DS:** the game asks for 804 MHz and the L2 cache. Nothing changes on an Old 3DS.
- **Asset bundle:** `build.sh` with your game folder builds the whole SD bundle from scratch,
  including the Bell of Awakening cutscene video, which comes pre-rendered with
  the repository (`data/cinematics/s100100.dsv`). Details: [asset recipe](docs/ASSET_RECIPE.md).

None of this has been tested on a console yet.

## Controls

Game mode (the default once `scripts/convert_gameplay_assets.sh` has run):

| Input | Action |
|---|---|
| Circle Pad | move (relative to the camera; locked on: strafe round the target); the speed follows the tilt in every direction, a full tilt runs |
| A | tap: evade, hold: run, again while running: jump; on a ladder: slide |
| B | interact: open the door / get onto the ladder / talk / pick up; B + R: kick, B + Y: jump attack |
| R / Y | light / heavy attack; R + Y: change grip |
| ZR (New 3DS, Circle Pad Pro) | heavy attack |
| ZL (New 3DS, Circle Pad Pro) | parry (L + Y also parries) |
| L (hold) | guard with the shield (blocks hits from in front for stamina) |
| C-Stick (New 3DS, Circle Pad Pro) | turn the camera; speed in the pause menu: System > Camera speed (50–500 %) |
| D-Pad up | lock onto the best target in view, again to release; none in view: camera behind the character |
| D-Pad left / right | turn the camera |
| D-Pad down | use the selected consumable (the Darksign returns to the last bonfire and costs all souls and Humanity) |
| START | pause; SELECT + START: exit |
| SELECT | toggle the debug camera only when `dev_free_camera=1` is explicitly enabled |

Menus keep the usual layout: A confirms, B goes back.

The Remastered layout (`controls=remastered`, and `auto` on a New 3DS) differs in these:

| Input | Action |
|---|---|
| R / ZR | light / heavy attack; R + ZR: change grip |
| L / ZL | guard / parry |
| X | lock on |
| Y | use the selected item |
| D-Pad up / down | next spell / next item |
| D-Pad left / right | change the weapon of the left / right hand |
| B + R / B + ZR | kick / jump attack |

On either layout the button at the top right of the lower screen changes the grip.

Character creation offers name, class and gift. Walking and running
keep their flat speed along slopes and stairs. A fall deeper than 30 m, or 8 s without ground under
the feet, kills the character, so a fall out of the world ends at the last bonfire. On a New 3DS the
game runs at 804 MHz with the L2 cache.

Debug view is opt-in: `dev_free_camera=1` permits SELECT during gameplay;
`game=0` starts the renderer-only diagnostic mode.

| Input | Action |
|---|---|
| Circle Pad | move |
| L / R | turn |
| D-Pad up/down | look up/down |
| D-Pad left/right | speed − / + |
| A / B | up / down (fly mode) |
| Y | toggle fly / walk (walk uses the original collision: floors, stairs, walls) |
| X | start/stop CSV profiling (`profile_<map>.csv`) |
| SELECT | `game=0`: reset to the player start; gameplay debug camera: return to the Knight |
| Touch bottom screen | `[groups]` original draw-group culling on/off · `[fog]` · `[markers]` · `[next]` jump to the next MSB player start / character |
| START | exit |

The bottom screen shows FPS, frame time, CPU time per stage (update, streaming, culling, GPU command
submission), time blocked waiting for the GPU/vsync, citro3d's GPU drawing time, command buffer use,
draw calls, triangles, vertices, visible/loaded chunks and blobs, memory (linear heap, heap, geometry,
textures, VRAM), camera position/heading, current collision and environment.

## `sdmc:/3ds/DarkSouls3DS/config.ini` (optional)

```ini
map=m18_01_00_00
draw_distance=32     # metres; also the far-LOD streaming radius. With the fog wall the fog is complete at about 0.7 of it in view depth (22.5 m), where the screen corners reach it
lod1_distance=24     # default: the converter profile's value
fov=55
fps=30               # frame cap
budget_mb=20         # geometry memory budget (linear heap)
stream_kb=128        # SD read budget per frame
crc=1                # verify blob CRCs while streaming
color565=0           # experimental 16-bit colour buffer; its only console test did not finish
sort=chunk           # draw order: "chunk" (default, fewer matrix/buffer setups) or "material" (fewer texture binds)
submit_split=0       # >0: experimental, start the GPU after every N opaque world draws instead of at frame end (not yet measured on hardware)
fast_submit=0        # 1: world draws write citro3d's command words directly (same GPU commands, less CPU); 2: also compare with citro3d (diagnostic); not yet measured on hardware
atmospheric_fog=1    # fog in the Full renderer: source fog zones from 18 m, full fog hiding the far edge at about 0.7 of draw_distance; 0: off. Fog gates are separate
fog_wall=1           # with atmospheric_fog in Full: dense fog, opaque at about 0.7 of draw_distance; the frame is cleared to the fog colour and the sky and far background are neither drawn nor loaded; 0: sky and per-part fogs
bench=0              # >0: automatic tour, seconds per waypoint -> bench_<map>.csv
autoexit=0
log_bench=0          # >0: logging benchmark, a ds3ds.log line every N frames, four every 10 N (time at exit)
csv=0                # 1: start the profile and gameplay CSVs at startup (as X does)
chars=1              # animated characters from maps/<map>/chars/ (converter --characters c2500)
char_limit=0         # animate only the first N MSB instances (0 = all)
anim_lod=1           # pose update rate by projected size (0: every visible actor every frame)
full_roster=1        # Burg/Parish: every enemy is loaded and placed at map load and stays (0: residency units wake by distance, at most 2)
ai_backread_m=55     # enemy AI runs within this distance of the player; quiet enemies 15 m farther park (0: every AI every frame)
demo_char=0          # 1: integration example, an API-driven c2500 walking a circle in front of the start
demo_nav=0           # 1: integration example, a c2500 walking navmesh paths (collision + navigation API)
demo_api=0           # 1: integration example using every public API, rendered from an API camera
bench_spatial=0      # 1: spatial query benchmark at startup -> spatial_<map>.csv + ds3ds.log
controls=auto        # auto (Remastered buttons on a New 3DS), classic or remastered (also System > Controls)
camera_sensitivity=1 # C-Stick camera speed, 0.5 .. 2 in 0.25 steps, then to 5 in 0.5 steps (also System > Camera speed, this session)
camera_debug=1       # camera lines on the bottom screen (mode, target, distances, rays, time)
start=x,y,z,yaw      # tests: the player's feet and facing instead of the MSB start
data_root=sdmc:/3ds/DarkSouls3DS
log_dir=sdmc:/3ds/DarkSouls3DS   # ds3ds.log, profile CSV, benchmark summary
```

## Tests

```bash
./scripts/run_tests.sh
```

- `tests/converter` (pytest): format parity with the C++ header, container/CRC/bounds rejection,
  determinism, quantisation, 16-bit batch splitting, UV ranges, winding vs. the FLVER's own normals,
  collision orientation under the player start, texture sizing, BC1 decode.
- `tests/engine` (host build with AddressSanitizer + UBSan): loading, missing/truncated/garbage files,
  every single-byte metadata corruption, corrupt blobs, allocation failures, streaming and texture
  reference counts, incremental loading, draw groups/frustum/distance/LOD selection, collision
  raycasts and walk mode, and the real converted map (streamed through all 38 MSB points).
- `tests/runtime`, `tests/gameplay`, `tests/original_ai`, `tests/ui` and the other host suites: runtime
  ownership, map modules, gameplay rules, enemy AI and the dual-screen UI.
- Emulator: Azahar in Old 3DS mode (functional only; its timings are not Old 3DS timings).
- Timing that matters is measured on a real Old 3DS.
- `tools/validation/simulate_view.py` replays the benchmark tour offline with the runtime's visibility
  logic and the console-fitted cost model (for ranking parameter changes before a hardware run).

## Layout

```
src/engine             platform layer, assets, scene streaming, renderer, animation, camera,
                       collision, navigation, combat volumes, audio, profiling
src/gameplay           character controller, AI, combat rules, progression, cutscenes
src/runtime            GameRuntime, MapSession, per-map modules
src/app                GameApp, configuration, log
src/ui, src/lighting, src/visuals   dual-screen UI, source lighting, surface effects
shaders/               PICA200 vertex shaders
third_party/lua50      Lua 5.0 (original enemy AI scripts)
data/gameplay          derived numeric gameplay tables
tools/asset_converter  convert.py + dsconv package
tests/                 converter, engine, runtime and gameplay tests, synthetic fixture
packaging/app.rsf      CIA description
```

## Legal

Dark Souls and its game assets belong to their respective rights holders, including Bandai Namco
and FromSoftware. This project is unofficial and is not affiliated with or endorsed by them or
Nintendo. Generate game asset packs locally from your own installation and keep them out of public
repositories and release attachments. Third-party components retain their own notices and licenses.
