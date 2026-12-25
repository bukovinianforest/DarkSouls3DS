#include "weapon_pack_residency.h"
#include "player_files.h"

#include <3ds.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "app/app_log.h"

namespace ds::runtime {
using app::logf;

namespace {
float msSince(uint64_t start) { return float(svcGetSystemTick() - start) / float(SYSCLOCK_ARM11 / 1000); }
void* mallocScratch(size_t bytes) { return std::malloc(bytes); }
void freeScratch(void* block) { std::free(block); }
}  // namespace

void* WeaponPackResidency::allocateKeys(size_t bytes, void* self) {
    auto& owner = *static_cast<WeaponPackResidency*>(self);
    if (!owner.alloc_.allocate_keys) return nullptr;
    void* block = owner.alloc_.allocate_keys(bytes, owner.alloc_.context);
    if (block && owner.loading_) owner.loading_->key_bytes += uint32_t(bytes);
    if (!block) owner.failed_key_request_ = uint32_t(bytes);
    return block;
}

void WeaponPackResidency::configure(const char* pack_dir, const WeaponPackAllocator& allocator) {
    releaseAll();
    std::snprintf(dir_, sizeof(dir_), "%s", pack_dir ? pack_dir : "");
    alloc_ = allocator;
}

bool WeaponPackResidency::requested(uint8_t group) const {
    return group && (group == right_ || group == left_ || pins_[group]);
}

uint32_t WeaponPackResidency::order(uint8_t* groups) const {
    uint32_t n = 0;
    if (right_) groups[n++] = right_;
    if (left_ && left_ != right_) groups[n++] = left_;
    for (uint32_t g = 1; g < 256; g++)
        if (pins_[g] && g != right_ && g != left_) groups[n++] = uint8_t(g);
    return n;
}

WeaponPackResidency::Record* WeaponPackResidency::find(uint8_t group) {
    if (!group) return nullptr;
    for (Record& r : records_)
        if (r.state != State::Free && r.group == group) return &r;
    return nullptr;
}

const WeaponPackResidency::Record* WeaponPackResidency::find(uint8_t group) const {
    return const_cast<WeaponPackResidency*>(this)->find(group);
}

void WeaponPackResidency::clear(Record& r) {
    if (r.data.data) freeCharacter(&r.data);
    r = Record();
}

bool WeaponPackResidency::awaitingRelease() const {
    for (const Record& r : records_)
        if (r.state == State::Loaded && !r.admitted) return true;
    return false;
}

// Brings the records in line with the requests: a withdrawn request loses its admission (a stream is
// aborted, a pack outside the view freed, a pack in the view waits for the commit that drops it);
// requests are admitted in order while fewer than kMaxPacks are. No allocation.
void WeaponPackResidency::admit() {
    retry_wait_ = 0;  // a request change retries a failed commit at once
    for (Record& r : records_) {
        if (r.state == State::Free || !r.admitted || requested(r.group)) continue;
        r.admitted = false;
        if (r.state == State::Streaming) {
            logf("weapon pack: abort group=%u read=%lu key_bytes=%lu ms=%.3f updates=%u", unsigned(r.group),
                 (unsigned long)stream_.bytesRead(), (unsigned long)r.key_bytes, double(r.ms), unsigned(r.updates));
            stream_.abort();  // releases its core, scratch and stored key blocks
            loading_ = nullptr;
            clear(r);
        } else if (r.state != State::Loaded || !r.in_view) {
            clear(r);
        }
    }
    for (uint32_t g = 1; g < 256; g++)
        if (!requested(uint8_t(g))) refused_[g >> 3] &= uint8_t(~(1u << (g & 7)));
    uint32_t admitted = 0;
    for (const Record& r : records_) admitted += r.state != State::Free && r.admitted;
    uint8_t groups[256];
    const uint32_t n = order(groups);
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t g = groups[i];
        Record* r = find(g);
        if (r && r->admitted) continue;
        const uint8_t bit = uint8_t(1u << (g & 7));
        if (admitted >= kMaxPacks) {
            if (!(refused_[g >> 3] & bit))
                logf("weapon pack: refused group=%u (%u packs already wanted or pinned) right=%u left=%u pinned=%u",
                     unsigned(g), unsigned(admitted), unsigned(right_), unsigned(left_), unsigned(pins_[g]));
            refused_[g >> 3] |= bit;
            continue;
        }
        if (!r) {  // a record awaiting release is re-admitted above (find); else a free one
            for (Record& f : records_)
                if (f.state == State::Free) {
                    r = &f;
                    break;
                }
            if (!r) continue;  // unreachable: kRecords covers kMaxPacks admitted plus kMaxPacks in the view
            r->group = g;
            r->state = State::Pending;
        }
        r->admitted = true;
        refused_[g >> 3] &= uint8_t(~bit);
        admitted++;
    }
}

