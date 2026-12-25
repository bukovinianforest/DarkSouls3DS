#include "lighting/lighting_file.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ds {

namespace {

constexpr uint32_t kMaxFileSize = 1u << 20;  // ~4.5 KiB for the asylum; anything near this is damaged
constexpr float kMaxColor = 64.0f;           // runtime units; real values are < 2

// Bit test instead of std::isfinite: the 3DS build uses -ffast-math, which may fold isfinite to true.
bool finite(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return (u & 0x7F800000u) != 0x7F800000u;
}

bool finiteAll(const float* v, int n) {
    for (int i = 0; i < n; i++)
        if (!finite(v[i])) return false;
    return true;
}

bool colorOk(const float* c, int n = 3) {
    if (!finiteAll(c, n)) return false;
    for (int i = 0; i < n; i++)
        if (c[i] < 0.0f || c[i] > kMaxColor) return false;
    return true;
}

template <typename T>
LoadError bind(const uint8_t* buf, const dsf::SectionEntry* table, uint32_t n, uint32_t type, const T** ptr,
               uint32_t* count) {
    for (uint32_t i = 0; i < n; i++) {
        if (table[i].type != type) continue;
        if (uint64_t(table[i].count) * sizeof(T) != table[i].size) return LoadError::BadSectionTable;
        *ptr = reinterpret_cast<const T*>(buf + table[i].offset);
        *count = table[i].count;
        return LoadError::None;
    }
    return LoadError::MissingSection;
}

bool refOk(uint16_t r, uint32_t count) { return r == dsl::kNoRecord || r < count; }

LoadError validate(const LightingData& d) {
    const dsl::LightingInfo& in = *d.info;
    if(in.flags!=0)return LoadError::BadVersion;
    if (in.zone_count != d.zone_count || in.char_light_count != d.char_light_count || in.fog_count != d.fog_count ||
        in.point_count != d.point_count)
        return LoadError::BadSectionTable;
    if (!finite(in.exposure) || !(in.exposure > 0.0f) || !finite(in.env_gain) || !(in.env_gain > 0.0f) ||
        !finite(in.blend_seconds) || in.blend_seconds < 0.0f || in.blend_seconds > 60.0f ||
        !finite(in.fog_tail_fraction) || in.fog_tail_fraction < 0.0f || in.fog_tail_fraction > 1.0f ||
        in.max_point_lights > 16)
        return LoadError::BadReference;
    if ((in.default_light != dsl::kNoDefault && in.default_light >= d.char_light_count) ||
        (in.default_fog != dsl::kNoDefault && in.default_fog >= d.fog_count))
        return LoadError::BadReference;
    for (uint32_t i = 0; i < d.zone_count+d.world_zone_count; i++) {
        const dsl::LightZone& z = i<d.zone_count ? d.zones[i] : d.world_zones[i-d.zone_count];
        if (!memchr(z.part_name, 0, sizeof(z.part_name))) return LoadError::BadReference;
        if (!refOk(z.char_light, d.char_light_count) || !refOk(z.char_fog, d.fog_count) ||
            !refOk(z.world_fog, d.fog_count))
            return LoadError::BadReference;
    }
    for (uint32_t i = 0; i < d.char_light_count; i++) {
        const dsl::CharLightRecord& c = d.char_lights[i];
        if (!finiteAll(&c.sh[0][0], 12) || !colorOk(c.env_scale) || !colorOk(c.key_color) || !finiteAll(c.key_dir, 3))
            return LoadError::BadReference;
        for (int k = 0; k < 3; k++) {
            if (c.sh[k][3] < 0.0f || c.sh[k][3] > kMaxColor) return LoadError::BadReference;
            for (int j = 0; j < 3; j++)
                if (c.sh[k][j] < -kMaxColor || c.sh[k][j] > kMaxColor) return LoadError::BadReference;
        }
        float len2 = c.key_dir[0] * c.key_dir[0] + c.key_dir[1] * c.key_dir[1] + c.key_dir[2] * c.key_dir[2];
        if (len2 < 0.98f || len2 > 1.02f) return LoadError::BadReference;
    }
    for (uint32_t i = 0; i < d.fog_count; i++) {
        const dsl::FogRecord& f = d.fogs[i];
        if (!finite(f.begin) || !finite(f.end) || !finite(f.density) || !colorOk(f.color)) return LoadError::BadReference;
        if (f.density < 0.0f || f.density > 1.0f || f.color[0] > 1.0f || f.color[1] > 1.0f || f.color[2] > 1.0f)
            return LoadError::BadReference;
        if ((f.flags & dsl::kFogActive) && !(f.end > f.begin)) return LoadError::BadReference;
    }
    for (uint32_t i = 0; i < d.point_count + d.lamp_count; i++) {
        const dsl::PointLightRecord& p = i < d.point_count ? d.points[i] : d.lamps[i - d.point_count];
        if (!finiteAll(p.pos, 3) || !colorOk(p.color) || !finite(p.fade_begin) || !finite(p.fade_end))
            return LoadError::BadReference;
        if (!(p.fade_end > 0.0f) || p.fade_begin < 0.0f || p.fade_begin > p.fade_end || p.fade_end > 1000.0f)
            return LoadError::BadReference;
        if (!memchr(p.name, 0, sizeof(p.name))) return LoadError::BadReference;
    }
    if(d.flame_count>dsl::kMaxFlames)return LoadError::BadReference;
    if(d.tone_count>d.zone_count)return LoadError::BadReference;
    for(uint32_t i=0;i<d.tone_count;++i) {
        const auto& t=d.tones[i];
        if(!memchr(t.part_name,0,sizeof(t.part_name)) || t.source_row<0 ||
           !finiteAll(t.tone.brightness,3)||!finiteAll(t.tone.contrast,3)||
           !finite(t.tone.saturation)||!finite(t.tone.hue)||!finite(t.tone.sfx))return LoadError::BadReference;
        bool found=false;
        for(uint32_t z=0;z<d.zone_count;++z)if(!strncmp(t.part_name,d.zones[z].part_name,16))found=true;
        if(!found)return LoadError::BadReference;
        for(uint32_t j=0;j<i;++j)if(!strncmp(t.part_name,d.tones[j].part_name,16))return LoadError::BadReference;
    }
    for(uint32_t i=0;i<d.flame_count;++i) {
        const auto& f=d.flames[i];
        if(!finiteAll(f.pos,3) || !finite(f.width) || !finite(f.height) || !finite(f.cycle_seconds) ||
           f.width<=0 || f.width>4 || f.height<=0 || f.height>4 || f.cycle_seconds<=0 || f.cycle_seconds>10 ||
           !f.entity || !f.lit_flag || f.columns!=8 || f.rows!=8 || f.texture_id!=61617 || f.source_effect!=90000)
            return LoadError::BadReference;
        for(uint32_t j=0;j<i;++j)if(d.flames[j].entity==f.entity)return LoadError::BadReference;
    }
    return LoadError::None;
}

}  // namespace

