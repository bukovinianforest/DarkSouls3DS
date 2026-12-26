#include "scene_file.h"

#include <cstdlib>
#include <cstring>
#include <cmath>

#include "../core/finite.h"

namespace ds {

const char* loadErrorString(LoadError e) {
    switch (e) {
        case LoadError::None: return "ok";
        case LoadError::FileNotFound: return "file not found";
        case LoadError::ReadFailed: return "read failed";
        case LoadError::OutOfMemory: return "out of memory";
        case LoadError::BadMagic: return "bad magic (not a DarkSouls3DS file)";
        case LoadError::BadVersion: return "unsupported format version (re-run the converter)";
        case LoadError::Truncated: return "file truncated";
        case LoadError::BadSectionTable: return "corrupt section table";
        case LoadError::CrcMismatch: return "CRC mismatch (corrupt file)";
        case LoadError::MissingSection: return "required section missing";
        case LoadError::BadReference: return "invalid reference between records";
        case LoadError::BadBlob: return "invalid geometry blob";
        case LoadError::Format: return "incompatible data (skeleton or clip mismatch)";
    }
    return "unknown error";
}

LoadError readAt(FILE* f, uint32_t offset, void* dst, uint32_t size) {
    if (fseek(f, long(offset), SEEK_SET) != 0) return LoadError::ReadFailed;
    if (size && fread(dst, 1, size, f) != size) return LoadError::Truncated;
    return LoadError::None;
}

bool sameFileContents(const char* a, const char* b) {
    FILE* fa = fopen(a, "rb");
    if (!fa) return false;
    FILE* fb = fopen(b, "rb");
    bool same = fb != nullptr;
    uint8_t ca[512], cb[512];
    while (same) {
        const size_t na = fread(ca, 1, sizeof(ca), fa), nb = fread(cb, 1, sizeof(cb), fb);
        same = na == nb && !memcmp(ca, cb, na) && !ferror(fa) && !ferror(fb);
        if (na < sizeof(ca)) break;
    }
    if (fb) fclose(fb);
    fclose(fa);
    return same;
}

namespace {

// Reads a whole container file (at least a FileHeader) into one malloc'd buffer and hands it to
// `parse(buf, size)`. On success the parsed struct owns the buffer (its pointers point into it and
// its free function releases it); on any failure the buffer is freed here.
template <class Parse>
LoadError loadWholeFile(const char* path, Parse parse) {
    FILE* f = fopen(path, "rb");
    if (!f) return LoadError::FileNotFound;
    LoadError err = LoadError::None;
    uint8_t* buf = nullptr;
    long fsize = 0;
    if (fseek(f, 0, SEEK_END) != 0 || (fsize = ftell(f)) < long(sizeof(dsf::FileHeader))) {
        err = fsize >= 0 ? LoadError::Truncated : LoadError::ReadFailed;
    } else if (!(buf = static_cast<uint8_t*>(malloc(size_t(fsize))))) {
        err = LoadError::OutOfMemory;
    } else if ((err = readAt(f, 0, buf, uint32_t(fsize))) == LoadError::None) {
        err = parse(buf, uint32_t(fsize));
    }
    fclose(f);
    if (err != LoadError::None) free(buf);
    return err;
}

struct SectionView {
    const uint8_t* data = nullptr;
    uint32_t size = 0;
    uint32_t count = 0;
    bool present = false;
};

LoadError parseContainer(const uint8_t* buf, uint32_t avail, uint32_t file_size, uint32_t magic, uint16_t version,
                         uint32_t* meta_end_out, const dsf::SectionEntry** table_out, uint32_t* count_out) {
    if (avail < sizeof(dsf::FileHeader)) return LoadError::Truncated;
    dsf::FileHeader h;
    memcpy(&h, buf, sizeof(h));
    if (h.magic != magic) return LoadError::BadMagic;
    if (h.version != version && !(magic==dsf::kSceneMagic && version==dsf::kSceneVersion &&
        h.version==dsf::kContextSceneVersion)) return LoadError::BadVersion;
    if (h.header_size != sizeof(dsf::FileHeader) || h.section_table_offset != sizeof(dsf::FileHeader))
        return LoadError::BadSectionTable;
    if (h.file_size != file_size) return LoadError::Truncated;
    uint64_t table_end = uint64_t(h.section_table_offset) + uint64_t(h.section_count) * sizeof(dsf::SectionEntry);
    if (h.section_count > 64 || table_end > h.meta_end || h.meta_end > file_size || h.meta_end > avail)
        return LoadError::BadSectionTable;
    if (crc32(buf + sizeof(dsf::FileHeader), h.meta_end - sizeof(dsf::FileHeader)) != h.meta_crc32)
        return LoadError::CrcMismatch;
    const auto* table = reinterpret_cast<const dsf::SectionEntry*>(buf + h.section_table_offset);
    for (uint32_t i = 0; i < h.section_count; i++) {
        uint64_t end = uint64_t(table[i].offset) + table[i].size;
        if (table[i].offset % 4 || table[i].offset < table_end || end > h.meta_end) return LoadError::BadSectionTable;
    }
    *meta_end_out = h.meta_end;
    *table_out = table;
    *count_out = h.section_count;
    return LoadError::None;
}

SectionView findSection(const uint8_t* buf, const dsf::SectionEntry* table, uint32_t count, uint32_t type) {
    SectionView v;
    for (uint32_t i = 0; i < count; i++) {
        if (table[i].type == type) {
            v.data = buf + table[i].offset;
            v.size = table[i].size;
            v.count = table[i].count;
            v.present = true;
            break;
        }
    }
    return v;
}

template <typename T>
LoadError bindArray(const SectionView& s, const T** ptr, uint32_t* count, bool required = true) {
    if (!s.present) {
        if (required) return LoadError::MissingSection;
        *ptr = nullptr;
        *count = 0;
        return LoadError::None;
    }
    if (uint64_t(s.count) * sizeof(T) != s.size) return LoadError::BadSectionTable;
    *ptr = reinterpret_cast<const T*>(s.data);
    *count = s.count;
    return LoadError::None;
}

#define DS_TRY(expr)                                   \
    do {                                               \
        LoadError e_ = (expr);                         \
        if (e_ != LoadError::None) return e_;          \
    } while (0)

LoadError validateScene(const SceneData& s) {
    for (uint32_t i = 0; i < s.texture_count; i++) {
        const auto& t = s.textures[i];
        if (t.width < 8 || t.height < 8 || t.width > 1024 || t.height > 1024 || (t.width & (t.width - 1)) ||
            (t.height & (t.height - 1)) || t.file[sizeof(t.file) - 1] != 0)
            return LoadError::BadReference;
    }
    for (uint32_t i = 0; i < s.material_count; i++) {
        const auto& m = s.materials[i];
        for (uint16_t t : m.tex)
            if (t != dsf::kNoTexture && t >= s.texture_count) return LoadError::BadReference;
        if (m.type >= dsf::kMatTypeCount || m.pass >= dsf::kPassCount || m.blend > dsf::kBlendAdd)
            return LoadError::BadReference;
        if (m.type == dsf::kMatUnlit && (!isFinite(m.lightmap_scale) ||
            m.lightmap_scale < 0 || m.lightmap_scale > 16)) return LoadError::BadReference;
        if ((m.type == dsf::kMatLightmap || m.type == dsf::kMatLightmapBlend2) && m.tex[1] == dsf::kNoTexture)
            return LoadError::BadReference;
        if (m.type == dsf::kMatLightmapBlend2 && m.tex[2] == dsf::kNoTexture) return LoadError::BadReference;
        if (m.tex[0] == dsf::kNoTexture) return LoadError::BadReference;
    }
    if (s.env_count == 0 || s.info->default_env >= s.env_count) return LoadError::BadReference;
    for (uint32_t ci = 0; ci < s.cell_count; ci++) {
        const auto& c = s.cells[ci];
        for (int lod = 0; lod < 2; lod++) {
            uint64_t blob_end = uint64_t(c.blob_offset[lod]) + c.blob_size[lod];
            if (c.blob_offset[lod] < s.meta_size || blob_end > s.file_size || c.blob_offset[lod] % 16 ||
                c.vertex_bytes[lod] > c.blob_size[lod])
                return LoadError::BadReference;
        }
        if (uint64_t(c.first_chunk) + c.chunk_count > s.chunk_count) return LoadError::BadReference;
        if (uint64_t(c.first_texref) + c.texref_count > s.texref_count) return LoadError::BadReference;
        for (uint32_t k = 0; k < c.texref_count; k++)
            if (s.texrefs[c.first_texref + k] >= s.texture_count) return LoadError::BadReference;
        for (uint32_t chi = c.first_chunk; chi < c.first_chunk + c.chunk_count; chi++) {
            const auto& ch = s.chunks[chi];
            if (ch.cell != ci) return LoadError::BadReference;
            if (ch.part >= s.part_count && s.part_count) return LoadError::BadReference;
            const uint32_t first[2] = {ch.first_batch, ch.lod1_first_batch};
            const uint32_t count[2] = {ch.batch_count, ch.lod1_batch_count};
            for (int lod = 0; lod < 2; lod++) {
                if (uint64_t(first[lod]) + count[lod] > s.batch_count) return LoadError::BadReference;
                for (uint32_t bi = first[lod]; bi < first[lod] + count[lod]; bi++) {
                    const auto& b = s.batches[bi];
                    if (b.lod != lod || b.material >= s.material_count || b.vertex_format >= dsf::kVfCount)
                        return LoadError::BadReference;
                    if (b.vertex_count == 0 || b.vertex_count > 0xFFFF || b.index_count % 3) return LoadError::BadReference;
                    uint64_t vend = uint64_t(b.vertex_offset) + uint64_t(b.vertex_count) * dsf::kVertexStride[b.vertex_format];
                    uint64_t iend = uint64_t(b.index_offset) + uint64_t(b.index_count) * 2;
                    if (b.vertex_offset % 16 || vend > c.vertex_bytes[lod]) return LoadError::BadReference;
                    if (b.index_offset % 4 || b.index_offset < c.vertex_bytes[lod] || iend > c.blob_size[lod])
                        return LoadError::BadReference;
                    // Every texture a batch uses must be in the cell's reference list (streaming relies on it).
                    const auto& m = s.materials[b.material];
                    for (uint16_t t : m.tex) {
                        if (t == dsf::kNoTexture) continue;
                        bool found = false;
                        for (uint32_t k = 0; k < c.texref_count && !found; k++) found = s.texrefs[c.first_texref + k] == t;
                        if (!found) return LoadError::BadReference;
                    }
                }
            }
        }
    }
    return LoadError::None;
}

}  // namespace

LoadError parseScene(uint8_t* buf, uint32_t meta_size, uint32_t file_size, SceneData* out) {
    uint32_t meta_end = 0, nsec = 0;
    const dsf::SectionEntry* table = nullptr;
    DS_TRY(parseContainer(buf, meta_size, file_size, dsf::kSceneMagic, dsf::kSceneVersion, &meta_end, &table, &nsec));
    SceneData s;
    s.meta = buf;
    s.meta_size = meta_end;
    s.file_size = file_size;
    uint32_t info_count = 0;
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecInfo), &s.info, &info_count));
    if (info_count != 1) return LoadError::BadSectionTable;
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecTextures), &s.textures, &s.texture_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecMaterials), &s.materials, &s.material_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecEnvLights), &s.envs, &s.env_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecCells), &s.cells, &s.cell_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecTexRefs), &s.texrefs, &s.texref_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecChunks), &s.chunks, &s.chunk_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecBatches), &s.batches, &s.batch_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecParts), &s.parts, &s.part_count, false));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecEntities), &s.entities, &s.entity_count, false));
    const auto* header=reinterpret_cast<const dsf::FileHeader*>(buf);
    if(header->version==dsf::kContextSceneVersion) {
        DS_TRY(bindArray(findSection(buf,table,nsec,dsf::fourcc('V','C','T','X')),&s.contexts,&s.context_count));
        uint32_t count=0;
        DS_TRY(bindArray(findSection(buf,table,nsec,dsf::fourcc('C','C','T','X')),&s.chunk_contexts,&count));
        if(!s.context_count || s.context_count>8 || count!=s.chunk_count)return LoadError::BadReference;
        for(uint32_t i=0;i<s.context_count;++i) {
            const auto& c=s.contexts[i];
            if(c.env>=s.env_count || !c.source_map || !(c.active_groups[0]|c.active_groups[1]|c.active_groups[2]|c.active_groups[3]) ||
               !(c.source_groups[0]|c.source_groups[1]|c.source_groups[2]|c.source_groups[3]))return LoadError::BadReference;
        }
        for(uint32_t i=0;i<s.chunk_count;++i)
            if(s.chunk_contexts[i]&~((1u<<s.context_count)-1u))return LoadError::BadReference;
    }
    for(uint32_t i=0;i<s.cell_count;++i) {
        const auto& c=s.cells[i];
        if(c.flags&~uint32_t(dsf::kCellAlwaysLoaded|dsf::kCellRequiredCoverage))return LoadError::BadReference;
        if(c.flags&dsf::kCellRequiredCoverage) {
            if(!s.chunk_contexts || !c.blob_size[1] || !c.chunk_count)return LoadError::BadReference;
            for(uint32_t k=c.first_chunk;k<c.first_chunk+c.chunk_count && k<s.chunk_count;++k)
                if(!s.chunk_contexts[k])return LoadError::BadReference;
        }
    }
    DS_TRY(validateScene(s));
    *out = s;
    return LoadError::None;
}