void WeaponPackResidency::want(uint8_t right_group, uint8_t left_group) {
    if (right_group == right_ && left_group == left_) return;
    right_ = right_group;
    left_ = left_group;
    admit();
}

void WeaponPackResidency::pin(uint8_t group) {
    if (!group) return;
    if (pins_[group] == 255) {
        logf("weapon pack: pin group=%u ignored (255 pins)", unsigned(group));
        return;
    }
    if (pins_[group]++ == 0) admit();
}

void WeaponPackResidency::unpin(uint8_t group) {
    if (!group) return;
    if (!pins_[group]) {
        logf("weapon pack: unpin group=%u ignored (not pinned)", unsigned(group));
        return;
    }
    if (--pins_[group] == 0) admit();
}

LoadError WeaponPackResidency::beginLoad(Record& r) {
    r.key_bytes = r.core_bytes = 0;
    failed_key_request_ = 0;
    r.ms = r.worst_ms = 0;
    r.updates = 0;
    loading_ = &r;
    const uint64_t started = svcGetSystemTick();
    char file[24], path[256];
    std::snprintf(file, sizeof(file), "wp_a%02u.dsa", unsigned(r.group));
    if (!playerFileDir(dir_, file, load_dir_, sizeof(load_dir_))) load_dir_[0] = 0;
    const int length = load_dir_[0] ? std::snprintf(path, sizeof(path), "%s/%s", load_dir_, file) : 0;
    stream_.deferCore();  // a file's first 100 KB are read in steps like its keys
    const bool own_scratch = alloc_.allocate_scratch && alloc_.release_scratch;
    const LoadError result = length <= 0 || size_t(length) >= sizeof(path) ? LoadError::BadReference :
        stream_.begin(path, allocateKeys, alloc_.release_keys, this, own_scratch ? alloc_.allocate_scratch : mallocScratch,
                      own_scratch ? alloc_.release_scratch : freeScratch, nullptr, true);
    r.took(msSince(started));
    if (result != LoadError::None) finishLoad(r, result);
    else r.state = State::Streaming;
    return result;
}

void WeaponPackResidency::stepLoad(Record& r, uint32_t byte_budget) {
    const uint64_t started = svcGetSystemTick();
    CharacterData out;
    bool done = false;
    const LoadError result = stream_.step(byte_budget, &out, &done);
    r.took(msSince(started));
    if (result != LoadError::None) {
        finishLoad(r, result);
    } else if (done) {
        r.data = out;
        finishLoad(r, LoadError::None);
    }
}

