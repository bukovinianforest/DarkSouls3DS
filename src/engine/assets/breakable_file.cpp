#include "breakable_file.h"

#include <cstdlib>
#include <cstring>

#include "../core/crc32.h"
#include "../core/finite.h"

namespace ds {

uint32_t breakableTableHash(const dsf::BreakableRecord* records, uint32_t count) {
    uint32_t crc = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t b[6];
        const uint32_t id = uint32_t(records[i].entity_id);
        for (int k = 0; k < 4; k++) b[k] = uint8_t(id >> (8 * k));
        b[4] = uint8_t(records[i].model);
        b[5] = uint8_t(records[i].model >> 8);
        crc = crc32(b, sizeof(b), crc);
    }
    return crc;
}

LoadError parseBreakables(uint8_t* buffer, uint32_t size, BreakableTable* out) {
    if (!buffer || !out) return LoadError::BadReference;
    if (size < sizeof(dsf::BreakableHeader)) return LoadError::Truncated;
    if (reinterpret_cast<uintptr_t>(buffer) % 4 != 0) return LoadError::BadReference;
    dsf::BreakableHeader h;
    std::memcpy(&h, buffer, sizeof(h));
    if (h.magic != dsf::kBreakableMagic) return LoadError::BadMagic;
    if (h.version != dsf::kBreakableVersion) return LoadError::BadVersion;

    const uint64_t record_bytes = uint64_t(h.record_count) * sizeof(dsf::BreakableRecord);
    const uint64_t run_bytes = uint64_t(h.run_count) * sizeof(dsf::BreakableRun);
    const uint64_t model_bytes = uint64_t(h.model_count) * sizeof(dsf::DebrisModel);
    const uint64_t piece_bytes = uint64_t(h.piece_count) * sizeof(dsf::DebrisPiece);
    const uint64_t total = sizeof(h) + record_bytes + run_bytes + model_bytes + piece_bytes;
    if (total > size) return LoadError::Truncated;
    if (total < size) return LoadError::BadSectionTable;
    if (crc32(buffer + sizeof(h), size - sizeof(h)) != h.payload_crc32) return LoadError::CrcMismatch;

    const auto* records = reinterpret_cast<const dsf::BreakableRecord*>(buffer + sizeof(h));
    const auto* runs = reinterpret_cast<const dsf::BreakableRun*>(buffer + sizeof(h) + record_bytes);
    const auto* models = reinterpret_cast<const dsf::DebrisModel*>(buffer + sizeof(h) + record_bytes + run_bytes);
    const auto* pieces =
        reinterpret_cast<const dsf::DebrisPiece*>(buffer + sizeof(h) + record_bytes + run_bytes + model_bytes);

    if (h.record_count > 0xFFFF) return LoadError::BadReference;  // BreakableRun::breakable is 16 bit
    if (breakableTableHash(records, h.record_count) != h.table_hash) return LoadError::BadReference;

    // Records tile the run table in order; every run of a record names it.
    uint64_t next_run = 0;
    for (uint32_t i = 0; i < h.record_count; i++) {
        const dsf::BreakableRecord& r = records[i];
        if (r.first_run != next_run || uint64_t(r.first_run) + r.run_count > h.run_count) return LoadError::BadReference;
        next_run += r.run_count;
        if (r.debris_model != dsf::kNoDebrisModel && r.debris_model >= h.model_count) return LoadError::BadReference;
        if (r.flags & ~dsf::kBrkKnownFlags) return LoadError::BadReference;
        if (!allFinite(r.position, 3) || !allFinite(r.rotation, 4) || !allFinite(r.box_center, 3) ||
            !allFinite(r.box_half, 3))
            return LoadError::BadReference;
        for (uint32_t k = r.first_run; k < r.first_run + r.run_count; k++)
            if (runs[k].breakable != i) return LoadError::BadReference;
    }
    if (next_run != h.run_count) return LoadError::BadReference;

    for (uint32_t k = 0; k < h.run_count; k++) {
        const dsf::BreakableRun& r = runs[k];
        if (r.breakable >= h.record_count) return LoadError::BadReference;
        if (r.index_count == 0 || r.index_count % 3 != 0 || r.first_index % 3 != 0) return LoadError::BadReference;
        if (uint64_t(r.first_index) + r.index_count > 0xFFFFFFFFull) return LoadError::BadReference;
        if (k > 0) {  // sorted by (breakable, cell, batch, first_index)
            const dsf::BreakableRun& p = runs[k - 1];
            const bool ordered =
                p.breakable != r.breakable ? p.breakable < r.breakable
                : p.cell != r.cell         ? p.cell < r.cell
                : p.batch != r.batch       ? p.batch < r.batch
                                           : p.first_index <= r.first_index;
            if (!ordered) return LoadError::BadReference;
        }
    }

    for (uint32_t i = 0; i < h.model_count; i++) {
        const dsf::DebrisModel& m = models[i];
        if (uint64_t(m.first_piece) + m.piece_count > h.piece_count) return LoadError::BadReference;
        if (uint64_t(m.pack_offset) + m.pack_bytes > 0xFFFFFFFFull) return LoadError::BadReference;
    }
    for (uint32_t i = 0; i < h.piece_count; i++) {
        const dsf::DebrisPiece& p = pieces[i];
        if (!allFinite(p.centre, 3) || !isFinite(p.radius) || !isFinite(p.mass)) return LoadError::BadReference;
    }

    out->buffer = buffer;
    out->size = size;
    out->map = h.map;
    out->scene_meta_crc32 = h.scene_meta_crc32;
    out->collision_crc32 = h.collision_crc32;
    out->table_hash = h.table_hash;
    out->record_count = h.record_count;
    out->run_count = h.run_count;
    out->model_count = h.model_count;
    out->piece_count = h.piece_count;
    out->records = records;
    out->runs = runs;
    out->models = models;
    out->pieces = pieces;
    return LoadError::None;
}