LoadError loadScene(const char* path, SceneData* out) {
    FILE* f = fopen(path, "rb");
    if (!f) return LoadError::FileNotFound;
    LoadError err = LoadError::None;
    uint8_t* buf = nullptr;
    dsf::FileHeader h;
    long fsize = 0;
    if (fseek(f, 0, SEEK_END) != 0 || (fsize = ftell(f)) < 0) {
        err = LoadError::ReadFailed;
    } else if ((err = readAt(f, 0, &h, sizeof(h))) == LoadError::None) {
        if (h.magic != dsf::kSceneMagic) err = LoadError::BadMagic;
        else if (h.meta_end < sizeof(h) || h.meta_end > uint32_t(fsize)) err = LoadError::Truncated;
        else if (!(buf = static_cast<uint8_t*>(malloc(h.meta_end)))) err = LoadError::OutOfMemory;
        else if ((err = readAt(f, 0, buf, h.meta_end)) == LoadError::None)
            err = parseScene(buf, h.meta_end, uint32_t(fsize), out);
    }
    fclose(f);
    if (err != LoadError::None) free(buf);
    return err;
}

void freeScene(SceneData* scene) {
    free(scene->meta);
    *scene = SceneData();
}

LoadError readSceneSpawn(const char* path, int32_t entity_id, SceneSpawnProbe* out) {
    if (!path || !out) return LoadError::BadReference;
    FILE* file = fopen(path, "rb");
    if (!file) return LoadError::FileNotFound;
    SceneSpawnProbe result;
    const LoadError error = [&]() -> LoadError {
        long size = 0;
        if (fseek(file, 0, SEEK_END) || (size = ftell(file)) < 0) return LoadError::ReadFailed;
        dsf::FileHeader h{};
        DS_TRY(readAt(file, 0, &h, sizeof(h)));
        if (h.magic != dsf::kSceneMagic) return LoadError::BadMagic;
        if (h.version != dsf::kSceneVersion && h.version != dsf::kContextSceneVersion) return LoadError::BadVersion;
        if (h.header_size != sizeof(h) || h.section_table_offset != sizeof(h)) return LoadError::BadSectionTable;
        if (uint64_t(size) != h.file_size) return LoadError::Truncated;
        const uint64_t table_end = uint64_t(sizeof(h)) + uint64_t(h.section_count) * sizeof(dsf::SectionEntry);
        if (h.section_count > 64 || table_end > h.meta_end || h.meta_end > h.file_size)
            return LoadError::BadSectionTable;
        dsf::SectionEntry sections[64]{};
        DS_TRY(readAt(file, sizeof(h), sections, h.section_count * sizeof(sections[0])));
        const dsf::SectionEntry* info = nullptr;
        const dsf::SectionEntry* entities = nullptr;
        for (unsigned i = 0; i < h.section_count; ++i) {
            const auto& section = sections[i];
            if (section.offset % 4 || section.offset < table_end || uint64_t(section.offset) + section.size > h.meta_end)
                return LoadError::BadSectionTable;
            if (section.type == dsf::kSecInfo) {
                if (info) return LoadError::BadSectionTable;
                info = &section;
            }
            if (section.type == dsf::kSecEntities) {
                if (entities) return LoadError::BadSectionTable;
                entities = &section;
            }
        }
        if (!info) return LoadError::MissingSection;
        if (info->count != 1 || info->size != sizeof(dsf::MapInfo) ||
            (entities && uint64_t(entities->count) * sizeof(dsf::Entity) != entities->size))
            return LoadError::BadSectionTable;
        // Sequential bounded CRC: no second resident metadata or per-record
        // allocation. In particular this must work after loadScene returned OOM.
        uint8_t buffer[1024];
        uint32_t offset = sizeof(h), crc = 0;
        if (fseek(file, long(offset), SEEK_SET)) return LoadError::ReadFailed;
        while (offset < h.meta_end) {
            const uint32_t count = h.meta_end - offset < sizeof(buffer) ? h.meta_end - offset : sizeof(buffer);
            if (fread(buffer, 1, count, file) != count) return LoadError::Truncated;
            crc = crc32(buffer, count, crc);
            offset += count;
        }
        if (crc != h.meta_crc32) return LoadError::CrcMismatch;
        DS_TRY(readAt(file, info->offset, &result.info, sizeof(result.info)));
        if (!memchr(result.info.map_id, 0, sizeof(result.info.map_id))) return LoadError::BadReference;
        if (entities) for (unsigned i = 0; i < entities->count; ++i) {
            dsf::Entity entity{};
            DS_TRY(readAt(file, entities->offset + i * sizeof(entity), &entity, sizeof(entity)));
            if (entity.kind != dsf::kEntSpawnPoint || entity.entity_id != entity_id) continue;
            if (result.found || !allFinite(entity.pos, 3) || !isFinite(entity.yaw)) return LoadError::BadReference;
            result.entity = entity;
            result.found = true;
        }
        return LoadError::None;
    }();
    const bool closed = fclose(file) == 0;
    if (error != LoadError::None) return error;
    if (!closed) return LoadError::ReadFailed;
    *out = result;
    return LoadError::None;
}

