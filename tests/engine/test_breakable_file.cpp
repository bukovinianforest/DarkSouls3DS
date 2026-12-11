// breakables.dbk parser: a valid file, corruption of every checked field, edge cases, the per-cell run index.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <fstream>
#include <vector>

#include "engine/assets/breakable_file.h"

using namespace ds;
static unsigned checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::fprintf(stderr, "%s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

struct Spec {
    std::vector<dsf::BreakableRecord> records;
    std::vector<dsf::BreakableRun> runs;
    std::vector<dsf::DebrisModel> models;
    std::vector<dsf::DebrisPiece> pieces;
};

static dsf::BreakableRecord record(int32_t id, uint16_t model, uint32_t first_run, uint32_t run_count, uint16_t debris) {
    dsf::BreakableRecord r{};
    r.entity_id = id; r.model = model; r.debris_model = debris; r.hp = 20; r.defense = 1;
    r.flags = dsf::kBrkPlayerCollide | dsf::kBrkChrHit;
    r.first_run = first_run; r.run_count = run_count;
    r.rotation[3] = 1.0f; r.box_half[0] = r.box_half[1] = r.box_half[2] = 0.5f;
    return r;
}

static Spec validSpec() {
    Spec s;
    s.records = {record(1000, 1150, 0, 2, 0), record(1001, 1150, 2, 0, dsf::kNoDebrisModel), record(1002, 1160, 2, 1, 0)};
    s.runs = {{2, 5, 0, 6, 0}, {5, 1, 3, 9, 0}, {5, 2, 0, 3, 2}};
    s.models = {{1150, 2, 0, 0, 4096, 1}};
    s.pieces = {{3, 0, 0, {0, 1, 0}, 0.25f, 1.5f}, {4, 1, 0, {0, 0, 0}, 0.1f, 0.5f}};
    return s;
}

static std::vector<uint8_t> build(Spec s, bool seal = true) {
    dsf::BreakableHeader h{};
    h.magic = dsf::kBreakableMagic; h.version = dsf::kBreakableVersion; h.map = 1001;
    h.record_count = uint32_t(s.records.size()); h.run_count = uint32_t(s.runs.size());
    h.model_count = uint32_t(s.models.size()); h.piece_count = uint32_t(s.pieces.size());
    h.scene_meta_crc32 = 0x11223344; h.collision_crc32 = 0x55667788;
    std::vector<uint8_t> b(sizeof(h));
    auto add = [&](const void* p, size_t n) { const auto* c = static_cast<const uint8_t*>(p); b.insert(b.end(), c, c + n); };
    add(s.records.data(), s.records.size() * sizeof(dsf::BreakableRecord));
    add(s.runs.data(), s.runs.size() * sizeof(dsf::BreakableRun));
    add(s.models.data(), s.models.size() * sizeof(dsf::DebrisModel));
    add(s.pieces.data(), s.pieces.size() * sizeof(dsf::DebrisPiece));
    h.table_hash = breakableTableHash(s.records.data(), uint32_t(s.records.size()));
    h.payload_crc32 = crc32(b.data() + sizeof(h), b.size() - sizeof(h));
    if (!seal) h.payload_crc32 ^= 1;
    std::memcpy(b.data(), &h, sizeof(h));
    return b;
}

// parse a copy in a malloc'ed buffer (the table owns it on success)
static LoadError parse(const std::vector<uint8_t>& bytes, BreakableTable* t) {
    uint8_t* buf = static_cast<uint8_t*>(malloc(bytes.size() ? bytes.size() : 1));
    if (!bytes.empty()) std::memcpy(buf, bytes.data(), bytes.size());
    const LoadError e = parseBreakables(buf, uint32_t(bytes.size()), t);
    if (e != LoadError::None) free(buf);
    return e;
}
static LoadError parseSpec(const Spec& s) { BreakableTable t; const LoadError e = parse(build(s), &t); if (e == LoadError::None) freeBreakables(&t); return e; }

static void parses_valid_file() {
    BreakableTable t;
    CHECK(parse(build(validSpec()), &t) == LoadError::None);
    CHECK(t.map == 1001 && t.scene_meta_crc32 == 0x11223344 && t.collision_crc32 == 0x55667788);
    CHECK(t.record_count == 3 && t.run_count == 3 && t.model_count == 1 && t.piece_count == 2);
    CHECK(t.records[2].entity_id == 1002 && t.runs[2].cell == 5 && t.models[0].pack_bytes == 4096 && t.pieces[1].bone == 4);
    CHECK(t.table_hash == breakableTableHash(t.records, 3));
    freeBreakables(&t);
    CHECK(t.buffer == nullptr && t.record_count == 0);
}

static void rejects_bad_crc() {
    BreakableTable t;
    CHECK(parse(build(validSpec(), false), &t) == LoadError::CrcMismatch);
    auto b = build(validSpec());
    b[sizeof(dsf::BreakableHeader) + 5] ^= 0x40;  // payload byte
    CHECK(parse(b, &t) == LoadError::CrcMismatch);
}

static void rejects_header_damage() {
    BreakableTable t;
    auto b = build(validSpec());
    auto bad = b; bad[0] ^= 1; CHECK(parse(bad, &t) == LoadError::BadMagic);
    bad = b; bad[4] = 2; CHECK(parse(bad, &t) == LoadError::BadVersion);
    bad = b; bad.pop_back(); CHECK(parse(bad, &t) == LoadError::Truncated);
    bad = b; bad.push_back(0); CHECK(parse(bad, &t) == LoadError::BadSectionTable);
    bad.assign(b.begin(), b.begin() + 20); CHECK(parse(bad, &t) == LoadError::Truncated);
    bad = b; uint32_t huge = 0xFFFFFFF0u; std::memcpy(&bad[8], &huge, 4);  // record_count: overflow-safe size math
    CHECK(parse(bad, &t) == LoadError::Truncated);
    bad = b; std::memcpy(&bad[24], &huge, 4);  // table_hash field is at 32; 24 = scene crc: harmless
    CHECK(parse(bad, &t) == LoadError::None && (freeBreakables(&t), true));
}

static void rejects_run_out_of_record() {
    Spec s = validSpec(); s.runs[1].breakable = 3;  // record_count == 3
    CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.runs[0].breakable = 1;  // inside the table but not the owning record
    CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.records[0].run_count = 3;  // record range leaves the table / names another record
    CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.records[2].first_run = 3; s.records[2].run_count = 0; s.records[1].run_count = 0;
    CHECK(parseSpec(s) == LoadError::BadReference);  // run 2 belongs to nobody
}

static void rejects_piece_range() {
    Spec s = validSpec(); s.models[0].piece_count = 3;  // first_piece + piece_count > piece_count (2)
    CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.models[0].first_piece = 1;
    CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.models[0].first_piece = 0xFFFFFFFFu;
    CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.models[0].pack_offset = 0xFFFFFF00u; s.models[0].pack_bytes = 0x1000;
    CHECK(parseSpec(s) == LoadError::BadReference);
}

static void rejects_other_fields() {
    Spec s = validSpec(); s.records[0].debris_model = 1; CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.records[0].flags = 8; CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.records[0].position[1] = std::numeric_limits<float>::infinity(); CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.records[1].box_half[2] = std::numeric_limits<float>::quiet_NaN(); CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.pieces[0].mass = std::numeric_limits<float>::quiet_NaN(); CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.pieces[1].centre[0] = std::numeric_limits<float>::infinity(); CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.runs[0].index_count = 5; CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.runs[0].index_count = 0; CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.runs[0].first_index = 1; CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); std::swap(s.runs[0], s.runs[1]);  // unsorted (and record ranges break)
    CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.runs[1].cell = 1; s.runs[1].batch = 0;  // record 0 runs: cell 2 then cell 1 -> unsorted
    CHECK(parseSpec(s) == LoadError::BadReference);
    s = validSpec(); s.records[0].entity_id = 7;  // table_hash no longer matches
    { auto b = build(s); dsf::BreakableHeader h; std::memcpy(&h, b.data(), sizeof h);
      Spec orig = validSpec(); h.table_hash = breakableTableHash(orig.records.data(), 3);
      std::memcpy(b.data(), &h, sizeof h); BreakableTable t; CHECK(parse(b, &t) == LoadError::BadReference); }
}

