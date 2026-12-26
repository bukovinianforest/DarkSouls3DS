# Asset recipe: from a game folder to the SD bundle

The build converts the player's own Dark Souls Remastered installation with an ordered list of
converter steps (`tools/build_system/recipe_steps.py`), run by a small engine
(`tools/build_system/asset_recipe.py`). This page explains how the recipe works, which steps it
contains, how a step is proven against the production bundle, and which parts of the production
bundle do not have a reproducible producer yet.

## How the recipe runs

- Every step writes an **overlay**: the files it produced, in bundle layout (`maps/<map>/...`,
  `ui/...`, `ai/...`). The bundle is all overlays applied in order; a later step replaces files of an
  earlier one. A step never edits another step's output: converters that edit a map in place get a
  private copy of it (`StepContext.copy_of`), and only the files that changed become the overlay.
- A step that reads the bundle so far (`reads_bundle`) sees `<work>/assets/dataset`, rebuilt from
  the overlays of the steps before it.
- **Cache and `--resume`.** A finished step leaves `complete.json` with its key: a SHA-256 over the
  converter sources (`tools/asset_converter`, `data/gameplay`, `tools/export_crow_transfer.py`), the
  game folder fingerprint, the step's own source code and parameters, and the previous step's key.
  The stamp also records the SHA-256 of every overlay file (and of `removed.json`); it is written
  last, through a rename. With `--resume` a step whose key did not change and whose overlay still
  holds exactly the recorded files is reused; a missing, extra or changed file, or a stamp without
  digests (written before they existed), re-runs the step. Any key change re-runs that step and
  every later one. Without `--resume` every step runs. A step that runs again makes the engine
  rebuild `<work>/assets/dataset` from the overlays, so the bundle never keeps its old output. The
  game folder fingerprint is the (path, size) listing of the read folders plus the executable's
  SHA-256: a same-size edit of a game file is not detected (use `--clean` after editing game files).
- **Parallelism.** Consecutive steps of one `group` run at the same time (the three base map
  conversions, for example); `--jobs` bounds the total.
- **Gaps are reported, not hidden.** A step whose input files (`requires`) no earlier step produced
  is reported as `BLOCKED` and skipped, so one run lists every gap. A step whose input already holds
  its result in a form its converter refuses (`StepBlocked`) is reported the same way. The bundle contract
  (`tools/build_system/asset_contract.json`) then fails the build: an incomplete bundle is never
  published.