LoadError validateCellBlob(const SceneData& s, uint32_t cell, int lod, const uint8_t* blob, uint32_t size,
                           bool check_crc) {
    if (cell >= s.cell_count || lod < 0 || lod > 1) return LoadError::BadReference;
    const auto& c = s.cells[cell];
    if (size != c.blob_size[lod]) return LoadError::BadBlob;
    if (check_crc && crc32(blob, size) != c.blob_crc32[lod]) return LoadError::CrcMismatch;
    for (uint32_t chi = c.first_chunk; chi < c.first_chunk + c.chunk_count; chi++) {
        const auto& ch = s.chunks[chi];
        uint32_t first = lod ? ch.lod1_first_batch : ch.first_batch;
        uint32_t count = lod ? ch.lod1_batch_count : ch.batch_count;
        for (uint32_t bi = first; bi < first + count; bi++) {
            const auto& b = s.batches[bi];
            const uint16_t* idx = reinterpret_cast<const uint16_t*>(blob + b.index_offset);
            uint16_t maxv = 0;
            for (uint32_t i = 0; i < b.index_count; i++) maxv = idx[i] > maxv ? idx[i] : maxv;
            if (b.index_count && maxv >= b.vertex_count) return LoadError::BadBlob;
        }
    }
    return LoadError::None;
}

