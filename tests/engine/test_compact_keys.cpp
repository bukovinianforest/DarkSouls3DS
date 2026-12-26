// Character files with compact clips (dsconv.compact_keys) against the same files with full rows: every loader gives the
// same keys, meshes and events, and the segmented one takes the same key blocks.
//   compact_keys_tests <root of full files> <root of compact files> [every n-th file]
#include "engine/anim/character.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using namespace ds;
namespace fs = std::filesystem;
#define REQUIRE(x) do { if (!(x)) { std::printf("%s:%d %s: REQUIRE %s\n", __FILE__, __LINE__, current.c_str(), #x); std::exit(1); } } while (0)

namespace {
std::string current;
struct Blocks { std::vector<size_t> bytes; };
void* takeKeys(size_t n, void* user) { static_cast<Blocks*>(user)->bytes.push_back(n); return std::malloc(n); }
struct Owned {
    CharacterData c;
    ~Owned() { if (c.data) freeCharacter(&c); }
};
bool external(const CharacterData& c) {
    for (uint32_t i = 0; i < c.anim_count; i++) if (c.anims[i].flags & dsf::kAnimExternal) return true;
    return false;
}
template <class T> bool same(const T* a, const T* b, size_t n) { return !n || (a && b && !std::memcmp(a, b, n * sizeof(T))); }
void compare(const CharacterData& a, const CharacterData& b, bool meshes) {
    REQUIRE(a.format_version == b.format_version && a.anim_count == b.anim_count && a.bone_count == b.bone_count && a.event_count == b.event_count);
    REQUIRE(same(a.info, b.info, 1) && same(a.bones, b.bones, a.bone_count) && same(a.events, b.events, a.event_count));
    REQUIRE(a.material_count == b.material_count && same(a.materials, b.materials, a.material_count));
    REQUIRE(a.batch_count == b.batch_count && same(a.batches, b.batches, a.batch_count));
    REQUIRE(a.root_sample_count == b.root_sample_count && same(a.root_samples, b.root_samples, a.root_sample_count));
    REQUIRE(a.attack_count == b.attack_count && same(a.attacks, b.attacks, a.attack_count));
    if (meshes) REQUIRE(a.vdat_size == b.vdat_size && same(a.vdat, b.vdat, a.vdat_size));
    for (uint32_t i = 0; i < a.anim_count; i++) {
        const auto &x = a.anims[i], &y = b.anims[i];
        REQUIRE(x.id == y.id && x.frame_count == y.frame_count && x.duration == y.duration && x.trans_scale == y.trans_scale &&
                (y.flags & ~dsf::kAnimCompactKeys) == (x.flags & ~dsf::kAnimCompactKeys) && x.first_event == y.first_event && x.event_count == y.event_count);
        const ClipKeyRows p = characterClipRows(a, i), q = characterClipRows(b, i);
        REQUIRE(p.rot && q.rot);
        for (uint32_t f = 0; f < x.frame_count; f++)
            for (uint32_t t = 0; t < a.info->track_count; t++) {
                const KeyRef k = clipFrameKey(p, f, t), l = clipFrameKey(q, f, t);
                REQUIRE(!std::memcmp(k.q, l.q, 8) && !std::memcmp(k.t, l.t, 6));
            }
    }
}
LoadError segmented(const std::string& path, CharacterData* out, Blocks* blocks, const CharacterData* donor, bool compact) {
    return loadSegmentedCharacter(path.c_str(), out, takeKeys, std::free, blocks, [](size_t n) { return std::malloc(n); }, std::free, donor,
                                  nullptr, compact);
}
std::vector<uint8_t> bytesOf(const std::string& path) {
    std::vector<uint8_t> out(fs::file_size(path));
    FILE* f = std::fopen(path.c_str(), "rb");
    REQUIRE(f && std::fread(out.data(), 1, out.size(), f) == out.size());
    std::fclose(f);
    return out;
}
}  // namespace

