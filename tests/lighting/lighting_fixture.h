// Synthetic lighting.dsl files for the host tests: a small, valid file built field by field (the same
// container the Python converter writes), plus helpers to damage it.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "engine/assets/scene_file.h"
#include "lighting/lighting_types.h"

namespace fixture {

struct Lighting {
    dsl::LightingInfo info{};
    std::vector<dsl::LightZone> zones;
    std::vector<dsl::CharLightRecord> chars;
    std::vector<dsl::FogRecord> fogs;
    std::vector<dsl::PointLightRecord> points, lamps;  // lamps: the optional section, left out when empty
    bool drop_points_section = false;
    std::vector<dsl::LightZone> world;                 // the two optional sections of the drawn parts
    std::vector<uint32_t> tints;
};

inline dsl::CharLightRecord charLight(int32_t row, float ambient, float key) {
    dsl::CharLightRecord r{};
    r.src_row = row;
    for (int c = 0; c < 3; c++) {
        r.sh[c][3] = ambient;
        r.sh[c][1] = 0.1f * ambient;  // a little more light from above
        r.env_scale[c] = 0.5f;
        r.key_color[c] = key;
    }
    r.key_dir[1] = 1.0f;  // from straight above
    return r;
}

inline dsl::FogRecord fog(int32_t row, float begin, float end, float density, float grey) {
    dsl::FogRecord f{};
    f.src_row = row;
    f.begin = begin;
    f.end = end;
    f.density = density;
    f.color[0] = f.color[1] = f.color[2] = grey;
    f.flags = density > 0 ? uint32_t(dsl::kFogActive) : 0u;
    return f;
}

inline dsl::PointLightRecord point(float x, float y, float z, float r, float fade_begin, float fade_end) {
    dsl::PointLightRecord p{};
    p.pos[0] = x;
    p.pos[1] = y;
    p.pos[2] = z;
    p.color[0] = r;
    p.color[1] = r * 0.6f;
    p.color[2] = r * 0.4f;
    p.fade_begin = fade_begin;
    p.fade_end = fade_end;
    p.src_row = 15;
    strcpy(p.name, "torch");
    return p;
}

inline dsl::LightZone zone(const char* name, uint16_t light, uint16_t char_fog, uint16_t world_fog) {
    dsl::LightZone z{};
    strncpy(z.part_name, name, sizeof(z.part_name) - 1);
    z.char_light = light;
    z.char_fog = char_fog;
    z.world_fog = world_fog;
    return z;
}

// Three zones: A (light 0, fog 0 for both), B (light 1, character fog 1, no world fog), C (no records).
inline Lighting standard() {
    Lighting l;
    strcpy(l.info.map_id, "m00_00_00_00");
    l.info.exposure = 0.12f;
    l.info.env_gain = 1.37f;
    l.info.blend_seconds = 1.0f;
    l.info.default_light = dsl::kNoDefault;
    l.info.default_fog = dsl::kNoDefault;
    l.info.max_point_lights = 4;
    l.info.fog_tail_fraction = 0.25f;
    l.zones = {zone("hA", 0, 0, 0), zone("hB", 1, 1, dsl::kNoRecord), zone("hC", dsl::kNoRecord, dsl::kNoRecord,
                                                                           dsl::kNoRecord)};
    l.chars = {charLight(33, 0.2f, 0.6f), charLight(35, 0.3f, 0.4f)};
    l.fogs = {fog(20, -20.0f, 300.0f, 1.0f, 0.05f), fog(35, 10.0f, 60.0f, 0.2f, 0.0f)};
    l.points = {point(0, 1, 0, 0.3f, 0.5f, 3.5f), point(2, 1, 0, 0.3f, 2.0f, 5.0f), point(50, 1, 0, 0.3f, 0.5f, 3.5f)};
    return l;
}

inline void put(std::vector<uint8_t>& out, const void* p, size_t n) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    out.insert(out.end(), b, b + n);
    while (out.size() % 4) out.push_back(0);
}