// ------------------------------------------------------------------------------------------------
// Collision

LoadError parseCollision(uint8_t* buf, uint32_t size, CollisionData* out) {
    uint32_t meta_end = 0, nsec = 0;
    const dsf::SectionEntry* table = nullptr;
    if (size < sizeof(dsf::FileHeader)) return LoadError::Truncated;
    dsf::FileHeader header;
    memcpy(&header, buf, sizeof(header));
    if (header.version != 1 && header.version != dsf::kCollisionVersion) return LoadError::BadVersion;
    DS_TRY(parseContainer(buf, size, size, dsf::kCollisionMagic, header.version, &meta_end, &table, &nsec));
    CollisionData c;
    c.data = buf;
    c.size = size;
    uint32_t n = 0;
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecCollInfo), &c.info, &n));
    if (n != 1) return LoadError::BadSectionTable;
    SectionView sv = findSection(buf, table, nsec, dsf::kSecCollVertices);
    if (!sv.present || uint64_t(sv.count) * 12 != sv.size) return LoadError::MissingSection;
    c.vertices = reinterpret_cast<const float*>(sv.data);
    c.vertex_count = sv.count;
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecCollTriangles), &c.triangles, &c.triangle_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecCollParts), &c.parts, &c.part_count));
    uint32_t noff = 0;
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecGridOffsets), &c.grid_offsets, &noff));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecGridIndices), &c.grid_indices, &c.grid_index_count));
    sv = findSection(buf, table, nsec, dsf::kSecNavVertices);
    if (sv.present) {
        if (uint64_t(sv.count) * 12 != sv.size) return LoadError::BadSectionTable;
        c.nav_vertices = reinterpret_cast<const float*>(sv.data);
        c.nav_vertex_count = sv.count;
    }
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecNavTriangles), &c.nav_triangles, &c.nav_triangle_count, false));

    // References
    uint64_t cells = uint64_t(c.info->grid_nx) * c.info->grid_nz;
    if (c.info->grid_nx == 0 || c.info->grid_nz == 0 || cells + 1 != noff || !(c.info->grid_cell > 0.0f))
        return LoadError::BadReference;
    if (c.grid_offsets[0] != 0 || c.grid_offsets[cells] != c.grid_index_count) return LoadError::BadReference;
    for (uint64_t i = 0; i < cells; i++)
        if (c.grid_offsets[i] > c.grid_offsets[i + 1]) return LoadError::BadReference;
    for (uint32_t i = 0; i < c.grid_index_count; i++)
        if (c.grid_indices[i] >= c.triangle_count) return LoadError::BadReference;
    for (uint32_t i = 0; i < c.triangle_count; i++) {
        const auto& t = c.triangles[i];
        if (t.v[0] >= c.vertex_count || t.v[1] >= c.vertex_count || t.v[2] >= c.vertex_count || t.part >= c.part_count)
            return LoadError::BadReference;
    }
    for (uint32_t i = 0; i < c.part_count; i++) {  // flags this engine does not know: a newer converter
        const uint32_t f = c.parts[i].flags;
        const uint32_t known = header.version == 1 ? 3u : dsf::kCollPartKnownFlags;
        if ((f & ~known) || ((f & dsf::kCollPartDoor) && !(f & dsf::kCollPartObject)) ||
            ((f & dsf::kCollPartFilterMask) && !(f & dsf::kCollPartSourceFilter)) ||
            ((f & dsf::kCollPartObject) && (f & dsf::kCollPartSourceFilter)) ||
            ((f & dsf::kCollPartBreakable) && (!(f & dsf::kCollPartObject) || (f & dsf::kCollPartDoor))) ||
            ((f & dsf::kCollPartNoCamera) && !(f & dsf::kCollPartBreakable)) ||
            ((f & dsf::kCollPartZoneOnly) &&
             (!(f & dsf::kCollPartSourceFilter) ||
              ((f & dsf::kCollPartFilterMask) >> dsf::kCollPartFilterShift) != 17u)))
            return LoadError::BadReference;
    }
    for (uint32_t i = 0; i < c.nav_triangle_count; i++) {
        const auto& t = c.nav_triangles[i];
        for (int k = 0; k < 3; k++) {
            if (t.v[k] >= c.nav_vertex_count) return LoadError::BadReference;
            if (t.adjacent[k] >= int32_t(c.nav_triangle_count)) return LoadError::BadReference;
        }
    }
    *out = c;
    return LoadError::None;
}