LoadError parseLighting(uint8_t* buf, uint32_t size, LightingData* out) {
    *out = LightingData();
    if (!buf || size < sizeof(dsf::FileHeader)) return LoadError::Truncated;
    dsf::FileHeader h;
    memcpy(&h, buf, sizeof(h));
    if (h.magic != dsl::kLightingMagic) return LoadError::BadMagic;
    if (h.version != dsl::kLightingVersion) return LoadError::BadVersion;
    if (h.header_size != sizeof(dsf::FileHeader) || h.section_table_offset != sizeof(dsf::FileHeader))
        return LoadError::BadSectionTable;
    if (h.file_size != size) return LoadError::Truncated;
    const uint64_t table_end = uint64_t(h.section_table_offset) + uint64_t(h.section_count) * sizeof(dsf::SectionEntry);
    if (h.section_count > 16 || table_end > h.meta_end || h.meta_end > size) return LoadError::BadSectionTable;
    if (crc32(buf + sizeof(dsf::FileHeader), h.meta_end - sizeof(dsf::FileHeader)) != h.meta_crc32)
        return LoadError::CrcMismatch;
    const auto* table = reinterpret_cast<const dsf::SectionEntry*>(buf + h.section_table_offset);
    for (uint32_t i = 0; i < h.section_count; i++) {
        const uint64_t end = uint64_t(table[i].offset) + table[i].size;
        if (table[i].offset % 4 || table[i].offset < table_end || end > h.meta_end) return LoadError::BadSectionTable;
    }
    LightingData d;
    uint32_t info_count = 0;
    LoadError e = bind(buf, table, h.section_count, dsl::kSecInfo, &d.info, &info_count);
    if (e == LoadError::None && info_count != 1) e = LoadError::BadSectionTable;
    if (e == LoadError::None) e = bind(buf, table, h.section_count, dsl::kSecZones, &d.zones, &d.zone_count);
    if (e == LoadError::None)
        e = bind(buf, table, h.section_count, dsl::kSecCharLights, &d.char_lights, &d.char_light_count);
    if (e == LoadError::None) e = bind(buf, table, h.section_count, dsl::kSecFogs, &d.fogs, &d.fog_count);
    if (e == LoadError::None) e = bind(buf, table, h.section_count, dsl::kSecPoints, &d.points, &d.point_count);
    if (e == LoadError::None) {
        const auto optional = bind(buf,table,h.section_count,dsf::fourcc('L','W','R','L'),&d.world_zones,&d.world_zone_count);
        if(optional != LoadError::MissingSection) e = optional;
    }
    if(e==LoadError::None) {
        const auto optional=bind(buf,table,h.section_count,dsl::kSecFlames,&d.flames,&d.flame_count);
        if(optional!=LoadError::MissingSection)e=optional;
    }
    if(e==LoadError::None) {
        const auto optional=bind(buf,table,h.section_count,dsf::fourcc('L','T','O','N'),&d.tones,&d.tone_count);
        if(optional!=LoadError::MissingSection)e=optional;
    }
    if(e==LoadError::None) {
        const auto optional=bind(buf,table,h.section_count,dsl::kSecLamps,&d.lamps,&d.lamp_count);
        if(optional!=LoadError::MissingSection)e=optional;
    }
    if(e==LoadError::None) {
        const auto optional=bind(buf,table,h.section_count,dsl::kSecTints,&d.tints,&d.tint_count);
        if(optional!=LoadError::MissingSection)e=optional;
        if(e==LoadError::None && d.tints && d.tint_count!=d.world_zone_count)e=LoadError::BadSectionTable;
    }
    if (e == LoadError::None) e = validate(d);
    if (e != LoadError::None) return e;
    d.data = buf;
    d.size = size;
    *out = d;
    return LoadError::None;
}

LoadError loadLighting(const char* path, LightingData* out) {
    *out = LightingData();
    FILE* f = fopen(path, "rb");
    if (!f) return LoadError::FileNotFound;
    LoadError e = LoadError::None;
    uint8_t* buf = nullptr;
    long len = -1;
    if (fseek(f, 0, SEEK_END) == 0) len = ftell(f);
    if (len < 0 || fseek(f, 0, SEEK_SET) != 0) e = LoadError::ReadFailed;
    else if (len < long(sizeof(dsf::FileHeader)) || uint64_t(len) > kMaxFileSize) e = LoadError::Truncated;
    else if (!(buf = static_cast<uint8_t*>(malloc(size_t(len))))) e = LoadError::OutOfMemory;
    else if (fread(buf, 1, size_t(len), f) != size_t(len)) e = LoadError::ReadFailed;
    fclose(f);
    if (e == LoadError::None) e = parseLighting(buf, uint32_t(len), out);
    if (e != LoadError::None) free(buf);
    return e;
}

void freeLighting(LightingData* d) {
    free(d->data);
    *d = LightingData();
}

}  // namespace ds
