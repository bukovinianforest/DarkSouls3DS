// The player's weapon class packs (maps/<map>/chars/c0000/wp_aNN.dsa, NN = motion group): which are
// resident, their streamed loads during play and the composite view of the player character over
// them. Platform independent apart from the system tick (host-tested with tests/runtime/fake_3ds).
#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/anim/character.h"
#include "engine/anim/composite_character.h"

namespace ds::runtime {

// Where a pack's key blocks go: the same allocator shape loadSegmentedCharacter takes (the player's
// key owner on the console, a counting or failing allocator in tests). Every block is released
// through release_keys. The scratch pair holds one clip while it is read (std::malloc/std::free
// when null). free_bytes (optional, called with context): the bytes allocate_keys and
// allocate_scratch can still get together (the console: linear memory free plus what the normal key
// budget and the normal heap have left), UINT32_MAX when unknown; it must not allocate or read files.
// It gates the retry of an out-of-memory load (see below); null: the retry waits alone decide.
struct WeaponPackAllocator {
    void* (*allocate_keys)(size_t, void*) = nullptr;
    void (*release_keys)(void*) = nullptr;
    void* context = nullptr;
    void* (*allocate_scratch)(size_t) = nullptr;
    void (*release_scratch)(void*) = nullptr;
    uint32_t (*free_bytes)(void*) = nullptr;
};

struct WeaponPackMemory {
    uint32_t packs = 0;       // resident (loaded) packs, those awaiting release included
    uint32_t key_bytes = 0;   // their key blocks, as requested from allocate_keys
    uint32_t core_bytes = 0;  // their core blocks (everything but the keys and the VDAT, released at load)
    uint32_t view_bytes = 0;  // the composite view's tables
};

// Requests: want() names the class of each hand (0 = none; both hands the same group = one pack),
// pin() holds a pack for another character (Solaire borrows a23 keys); pins count. A requested group
// is admitted while at most CompositeCharacter::kMaxParts are; one that does not fit is refused
// (logged, never ready) and admitted later when room appears. An admitted pack is never evicted.
//
// Mesh data: a loaded pack keeps no VDAT (releaseCharacterUploadData when its load completes, if the
// section is 16-byte sized): pack()->vdat is null, the GPU upload of the equipped parts reads the
// vertices again from the file (weapon_pack_gpu.cpp). Batches, materials and textures stay.
//
// Lifetime: an admitted pack loads (loadNow at map load, update during play) and joins the view at
// the next successful commit; ready() is true from then on. A pack that is no longer requested stays
// resident and in the view until a commit has rebuilt the view without it, and is released by that
// commit; a failed commit releases nothing. A pack still streaming when it stops being requested is
// aborted at once. update() starts no new load while such a pack awaits its release.
//
// Load failure (missing file, bad CRC, out of memory): the group is failed() and holds no memory.
// View failure (a skeleton that does not match the base, a clip id another pack holds with other
// data): commit finds the culprit by building the view with the parts already in it plus one new
// part at a time (pinned ones first); only parts that fail that way are failed(): freed, or, when
// pinned, kept loaded but out of the view (never ready, pack() null). The other parts join the view
// in the same commit. A failed group is not retried while it stays requested: want() with the same
// groups changes nothing. It retries once its request is withdrawn and made again (want without it,
// then with it; unpin then pin), or after releaseAll/configure.
//
// The exception: a load that failed out of memory (outOfMemory()) is retried while it stays
// requested. Its need is recorded at the failure: the key bytes the attempt held, the key block it
// could not get and its scratch block (0 when it failed before its first key block; a retry that
// fails earlier than a previous attempt keeps the larger need). update() counts down a wait of
// kOomRetryWait calls; then, when no other load streams and no dropped pack awaits
// release, it asks free_bytes once (no allocation, no file read) and starts the retry if that is at
// least the need (logged: group, need, free, attempt, next wait), else waits again as long. Each
// retry that fails out of memory again doubles the wait, up to kOomRetryMaxWait; a success or any
// other failure ends the retries, and a request change (withdrawn and made again) starts over.
//
// A commit that fails for lack of memory keeps the old view and every pack, logs once and is tried
// again after kCommitRetryWait commits, or at once after a request change (want, pin, unpin) or
// when the set of packs it would build changes. Between two new packs that hold one clip id with
// different data, the one tried later is blamed: pinned packs are tried first, then right, left.
//
// Allocation only in loadNow, update and commit (and nothing in an update or commit with no load
// pending and no request changed). Not copyable; the allocator context must outlive the owner.
class WeaponPackResidency {
public:
    static constexpr uint32_t kMaxPacks = CompositeCharacter::kMaxParts;
    static constexpr uint32_t kCommitRetryWait = 30;  // commits (frames) between retries of a failed view
    // update() calls (frames) before an out-of-memory load is checked for a retry (1 s at 30 FPS), and
    // the cap its doubling wait reaches after retries that fail again (10 s).
    static constexpr uint32_t kOomRetryWait = 30;
    static constexpr uint32_t kOomRetryMaxWait = 300;