LoadError loadCollision(const char* path, CollisionData* out) {
    return loadWholeFile(path, [&](uint8_t* buf, uint32_t size) { return parseCollision(buf, size, out); });
}

uint32_t dropCollisionGrid(CollisionData* c) {
    if (!c->data || !c->grid_offsets || !c->grid_indices) return 0;
    const auto at = [&](const void* p) { return uint32_t(static_cast<const uint8_t*>(p) - c->data); };
    const uint32_t cells = c->info->grid_nx * c->info->grid_nz;
    const uint32_t first = at(c->grid_offsets), indices = at(c->grid_indices), end = indices + c->grid_index_count * 4;
    // The converter writes offsets, indices, then the walk mesh; anything else in between stays.
    if (indices < first || indices - first > (cells + 1) * 4 + 16) return 0;
    const auto behind = [&](const void* p) { return p && at(p) >= end; };
    const auto inside = [&](const void* p) { return p && at(p) >= first && at(p) < end; };
    if (inside(c->vertices) || inside(c->triangles) || inside(c->parts) || inside(c->info) || inside(c->nav_vertices) ||
        inside(c->nav_triangles))
        return 0;
    const uint32_t drop = (end - first) & ~15u;  // what follows keeps its alignment
    if (!drop) return 0;
    const uint32_t info = at(c->info), vertices = at(c->vertices), triangles = at(c->triangles), parts = at(c->parts);
    const uint32_t nav_v = c->nav_vertices ? at(c->nav_vertices) : 0, nav_t = c->nav_triangles ? at(c->nav_triangles) : 0;
    const bool move[6] = {behind(c->info), behind(c->vertices), behind(c->triangles), behind(c->parts), behind(c->nav_vertices),
                          behind(c->nav_triangles)};
    memmove(c->data + end - drop, c->data + end, c->size - end);
    c->size -= drop;
    if (void* less = realloc(c->data, c->size)) c->data = static_cast<uint8_t*>(less);
    const auto to = [&](uint32_t offset, bool moved) { return c->data + offset - (moved ? drop : 0); };
    c->info = reinterpret_cast<decltype(c->info)>(to(info, move[0]));
    c->vertices = reinterpret_cast<decltype(c->vertices)>(to(vertices, move[1]));
    c->triangles = reinterpret_cast<decltype(c->triangles)>(to(triangles, move[2]));
    c->parts = reinterpret_cast<decltype(c->parts)>(to(parts, move[3]));
    if (c->nav_vertices) c->nav_vertices = reinterpret_cast<decltype(c->nav_vertices)>(to(nav_v, move[4]));
    if (c->nav_triangles) c->nav_triangles = reinterpret_cast<decltype(c->nav_triangles)>(to(nav_t, move[5]));
    c->grid_offsets = c->grid_indices = nullptr;
    c->grid_index_count = 0;
    return drop;
}

void freeCollision(CollisionData* c) {
    free(c->data);
    *c = CollisionData();
}

LoadError parseCollisionBvh(uint8_t* buf, uint32_t size, const CollisionData& coll, CollisionBvh* out) {
    uint32_t meta_end = 0, nsec = 0;
    const dsf::SectionEntry* table = nullptr;
    DS_TRY(parseContainer(buf, size, size, dsf::kBvhMagic, dsf::kBvhVersion, &meta_end, &table, &nsec));
    CollisionBvh b;
    b.data = buf;
    b.size = size;
    uint32_t n = 0;
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecBvhHeader), &b.header, &n));
    if (n != 1) return LoadError::BadSectionTable;
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecBvhNodes), &b.nodes, &b.node_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecBvhTriangles), &b.triangles, &b.triangle_count));
    const dsf::BvhHeader& h = *b.header;
    // bound to this collision.dsc
    if (!coll.data || coll.size < sizeof(dsf::FileHeader)) return LoadError::BadReference;
    dsf::FileHeader ch;
    memcpy(&ch, coll.data, sizeof(ch));
    if (h.collision_meta_crc != ch.meta_crc32 || h.triangle_count != coll.triangle_count ||
        b.triangle_count != coll.triangle_count || h.node_count != b.node_count || b.node_count == 0)
        return LoadError::BadReference;
    for (int k = 0; k < 3; k++)
        if (!(h.step[k] > 0.0f) || !(h.step[k] < 1e3f) || !(h.origin[k] > -1e7f && h.origin[k] < 1e7f))
            return LoadError::BadReference;
    // every triangle exactly once
    uint32_t words = (b.triangle_count + 31) / 32;
    uint32_t* seen = static_cast<uint32_t*>(calloc(words ? words : 1, sizeof(uint32_t)));
    if (!seen) return LoadError::OutOfMemory;
    LoadError err = LoadError::None;
    for (uint32_t i = 0; i < b.triangle_count && err == LoadError::None; i++) {
        uint32_t t = b.triangles[i];
        if (t >= coll.triangle_count || (seen[t >> 5] >> (t & 31)) & 1) err = LoadError::BadReference;
        else seen[t >> 5] |= 1u << (t & 31);
    }
    free(seen);
    if (err != LoadError::None) return err;
    // tree shape: children come after their parent (no cycles), every node reached once, leaf ranges
    // tile the triangle list, children inside parents, triangles inside their leaves
    uint8_t* reached = static_cast<uint8_t*>(calloc(b.node_count, 1));
    if (!reached) return LoadError::OutOfMemory;
    uint32_t stack[64];
    uint32_t sp = 0, leaf_tris = 0;
    stack[sp++] = 0;
    while (sp && err == LoadError::None) {
        uint32_t i = stack[--sp];
        if (reached[i]) {
            err = LoadError::BadReference;
            break;
        }
        reached[i] = 1;
        const dsf::BvhNode& nd = b.nodes[i];
        for (int k = 0; k < 3; k++)
            if (nd.mn[k] > nd.mx[k]) err = LoadError::BadReference;
        if (nd.data & dsf::kBvhLeafBit) {
            uint32_t count = (nd.data >> 24) & 0x7F, first = nd.data & 0xFFFFFF;
            // left-first traversal meets the leaves in list order: ranges must follow each other
            if (count == 0 || first != leaf_tris || uint64_t(first) + count > b.triangle_count) {
                err = LoadError::BadReference;
                break;
            }
            leaf_tris += count;
            for (uint32_t j = first; j < first + count && err == LoadError::None; j++) {
                const dsf::CollTriangle& t = coll.triangles[b.triangles[j]];
                for (int v = 0; v < 3; v++)
                    for (int k = 0; k < 3; k++) {
                        float x = coll.vertices[3 * t.v[v] + k];
                        float lo = h.origin[k] + float(nd.mn[k]) * h.step[k], hi = h.origin[k] + float(nd.mx[k]) * h.step[k];
                        float tol = 1e-4f;  // the converter pads bounds by a step: only float rounding
                        if (x < lo - tol || x > hi + tol) err = LoadError::BadReference;
                    }
            }
        } else {
            uint32_t left = i + 1, right = nd.data;
            if (left >= b.node_count || right <= left || right >= b.node_count || sp + 2 > 64) {
                err = LoadError::BadReference;
                break;
            }
            const uint32_t kids[2] = {left, right};
            for (uint32_t c : kids)
                for (int k = 0; k < 3; k++)
                    if (b.nodes[c].mn[k] < nd.mn[k] || b.nodes[c].mx[k] > nd.mx[k]) err = LoadError::BadReference;
            stack[sp++] = right;
            stack[sp++] = left;
        }
    }
    for (uint32_t i = 0; i < b.node_count && err == LoadError::None; i++)
        if (!reached[i]) err = LoadError::BadReference;
    free(reached);
    if (err == LoadError::None && leaf_tris != b.triangle_count) err = LoadError::BadReference;
    if (err != LoadError::None) return err;
    *out = b;
    return LoadError::None;
}