void WeaponPackResidency::finishLoad(Record& r, LoadError result) {
    loading_ = nullptr;
    const uint32_t scratch = stream_.scratchBytes();
    uint32_t vdat_released = 0;
    if (result == LoadError::None) {
        r.state = State::Loaded;
        r.serial = ++serial_;
        // The pack's meshes are uploaded per equipped part, read again from the file
        // (weapon_pack_gpu.cpp): the core block keeps no VDAT. Before the pack joins the view, as the
        // release moves the core block the view borrows events and root samples from.
        vdat_released = releaseCharacterUploadData(&r.data);
        // The core block holds the file but its keys (data.size counts the keys, as the clone leaves it).
        r.core_bytes = uint32_t(r.data.size - uint64_t(r.data.key_count) * sizeof(dsf::AnimKey));
    } else {
        stream_.abort();  // already released by the failed call; also closes a stream begin() left
        if (r.data.data) freeCharacter(&r.data);
        r.state = State::Failed;
    }
    // What a retry needs at least to get as far: the key bytes this attempt held, the block it could
    // not get and its scratch block (all released now; scratch is 0 when begin failed before it).
    const uint64_t need = uint64_t(r.key_bytes) + failed_key_request_ + scratch;
    logf("weapon pack: load group=%u file=%s/wp_a%02u.dsa result=%s key_bytes=%lu core_bytes=%lu vdat_released=%lu scratch=%lu key_section=%lu ms=%.3f worst_ms=%.3f updates=%u",
         unsigned(r.group), load_dir_, unsigned(r.group), loadErrorString(result), (unsigned long)r.key_bytes,
         (unsigned long)r.core_bytes, (unsigned long)vdat_released, (unsigned long)scratch,
         (unsigned long)stream_.keySectionBytes(), double(r.ms), double(r.worst_ms), unsigned(r.updates));
    if (result == LoadError::None && r.key_bytes && stream_.keySectionBytes()) {
        loaded_key_bytes_ += r.key_bytes;
        loaded_key_section_ += stream_.keySectionBytes();
    }
    if (result != LoadError::None) r.key_bytes = r.core_bytes = 0;
    if (result != LoadError::OutOfMemory) {
        r.oom = false;  // loaded, or failed for good while requested
        r.oom_need = r.oom_claim = 0;
        r.oom_wait = r.oom_countdown = r.oom_attempts = 0;
        return;
    }
    // The first failure waits kOomRetryWait updates; each retry that fails again doubles the wait.
    const uint32_t doubled = r.oom ? uint32_t(r.oom_wait) * 2 : kOomRetryWait;
    // A retry that failed earlier than the last attempt (e.g. its scratch block in begin) knows less:
    // the larger need stands, so the memory check never loosens while the retries go on.
    const uint32_t recorded = need < UINT32_MAX ? uint32_t(need) : UINT32_MAX;
    r.oom_need = r.oom && r.oom_need > recorded ? r.oom_need : recorded;
    // The whole load as the file declares it, its keys scaled by the compaction seen so far, for the
    // geometry claim (outOfMemoryNeed).
    uint64_t keys = stream_.keySectionBytes();
    if (loaded_key_section_) {
        // Key bytes per KEYS byte in 1/4096ths (no overflow however long the session's totals grow).
        const uint64_t per_4096 = loaded_key_bytes_ * 4096 / loaded_key_section_;
        keys = keys * per_4096 * (8 + kClaimMarginEighths) / (4096 * 8);
    }
    const uint64_t whole = keys + stream_.scratchRequested();
    const uint32_t estimate = whole < UINT32_MAX ? uint32_t(whole) : UINT32_MAX;
    uint32_t claim = estimate > r.oom_need ? estimate : r.oom_need;
    if (r.oom && r.oom_claim > claim) claim = r.oom_claim;
    r.oom_claim = claim;
    r.oom = true;
    r.oom_wait = uint16_t(doubled < kOomRetryMaxWait ? doubled : kOomRetryMaxWait);
    r.oom_countdown = r.oom_wait;
    logf("weapon pack: oom group=%u need=%lu claim=%lu wait=%u attempt=%u (retried while requested once free memory reaches need)",
         unsigned(r.group), (unsigned long)r.oom_need, (unsigned long)r.oom_claim, unsigned(r.oom_wait), unsigned(r.oom_attempts));
}

