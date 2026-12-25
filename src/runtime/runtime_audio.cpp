#include "game_runtime.h"
namespace ds::runtime {
using namespace ds::app;
void GameRuntime::updateAudio(Frame& frame_state) {
    if(map_.surfaces_ready) {
        Vec3 explosions[ds::visuals::BombPresentation::kCapacity];
        const unsigned n=map_.surfaces.bombs().update(map_.actors.projectiles,paused?0.f:frame_state.dt,explosions);
        for(unsigned i=0;i<n;++i)pushSound(&map_.actors,TaeSoundCue{5,6900},explosions[i],7550,"Firebomb FXR",0);
        if(n)logf("Firebomb source FX: detonations=%u ready=%u total=%lu overflow=%lu sound=5/6900",n,
            unsigned(map_.surfaces.bombs().ready()),(unsigned long)map_.surfaces.bombs().state().started,
            (unsigned long)map_.surfaces.bombs().state().overflow);
    }
    if (map_.audio.initialized()) {
        const uint64_t subsystem_start = ticks();
        map_.audio.setListener(frame_state.eye, frame_state.view_yaw);
        // Wakes/sleeps the Bell Gargoyle overlay by the player's distance (disabled off Burg).
        map_.gargoyle_sounds.update(player.position(), frame_state.dt);
        const auto coating=playerCoatingFrame();
        const auto* item=coating.count?coating_source::item(coating.goods):nullptr;
        const uint32_t sound=item?item->sound:0;
        if(sound!=map_.coating_sound) {
            map_.audio.stopLoop(map_.coating_audio);map_.coating_audio={};map_.coating_sound=sound;
            logf("coating sound binding id=%lu available=%u frame=%lu",(unsigned long)sound,
                 unsigned(sound && map_.audio.findEvent(5,sound)>=0),(unsigned long)frame);
        }
        if(sound && map_.audio.findEvent(5,sound)>=0) {
            // ChrWepEnchantSlot uses the mean of its dummy206 positions for one
            // owned sound, while its visual emits once per attachment.
            Vec3 position{};for(unsigned i=0;i<coating.count;++i)position=position+coating.points[i];
            position=position*(1.f/coating.count);
            if(!map_.audio.moveLoop(map_.coating_audio,position))
                map_.coating_audio=map_.audio.playLoop(5,sound,dsf::kSoundAnyMaterial,position);
        }
        for (int k = 0; k < map_.actors.sound_count; k++) {
            const PendingSound& snd = map_.actors.sounds[k];
            const Vec3 rel = snd.pos - frame_state.eye;
            if (rel.x * rel.x + rel.y * rel.y + rel.z * rel.z > 40.0f * 40.0f) continue;  // beyond every event's range
            uint16_t mat = dsf::kSoundAnyMaterial;
            CollisionHit hit;
            if (snd.type == 8 && cerr == LoadError::None &&
                map_.col_query.raycast(snd.pos + Vec3(0, 0.5f, 0), Vec3(0, -1, 0), 1.5f, CollisionFilter(), &hit))
                mat = uint16_t(hit.surface.material % 100);  // footsteps: the floor's material
            const uint32_t missing_before = map_.audio.stats().missing;
            map_.audio.play(snd.type, snd.id, mat, snd.pos);
            if(snd.type==1 && snd.id==8000 && snd.emitter && !std::strcmp(snd.emitter,"player")) {
                const auto& t=map_.audio.lastPlay();
                const char* sample=t.sample>=0 && uint32_t(t.sample)<map_.sound_bank.sample_count?map_.sound_bank.samples[t.sample].name:"none";
                logf("movement cue: clip=%lu TAE=1/8000 admission=%u event=%d sample=%d/%s voice=%d gain=%.6f/%.6f frame=%lu",
                    (unsigned long)snd.clip,unsigned(t.result),t.event,t.sample,sample,t.voice,t.left,t.right,(unsigned long)frame);
            }
            if (map_.audio.stats().missing != missing_before) {
                uint32_t slot = 0;
                while (slot < map_.actors.missing_sound_kinds &&
                       (map_.actors.missing_sounds[slot].type != snd.type ||
                        map_.actors.missing_sounds[slot].id != snd.id ||
                        map_.actors.missing_sounds[slot].material != mat)) ++slot;
                if (slot < map_.actors.missing_sound_kinds) ++map_.actors.missing_sounds[slot].count;
                else if (slot < 16) {
                    MissingSound& m = map_.actors.missing_sounds[map_.actors.missing_sound_kinds++];
                    m.type = snd.type; m.id = snd.id; m.material = mat;
                    m.clip = snd.clip; m.emitter = snd.emitter; m.count = 1;
                    // First occurrence only; logf queues to the accepted async writer.
                    logf("sound missing: type=%u id=%lu material=%u emitter=%s clip=%lu frame=%lu",
                         unsigned(snd.type), (unsigned long)snd.id, unsigned(mat),
                         snd.emitter ? snd.emitter : "unknown", (unsigned long)snd.clip, (unsigned long)frame);
                } else ++map_.actors.missing_sound_overflow;
            }
        }
        map_.sound_places.update(frame_state.eye);  // after the fight's sounds: they choose their voices first
        map_.audio.update();
        frame_state.audio_ms = msSince(subsystem_start);
    }
    if(!map_.audio.initialized())for(int k=0;k<map_.actors.sound_count;++k) {
        const auto& s=map_.actors.sounds[k];if(s.type==1&&s.id==8000)
            logf("movement cue unavailable: clip=%lu DSP/bank inactive sound_config=%u frame=%lu",(unsigned long)s.clip,unsigned(cfg.sound),(unsigned long)frame);
    }
    map_.actors.sound_count = 0;
    if (persistent_.finite_audio.initialized()) {
        const uint64_t start=ticks();
        const auto voice=persistent_.finite_audio.voice();
        const auto binding=persistent_.finite_audio.bindings();
        persistent_.finite_audio.update();
        if(binding!=persistent_.finite_audio.bindings())
            logf("finite audio deferred bank: ready=%u asset=%s backend=%u service=%08lx",
                unsigned(persistent_.finite_audio.initialized()),loadErrorString(persistent_.finite_audio.loadError()),
                unsigned(persistent_.finite_audio.streamer.initError()),(unsigned long)persistent_.finite_audio.streamer.serviceError());
        if(voice && !persistent_.finite_audio.voice())logf("finite audio ended id=%lu read_failures=%lu cache_failures=%lu submitted=%lu",
            (unsigned long)voice,(unsigned long)persistent_.finite_audio.streamer.readFailures(),(unsigned long)persistent_.finite_audio.streamer.cacheFailures(),
            (unsigned long)persistent_.finite_audio.streamer.playbackStats().submitted);
        frame_state.audio_ms+=msSince(start);
    }
    if (map_.amb.initialized()) {  // also refills one stream block when one is due
        const uint64_t subsystem_start = ticks();
        map_.amb.setListener(frame_state.eye, frame_state.view_yaw);
        gateRoofWind();  // Burg: MSB sound 1013801 only at flag 3 (no-op elsewhere)
        map_.amb.update();
        if (cfg.ambience_log && frame % 60 == 0) {
            if (map_.sound_places.initialized()) logf("sound places: %lu playing", (unsigned long)map_.sound_places.playing());
            for (uint32_t k = 0; k < map_.streamer.slotCount(); k++) {
                uint32_t st, pos, queued;
                bool playing;
                float g[4];
                if (!map_.streamer.slotInfo(k, &st, &pos, &playing, &queued, g)) continue;
                logf("ambience slot %lu: %s pos %lu %s queued %lu gains %.3f %.3f %.3f %.3f eye %.1f %.1f %.1f",
                     (unsigned long)k, map_.ambience.streams[st].name, (unsigned long)pos, playing ? "playing" : "STOPPED",
                     (unsigned long)queued, g[0], g[1], g[2], g[3], frame_state.eye.x, frame_state.eye.y, frame_state.eye.z);
            }
        }
        frame_state.ambience_ms = msSince(subsystem_start);
    }
    const bool burg=world_maps::is(cfg.map,world_maps::Burg);
    if (burg) selectBurgMusic();  // Taurus or Bell Gargoyle track; switches only while silent
    else selectScriptMusic();
    if (map_.boss_music.initialized()) {
        const uint64_t subsystem_start = ticks();
        const bool was_playing = map_.boss_music.playing();
        const uint32_t failures = map_.boss_music.failures();
        const bool voiced_line = persistent_.finite_audio.voice() != 0;
        if (map_.boss_music.setDialogueActive(voiced_line, frame_state.dt))
            logf("source music mix map=%s: voiced_dialogue=%u target_scale=%.2f", cfg.map,
                 unsigned(voiced_line), voiced_line ? 0.35 : 1.0);
        map_.boss_music.update(!map_.crow_transfer.active() && (world_maps::is(cfg.map,world_maps::Firelink) ? persistent_.progression.flag(11810000) : map_.script_track?map_.script_music==map_.script_track : burg?burgMusicEncounter():map_.asylum_events.bossHudVisible()), player.health() > 0 && player.state() != CharacterState::Dead);
        if (was_playing != map_.boss_music.playing() || failures != map_.boss_music.failures())
            logf("source music map=%s: %s starts=%lu stops=%lu failures=%lu", cfg.map,map_.boss_music.playing() ? "start" : "stop",
                 (unsigned long)map_.boss_music.starts(), (unsigned long)map_.boss_music.stops(), (unsigned long)map_.boss_music.failures());
        frame_state.audio_ms += msSince(subsystem_start);
    }
    frame_state.anim_ms= msSince(frame_state.t0);

}
}