    WeaponPackResidency() = default;
    WeaponPackResidency(const WeaponPackResidency&) = delete;
    WeaponPackResidency& operator=(const WeaponPackResidency&) = delete;
    ~WeaponPackResidency() { releaseMemory(); }

    // The map's pack directory (maps/<map>/chars/c0000; a pack that is not there loads from the folder all
    // maps share, player_files.h) and the key allocator. Releases everything
    // resident first (call at map load, before loadNow); requests stay.
    void configure(const char* pack_dir, const WeaponPackAllocator& allocator);
    // Identical arguments to the last call do nothing (no retry of a failed group, see above).
    void want(uint8_t right_group, uint8_t left_group);
    // Map load: commits first if a dropped pack awaits release (on failure it loads nothing and
    // returns false, so old and new packs are never resident together), loads every admitted pack
    // synchronously, then commits (both commits without the retry wait). False if any admitted pack
    // failed or a commit failed.
    bool loadNow(const CharacterData& base);
    // Per frame: advances one pending pack by at most byte_budget key bytes (the first call of a
    // load reads the file's core block only); counts down the out-of-memory retry waits.
    void update(uint32_t byte_budget);
    // Frame boundary: rebuilds the view of `base` over the loaded admitted packs (right, left, then
    // pinned groups ascending), then releases the packs it left out. No-op when nothing changed.
    bool commit(const CharacterData& base);
    bool ready(uint8_t group) const;   // admitted and in the committed view
    bool failed(uint8_t group) const;  // its load failed or the view refused it (see above)
    bool loaded(uint8_t group) const;  // loaded and not refused: in the view or joining it at the next commit
    // Its last load failed out of memory and it has not loaded since: true while it waits for a retry
    // (failed() too) and while a retry streams (failed() false). Cleared by a successful load, another
    // failure or a request change.
    bool outOfMemory(uint8_t group) const;
    // What every outOfMemory() group's whole load asks for, summed (saturating): from the failure until
    // the retry has loaded, 0 once it has or its request is withdrawn. Per group the larger of its
    // recorded need (above) and an estimate of the whole load: the scratch block it requested plus its
    // KEYS section (SegmentedCharacterStream::keySectionBytes, scratchRequested) scaled by the key bytes
    // per KEYS byte the packs loaded so far took (compact keys with block headers: 0.32-0.35 in the
    // Burg bundle) plus kClaimMarginEighths eighths; the whole section before any pack has loaded. So a
    // load refused its first block still asks for the whole pack. Burg's geometry budget claims it, and
    // the streamer frees that much linear memory before the retry (weaponPackGeometryClaim); the retry
    // itself still waits for the recorded need only. While the retry streams, the key bytes it has
    // already allocated are left out (they are counted where the blocks are, PackKeyBudget::linear_bytes).
    uint32_t outOfMemoryNeed() const;
    static constexpr uint32_t kClaimMarginEighths = 1;
    // A pack load is pending, streaming or waiting for its out-of-memory retry, or a dropped pack awaits
    // its release: the residency is changing (weaponPackGeometryClaim holds the claim meanwhile).
    bool busy() const;
    void pin(uint8_t group);
    void unpin(uint8_t group);
    // The pack of `group` once it is in the committed view, else null (also while it is loaded but
    // not yet committed, or refused by the view). Safe to borrow from (Solaire's key_donor) only while
    // non-null and pinned: a pinned pack in the view leaves it only through releaseAll/configure;
    // without a pin it is released by the commit after its request is withdrawn.
    const CharacterData* pack(uint8_t group) const;
    // The composite character (empty before the first commit). Its clips keep the key_offset of
    // the file they come from, so unrelated clips of different sources can share an offset: never
    // pass it to code that identifies shared keys by key_offset (actor_lifecycle.cpp's
    // allocateContextKeys and residency key records, character.cpp shareEarlierClip /
    // cloneSegmentedCharacter) or to anything that frees or re-keys a character.
    const CharacterData& view() const { return composite_.view(); }
    // Releases every pack, any stream and the view (map unload, death reload). Requests stay, so the
    // next loadNow loads the equipped and pinned packs again; failures are forgotten.
    void releaseAll();
    WeaponPackMemory memory() const;
    const char* packDir() const { return dir_; }

private:
    enum class State : uint8_t { Free, Pending, Streaming, Loaded, Failed };
    struct Record {
        uint8_t group = 0;
        State state = State::Free;
        bool admitted = false;
        bool in_view = false;
        bool rejected = false;    // loaded and pinned, but the view refused it (failed())
        uint32_t serial = 0;      // the load's number, to tell a reused record from its last pack
        uint32_t key_bytes = 0, core_bytes = 0;
        float ms = 0, worst_ms = 0;  // main-thread time of the load so far, and of its longest call
        uint16_t updates = 0;     // calls the load took
        void took(float call_ms) { ms += call_ms; worst_ms = call_ms > worst_ms ? call_ms : worst_ms; updates++; }
        // Out-of-memory retry (kept by beginLoad; cleared with the record): the need recorded at the
        // failure, the current wait, the updates left before the next check and the retries so far.
        bool oom = false;
        uint32_t oom_need = 0;
        uint32_t oom_claim = 0;  // outOfMemoryNeed's part: max(oom_need, KEYS section + scratch requested)
        uint16_t oom_wait = 0, oom_countdown = 0, oom_attempts = 0;
        CharacterData data;
    };
    static constexpr uint32_t kRecords = 2 * kMaxPacks;  // admitted ones plus those awaiting release
    static void* allocateKeys(size_t bytes, void* self);