inline std::vector<uint8_t> build(const Lighting& in) {
    dsl::LightingInfo info = in.info;
    info.zone_count = uint32_t(in.zones.size());
    info.char_light_count = uint32_t(in.chars.size());
    info.fog_count = uint32_t(in.fogs.size());
    info.point_count = uint32_t(in.points.size());
    struct Sec {
        uint32_t type;
        const void* p;
        uint32_t size, count;
    };
    std::vector<Sec> secs = {
        {dsl::kSecInfo, &info, sizeof(info), 1},
        {dsl::kSecZones, in.zones.data(), uint32_t(in.zones.size() * sizeof(dsl::LightZone)), uint32_t(in.zones.size())},
        {dsl::kSecCharLights, in.chars.data(), uint32_t(in.chars.size() * sizeof(dsl::CharLightRecord)),
         uint32_t(in.chars.size())},
        {dsl::kSecFogs, in.fogs.data(), uint32_t(in.fogs.size() * sizeof(dsl::FogRecord)), uint32_t(in.fogs.size())},
    };
    if (!in.drop_points_section)
        secs.push_back({dsl::kSecPoints, in.points.data(), uint32_t(in.points.size() * sizeof(dsl::PointLightRecord)),
                        uint32_t(in.points.size())});
    if (!in.lamps.empty())
        secs.push_back({dsl::kSecLamps, in.lamps.data(), uint32_t(in.lamps.size() * sizeof(dsl::PointLightRecord)),
                        uint32_t(in.lamps.size())});
    if (!in.world.empty())
        secs.push_back({dsf::fourcc('L', 'W', 'R', 'L'), in.world.data(), uint32_t(in.world.size() * sizeof(dsl::LightZone)),
                        uint32_t(in.world.size())});
    if (!in.tints.empty())
        secs.push_back({dsl::kSecTints, in.tints.data(), uint32_t(in.tints.size() * 4), uint32_t(in.tints.size())});
    std::vector<uint8_t> out(sizeof(dsf::FileHeader) + secs.size() * sizeof(dsf::SectionEntry), 0);
    std::vector<dsf::SectionEntry> table;
    for (const Sec& s : secs) {
        dsf::SectionEntry e{s.type, uint32_t(out.size()), s.size, s.count};
        table.push_back(e);
        if (s.size) put(out, s.p, s.size);
    }
    memcpy(out.data() + sizeof(dsf::FileHeader), table.data(), table.size() * sizeof(dsf::SectionEntry));
    dsf::FileHeader h{};
    h.magic = dsl::kLightingMagic;
    h.version = dsl::kLightingVersion;
    h.header_size = sizeof(dsf::FileHeader);
    h.file_size = uint32_t(out.size());
    h.section_count = uint32_t(secs.size());
    h.section_table_offset = sizeof(dsf::FileHeader);
    h.meta_end = uint32_t(out.size());
    h.meta_crc32 = ds::crc32(out.data() + sizeof(dsf::FileHeader), h.meta_end - uint32_t(sizeof(dsf::FileHeader)));
    memcpy(out.data(), &h, sizeof(h));
    return out;
}

// Recomputes the CRC after a test edited bytes inside the metadata on purpose.
inline void fixCrc(std::vector<uint8_t>& f) {
    dsf::FileHeader h;
    memcpy(&h, f.data(), sizeof(h));
    h.meta_crc32 = ds::crc32(f.data() + sizeof(dsf::FileHeader), h.meta_end - uint32_t(sizeof(dsf::FileHeader)));
    memcpy(f.data(), &h, sizeof(h));
}

// parseLighting takes ownership of a malloc buffer on success.
inline uint8_t* mallocCopy(const std::vector<uint8_t>& f) {
    uint8_t* p = static_cast<uint8_t*>(malloc(f.empty() ? 1 : f.size()));
    if (!f.empty()) memcpy(p, f.data(), f.size());
    return p;
}

}  // namespace fixture