- **The contract** lists the 2042 files of the production bundle: 1285 required ones, 73
  `unreferenced` ones that the runtime never loads (textures in `maps/<map>/textures/` whose names the
  map's `scene.dsm` does not reference; they were made for an older Asylum conversion), 3 `unused`
  ones that no code opens (`fog_917.t3x` from an older `fog_gates`, and two stale Firelink conversion
  reports) and 681 `removed` ones: the PSX render mode files (`psxNN[d]/` texture companions and `psx-manifest.json`).
  The PSX mode is no longer part of the runtime or the converter, so a build does not make them.
- **Superseded steps.** A step whose output a later step now makes (`superseded_by`) is not run; it
  stays in the list so that `step_check` can still replay the transition it made in production.
- **Ports** (`tools/build_system/ports/`) replace production steps that were one-off scripts. They
  run in the converter environment and call only tracked converter code; a port's own source and
  data files are hashed into its step's parameters, so editing one re-runs that step and the later
  ones only.
- Regenerated C++ source tables (headers written by some converters) are compared with the tracked
  copies under `src/`. The runtime compiles the tracked copies in, and some hold checksums of bundle
  files (`merchant_camera_source.h` keeps the CRC of each camera file, which the Burg checks on load),
  so a difference fails the build.

## Proving a step against production

The production r4 bundle (`cd7aa19fe2ffa360`) was not built in one run: it is the end of about
forty incremental steps, each applied to the previous bundle. Most intermediate bundles still exist
on the maintainer's machine, so a recipe step can be proven in isolation:

```bash
PYTHONPATH=tools/asset_converter:tools python -m build_system.step_check <step> \
    --game <DSR> --parent <bundle before> --expect <bundle after> --work <scratch> --tex3ds <tex3ds>
```

It runs the step on the earlier bundle and compares its output with every file that changed in the
recorded transition. A step is **verified** when all of them are byte-identical.

## Steps

| # | Step | Converter | Production provenance | Status |
|---|---|---|---|---|
| 1-3 | `map-<map>` | `convert.py --map <map>`; Asylum and Firelink through port `ports/convert_map.py --cutout-min 0 --far-lod-without-uv-seams` | first conversions of the three maps (arguments recorded) | runs; see coverage below and the cutout and far-LOD pins |
| 4-6 | `asylum-lighting`, `-water`, `-cutscene` | `lighting_converter --bonfire-visuals`, `water`, `cutscene_actor --complete` | Asylum bundle script; bonfire flame from milestone 64 | runs |
| 7 | `asylum-kick` | port `ports/asylum_kick.py` (`convert_character` with clips 2050/12050 alone, `critical_resources.append_motions`) | untracked RC phase 2.2 script, 2026-11-19 | appended clip rows identical to production; the bases still differ (item 2) |
| 8 | `burg-lighting` | `lighting_converter --bonfire-visuals` | Burg milestone | runs |
| 9 | `firelink` | `gameplay.firelink --map-dir --asylum-map` | first Firelink bundle | runs |
| 10 | `firelink-bonfire` | `lighting_converter --bonfire-visuals` on Firelink | milestone 64 (`bonfire_flame.t3x`) | from scratch: `bonfire_flame.t3x` identical in all three maps; Firelink `lighting.dsl` still differs |
| 11 | `firelink-lift` | `gameplay.firelink_lift` (`--bundle-maps`, writes `firelink_lift_source.h`) | Firelink-Parish lift, 2026-12-10 | new production data, no earlier bundle to compare: writes m10_02 `objs/o1460` (animated lift, split collision parts PA/PB/GA/GB, zone-only filter-17 planes), the m10_01 posed copy `objs/o1460` (no collision), the top doorway floor strips and both rebuilt BVHs; the lift cues go through `sound-additions` (`firelink-lift` entry of `ports/sound_banks.json`) |
| 12 | `bombs` | `bomb_visuals` | bomb presentation step | runs |
| 13-15 | `fog-gates-<map>` | `fog_gates --map` | fog-gate steps | runs |
| 16-20 | `original-ai`, `oscar-dialogue`, `original-ui`, `title`, `merchant-camera` | `ai_scripts`+`ai_profiles`, `oscar_dialogue`, `ui_convert`, `title_convert`, `merchant_camera --collision-version 1` | shared resources | runs; camera files and `merchant_camera_source.h` identical |
| 21 | `treasure` | `treasure_visuals` with the scope read back from the tracked header (port `ports/treasure_scope.py`) | gameplay effects, 2026-12-03 | from scratch: `treasure_1036.t3x` identical in all three maps |
| 22 | `crow-transfer` | `tools/export_crow_transfer.py` | crow transfer step | runs |
| 23 | `burg-music` | port `ports/audio.py burg-music` (`ambience.build_ambience`, `music.build_music` entity 1013802, and `gargoyle_music.dsb` entity 1013800; checks that exactly one ambience emitter is the roof wind 1013801, by its stored name and sound 100100001) | milestone 71/74 Burg audio, Bell Gargoyles gaps | from scratch: `ambience.dsb`, `boss_music.dsb` identical; `gargoyle_music.dsb` new |
| 24 | `sound-banks` | port `ports/audio.py base-banks` (`build_sound_bank` with the recorded cues, floors and FEV lists of `ports/sound_banks.json`) | milestone 74 Burg bank, firelink-encounters Firelink bank | see `sound-additions` |
| 25 | `crow-return` | port `ports/crow_return.py` (`crow_transfer.export(RETURN_SCENES)`, `o8550`, `crow_return.source_header`) | milestone 74-c3 return crow | from scratch: the 26 cutscene/nest files identical; adds the return rows to `crow_transfer_source.h` |
| 26-27 | `burg-encounters`, `taurus` | `gameplay.*` | Burg steps | runs |
| 28 | `burg-alley` | `gameplay.burg_alley --baseline-map-dir <Burg>` (only `objs/o1318` is taken) | milestone 74-c11 | from scratch: `objs/o1318` identical (3 of 3) |
| 29-30 | `solaire`, `hellkite` | `gameplay.*` (`hellkite` also takes the bridge model `c1201`) | Burg steps | runs |
| 31 | `burg-cells` | `streaming_cells --per-chunk --max-blob-bytes 1048576` | Burg streaming-cell split | **verified** (1 of 1); runs again since 2026-12-16, see below |
| 32 | `trade-death` | `trade_death` | trade/death step | **verified** (5 of 5) |
| 33 | `homeward-icon` | port `ports/homeward_icon.py` (`ui_append.append_subset` with the Homeward Bone, `EquipParamGoods` 330) | status overlay of the gameplay-complete candidate, 2026-12-04 | standalone: the three icon sprites have production's pixels, no GPU growth; the skin still differs (item 5) |
| 34 | `warrior` | `gameplay.warrior_assembly` | warrior assembler | superseded by `player-base`; 32 of 40, see below |
| 35 | `hellkite-repeat` | `gameplay.hellkite_repeat` | Hellkite repeat | **verified** (1 of 1) |
| 36 | `hellkite-battle` | `gameplay.hellkite_battle --base <c3430 after the repeat>` | Hellkite ground battle, 2026-12-04 (`c3430` clips, tail actor `c3431`) | from scratch: `c3430` and `c3431` identical (4 of 4) |
| 37 | `player-base` | port `ports/player_base.py` (`convert_player` with the recorded clip order) | net result of the player chain before the Drake Sword (bundle `8dba5db48cc92933`) | every clip and dummy identical to `8dba`, see below |
| 38 | `drake-sword` | `gameplay.drake_sword_assembly` | Drake Sword | **verified** (233 of 233) |
| 39 | `creator` | `gameplay.creator_resources` | creation gear and faces | **verified** (168 of 168) |
| 40 | `adjacent-visuals` | port `ports/adjacent_visuals.py` (`dsconv.adjacent_visuals.export` on both m10 maps from the same pre-step bundle; two copy names pinned in `ports/adjacent_visuals.json`) | world-visuals 2026-11-28 (`export_adjacent.py`) and the D2 light-row fix 2026-12-04 (`d2_export.py`, `d2_child_dataset.py`) | research replay: the 62 world-visuals textures identical from the recipe's own bundle; both `lighting.dsl` and the ENVL rows identical |
| 41 | `burg-lineage` | port `ports/burg_lineage.py` (legacy base with the recorded INST rows of `ports/burg_lineage.json`, the critical/phase 2/kick appends, `burg_restoration.extend_model` per recorded part list, `crossbow_variant` for `c2550`) | milestone 71-74 bases, rc-combat appends, rc31 restoration, Hellkite bridge, gameplay-complete crossbow | standalone: every intermediate version identical to production's; `c2540` = production, `c2500`/`c2550` = the input of `parish-garrison` |
| 42-44 | `parish-garrison`, `parish-player`, `parish-gate` | `gameplay.parish_*` | Parish courtyard | **verified** (30 of the courtyard's 41 files; the other 11 are `parish-special`'s) |
| 45 | `skull` | `gameplay.skull_motion_assembly` | Alluring Skull | **verified** (66 of 66) |
| 46 | `parish-church` | `gameplay.parish_garrison --parts church` | Parish church | **verified** (2 of 2); from scratch after `burg-lineage`: Burg `c2500`/`c2550` identical to production |
| 47 | `parish-special` | `gameplay.parish_special` | Parish boar and knights | **verified** (13 of 13; of the courtyard's 11 model files 8 identical, the boar `c3460` matches the final bundle, which no longer has its two old textures) |
| 49 | `bell-video` | copies `data/cinematics/s100100.dsv` (pinned SHA-256 `50208e3f…`, DSV1 header checked) to `maps/m10_01_00_00/cinematics/` | cutscene 100100 far cuts, pre-rendered once in Azahar (2026-12-09) and shipped with the repository (owner decision, 2026-12-16) | byte-identical to the console-verified pack (2026-12-10: 429 frames, none held, blank or skipped) |
| 50 | `optional-characters` | port `ports/optional_characters.py` (`optional_encounters` + `burg_encounters.convert_assets`, `asylum_return`, `optional_humanoid.convert_oscar`, recorded appends in `ports/character_chains.json`) | milestone 74 optional encounters, rc-combat appends, Asylum return | standalone: 24 of 24 files identical (`c2792` in both maps, `n6024`) |
| 51 | `firelink-characters` | port `ports/firelink_characters.py` (`firelink_encounters` + `burg_encounters.convert_assets`, merchant `c2510`, humans `n6070`/`n6270` + `neutral_npc`) | firelink-encounters 2026-11-15, milestone 6 humans, rc-phase27 Crestfallen | standalone: 40 of 40 files identical, with the two pins below |
| 52 | `burg-ladder` | port `ports/burg_ladder.py` (the object half of `gameplay.world_resources`) | kick-down ladder `o1208` | standalone: 2 of 2 identical |
| 53 | `sound-additions` | port `ports/audio.py additions` (`build_sound_bank` + `add_missing_bank_events`: bomb, resin, Homeward Bone) | consumables 2026-11-27, gameplay-complete 2026-12-04 | Burg and Firelink `sounds.dsb` identical to production after `sound-banks`, `crow-return` and this step (research replay) |
| 54 | `gargoyle-sounds` | `gameplay.gargoyle_sounds` (`build_sound_bank` over the c5350/c5352 TAE cues of the bundle plus the `gargoyle` entry of `ports/sound_banks.json`, encoded at its `sample_rate` 16000 Hz) | Bell Gargoyles gaps, 2026-12-11 | new production data, no earlier bundle to compare: writes `maps/m10_01_00_00/gargoyle_sounds.dsb` (overlay bank for the Parish roof); the Burg main bank no longer carries the c5350/c5352 cues or the bell 130300002 in the dev pipeline |
| 55 | `breakables` | `dsconv.breakable_pack` (once per map: `breakable_table` + `breakable_mask.find_runs` + `breakable_collision.append_breakable_parts` + `breakable_debris.export_models`) | breakable objects, 2026-12-10 | new production data, no earlier bundle to compare: writes `breakables.dbk`, `breakables/debris.dpk` and replaces `collision.dsc`/`.bvh` of the three maps |
| 56 | `people` | `gameplay.map_events`, `gameplay.map_encounters` on the Burg and Firelink | people and talks, 2026-12-23 | new production data: events, models, talks and voices of the people of both maps, by the converters of the data-driven maps. After `breakables`, whose props come from maps without `events.dsq` |
| 57 | `bounce-clips` | `gameplay.bounce_clips` | reactions to blows, 2026-12-25 | clips 3500 and 3501 of an enemy whose blow bounces off a shield; before `map-sounds`, because the clips have sounds |
| 58 | `map-sounds` | port `ports/audio.py map-sounds` (`dsconv.map_sounds` `cues`, `projects`; `add_missing_bank_events`, `stream_bank`) | weapon classes 2026-12-15, spells 2026-12-21 and people 2026-12-23, which the recorded cues of steps 24 and 51 predate | every sound that the player's clips and packs, the people, enemies, objects, props and events of a map name, by the rule of the data-driven maps; the earlier events and samples stay as they are. The Burg and Firelink banks are then marked as streamed (512 KiB of linear memory, not 2.1 and 1.8 MB); the Asylum's holds the opening film's cues of up to 10 s, stays resident and gets the player's sounds only |
| 59 | `items` | `gameplay.item_catalog` | items and upgrades, 2026-12-22 | item catalogue and item lots of the whole game |
| 60 | `shared-player` | `dsconv.shared_player` | armour packs, 2026-12-21 | moves the player's files that are the same on every map to `chars/c0000`; the class creator reads the armour packs only there |
| 61-76 | `world-<map>` (16 steps) | `tools/roadmap/convert_all.py --maps <map> --finish <bundle>` | the data-driven maps, 2026-12-21..25 | new production data: everything of one map that runs from the game's own scripts (geometry, light, events, enemies, bosses, objects, water, effects, sounds) |
| 77 | `map-seams` | `dsconv.map_seams` over every map (`dsconv.map_zones` first when `m10_03` or `m18_02` is there) | borders, 2026-12-21 | `seams.dsw` and the neighbour's floor and walls in `collision.dsc`/`.bvh`; it needs the final collision of both sides |
| 78 | `story-scenes` | `dsconv.story_all` (`story_scene`, `story_props`, `cutscene_camera`, `cutscene_audio`) | all scenes, 2026-12-26 | the 62 scenes a single player sees that the engine tells itself: `cutscene_<id>.dst/.dcc/.dcs` of 15 maps and `cinematics/<model>/` for what only a scene shows; it reads the models of every map |
| - | `unpublished-maps` | - | builds with a part of the maps, 2026-12-25 | only with `--maps`: removes the maps that are not chosen, after the seams |
| 79 | `out-of-view` | `dsconv.map_sight`, `dsconv.map_clusters` | out-of-view tables, 2026-12-23 | `sight.dss` and `clusters.dct` of every map with a scene, the converted maps included; bound to the final `scene.dsm` and `collision.dsc`, so it stays last. The Asylum held 30 FPS at 11 to 14 of 24 places without `clusters.dct`, with it at all of them |
| 80 | `crow-videos` | - | crow flight films, 2026-12-25 | only when the two local films exist (see below) |
| 81 | `compact-keys` | `dsconv.compact_keys` | compact animation keys, 2026-12-25 | always last: animation keys without the channels that never change, 1.26 GB to 0.63 GB over all maps |

`breakables`: a post-pass over the finished scenes and collisions. It reads `scene.dsm` and
`collision.dsc` of `m18_01_00_00`, `m10_01_00_00` and `m10_02_00_00` and writes into the overlay, per map,
`breakables.dbk` (props, the runs of their triangles in the scene's batches, debris models and pieces),
`collision.dsc` + `collision.bvh` with one collision part per breakable prop appended, and
`breakables/debris.dpk` (the debris models, DSA + textures). `scene.dsm` is not rewritten. The `.dbk`
stores the CRCs of the scene and of the NEW collision file, so any step that changes either file after
`breakables` invalidates it: keep the step after all of those, and re-run it after such a change (it is keyed on the
bundle it reads). The CLI checks the `.dbk` with `validate_breakables_bytes` before it writes anything;
`validate_map_dir` checks `breakables.dbk` whenever the file exists and ignores maps without it. Run it by
hand with `python -m dsconv.breakable_pack --game-dir <game> --map-dir <map> --out-map-dir <out>
--tex3ds <tex3ds> --cache <dir> --report <report.json>`; `--out-map-dir` must differ from `--map-dir`.
The pack appends its parts to the `collision.dsc` it reads, so it needs a collision file without breakable
parts: on a finished bundle that already has them (an incremental build on top of an earlier bundle) a re-run
would add them a second time. When the later steps of such a build leave every `scene.dsm` and
`collision.dsc` unchanged, keep the existing `breakables.dbk` and check it with `validate_breakables_bytes`
instead (done for the Bell Gargoyles gaps bundle, 2026-12-11).

`warrior`: the current assembler is newer than the one that made the recorded transition. Its output
matches the **final** production bundle in 109 of 115 files (every wearable texture and model, and the
creation-screen hair models); the six that differ are the player animation files
(`c0000.dsa`, `c0000_h1.dsa` in each map), which later, unscripted production steps rewrote; the
`player-base` port now writes their net result.

`parish-garrison` and `parish-church` extend the Burg `c2500`/`c2550` that `burg-lineage` writes. The
current `burg_encounters` places the Parish instances itself (with a yaw about 4e-6 rad from this
step's), so without `burg-lineage` both steps would report `BLOCKED`. With it they run from scratch,
and the final Burg `c2500`, `c2540` and `c2550` are identical to production.

`burg-cells`: production split the Burg streaming cells so that no blob is larger than
920672 bytes; `step_check` reproduces the recorded transition byte for byte. The current Burg
conversion has two more chunks than the one production split, and one of them (cell 629, chunk 1890,
933136 bytes) is larger than that cap on its own, so from 2026-12-09 every build reported the step as
`BLOCKED` and shipped Burg with 819 unsplit cells of up to 1.7 MB. On the console that showed as
geometry holes: the visible cells needed up to 10 MB against a 6.2 MB budget, and the large blobs
failed to fit the fragmented linear heap (`out/geometry-holes-20261215`). Per chunk the cap only
rejects and never merges, so the step now uses 1 MiB and the output is the same as with any cap at or
above the largest chunk. A bundle that already carries the later steps can be split in place:
`streaming_cells --per-chunk --max-blob-bytes 1048576 --breakables IN OUT --collision collision.dsc`
keeps the context sections, required-coverage cells and parish-gate's detached batches as they are,
and rebinds `breakables.dbk` (run cells, scene CRC) to the split scene.

`player-base`: the player chain before the Drake Sword was about ten bundle-editing scripts, most of
them untracked. Their net result is the current converter's default player with a fixed clip order
per map, production's dummy order (`ports/player_clip_order.json`, ids only) and `c0000_h1.dsa`, the
hair-1 geometry over the same animation sections. The converter also writes dummy 1, the Drake Sword
bullet origin; production added it only in the `drake-sword` step, which appends it and stops when the
merge would move an existing dummy, so the port leaves it out. Compared with bundle `8dba5db48cc92933` every clip (header, keys,
events, root motion), every dummy (ids, order, rows) and all 47 textures are identical; the geometry
sections match the final production bundle rather than `8dba`. After `drake-sword` the player files
match production's Drake Sword bundle `dffafa0dff5adb39` in every clip and dummy, and the final
production bundle in every section except the clips that later steps append.
In a build from scratch the 66 player animation files (`c0000*.dsa` in the three maps) then differ
from the final production bundle only in two `RMIX` rows: clips 7530 and 7570 have no root-motion
samples, and production stores the unused start index 6166 where the current tools store 0. The
runtime reads root motion only for clips with at least two samples.

## Which maps a bundle holds

`--maps all` (the default) makes all 18 maps; `--maps none` the three hand-written ones (Asylum, Firelink, Burg), which are
in every bundle; `--maps m10_00,m10_03,m15_00` adds the named ones. The recipe always converts every map: a border needs the
collision of both sides, so `map-seams` runs over all of them and `unpublished-maps` takes the rest out afterwards. The
published neighbour keeps the borrowed strip of floor and the walls behind the border.

The game closes the ways to a map the data does not hold (`PersistentSession::absent`, from the `scene.dsm` files at the
start): the player is put back at the border with a message, a script whose event leads there does not start, and the list of
a bonfire leaves its places out.

**The crow's flight.** The far cuts of cutscenes 180125 (Asylum) and 100225 (Firelink) look past the land the Old 3DS can
hold. `data/cinematics/s180125.dsv` and `s100225.dsv` are films of them, made like the bell's film below with
`dev_prerender=1;fog_wall=0;draw_distance=480;budget_mb=36` from cut 20 of 180125 and cut 110 of 100225. They are
git-ignored; without them the game draws those cuts itself and the far land ends in the fog.

## What is missing for the complete production bundle

These parts of the production bundle were made by scripts that are not in the repository, by hand,
or from intermediate files that no longer exist. Until each has a tracked recipe step, a build from
a clean checkout writes these files differently from production.

State on 2026-12-16, from a build from scratch (`build.sh --assets-only`, fresh work directory,
26.3 minutes on 12 jobs, every step run, none `BLOCKED`), compared with the latest complete SD bundle
(the 2026-12-15 weapon-system bundle plus the 2026-12-16 Burg cell patch, 1462 files): 1454 files
are byte-identical. The bundle has one file fewer, because the cutscene video
`maps/m10_01_00_00/cinematics/s100100.dsv` had no recipe step then; since the same day the
`bell-video` step installs it (below). Seven files differ, and
each difference is explained:

- Burg `scene.dsm`, `breakables.dbk`, `collision.dsc`, `collision.bvh`. The recipe splits the cells
  at step 31, and the later steps add 70 cells, all below the blob cap. The reference split the
  finished scene in place. Both scenes have 2223 cells, and neither can be split further. The
  collision files hold the same parts: four breakable parts (`o1403`..`o1406`) come in another
  order, and their vertices and grid entries move with them.
- Burg `sounds.dsb`. The bell 130300002 is only in `gargoyle_sounds.dsb`, which `parish_bell`
  plays from. The reference main bank still carried a copy.
- Asylum `sounds.dsb`. It has five more events (1/5500..5800, 9/6025); see item 1.
- `firelink_assets.json`. A converter report that the runtime does not read.

**Cutscene 100100 video.** The repository ships the recorded pack as
`data/cinematics/s100100.dsv`, and the `bell-video` step copies it into the bundle, so a build needs no
emulator. To record it again (after a change to the Burg scene or the cutscene), the pack is made by hand:
1. Build a pre-render variant of the runtime (`dev_prerender=1`, CMake `DS_LINEAR_HEAP_MB=56`,
   96 MB app mode).
2. Run it in Azahar from a save at the bell lever, and capture the top screen frame by frame.
3. Pack the frames with `dsconv.cinematic_video`.

Then replace the file and `BELL_VIDEO_SHA256` in `recipe_steps.py`. Without the file the runtime shows
the stylised island fallback for the far cuts.

State on 2026-12-09, from a build from scratch with every step and every pin (fresh work
directory, 23.7 minutes on 16 jobs): the build completes all 12 stages. All 1285 required files are
present; 1198 are identical to production, 66 have the same content (the player files above) and 21
differ (items 1, 2, 3 and 5). Two full builds in different work directories gave the same bytes for
every file the changes between them did not touch.

In Azahar (Old 3DS profile, CPU 40 %, the same runtime and saves for both bundles) this bundle
loads the Asylum courtyard, Firelink with the crossing into the Burg, and a Burg spot, with linear
memory close to production's (Asylum 3.62 MiB free after loading against 4.55 MiB). The build before
the far-LOD pin and the `asylum-kick` step did not load the Asylum. Not run on the console.

Already ported (steps 7, 23-25, 33, 40-41 and 48-51 above): the Burg ambience and boss music, the Burg
and Firelink base sound banks and the three bank additions, the return crow (26 files and the
return rows of `crow_transfer_source.h`), the adjacent-map visuals, the Burg `c2500`/`c2540`/`c2550`
lineage, `c2792` and `n6024`, the Firelink enemies, merchant and humans, the Hellkite battle, the
Burg objects `o1318` and `o1208`, and the Homeward Bone inventory icon.

`firelink-characters` keeps two pins from production, both recorded in
`ports/character_chains.json`: the Firelink enemies have no chase clip 500 (production converted
them before `npc_animation_dependencies` added it), and `n6070`/`n6270` keep the BC1 alpha opaque
(they were converted before commit `43c3970`). Removing a pin gives the current converter's result,
which differs from production.

The Asylum and Firelink map steps keep one more pin: production converted both maps before commit
`a135a08` (2026-11-15), which raised cutout textures (sampled by alpha-tested map materials) to
`Profile.cutout_min` = 64 px. `ports/convert_map.py --cutout-min 0` runs `convert.py` with the old
rule; it changes only the 11 Asylum and 12 Firelink cutout textures and `scene.dsm`, and gives all
117 Asylum and 86 Firelink map textures in production bytes. It also keeps r4's smaller textures, so
the Old 3DS memory budget does not change. The Burg conversion is newer and uses the current rule.

The same two maps also keep production's far-LOD rule. Commit `991e798` (2026-11-22) reduced meshes
with UV seams with the indexed simplifier in the far LOD, so the current converter writes LOD1 at
about 87 % of LOD0 (Asylum 16.4 of 18.9 MB). Production's last scene pass for these maps (the
2026-12-03 seam fix) converted them with `geometry._has_uv_seams` forced to `False`, which gives the
earlier position-only reduction: production LOD1 is 5.8 MB (Asylum) and 11.0 MB (Firelink). In
Azahar the run 14 bundle without this rule was rejected in the Asylum courtyard: the preload filled
linear memory (17.6 MiB of geometry against production's 11.4 MiB) and the bomb and fog-gate
effects could not allocate. `ports/convert_map.py --far-lod-without-uv-seams` (`FAR_LOD_WITHOUT_UV_SEAMS`
in `recipe_steps.py`) repeats production's rule: the Asylum gets 6.9 MB of LOD1 (2.25 MB around the
courtyard start against production's 2.20 MB). Firelink gets 15.5 MB, still above production's
11.0 MB; the rest of that difference is not traced. Geometry runs in the converter's
main process, so the replaced function also holds where worker processes are spawned (Windows).

The `merchant-camera` step keeps the collision format of its files: production wrote both camera
files on 2026-11-28 (commit `4c89dc1`) in DSC1, hours before commit `1af9f55` raised the collision
format to DSC2, which stores the MSB hit filter in the part flags. The runtime compiles in their CRCs
(`merchant_camera_source.h`), so `MERCHANT_CAMERA_COLLISION_VERSION = 1` in `recipe_steps.py` passes
`--collision-version 1`: `write_collision(version=1)` writes the same layout without the
source-filter part bits. Both files and the header are then identical to production; the runtime
does not change.

Still missing:

1. **Asylum base sound bank.** Its producer is not traced. The Asylum `sounds.dsb` is the map
   conversion's bank plus the crow, return crow and additions, so it differs from production.
2. **Not reproducible byte for byte.** `o1314`, Asylum `c2232`, `o8549` and the Asylum
   `c2500`/`c2550` bases were made with converter versions whose output later changed on purpose
   (the BC1 alpha fix, the AlphaTest fix). Their current output must be checked in the emulator and on
   hardware before it replaces the production files. The Asylum `c2500`/`c2550` lacked the kick
   clips the runtime requires (2050, and 12050 for `c2500`); step 7 appends them, and the appended
   clip rows equal production's.
3. **Graphics passes on `scene.dsm`.** Traced on 2026-12-09:
   - world-visuals (`2804c64f` → `42cb939b`) and D2 (`170f4445` → `54182148`) are step 40: the tracked
     `adjacent_visuals` is the fixed exporter, so one run gives both. `collision_roles` needs no step:
     the recipe's map conversion already writes production's collision files.
   - The seam fix (`4c907707` → `0e3acec5`) edge-filled 89 ETC1A4 cutout textures and replaced
     far-LOD chunks of the three scenes. The current converter edge-fills cutout textures itself, so
     with the cutout pin above every map texture it touched is identical. Its scene patch is not
     reproducible byte for byte: the Asylum `scene.dsm` keeps 37 chunks of the pre-pass scene
     (146,253 triangles) that no tested converter revision writes. Its far-LOD emulation
     (`DS_EMULATE=no_uv_seam_far_lod`, a monkeypatch outside the repository) is now the far-LOD pin
     above, so LOD1 sizes follow production.
   - One Firelink copy, `adj_e8a87318ea6113619c856a7d.t3x`, is named after the hash of the Burg ivy
     texture before the edge fill; the current export would name the same bytes after the filled
     content. `adjacent_visuals.export(names=...)` takes a content sha256 → name map (owner decision,
     2026-12-09), and `ports/adjacent_visuals.json` pins this name; a pin applies only to exactly
     those bytes. Since the converter chooses the mip filter per texture (`textures.mip_filter`, 2026-12-23),
     this ivy and the Firelink cliff that the Burg copies (`adj_ab338ba3a3912b304c5c4f98.t3x`) have other
     bytes: both names are pinned to the new content. A later change of the texture encoding needs new
     hashes there (`tests/converter/test_adjacent_visuals.py` encodes both and fails until then).
   - The Parish courtyard step already writes production's `scene.dsm` change (two gate chunks
     zeroed) and `collision.bvh`; the Burg `scene.dsm` differs only because its input does.
   - The Burg texture `m15_tree_04_m1b5a95f6a00c31c0.t3x`: production left it without the edge fill
     (the seam pass captured the Burg only with the `m15` texture area), and the current converter
     fills it. A "no fill" pin for this one name would reproduce it; not made.
   - Consequence: the three `scene.dsm` files stay different from production. They must be checked in
     the emulator and on hardware before a build from scratch replaces the production scenes.
4. **Tables compiled into the runtime:** done. Without a pin a scratch build regenerated
   `merchant_camera_source.h` with other camera-file CRCs (DSC2 files: each differed in 7 bytes, the
   version, the flags of one part and the metadata CRC), and the build refused the bundle. The DSC1
   pin of the `merchant-camera` step (owner decision, 2026-12-09) gives both files and the header in
   production bytes.
5. **Analysed 2026-12-09, left as they are:**
   - Asylum `objs/o0500/o0500.dsa`: only `VDAT` differs; 49 vertex normals differ by one quantization
     step. Production converted it on 2026-11-27; commit `50fb449` (2026-12-03, mesh simplification
     guard) most likely changed the rounding. Both environments have the same Python, numpy, meshopt
     and soulstruct versions. Not proven by a replay of the older converter.
   - `ui/ui_original.dsu`: the font glyphs sit at other atlas positions (same metrics), the colour
     records are in another order, and the placements are the same. Production also held the
     Homeward Bone icon (goods 330, three sizes), which its untracked status overlay appended on
     2026-12-04; step 33 now appends it (same pixels, no GPU growth). The skin still differs in
     packing.
   - Six JSON files (`lighting_report.json` of the three maps, `firelink_assets.json`,
     `cutscene_180101_objects.json`, `ui/title/title_manifest.json`) are converter reports; the
     runtime reads no JSON. The current converter writes more fields, and production kept reports of
     earlier intermediate files (its Asylum report describes a 12192-byte `lighting.dsl`, the
     bundle holds the 14896-byte one).

The way forward is one tracked step or port per item, each proven with `step_check` on its recorded
transition, oldest first. Where the original intermediate input is lost (items 2 and 3), the step
has to be re-derived, and its output will differ from the production bytes; such differences must be
checked in the emulator and on hardware before the result replaces the production bundle.
