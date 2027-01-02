#include "lighting/lighting_system.h"

#include <cstdlib>
#include <cstring>

namespace ds {

namespace {

constexpr uint16_t kNoZone = 0xFFFF;

}  // namespace

bool LightingSystem::init(const LightingData* data, PartName part_name, const void* ctx, uint32_t part_count,
                          const LightingConfig& cfg) {
    shutdown();
    if (!data || !data->info || !part_name || part_count > 0xFFFF) return false;
    if (!(cfg.zfar > cfg.znear) || !(cfg.znear > 0.0f)) return false;
    if(cfg.fog_depth!=FogDepthMode::Perspective && cfg.fog_depth!=FogDepthMode::Linear)return false;
    if (part_count) {
        part_zone_ = static_cast<uint16_t*>(malloc(sizeof(uint16_t) * part_count));
        if (!part_zone_) return false;
    }
    for (uint32_t i = 0; i < part_count; i++) {
        part_zone_[i] = kNoZone;
        const char* name = part_name(ctx, i);
        if (!name) continue;
        for (uint32_t z = 0; z < data->zone_count; z++) {
            if (!strncmp(name, data->zones[z].part_name, sizeof(data->zones[z].part_name))) {
                part_zone_[i] = uint16_t(z);
                break;
            }
        }
    }
    data_ = data;
    cfg_ = cfg;
    part_count_ = part_count;
    const int want = cfg.max_point_lights >= 0 ? cfg.max_point_lights : int(data->info->max_point_lights);
    max_lights_ = uint32_t(want < 0 ? 0 : (want > lighting::kMaxPointLights ? lighting::kMaxPointLights : want));
    for (int i = 0; i < kFogLutEntries; i++) depth_[i] = fogLutDepth(i / 128.0f, cfg.znear, cfg.zfar,cfg.fog_depth);
    original_ = engineFogCurve(cfg.fog_near, cfg.fog_far, cfg.scene_fog_color);
    if (cfg.distance_fog) original_ = distanceFogCurve(original_);
    if (cfg.distance_fog && cfg.fog_wall) original_ = fogWallCurve(original_, cfg.fog_far, cfg.fog_wall_clear);
    tone_=tone_from_=tone_to_=SourceTone();
    world_ = FogBlend();
    chars_ = FogBlend();
    zone_ = -1;
    have_light_ = false;
    blend_t_ = 1.0f;
    stats_ = LightingStats();
    if (data->info->default_light != dsl::kNoDefault) {
        lighting::zoneFromRecord(data->char_lights[data->info->default_light], &cur_);
        from_ = to_ = cur_;
        have_light_ = true;
    }
    return true;
}

void LightingSystem::shutdown() {
    free(part_zone_);
    part_zone_ = nullptr;
    part_count_ = 0;
    data_ = nullptr;
    tone_=tone_from_=tone_to_=SourceTone();
    zone_ = -1;
    lamp_ = nullptr;
    have_light_ = false;
}

int LightingSystem::zoneOfPart(int part) const {
    if (!data_ || part < 0 || uint32_t(part) >= part_count_ || part_zone_[part] == kNoZone) return -1;
    return part_zone_[part];
}

const dsl::LightZone* LightingSystem::zone(int z) const {
    return data_ && z >= 0 && uint32_t(z) < data_->zone_count ? &data_->zones[z] : nullptr;
}

FogCurve LightingSystem::fogTarget(uint16_t rec, bool* original) const {
    *original = true;
    if (rec == dsl::kNoRecord || rec >= data_->fog_count) return original_;
    const dsl::FogRecord& f = data_->fogs[rec];
    if (!(f.flags & dsl::kFogActive)) return original_;
    FogCurve c;
    memcpy(c.color, f.color, sizeof(c.color));
    c.begin = f.begin;
    c.end = f.end;
    c.density = f.density;
    // Engine fade over the end of the draw distance, so the far plane stays hidden.
    c.tail_end = cfg_.fog_far;
    c.tail_begin = cfg_.fog_far * (1.0f - data_->info->fog_tail_fraction);
    *original = false;
    if(cfg_.distance_fog)c.tail_begin=c.tail_end=0; // source fog, no engine draw-range tail
    if(cfg_.distance_fog && cfg_.fog_wall)c=fogWallCurve(c,cfg_.fog_far,cfg_.fog_wall_clear);
    return c;
}

void LightingSystem::setViewRange(float zfar, float fog_far, float fog_wall_clear) {
    if (!data_ || !(zfar > cfg_.znear)) return;
    cfg_.zfar = zfar; cfg_.fog_far = fog_far; cfg_.fog_wall_clear = fog_wall_clear;
    for (int i = 0; i < kFogLutEntries; i++) depth_[i] = fogLutDepth(i / 128.0f, cfg_.znear, cfg_.zfar, cfg_.fog_depth);
    original_ = engineFogCurve(cfg_.fog_near, cfg_.fog_far, cfg_.scene_fog_color);
    if (cfg_.distance_fog) original_ = distanceFogCurve(original_);
    if (cfg_.distance_fog && cfg_.fog_wall) original_ = fogWallCurve(original_, cfg_.fog_far, cfg_.fog_wall_clear);
    if (zone_ < 0) return;
    const dsl::LightZone& zr = data_->zones[zone_];
    bool original = true;
    const FogCurve w = fogTarget(zr.world_fog, &original);
    retarget(&world_, w, original, true);
    const FogCurve c = cfg_.distance_fog && cfg_.fog_wall ? w : fogTarget(zr.char_fog, &original);
    retarget(&chars_, c, original, true);
    evalFog(&world_, blend_t_);
    evalFog(&chars_, blend_t_);
}

void LightingSystem::curveLut(const FogCurve& c, float out[kFogLutEntries]) const {
    for (int i = 0; i < kFogLutEntries; i++) out[i] = 1.0f - fogAmount(c, depth_[i]);
}

void LightingSystem::retarget(FogBlend* b, const FogCurve& target, bool original, bool snap) {
    curveLut(target, b->to_vis);
    memcpy(b->to_color, target.color, sizeof(b->to_color));
    if (snap) {
        memcpy(b->from_vis, b->to_vis, sizeof(b->from_vis));
        memcpy(b->from_color, b->to_color, sizeof(b->from_color));
        b->from_original = original;
    } else if (b->active) {
        memcpy(b->from_vis, b->out.visibility, sizeof(b->from_vis));
        memcpy(b->from_color, b->out.color, sizeof(b->from_color));
        b->from_original = false;
    } else {
        curveLut(original_, b->from_vis);
        memcpy(b->from_color, original_.color, sizeof(b->from_color));
        b->from_original = true;
    }
    b->to_original = original;
}

void LightingSystem::evalFog(FogBlend* b, float t) {
    b->active = !((t >= 1.0f || b->from_original) && b->to_original);
    if (!b->active) return;
    for (int k = 0; k < 3; k++) b->out.color[k] = b->from_color[k] + (b->to_color[k] - b->from_color[k]) * t;
    for (int i = 0; i < kFogLutEntries; i++)
        b->out.visibility[i] = b->from_vis[i] + (b->to_vis[i] - b->from_vis[i]) * t;
    b->out.revision = ++revision_;
    stats_.fog_rebuilds++;
}

void LightingSystem::update(int part, float dt) {
    stats_.char_queries = stats_.lights_considered = stats_.lights_applied = stats_.max_lights_one_char = 0;
    if (!data_) return;
    const int z = zoneOfPart(part);
    if (z < 0 && part >= 0) stats_.unknown_parts++;
    bool changed = false;
    if (z >= 0 && z != zone_) {
        const dsl::LightZone& zr = data_->zones[z];
        const bool first = zone_ < 0;
        zone_ = z;
        tone_from_=tone_;tone_to_=SourceTone();
        for(uint32_t i=0;i<data_->tone_count;++i)
            if(!strncmp(zr.part_name,data_->tones[i].part_name,16) && SourceTone(data_->tones[i].tone).supported()) {
                tone_to_=data_->tones[i].tone;break;
            }
        if(first)tone_=tone_from_=tone_to_;
        stats_.zone_changes++;
        changed = true;
        // Blend from what is on screen; a zone without a light record keeps the current target.
        if (have_light_) from_ = cur_;
        if (zr.char_light != dsl::kNoRecord) {
            lighting::ZoneLight target;
            lighting::zoneFromRecord(data_->char_lights[zr.char_light], &target);
            if (!have_light_) {
                from_ = cur_ = target;
                have_light_ = true;
            }
            to_ = target;
        }
        bool original = true;
        FogCurve w = fogTarget(zr.world_fog, &original);
        retarget(&world_, w, original, first);
        // A character fogged in another colour would stand out against the fog wall.
        FogCurve c = cfg_.distance_fog && cfg_.fog_wall ? w : fogTarget(zr.char_fog, &original);
        retarget(&chars_, c, original, first);
        blend_t_ = first ? 1.0f : 0.0f;
    }
    const bool blending = blend_t_ < 1.0f;
    if (blending) {
        const float bs = data_->info->blend_seconds;
        blend_t_ = bs > 0.0f && dt >= 0.0f ? blend_t_ + dt / bs : 1.0f;
        if (blend_t_ > 1.0f) blend_t_ = 1.0f;
    }
    if (have_light_) lighting::lerpZone(from_, to_, blend_t_, &cur_);
    if (changed || blending) {
        tone_=blendTone(tone_from_,tone_to_,blend_t_);
        evalFog(&world_, blend_t_);
        evalFog(&chars_, blend_t_);
    }
}

const dsl::LightZone* LightingSystem::worldZone(const char* name) const {
    if(!data_ || !enabled_ || !name) return nullptr;
    for(uint32_t i=0;i<data_->world_zone_count;++i)
        if(!std::strcmp(data_->world_zones[i].part_name,name))return &data_->world_zones[i];
    return nullptr;
}

bool LightingSystem::worldLight(const dsl::LightZone* z, const float env_sh[3][4], lighting::CharacterLight* out) const {
    if(!data_ || !enabled_ || !z || z->char_light==dsl::kNoRecord || !env_sh || !out)return false;
    lighting::ZoneLight light;
    lighting::zoneFromRecord(data_->char_lights[z->char_light],&light);
    lighting::composeCharacterLight(light,env_sh,nullptr,nullptr,0,out);
    return true;
}

bool LightingSystem::worldFogRecord(uint16_t record, FogOverride* out,float background_far) const {
    if(!data_ || !enabled_ || !cfg_.world_fog || !out) return false;
    bool original;
    const auto curve=fogTarget(record,&original);
    if(original) return false;
    std::memcpy(out->color,curve.color,sizeof(out->color));
    if(background_far>1)fogVisibilityLut(curve,1,background_far,out->visibility,FogDepthMode::Linear);
    else curveLut(curve,out->visibility);
    out->revision=1;
    return true;
}

void LightingSystem::setLamp(const Vec3* at) {
    lamp_ = nullptr;
    const dsl::LightZone* z = at && data_ && zone_ >= 0 ? zone(zone_) : nullptr;
    if (!z || z->src_point < 0) return;
    for (uint32_t i = 0; i < data_->lamp_count && !lamp_; i++)
        if (data_->lamps[i].src_row == z->src_point + dsl::kLampRow) lamp_ = &data_->lamps[i];
    lamp_at_ = *at;
}

bool LightingSystem::characterLight(const Vec3& center, const float env_sh[3][4], lighting::CharacterLight* out) {
    if (!data_ || !enabled_ || !cfg_.characters || !have_light_ || !env_sh) return false;
    lighting::PointSample samples[lighting::kMaxPointLights];
    uint32_t considered = 0;
    int n = 0;
    if (cfg_.point_lights && max_lights_)
        n = lighting::selectPointLights(data_->points, data_->point_count, center, int(max_lights_), samples,
                                        &considered);
    lighting::composeCharacterLight(cur_, env_sh, data_->points, samples, n, out);
    if (lamp_) {
        const Vec3 way = lamp_at_ - center;
        const float d = length(way), w = lighting::pointAttenuation(d, lamp_->fade_begin, lamp_->fade_end);
        if (w > 0) lighting::shAddDirectional(out->sh, lamp_->color, d > .01f ? way * (1.f / d) : Vec3(0, 1, 0), w);
    }
    stats_.char_queries++;
    stats_.lights_considered += considered;
    stats_.lights_applied += uint32_t(n);
    if (uint32_t(n) > stats_.max_lights_one_char) stats_.max_lights_one_char = uint32_t(n);
    return true;
}

const FogOverride* LightingSystem::worldFog() const {
    return data_ && enabled_ && cfg_.world_fog && world_.active ? &world_.out : nullptr;
}

const FogOverride* LightingSystem::characterFog() const {
    if (!data_ || !enabled_) return nullptr;
    if (cfg_.char_fog && chars_.active) return &chars_.out;
    return worldFog();  // as the original path: characters use the world's fog
}

}  // namespace ds