static void accepts_edge_cases() {
    CHECK(parseSpec(validSpec()) == LoadError::None);
    Spec s;  // empty file
    BreakableTable t;
    CHECK(parse(build(s), &t) == LoadError::None && t.record_count == 0 && t.records != nullptr);
    freeBreakables(&t);
    s.records = {record(5, 1150, 0, 0, dsf::kNoDebrisModel)};  // zero-run record, no models, no pieces
    CHECK(parse(build(s), &t) == LoadError::None && t.records[0].run_count == 0 && t.run_count == 0);
    freeBreakables(&t);
    s = validSpec(); s.models.clear(); s.pieces.clear(); for (auto& r : s.records) r.debris_model = dsf::kNoDebrisModel;
    CHECK(parseSpec(s) == LoadError::None);
    s = validSpec(); s.models[0].piece_count = 0; s.pieces.clear();  // model without pieces
    CHECK(parseSpec(s) == LoadError::None);
    s = validSpec(); s.records[1].run_count = 0;  // zero-run record in the middle (already so)
    CHECK(s.records[1].run_count == 0 && parseSpec(s) == LoadError::None);
}

static void load_from_file() {
    namespace fs = std::filesystem;
    const fs::path path = fs::temp_directory_path() / "breakable_file_test.dbk";
    const auto b = build(validSpec());
    { std::ofstream f(path, std::ios::binary); f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size())); }
    BreakableTable t;
    CHECK(loadBreakables(path.string().c_str(), &t) == LoadError::None && t.record_count == 3);
    freeBreakables(&t);
    CHECK(loadBreakables((path.string() + ".missing").c_str(), &t) == LoadError::FileNotFound);
    { std::ofstream f(path, std::ios::binary); f.write(reinterpret_cast<const char*>(b.data()), 30); }
    CHECK(loadBreakables(path.string().c_str(), &t) == LoadError::Truncated);
    { std::ofstream f(path, std::ios::binary | std::ios::app); f.write(reinterpret_cast<const char*>(b.data()) + 30, std::streamsize(b.size() - 31)); }
    CHECK(loadBreakables(path.string().c_str(), &t) == LoadError::Truncated);
    fs::remove(path);
}