LoadError loadCollisionBvh(const char* path, const CollisionData& collision, CollisionBvh* out) {
    return loadWholeFile(path, [&](uint8_t* buf, uint32_t size) { return parseCollisionBvh(buf, size, collision, out); });
}

void freeCollisionBvh(CollisionBvh* b) {
    free(b->data);
    *b = CollisionBvh();
}

namespace {

// Counts, event order, variant and sample references, sample ranges inside SDAT (adpcm_size) and,
// when the samples are present (adpcm), each sample's initial predictor against its first frame.
LoadError validateSoundBank(const SoundBankData& b, uint32_t info_n) {
    const dsf::SoundInfo& in = *b.info;
    if (info_n != 1 || in.event_count != b.event_count || in.variant_count != b.variant_count ||
        in.sample_count != b.sample_count || b.sample_count > 0xFFFF)
        return LoadError::BadReference;
    for (uint32_t i = 0; i < b.event_count; i++) {
        const dsf::SoundEvent& e = b.events[i];
        if (e.variant_count == 0 || uint32_t(e.first_variant) + e.variant_count > b.variant_count ||
            !(e.volume >= 0.0f && e.volume <= 4.0f) || !(e.min_distance >= 0.0f && e.min_distance <= e.max_distance) ||
            !(e.max_distance <= 1000000000.0f))
            return LoadError::BadReference;  // also rejects NaN
        if (i) {  // sorted by (type, id, material), no duplicates
            const dsf::SoundEvent& p = b.events[i - 1];
            const uint64_t ka = (uint64_t(p.type) << 48) | (uint64_t(p.id) << 16) | p.material;
            const uint64_t kb = (uint64_t(e.type) << 48) | (uint64_t(e.id) << 16) | e.material;
            if (kb <= ka) return LoadError::BadReference;
        }
    }
    for (uint32_t i = 0; i < b.variant_count; i++)
        if (b.variants[i].sample >= b.sample_count || b.variants[i].weight == 0) return LoadError::BadReference;
    for (uint32_t i = 0; i < b.sample_count; i++) {
        const dsf::SoundSample& s = b.samples[i];
        if (s.offset % 8 || uint64_t(s.offset) + s.bytes > b.adpcm_size || s.bytes != (s.samples + 13) / 14 * 8 ||
            s.samples == 0 || s.rate < 4000 || s.rate > 48000 || (b.adpcm && s.ps != b.adpcm[s.offset]))
            return LoadError::BadReference;
    }
    return LoadError::None;
}

// Header and section table of a bank whose SDAT is the last section, ending at meta_end (as the
// converter writes it), from the first `size` bytes. SDAT's payload need not be in `size`.
LoadError soundBankTable(const uint8_t* data, uint32_t size, dsf::FileHeader* h, const dsf::SectionEntry** table,
                         const dsf::SectionEntry** sdat) {
    if (!data || size < sizeof(dsf::FileHeader)) return LoadError::Truncated;
    memcpy(h, data, sizeof(*h));
    if (h->magic != dsf::kSoundMagic) return LoadError::BadMagic;
    if (h->version != dsf::kSoundVersion) return LoadError::BadVersion;
    if (h->header_size != sizeof(dsf::FileHeader) || h->section_table_offset != sizeof(dsf::FileHeader) ||
        h->section_count > 64)
        return LoadError::BadSectionTable;
    const uint64_t table_end =
        uint64_t(h->section_table_offset) + uint64_t(h->section_count) * sizeof(dsf::SectionEntry);
    if (table_end > size) return LoadError::Truncated;
    if (table_end > h->meta_end || h->meta_end > h->file_size) return LoadError::BadSectionTable;
    const auto* t = reinterpret_cast<const dsf::SectionEntry*>(data + h->section_table_offset);
    const dsf::SectionEntry* d = nullptr;
    for (uint32_t i = 0; i < h->section_count; i++) {
        const uint64_t end = uint64_t(t[i].offset) + t[i].size;
        if (t[i].offset % 4 || t[i].offset < table_end || end > h->meta_end) return LoadError::BadSectionTable;
        if (t[i].type == dsf::kSecSoundData) {
            if (d) return LoadError::BadSectionTable;
            d = &t[i];
        }
    }
    if (!d) return LoadError::MissingSection;
    if (uint64_t(d->offset) + d->size != h->meta_end) return LoadError::BadSectionTable;
    for (uint32_t i = 0; i < h->section_count; i++)
        if (&t[i] != d && uint64_t(t[i].offset) + t[i].size > d->offset) return LoadError::BadSectionTable;
    *table = t;
    *sdat = d;
    return LoadError::None;
}

}  // namespace