void WeaponPackResidency::retryOutOfMemory() {
    Record* due = nullptr;
    for (Record& r : records_) {
        if (r.state != State::Failed || !r.oom) continue;
        if (r.oom_countdown) r.oom_countdown--;
        if (!r.oom_countdown && r.admitted && !due) due = &r;
    }
    // One check per update, never while a load streams or a dropped pack awaits its release (the
    // countdown stays at 0 until then).
    if (!due || awaitingRelease()) return;
    for (const Record& r : records_)
        if (r.state == State::Streaming) return;
    const uint32_t room = alloc_.free_bytes ? alloc_.free_bytes(alloc_.context) : UINT32_MAX;
    if (room < due->oom_need) {
        due->oom_countdown = due->oom_wait;  // checked again after the same wait, quietly
        return;
    }
    if (due->oom_attempts < UINT16_MAX) due->oom_attempts++;
    const uint32_t doubled = uint32_t(due->oom_wait) * 2;
    char seen[16];
    if (room == UINT32_MAX) std::snprintf(seen, sizeof(seen), "unknown");
    else std::snprintf(seen, sizeof(seen), "%lu", (unsigned long)room);
    logf("weapon pack: oom retry group=%u need=%lu free=%s attempt=%u next_wait=%u", unsigned(due->group),
         (unsigned long)due->oom_need, seen, unsigned(due->oom_attempts),
         unsigned(doubled < kOomRetryMaxWait ? doubled : kOomRetryMaxWait));
    due->state = State::Pending;  // update() starts it below, in request order with any other pending load
}

void WeaponPackResidency::update(uint32_t byte_budget) {
    retryOutOfMemory();
    for (Record& r : records_)
        if (r.state == State::Streaming) {
            stepLoad(r, byte_budget);
            return;
        }
    // A pack awaiting release goes first: the next load starts after the commit that frees it.
    if (awaitingRelease()) return;
    uint8_t groups[256];
    const uint32_t n = order(groups);
    for (uint32_t i = 0; i < n; i++) {
        Record* r = find(groups[i]);
        if (r && r->admitted && r->state == State::Pending) {
            beginLoad(*r);
            return;
        }
    }
}

bool WeaponPackResidency::loadNow(const CharacterData& base) {
    // Dropped packs go first, so old and new packs are never resident together.
    if (awaitingRelease() && !commitView(base, true)) {
        logf("weapon pack: map load: dropped packs not released (commit failed); no pack loaded");
        return false;
    }
    uint8_t groups[256];
    const uint32_t n = order(groups);
    for (uint32_t i = 0; i < n; i++) {
        Record* r = find(groups[i]);
        if (!r || !r->admitted) continue;
        if (r->state == State::Pending && beginLoad(*r) != LoadError::None) continue;
        while (r->state == State::Streaming) stepLoad(*r, UINT32_MAX);
    }
    const bool committed = commitView(base, true);
    bool loaded = true;
    for (const Record& r : records_)
        if (r.state != State::Free && r.admitted && (r.state != State::Loaded || r.rejected)) loaded = false;
    return loaded && committed;
}

uint32_t WeaponPackResidency::collect(const CharacterData** parts, Record** owners, uint32_t* serials) {
    uint32_t n = 0;
    uint8_t groups[256];
    const uint32_t requests = order(groups);
    for (uint32_t i = 0; i < requests && n < kMaxPacks; i++) {
        Record* r = find(groups[i]);
        if (!r || !r->admitted || r->state != State::Loaded || r->rejected) continue;
        parts[n] = &r->data;
        owners[n] = r;
        serials[n++] = r->serial;
    }
    return n;
}

// A part that does not fit the view: a pinned one stays loaded (another character may hold it) and
// out of the view; any other is freed.
void WeaponPackResidency::blame(Record& r, LoadError result) {
    if (pins_[r.group]) {
        r.rejected = true;
        logf("weapon pack: group=%u refused by the view result=%s; pinned, kept loaded out of the view",
             unsigned(r.group), loadErrorString(result));
        return;
    }
    logf("weapon pack: group=%u refused by the view result=%s; freed", unsigned(r.group), loadErrorString(result));
    freeCharacter(&r.data);
    r.key_bytes = r.core_bytes = 0;
    r.state = State::Failed;
}

