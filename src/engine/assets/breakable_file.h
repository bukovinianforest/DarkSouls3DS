// Loading and validation of maps/<map>/breakables.dbk (layout: breakable_format.h). Platform
// independent (stdio only), so the host tests run it under AddressSanitizer.
#pragma once

#include <cstdint>

#include "breakable_format.h"
#include "scene_file.h"

namespace ds {

// Pointers point into `buffer` (owned by the table once parse/load succeeded). Counts are validated.
struct BreakableTable {
    uint8_t* buffer = nullptr;
    uint32_t size = 0;
    uint16_t map = 0;
    uint32_t scene_meta_crc32 = 0;  // to be matched against the loaded scene at runtime
    uint32_t collision_crc32 = 0;   // to be matched against the loaded collision at runtime
    uint32_t table_hash = 0;        // keep next to the saved broken-bitset
    uint32_t record_count = 0, run_count = 0, model_count = 0, piece_count = 0;
    const dsf::BreakableRecord* records = nullptr;
    const dsf::BreakableRun* runs = nullptr;
    const dsf::DebrisModel* models = nullptr;
    const dsf::DebrisPiece* pieces = nullptr;
};

// CRC-32 over each record's entity_id (i32) and model (u16), little-endian, in record order.
uint32_t breakableTableHash(const dsf::BreakableRecord* records, uint32_t count);

// Validates and adopts `buffer` (malloc'ed, 4-byte aligned). On success the table owns it
// (freeBreakables); on error the caller keeps ownership.
LoadError parseBreakables(uint8_t* buffer, uint32_t size, BreakableTable* out);
LoadError loadBreakables(const char* path, BreakableTable* out);
void freeBreakables(BreakableTable* table);

// Counting sort of the runs by cell, once at load, no allocation. cell_first has cell_count + 1
// entries: the runs of cell c are run_order[cell_first[c] .. cell_first[c + 1]) (indices into
// table.runs, in table order). run_order has table.run_count entries. False if a run names a cell
// >= cell_count.
bool buildCellRunIndex(const BreakableTable& table, uint32_t cell_count, uint32_t* cell_first,
                       uint32_t* run_order);

}  // namespace ds