static void cell_index_orders_runs() {
    Spec s;  // runs of cells 5, 2, 5 (one record each so the file stays sorted)
    s.records = {record(1, 1, 0, 1, dsf::kNoDebrisModel), record(2, 1, 1, 1, dsf::kNoDebrisModel), record(3, 1, 2, 1, dsf::kNoDebrisModel)};
    s.runs = {{5, 0, 0, 3, 0}, {2, 0, 0, 3, 1}, {5, 1, 0, 3, 2}};
    BreakableTable t;
    CHECK(parse(build(s), &t) == LoadError::None);
    uint32_t first[8], order[3];
    CHECK(buildCellRunIndex(t, 7, first, order));
    CHECK(first[0] == 0 && first[2] == 0 && first[3] - first[2] == 1 && first[5] == 1 && first[6] - first[5] == 2 && first[7] == 3);
    CHECK(order[first[2]] == 1);
    CHECK(order[first[5]] == 0 && order[first[5] + 1] == 2);  // table order inside a cell
    CHECK(!buildCellRunIndex(t, 5, first, order));            // cell 5 is outside 5 cells
    CHECK(buildCellRunIndex(t, 6, first, order) && first[6] == 3);
    freeBreakables(&t);
    BreakableTable empty;
    uint32_t f2[4];
    CHECK(buildCellRunIndex(empty, 3, f2, nullptr) && f2[0] == 0 && f2[3] == 0);
}