LoadError parseSoundBank(uint8_t* buf, uint32_t size, SoundBankData* out) {
    uint32_t meta_end, nsec;
    const dsf::SectionEntry* table;
    DS_TRY(parseContainer(buf, size, size, dsf::kSoundMagic, dsf::kSoundVersion, &meta_end, &table, &nsec));
    SoundBankData b;
    b.data = buf;
    b.size = size;
    uint32_t info_n = 0;
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecSoundInfo), &b.info, &info_n));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecSoundEvents), &b.events, &b.event_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecSoundVariants), &b.variants, &b.variant_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecSoundSamples), &b.samples, &b.sample_count));
    SectionView sdat = findSection(buf, table, nsec, dsf::kSecSoundData);
    if (!sdat.present) return LoadError::MissingSection;
    b.adpcm = sdat.data;
    b.adpcm_size = sdat.size;
    DS_TRY(validateSoundBank(b, info_n));
    *out = b;
    return LoadError::None;
}

uint32_t soundBankMetaBytes(const uint8_t* data, uint32_t size) {
    dsf::FileHeader h;
    const dsf::SectionEntry *table, *sdat;
    return soundBankTable(data, size, &h, &table, &sdat) == LoadError::None ? sdat->offset : 0;
}

LoadError parseSoundBankMeta(const uint8_t* data, uint32_t size, SoundBankData* out, uint32_t* sdat_offset,
                             uint32_t* sdat_bytes) {
    dsf::FileHeader h;
    const dsf::SectionEntry *table, *sdat;
    DS_TRY(soundBankTable(data, size, &h, &table, &sdat));
    if (size < sdat->offset) return LoadError::Truncated;
    SoundBankData b;
    uint32_t info_n = 0;
    DS_TRY(bindArray(findSection(data, table, h.section_count, dsf::kSecSoundInfo), &b.info, &info_n));
    DS_TRY(bindArray(findSection(data, table, h.section_count, dsf::kSecSoundEvents), &b.events, &b.event_count));
    DS_TRY(bindArray(findSection(data, table, h.section_count, dsf::kSecSoundVariants), &b.variants, &b.variant_count));
    DS_TRY(bindArray(findSection(data, table, h.section_count, dsf::kSecSoundSamples), &b.samples, &b.sample_count));
    b.adpcm_size = sdat->size;  // adpcm stays null: the samples are not in `data`
    DS_TRY(validateSoundBank(b, info_n));
    *out = b;
    *sdat_offset = sdat->offset;
    *sdat_bytes = sdat->size;
    return LoadError::None;
}

bool soundBankCrcMatches(const uint8_t* prefix, uint32_t prefix_size, const uint8_t* sdat, uint32_t sdat_bytes) {
    dsf::FileHeader h;
    const dsf::SectionEntry *table, *d;
    if (!sdat || soundBankTable(prefix, prefix_size, &h, &table, &d) != LoadError::None || prefix_size < d->offset ||
        sdat_bytes != d->size)
        return false;
    // SDAT ends at meta_end, so the prefix after the header and SDAT are all the CRC covers
    const uint32_t crc = crc32(prefix + sizeof(dsf::FileHeader), d->offset - sizeof(dsf::FileHeader));
    return crc32(sdat, sdat_bytes, crc) == h.meta_crc32;
}

LoadError loadSoundBank(const char* path, SoundBankData* out) {
    return loadWholeFile(path, [&](uint8_t* buf, uint32_t size) { return parseSoundBank(buf, size, out); });
}

LoadError loadSoundBankMeta(const char* path, SoundBankData* out, uint32_t* sdat_offset) {
    FILE* f = fopen(path, "rb");
    if (!f) return LoadError::FileNotFound;
    alignas(4) uint8_t head[512];  // the header and the table of up to 16 sections
    const uint32_t got = uint32_t(fread(head, 1, sizeof(head), f));
    const uint32_t bytes = soundBankMetaBytes(head, got);
    LoadError e = bytes ? LoadError::None : LoadError::BadSectionTable;
    uint8_t* buf = bytes ? static_cast<uint8_t*>(malloc(bytes)) : nullptr;
    if (bytes && !buf) e = LoadError::OutOfMemory;
    if (buf && (fseek(f, 0, SEEK_SET) || fread(buf, 1, bytes, f) != bytes)) e = LoadError::ReadFailed;
    fclose(f);
    uint32_t sdat_bytes = 0;
    SoundBankData b;
    if (e == LoadError::None) e = parseSoundBankMeta(buf, bytes, &b, sdat_offset, &sdat_bytes);
    if (e != LoadError::None) {
        free(buf);
        return e;
    }
    b.data = buf;
    b.size = bytes;
    *out = b;
    return LoadError::None;
}

uint32_t discardSoundBankSamples(SoundBankData* b) {
    if (!b || !b->data || !b->adpcm || !b->adpcm_size) return 0;
    const uintptr_t base = reinterpret_cast<uintptr_t>(b->data);
    const uintptr_t payload = reinterpret_cast<uintptr_t>(b->adpcm);
    if (payload <= base || payload - base > b->size) return 0;
    const uint32_t keep = uint32_t(payload - base);
    if (b->adpcm_size != b->size - keep) return 0;
    const void* views[] = {b->info, b->events, b->variants, b->samples};
    const bool present[] = {views[0] != nullptr, views[1] != nullptr, views[2] != nullptr, views[3] != nullptr};
    const uint64_t bytes[] = {sizeof(dsf::SoundInfo), uint64_t(b->event_count) * sizeof(dsf::SoundEvent),
                             uint64_t(b->variant_count) * sizeof(dsf::SoundVariant),
                             uint64_t(b->sample_count) * sizeof(dsf::SoundSample)};
    uint32_t offsets[4] = {};
    for (int i = 0; i < 4; ++i) {
        if (!views[i]) {
            if (bytes[i]) return 0;
            continue;
        }
        const uintptr_t address = reinterpret_cast<uintptr_t>(views[i]);
        if (address < base || address - base > keep || bytes[i] > keep - (address - base)) return 0;
        offsets[i] = uint32_t(address - base);
    }
    // Shrinking needs no second metadata block. realloc is permitted to move the allocation;
    // preserve offsets before calling it, and leave every old view intact if it fails.
    auto* data = static_cast<uint8_t*>(realloc(b->data, keep));
    if (!data) return 0;
    const uint32_t released = b->adpcm_size;
    b->data = data;
    b->size = keep;
    b->info = reinterpret_cast<const dsf::SoundInfo*>(data + offsets[0]);
    b->events = present[1] ? reinterpret_cast<const dsf::SoundEvent*>(data + offsets[1]) : nullptr;
    b->variants = present[2] ? reinterpret_cast<const dsf::SoundVariant*>(data + offsets[2]) : nullptr;
    b->samples = present[3] ? reinterpret_cast<const dsf::SoundSample*>(data + offsets[3]) : nullptr;
    b->adpcm = nullptr;
    b->adpcm_size = 0;
    return released;
}