int main(int argc, char** argv) {
    REQUIRE(argc >= 3);
    const fs::path full = argv[1], packed = argv[2];
    const size_t step = argc > 3 ? size_t(std::atoi(argv[3])) : 1;
    std::vector<fs::path> files;
    for (const auto& e : fs::recursive_directory_iterator(full, fs::directory_options::follow_directory_symlink))
        if (e.path().extension() == ".dsa") files.push_back(fs::relative(e.path(), full));
    std::sort(files.begin(), files.end());
    Owned player_a, player_b;
    current = "chars/c0000/c0000.dsa";
    const bool player = fs::exists(full / current);
    if (player) {
        Blocks a, b;
        REQUIRE(segmented((full / current).string(), &player_a.c, &a, nullptr, true) == LoadError::None);
        REQUIRE(segmented((packed / current).string(), &player_b.c, &b, nullptr, true) == LoadError::None);
        REQUIRE(a.bytes == b.bytes);
        compare(player_a.c, player_b.c, true);
    }
    unsigned compact_files = 0, clips = 0, donors = 0, refused = 0, bodies = 0;
    for (size_t n = 0; n < files.size(); n += step) {
        current = files[n].string();
        const std::string a_path = (full / files[n]).string(), b_path = (packed / files[n]).string();
        std::vector<uint8_t> raw = bytesOf(b_path);
        const bool compact = reinterpret_cast<const dsf::FileHeader*>(raw.data())->version & dsf::kCharCompactKeys;
        compact_files += compact;
        Owned a, b;
        const LoadError plain = loadCharacter(a_path.c_str(), &a.c), plain_b = loadCharacter(b_path.c_str(), &b.c);
        REQUIRE(plain == plain_b);
        if (plain == LoadError::None) {
            compare(a.c, b.c, true);
            clips += a.c.anim_count;
            Owned moved;
            REQUIRE(loadCharacter(b_path.c_str(), &moved.c) == LoadError::None);
            (void)releaseCharacterUploadData(&moved.c);
            compare(a.c, moved.c, false);
        }
        // The body alone: the same bones, mesh and materials in one block, no clip, whichever form the keys have.
        for (const std::string& path : {a_path, b_path}) {
            Owned body;
            REQUIRE(loadCharacterBody(path.c_str(), &body.c, [](size_t k) { return std::malloc(k); }, std::free) == LoadError::None);
            REQUIRE(!body.c.anim_count);
            bodies++;
            if (plain != LoadError::None) continue;
            REQUIRE(same(a.c.info, body.c.info, 1) && same(a.c.bones, body.c.bones, a.c.bone_count));
            REQUIRE(a.c.bone_count == body.c.bone_count && a.c.material_count == body.c.material_count && a.c.batch_count == body.c.batch_count);
            REQUIRE(same(a.c.materials, body.c.materials, a.c.material_count) && same(a.c.batches, body.c.batches, a.c.batch_count));
            REQUIRE(a.c.vdat_size == body.c.vdat_size && same(a.c.vdat, body.c.vdat, a.c.vdat_size));
        }
        if (compact && plain == LoadError::None) {
            Blocks x, y, z;
            Owned p, q, r;
            CharacterData source;
            REQUIRE(segmented(a_path, &p.c, &x, nullptr, true) == LoadError::None);
            REQUIRE(segmented(b_path, &q.c, &y, nullptr, n & 1) == LoadError::None);
            REQUIRE(x.bytes == y.bytes);
            compare(p.c, q.c, true);
            REQUIRE(parseCharacter(raw.data(), uint32_t(raw.size()), &source) == LoadError::None);
            REQUIRE(cloneSegmentedCharacter(source, &r.c, takeKeys, std::free, &z, nullptr, nullptr, true) == LoadError::None);
            REQUIRE(x.bytes == z.bytes);
            compare(p.c, r.c, true);
            // A damaged file is refused by every loader.
            for (unsigned k = 1; k < 4; k++) {
                std::vector<uint8_t> bad = raw;
                const auto* h = reinterpret_cast<const dsf::FileHeader*>(raw.data());
                bad[sizeof(dsf::FileHeader) + (h->meta_end - sizeof(dsf::FileHeader)) / 4 * k] ^= 0x41;
                CharacterData none;
                REQUIRE(parseCharacter(bad.data(), uint32_t(bad.size()), &none) != LoadError::None);
                refused++;
            }
        } else if (compact && player && plain == LoadError::BadReference) {
            Blocks x, y;
            Owned p, q;
            const LoadError e = segmented(a_path, &p.c, &x, &player_a.c, true);
            REQUIRE(segmented(b_path, &q.c, &y, &player_b.c, true) == e);
            if (e == LoadError::None) {
                REQUIRE(external(p.c) && x.bytes == y.bytes);
                compare(p.c, q.c, true);
                donors++;
            }
        }
    }
    std::printf("compact keys: %zu files, %u compact, %u clips, %u with a donor, %u damaged refused, %u bodies PASS\n", (files.size() + step - 1) / step,
                compact_files, clips, donors, refused, bodies);
}