    bool requested(uint8_t group) const;
    uint32_t order(uint8_t* groups) const;  // requested groups: right, left, pins ascending
    Record* find(uint8_t group);
    const Record* find(uint8_t group) const;
    void admit();
    void clear(Record& r);
    void releaseMemory();  // releaseAll without re-admitting the requests (no log)
    LoadError beginLoad(Record& r);
    void stepLoad(Record& r, uint32_t byte_budget);
    void finishLoad(Record& r, LoadError result);
    void retryOutOfMemory();  // update(): the countdowns, then at most one free_bytes check
    bool awaitingRelease() const;
    uint32_t collect(const CharacterData** parts, Record** owners, uint32_t* serials);  // the view's parts
    void blame(Record& r, LoadError result);
    bool isolate(const CharacterData& base, const CharacterData* const* parts, Record* const* owners, uint32_t n);
    bool commitView(const CharacterData& base, bool force);

    char dir_[192] = {};        // the map's own folder
    char load_dir_[192] = {};   // the folder of the pack that is loading or loaded last
    WeaponPackAllocator alloc_;
    uint8_t right_ = 0, left_ = 0;
    uint8_t pins_[256] = {};
    uint8_t refused_[32] = {};  // bit per group: its refusal was logged
    Record records_[kRecords];
    Record* loading_ = nullptr;  // the record allocateKeys charges
    uint32_t failed_key_request_ = 0;  // the key block allocate_keys refused in the current load
    // The key bytes and KEYS section bytes of every pack loaded with clips: the compaction outOfMemoryNeed
    // scales a section by (kept across configure: the files' key data decides it, not the map).
    uint64_t loaded_key_bytes_ = 0, loaded_key_section_ = 0;
    SegmentedCharacterStream stream_;
    CompositeCharacter composite_;
    bool built_ = false;
    const CharacterData* built_base_ = nullptr;
    const dsf::CharAnim* built_base_anims_ = nullptr;
    uint32_t view_serials_[kMaxPacks] = {};
    uint32_t view_parts_ = 0;
    uint32_t serial_ = 0;
    // The last failed commit's parts, its wait before the next try and whether it was logged.
    bool failure_known_ = false;
    uint32_t retry_wait_ = 0;
    const CharacterData* failed_base_ = nullptr;
    const dsf::CharAnim* failed_base_anims_ = nullptr;
    uint32_t failed_serials_[kMaxPacks] = {};
    uint32_t failed_parts_ = 0;
};

}  // namespace ds::runtime