LoadError loadBreakables(const char* path, BreakableTable* out) {
    if (!path || !out) return LoadError::BadReference;
    FILE* f = fopen(path, "rb");
    if (!f) return LoadError::FileNotFound;
    LoadError err = LoadError::None;
    uint8_t* buf = nullptr;
    long fsize = 0;
    if (fseek(f, 0, SEEK_END) != 0 || (fsize = ftell(f)) < 0 || fsize > 0x7FFFFFFFl) {
        err = LoadError::ReadFailed;
    } else if (fsize < long(sizeof(dsf::BreakableHeader))) {
        err = LoadError::Truncated;
    } else if (!(buf = static_cast<uint8_t*>(malloc(size_t(fsize))))) {
        err = LoadError::OutOfMemory;
    } else if ((err = readAt(f, 0, buf, uint32_t(fsize))) == LoadError::None) {
        err = parseBreakables(buf, uint32_t(fsize), out);
    }
    fclose(f);
    if (err != LoadError::None) free(buf);
    return err;
}

void freeBreakables(BreakableTable* table) {
    free(table->buffer);
    *table = BreakableTable();
}

bool buildCellRunIndex(const BreakableTable& table, uint32_t cell_count, uint32_t* cell_first,
                       uint32_t* run_order) {
    if (!cell_first || (!run_order && table.run_count)) return false;
    for (uint32_t k = 0; k < table.run_count; k++)
        if (table.runs[k].cell >= cell_count) return false;
    for (uint32_t c = 0; c <= cell_count; c++) cell_first[c] = 0;
    for (uint32_t k = 0; k < table.run_count; k++) cell_first[table.runs[k].cell + 1]++;
    for (uint32_t c = 0; c < cell_count; c++) cell_first[c + 1] += cell_first[c];
    // Fill using cell_first[c] as a moving cursor (it ends at the end of cell c), then shift back.
    for (uint32_t k = 0; k < table.run_count; k++) run_order[cell_first[table.runs[k].cell]++] = k;
    for (uint32_t c = cell_count; c > 0; c--) cell_first[c] = cell_first[c - 1];
    cell_first[0] = 0;
    return true;
}

}  // namespace ds