// Golden bytes: the output of the converter's formats.pack_breakables for the spec below, pinned in
// tests/converter/test_breakable_pack.py (test_golden_bytes) with the same hex. The loader must accept it
// and read every field back; a layout drift on either side fails one of the two tests.
static const uint8_t kGolden[] = {
    0x44, 0x42, 0x4b, 0x31, 0x01, 0x00, 0xe9, 0x03, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x44, 0x33, 0x22, 0x11, 0x88, 0x77, 0x66, 0x55,
    0xcf, 0xfa, 0x31, 0x5b, 0x90, 0x9c, 0xe0, 0x91, 0xe8, 0x03, 0x00, 0x00, 0x7e, 0x04, 0x00, 0x00,
    0x07, 0x00, 0x00, 0x00, 0xc0, 0xc2, 0xda, 0x06, 0x14, 0x00, 0x01, 0x07, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x40, 0x40,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f,
    0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x3f, 0xff, 0xff, 0xff, 0xff, 0x88, 0x04, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0x00, 0x03, 0x02, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x40, 0x00, 0x00, 0xa0, 0x40, 0x00, 0x00, 0xc0, 0x40,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f,
    0x00, 0x00, 0x80, 0x3f, 0x00, 0x00, 0x80, 0x3f, 0x02, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x03, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x01, 0x00, 0x7e, 0x04, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3e,
    0x00, 0x00, 0xc0, 0x3f, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xcd, 0xcc, 0xcc, 0x3d, 0x00, 0x00, 0x00, 0x3f,
};

static void parses_converter_golden_bytes() {
    BreakableTable t;
    CHECK(parse(std::vector<uint8_t>(kGolden, kGolden + sizeof(kGolden)), &t) == LoadError::None);
    CHECK(t.map == 1001 && t.scene_meta_crc32 == 0x11223344 && t.collision_crc32 == 0x55667788);
    CHECK(t.record_count == 2 && t.run_count == 3 && t.model_count == 1 && t.piece_count == 2);
    CHECK(t.records[0].entity_id == 1000 && t.records[0].model == 1150 && t.records[0].debris_model == 0);
    CHECK(t.records[0].coll_part == 7 && t.records[0].sound_event == 115000000u && t.records[0].hp == 20);
    CHECK(t.records[0].defense == 1 && t.records[0].flags == 7 && t.records[0].first_run == 0 && t.records[0].run_count == 2);
    CHECK(t.records[0].position[2] == 3.0f && t.records[0].rotation[3] == 1.0f && t.records[0].box_center[1] == 0.5f);
    CHECK(t.records[1].entity_id == -1 && t.records[1].debris_model == dsf::kNoDebrisModel);
    CHECK(t.records[1].coll_part == dsf::kNoCollPart && t.records[1].hp == -1 && t.records[1].first_run == 2 && t.records[1].run_count == 1);
    CHECK(t.runs[1].cell == 5 && t.runs[1].batch == 1 && t.runs[1].first_index == 3 && t.runs[1].index_count == 9);
    CHECK(t.runs[2].breakable == 1 && t.runs[2].batch == 2 && t.runs[2].index_count == 3);
    CHECK(t.models[0].model == 1150 && t.models[0].pack_bytes == 4096 && t.models[0].texture_count == 1);
    CHECK(t.pieces[0].bone == 3 && t.pieces[0].centre[1] == 1.0f && t.pieces[0].radius == 0.25f && t.pieces[0].mass == 1.5f);
    CHECK(t.pieces[1].bone == 4 && t.pieces[1].fixed == 1);
    freeBreakables(&t);
}

int main() {
    parses_valid_file();
    parses_converter_golden_bytes();
    rejects_bad_crc();
    rejects_header_damage();
    rejects_run_out_of_record();
    rejects_piece_range();
    rejects_other_fields();
    accepts_edge_cases();
    load_from_file();
    cell_index_orders_runs();
    std::printf("breakable_file_tests: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
