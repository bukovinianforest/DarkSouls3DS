#include "game_runtime.h"
#include "map_paths.h"
namespace ds::runtime {
using namespace ds::app;
namespace {
constexpr uint32_t kStreamedSoundBlock = 512 * 1024;  // the player's own sounds and those of a fight
}
void GameRuntime::initializeResidentSound() {
    // Sound: the bank's samples go to linear memory for the DSP; without DSP firmware the game is silent.

    if (cfg.sound) {
        char sound_path[256];
        mapFile(sound_path, sizeof(sound_path), cfg.data_root, cfg.map, "sounds.dsb");
        // A bank too large for linear memory keeps only its tables here; its samples are read while playing.
        uint32_t sdat_offset = 0;
        LoadError se = loadSoundBankMeta(sound_path, &map_.sound_bank, &sdat_offset);
        const bool streamed = se == LoadError::None && (map_.sound_bank.info->flags & dsf::kSoundBankStreamed);
        if (se == LoadError::None && !streamed) {
            freeSoundBank(&map_.sound_bank);
            se = loadSoundBank(sound_path, &map_.sound_bank);
        }
        if (streamed) map_.sound_backend.streamFrom(sound_path, sdat_offset, kStreamedSoundBlock);
        if (se != LoadError::None)
            logf("sound: %s (%s)", loadErrorString(se), sound_path);
        else if (!map_.sound_backend.init())
            logf("sound: DSP unavailable (sdmc:/3ds/dspfirm.cdc missing?), silent");
        else if (!map_.audio.init(&map_.sound_backend, &map_.sound_bank))
            logf("sound: %lu KiB sample upload failed (linear allocation or DSP cache service), silent",
                 (unsigned long)(map_.sound_bank.adpcm_size / 1024));
        else if (streamed)
            logf("sound: %lu events, %lu samples, %lu KiB read while playing into %lu KiB, tables %lu B (linear free %lu KiB)",
                 (unsigned long)map_.sound_bank.event_count, (unsigned long)map_.sound_bank.sample_count,
                 (unsigned long)(map_.sound_bank.adpcm_size / 1024), (unsigned long)(map_.sound_backend.uploadedBytes() / 1024),
                 (unsigned long)map_.sound_bank.size, (unsigned long)(linearSpaceFree() / 1024));
        else {
            logf("sound: %lu events, %lu samples, %lu KiB ADPCM in linear memory (linear free %lu KiB)",
                 (unsigned long)map_.sound_bank.event_count, (unsigned long)map_.sound_bank.sample_count,
                 (unsigned long)(map_.sound_backend.uploadedBytes() / 1024), (unsigned long)(linearSpaceFree() / 1024));
            // NDSP owns its linear copy. Keep only lookup/decoder metadata on the CPU: retaining
            // the complete SDAT here exhausted Old 3DS's normal heap before draw/profiler setup.
            const uint32_t released = discardSoundBankSamples(&map_.sound_bank);
            logf("sound memory: CPU samples released %lu B, CPU bank %lu B; normal used %lu/%lu KiB",
                 (unsigned long)released, (unsigned long)map_.sound_bank.size,
                 (unsigned long)(mallinfo().uordblks / 1024), (unsigned long)(envGetHeapSize() / 1024));
        }
    }
}
void GameRuntime::initializeAudio() {
    map_.opening_sound_cues_ready= false;
    if (cfg.dev_opening) {
        char cue_path[256];
        snprintf(cue_path, sizeof(cue_path), "%s/cutscene_180101.dcs", map_.map_dir);
        map_.opening_sound_cues_ready = map_.opening_sound_cues.load(cue_path);
        if (map_.opening_sound_cues_ready)
            logf("REMO audio: %lu source TAE PlaySound cues loaded; emitter positions use centered diagnostic audio",
                 (unsigned long)map_.opening_sound_cues.cueCount());
        else
            logf("REMO audio: cue sidecar unavailable or invalid (%s)", cue_path);
    }
    // Finite voices retain channels 20/21 across a death respawn/map replacement.
    if (cfg.sound) {
        char path[256];snprintf(path,sizeof(path),"%s/dialogue_voice.dsb",map_.map_dir);
        auto& finite=persistent_.finite_audio;
        if(finite.bind(path))
            logf("finite audio: %lu source streams, channels 20/21, retained_death=%u",
                 (unsigned long)finite.streamCount(),unsigned(finite.deathPlaying()));
        else logf("dialogue audio unavailable: asset=%s backend=%u service=%08lx path=%s; text remains available",
                 loadErrorString(finite.loadError()),unsigned(finite.streamer.initError()),
                 (unsigned long)finite.streamer.serviceError(),path);
    }
    // Bell Gargoyle cues (Burg): an overlay bank loaded near the Parish roof (GargoyleSoundBank), after the
    // main bank. Only its metadata prefix is read here; a missing file leaves it disabled.
    if (cfg.sound && world_maps::is(cfg.map,world_maps::Burg)) {
        char path[256];snprintf(path,sizeof(path),"%s/gargoyle_sounds.dsb",map_.map_dir);
        map_.gargoyle_sounds.open(path,&map_.audio,&map_.sound_backend);
    }
    // Ambience: the MSB's ambient regions, streamed from the SD card while playing.

    if (cfg.sound) {
        char amb_path[256];
        mapFile(amb_path, sizeof(amb_path), cfg.data_root, cfg.map, "ambience.dsb");
        LoadError ae = loadAmbience(amb_path, &map_.ambience);
        if (ae != LoadError::None)
            logf("ambience: %s (%s)", loadErrorString(ae), amb_path);
        else {
            AmbienceConfig acfg;
            acfg.master *= cfg.ambience_gain > 0.0f ? cfg.ambience_gain : 1.0f;
            if (!map_.streamer.init(&map_.ambience,16,persistent_.finite_audio.initialized()?2:3) || !map_.amb.init(&map_.streamer, &map_.ambience, acfg))
                logf("ambience unavailable: backend=%u service=%08lx",unsigned(map_.streamer.initError()),(unsigned long)map_.streamer.serviceError());
            else {
                logf("ambience: %lu regions, %lu streams, %lu slots, master %.2f", (unsigned long)map_.ambience.emitter_count,
                     (unsigned long)map_.ambience.stream_count, (unsigned long)map_.streamer.slotCount(), acfg.master);
                // After amb.init (which enables every emitter): the roof wind stays off until flag 3.
                if (world_maps::is(cfg.map,world_maps::Burg)) bindRoofWind();
            }
            map_.startSoundPlaces(acfg.master, map_.sound_backend.uploadedBytes());
        }
    }
    // Music retains its dedicated DSP channels in both maps.

    if (cfg.sound && world_maps::is(cfg.map,world_maps::Burg)) loadBurgMusic();
    else if (cfg.sound && (world_maps::is(cfg.map,world_maps::Asylum) || world_maps::is(cfg.map,world_maps::Firelink))) {
        const bool firelink=world_maps::is(cfg.map,world_maps::Firelink);
        char path[256];
        snprintf(path, sizeof(path), "%s/%s", map_.map_dir,firelink?"map_music.dsb":"boss_music.dsb");
        const LoadError error = loadAmbience(path, &map_.boss_music_data);
        if (error != LoadError::None)
            logf("source music %s: %s (%s)", cfg.map, loadErrorString(error), path);
        else if (!map_.music_streamer.init(&map_.boss_music_data, 22, 1) || !map_.boss_music.init(&map_.music_streamer, map_.boss_music_data,firelink?firelink_source::kMusicSound:180100001)) {
            map_.music_streamer.shutdown();
            logf("source music %s: invalid source streams or DSP unavailable",cfg.map);
        } else logf("source music %s intro+loop ready, channels 22/23, source gain %.3f",cfg.map,
                    map_.boss_music_data.emitters[0].volume);
    }
    else if (cfg.sound) if (const int32_t first = map_module_.get().firstMusic(*this)) openScriptMusic(first);
}
// Burg track switch (selectBurgMusic) and first open (loadBurgMusic). The caller keeps BossMusic silent: its
// shutdown stops nothing, then the streamer's worker is joined and its buffers freed before it re-opens on
// the other file (one linear allocation per buffer, at a switch only).
bool GameRuntime::openMusicTrack(const AmbienceData& data, uint32_t sound) {
    map_.boss_music.shutdown();
    map_.music_streamer.shutdown();
    if (!map_.music_streamer.workerJoined()) return false;  // still owns the old file and buffers
    if (!map_.music_streamer.init(&data, 22, 1)) return false;
    if (map_.boss_music.init(&map_.music_streamer, data, sound)) return true;
    map_.music_streamer.shutdown();
    return false;
}
}