// After a Format/BadReference build: which new parts (not in the view) cause it. Starting from the
// parts in the view, each new part (pinned ones first) is tried with those accepted so far; one whose
// build fails that way is blamed, one that builds is accepted. Out of memory decides nothing more.
// True if a part was blamed. Allocates (a probe view) only on this failure path.
bool WeaponPackResidency::isolate(const CharacterData& base, const CharacterData* const* parts, Record* const* owners,
                                  uint32_t n) {
    CompositeCharacter probe;
    const CharacterData* accepted[kMaxPacks];
    uint32_t m = 0;
    for (uint32_t i = 0; i < n; i++)
        if (owners[i]->in_view) accepted[m++] = parts[i];
    const LoadError old = probe.build(base, accepted, m);
    if (old != LoadError::None) {
        logf("weapon pack: the parts in the view no longer build (%s); no pack blamed", loadErrorString(old));
        return false;
    }
    bool blamed = false;
    for (int pass = 0; pass < 2; pass++)
        for (uint32_t i = 0; i < n; i++) {
            Record& r = *owners[i];
            if (r.in_view || (pins_[r.group] != 0) != (pass == 0)) continue;
            accepted[m] = parts[i];
            const LoadError e = probe.build(base, accepted, m + 1);
            if (e == LoadError::None) {
                m++;
            } else if (e == LoadError::Format || e == LoadError::BadReference) {
                blame(r, e);
                blamed = true;
            } else {
                return blamed;
            }
        }
    return blamed;
}

bool WeaponPackResidency::commit(const CharacterData& base) { return commitView(base, false); }

bool WeaponPackResidency::commitView(const CharacterData& base, bool force) {
    const CharacterData* parts[kMaxPacks];
    Record* owners[kMaxPacks];
    uint32_t serials[kMaxPacks] = {};
    uint32_t n = collect(parts, owners, serials);
    bool same = built_ && built_base_ == &base && built_base_anims_ == base.anims && n == view_parts_;
    for (uint32_t i = 0; same && i < n; i++) same = serials[i] == view_serials_[i];
    if (same) {
        failure_known_ = false;
        return true;
    }
    // The same parts failed before: wait kCommitRetryWait commits (a request or load that changes
    // the parts retries at once), and log a failure state once.
    bool known = failure_known_ && failed_base_ == &base && failed_base_anims_ == base.anims && n == failed_parts_;
    for (uint32_t i = 0; known && i < n; i++) known = serials[i] == failed_serials_[i];
    if (known && !force && retry_wait_) {
        retry_wait_--;
        return false;
    }
    const uint64_t started = svcGetSystemTick();
    LoadError result = composite_.build(base, parts, n);
    if ((result == LoadError::Format || result == LoadError::BadReference) && isolate(base, parts, owners, n)) {
        n = collect(parts, owners, serials);
        result = composite_.build(base, parts, n);
    }
    const float ms = msSince(started);
    if (result != LoadError::None) {
        known = failure_known_ && failed_base_ == &base && failed_base_anims_ == base.anims && n == failed_parts_;
        for (uint32_t i = 0; known && i < n; i++) known = serials[i] == failed_serials_[i];
        if (!known)
            logf("weapon pack: commit failed result=%s parts=%u view_parts=%u ms=%.3f (old view and packs kept; "
                 "retried after %u commits or when the packs change)",
                 loadErrorString(result), unsigned(n), unsigned(view_parts_), double(ms), unsigned(kCommitRetryWait));
        failure_known_ = true;
        failed_base_ = &base;
        failed_base_anims_ = base.anims;
        failed_parts_ = n;
        for (uint32_t i = 0; i < n; i++) failed_serials_[i] = serials[i];
        retry_wait_ = kCommitRetryWait;
        return false;
    }
    failure_known_ = false;
    retry_wait_ = 0;
    for (Record& r : records_) r.in_view = false;
    for (uint32_t i = 0; i < n; i++) {
        owners[i]->in_view = true;
        view_serials_[i] = serials[i];
    }
    built_ = true;
    built_base_ = &base;
    built_base_anims_ = base.anims;
    view_parts_ = n;
    // Only now that the view no longer refers to them: the packs nobody requests any more.
    uint32_t released = 0, released_keys = 0;
    for (Record& r : records_)
        if (r.state == State::Loaded && !r.admitted) {
            logf("weapon pack: release group=%u key_bytes=%lu core_bytes=%lu", unsigned(r.group),
                 (unsigned long)r.key_bytes, (unsigned long)r.core_bytes);
            released++;
            released_keys += r.key_bytes;
            clear(r);
        }
    logf("weapon pack: view parts=%u groups=%u,%u,%u clips=%lu view_bytes=%lu released=%u released_key_bytes=%lu ms=%.3f",
         unsigned(n), unsigned(n > 0 ? owners[0]->group : 0), unsigned(n > 1 ? owners[1]->group : 0),
         unsigned(n > 2 ? owners[2]->group : 0), (unsigned long)composite_.view().anim_count,
         (unsigned long)composite_.memoryBytes(), unsigned(released), (unsigned long)released_keys, double(ms));
    return true;
}