void freeSoundBank(SoundBankData* b) {
    free(b->data);
    *b = SoundBankData();
}

LoadError parseAmbience(uint8_t* buf, uint32_t meta_size, uint32_t file_size, AmbienceData* out) {
    uint32_t meta_end, nsec;
    const dsf::SectionEntry* table;
    DS_TRY(parseContainer(buf, meta_size, file_size, dsf::kAmbienceMagic, dsf::kAmbienceVersion, &meta_end, &table, &nsec));
    AmbienceData a;
    a.meta = buf;
    a.meta_size = meta_size;
    a.file_size = file_size;
    uint32_t info_n = 0;
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecAmbienceInfo), &a.info, &info_n));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecAmbienceEmitters), &a.emitters, &a.emitter_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecAmbienceStreams), &a.streams, &a.stream_count));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecAmbienceContexts), &a.contexts, &a.context_count));
    uint32_t entity_count = 0;
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecAmbienceEntities), &a.entities, &entity_count, false));
    DS_TRY(bindArray(findSection(buf, table, nsec, dsf::kSecAmbiencePlaces), &a.places, &a.place_count, false));
    const dsf::AmbienceInfo& in = *a.info;
    if (info_n != 1 || in.emitter_count != a.emitter_count || in.stream_count != a.stream_count ||
        in.context_count != a.context_count || in.block_frames == 0 || in.block_frames > 4096 ||
        (a.entities && entity_count != a.emitter_count))
        return LoadError::BadReference;
    for (uint32_t i = 0; i < a.place_count; i++) {
        const dsf::AmbientPlace& p = a.places[i];
        bool ok = allFinite(p.centre, 3) && isFinite(p.radius) && isFinite(p.stop_distance) && isFinite(p.gain) &&
                  p.radius >= 0.0f && p.radius < 1000.0f && p.stop_distance > 0.0f && p.stop_distance < 1000.0f &&
                  p.gain >= 0.0f && p.gain <= 1.0f;
        for (int k = 0; k < 3 && ok; k++) ok = p.centre[k] > -1e5f && p.centre[k] < 1e5f;
        if (!ok) return LoadError::BadReference;
    }
    for (uint32_t i = 0; i < a.emitter_count; i++) {
        const dsf::AmbientEmitter& e = a.emitters[i];
        bool ok = e.stream < a.stream_count && e.shape <= dsf::kEmitterBox && e.volume >= 0.0f && e.volume <= 4.0f &&
                  e.min_distance >= 0.0f && e.min_distance <= e.max_distance && e.max_distance < 1000.0f;
        for (int k = 0; k < 3 && ok; k++) ok = e.half[k] >= 0.0f && e.half[k] < 1e4f && e.centre[k] > -1e5f && e.centre[k] < 1e5f;
        for (int k = 0; k < 9 && ok; k++) ok = e.rotation[k] >= -1.01f && e.rotation[k] <= 1.01f;
        if (!ok) return LoadError::BadReference;  // also rejects NaN
    }
    for (uint32_t i = 0; i < a.stream_count; i++) {
        const dsf::AmbientStream& s = a.streams[i];
        const uint64_t frames = (uint64_t(s.samples) + 13) / 14;
        if ((s.channels != 1 && s.channels != 2) || s.samples == 0 || s.rate < 4000 || s.rate > 48000 ||
            s.block_count != (frames + in.block_frames - 1) / in.block_frames || s.bytes != frames * 8 * s.channels ||
            s.offset < meta_end || s.offset % 16 || uint64_t(s.offset) + s.bytes > file_size ||
            uint64_t(s.first_context) + uint64_t(s.block_count) * s.channels > a.context_count || s.loop_start >= s.samples)
            return LoadError::BadReference;
    }
    *out = a;
    return LoadError::None;
}

LoadError loadAmbience(const char* path, AmbienceData* out) {
    FILE* f = fopen(path, "rb");
    if (!f) return LoadError::FileNotFound;
    dsf::FileHeader h;
    LoadError err = readAt(f, 0, &h, sizeof(h));
    uint8_t* buf = nullptr;
    long fsize = 0;
    if (err == LoadError::None && (fseek(f, 0, SEEK_END) != 0 || (fsize = ftell(f)) < long(sizeof(h))))
        err = LoadError::Truncated;
    if (err == LoadError::None && (h.meta_end < sizeof(h) || h.meta_end > uint32_t(fsize) || h.meta_end > (8u << 20)))
        err = LoadError::BadSectionTable;
    if (err == LoadError::None && !(buf = static_cast<uint8_t*>(malloc(h.meta_end)))) err = LoadError::OutOfMemory;
    if (err == LoadError::None) err = readAt(f, 0, buf, h.meta_end);
    if (err == LoadError::None) err = parseAmbience(buf, h.meta_end, uint32_t(fsize), out);
    fclose(f);
    if (err != LoadError::None) {
        free(buf);
        return err;
    }
    snprintf(out->path, sizeof(out->path), "%s", path);
    return LoadError::None;
}

void freeAmbience(AmbienceData* a) {
    free(a->meta);
    *a = AmbienceData();
}

}  // namespace ds