bool WeaponPackResidency::ready(uint8_t group) const {
    const Record* r = find(group);
    return r && r->admitted && r->state == State::Loaded && r->in_view;
}

bool WeaponPackResidency::failed(uint8_t group) const {
    const Record* r = find(group);
    return r && (r->state == State::Failed || r->rejected);
}

bool WeaponPackResidency::outOfMemory(uint8_t group) const {
    const Record* r = find(group);
    return r && r->oom;
}

uint32_t WeaponPackResidency::outOfMemoryNeed() const {
    uint64_t need = 0;
    for (const Record& r : records_) {
        if (!r.oom) continue;
        const uint32_t held = r.state == State::Streaming ? r.key_bytes : 0;  // counted where its blocks are
        need += r.oom_claim > held ? r.oom_claim - held : 0;
    }
    return need < UINT32_MAX ? uint32_t(need) : UINT32_MAX;
}

bool WeaponPackResidency::busy() const {
    for (const Record& r : records_)
        if (r.state == State::Pending || r.state == State::Streaming || r.oom) return true;
    return awaitingRelease();
}

bool WeaponPackResidency::loaded(uint8_t group) const {
    const Record* r = find(group);
    return r && r->state == State::Loaded && !r->rejected;
}

const CharacterData* WeaponPackResidency::pack(uint8_t group) const {
    const Record* r = find(group);
    return r && r->state == State::Loaded && r->in_view ? &r->data : nullptr;
}

void WeaponPackResidency::releaseAll() {
    releaseMemory();
    admit();
}

void WeaponPackResidency::releaseMemory() {
    stream_.abort();
    loading_ = nullptr;
    composite_.reset();  // the view refers to the packs' keys: it goes first
    for (Record& r : records_) clear(r);
    built_ = false;
    built_base_ = nullptr;
    built_base_anims_ = nullptr;
    view_parts_ = 0;
    std::memset(view_serials_, 0, sizeof(view_serials_));
    std::memset(refused_, 0, sizeof(refused_));
    failure_known_ = false;
    retry_wait_ = 0;
}

WeaponPackMemory WeaponPackResidency::memory() const {
    WeaponPackMemory m;
    for (const Record& r : records_)
        if (r.state == State::Loaded) {
            m.packs++;
            m.key_bytes += r.key_bytes;
            m.core_bytes += r.core_bytes;
        }
    m.view_bytes = composite_.memoryBytes();
    return m;
}

}  // namespace ds::runtime
