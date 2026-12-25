#include "breakable_debris_cache.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "app/app_log.h"

namespace ds::runtime {
namespace {
void* (*g_alloc)(size_t) = nullptr;
uint64_t align16(uint64_t v) { return (v + 15u) & ~uint64_t(15); }
}  // namespace

bool debrisBlockLayout(const uint8_t* block, uint32_t block_bytes, uint32_t texture_count, DebrisBlock* out) {
    if (!block || !out || texture_count == 0 || texture_count > DebrisBlock::kMaxTextures) return false;
    const uint64_t header = align16(4u * (1u + uint64_t(texture_count)));
    if (header > block_bytes) return false;
    DebrisBlock b;
    b.texture_count = texture_count;
    memcpy(&b.dsa_bytes, block, 4);
    if (b.dsa_bytes == 0) return false;
    b.dsa_offset = uint32_t(header);
    uint64_t off = header + align16(b.dsa_bytes);
    for (uint32_t i = 0; i < texture_count; ++i) {
        memcpy(&b.texture_bytes[i], block + 4 + 4 * i, 4);
        if (b.texture_bytes[i] == 0 || off + b.texture_bytes[i] > block_bytes) return false;
        b.texture_offset[i] = uint32_t(off);
        off += align16(b.texture_bytes[i]);
    }
    if (uint64_t(b.dsa_offset) + b.dsa_bytes > block_bytes) return false;
    *out = b;
    return true;
}

void DebrisCache::setBlockAllocatorForTest(void* (*alloc)(size_t)) { g_alloc = alloc; }

bool DebrisCache::start(const char* pack_path, const BreakableTable* table) {
    stop(nullptr);
    if (!pack_path || !table || table->model_count == 0 || !table->models) return false;
    const size_t resident = debrisResidentStorage();
    stride_ = size_t(align16(resident));
    entries_ = static_cast<Entry*>(calloc(table->model_count, sizeof(Entry)));
    storage_ = static_cast<uint8_t*>(calloc(table->model_count, stride_));
    port_ = debrisPortOpen(pack_path);
    table_ = table;
    if (!entries_ || !storage_ || !port_) {
        stop(nullptr);
        return false;
    }
    clock_ = 0;
    now_ = retry_at_ = 0;
    return true;
}

void DebrisCache::dropBlock() {
    free(block_);
    block_ = nullptr;
    reading_ = -1;
}

void DebrisCache::stop(Renderer* r) {
    debrisPortClose(port_);  // waits for the read in flight: the block is no longer written
    port_ = nullptr;
    dropBlock();
    if (table_ && entries_ && storage_)
        for (uint32_t m = 0; m < table_->model_count; ++m)
            if (entries_[m].state == State::Resident || entries_[m].state == State::Pending) debrisFree(storage(m), r);
    free(entries_);
    free(storage_);
    entries_ = nullptr;
    storage_ = nullptr;
    table_ = nullptr;
}

uint32_t DebrisCache::residentBytes() const {
    uint32_t sum = 0;
    if (table_ && entries_)
        for (uint32_t m = 0; m < table_->model_count; ++m)
            if (entries_[m].state == State::Resident) sum += entries_[m].gpu_bytes;
    return sum;
}

uint32_t DebrisCache::residentCount() const {
    uint32_t n = 0;
    if (table_ && entries_)
        for (uint32_t m = 0; m < table_->model_count; ++m) n += entries_[m].state == State::Resident;
    return n;
}

bool DebrisCache::bad(uint16_t model) const {
    return table_ && model < table_->model_count && entries_[model].state == State::Bad;
}

const CharacterGpu* DebrisCache::resident(uint16_t model) {
    if (!table_ || model >= table_->model_count || entries_[model].state != State::Resident) return nullptr;
    entries_[model].last_used = ++clock_;
    return debrisGpu(storage(model));
}

bool DebrisCache::canSpawn(uint16_t model) {
    if (resident(model)) return true;
    app::logf("debris resident=0 model=%u", unsigned(model));
    return false;
}

bool DebrisCache::pinned(uint16_t model, const DebrisPool& piles) const {
    for (uint32_t p = 0; p < DebrisPool::kPiles; ++p)
        if (piles.active(int(p)) && piles.model(int(p)) == model) return true;
    return false;
}

void DebrisCache::measure(const Vec3& player, const BreakableSystem& breakables) {
    for (uint32_t m = 0; m < table_->model_count; ++m) entries_[m].distance = kFar;
    for (uint32_t i = 0; i < table_->record_count; ++i) {
        const dsf::BreakableRecord& rec = table_->records[i];
        if (rec.debris_model == dsf::kNoDebrisModel || rec.debris_model >= table_->model_count) continue;
        if (breakables.broken(i)) continue;
        const float dx = rec.position[0] - player.x, dy = rec.position[1] - player.y, dz = rec.position[2] - player.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > kRadius * kRadius) continue;
        const float d = std::sqrt(d2);
        if (d < entries_[rec.debris_model].distance) entries_[rec.debris_model].distance = d;
    }
}

bool DebrisCache::givesWay(uint32_t m, uint32_t newcomer, const DebrisPool& piles) const {
    return m != newcomer && entries_[m].state == State::Resident && !pinned(uint16_t(m), piles) &&
           entries_[m].distance > entries_[newcomer].distance + kSwapMargin;
}

int DebrisCache::victim(const DebrisPool& piles, uint32_t newcomer) const {
    int best = -1;
    for (uint32_t m = 0; m < table_->model_count; ++m) {
        if (!givesWay(m, newcomer, piles)) continue;
        const Entry& e = entries_[m];
        if (best < 0 || e.distance > entries_[best].distance ||
            (e.distance == entries_[best].distance && e.last_used < entries_[best].last_used)) best = int(m);
    }
    return best;
}

uint32_t DebrisCache::need(uint32_t m) const { return entries_[m].real_bytes ? entries_[m].real_bytes : table_->models[m].pack_bytes; }

bool DebrisCache::fits(uint32_t m, const DebrisPool& piles) const {
    uint32_t stays = 0;
    for (uint32_t k = 0; k < table_->model_count; ++k)
        if (entries_[k].state == State::Resident && !givesWay(k, m, piles)) stays += entries_[k].gpu_bytes;
    return stays + need(m) <= kBudget;
}

void DebrisCache::evict(uint32_t m, bool then_bad) {
    entries_[m].state = State::Pending;
    entries_[m].gpu_bytes = 0;
    entries_[m].bad_after_release = then_bad;
}

void DebrisCache::releasePending(Renderer* r) {
    if (!table_ || !entries_) return;
    for (uint32_t m = 0; m < table_->model_count; ++m) {
        if (entries_[m].state != State::Pending) continue;
        debrisFree(storage(m), r);
        memset(storage(m), 0, stride_);
        entries_[m].state = entries_[m].bad_after_release ? State::Bad : State::Absent;
        entries_[m].bad_after_release = 0;
    }
}

void DebrisCache::finishRead(const DebrisPool& piles, Renderer* r) {
    const DebrisRead st = debrisPortState(port_);
    if (st == DebrisRead::Pending) return;
    const uint32_t m = uint32_t(reading_);
    const dsf::DebrisModel& dm = table_->models[m];
    if (st != DebrisRead::Ready) {
        // One retry after kRetrySeconds, then the model is Bad.
        const bool again = entries_[m].read_failures++ == 0;
        app::logf("debris read failed model=%u%s", unsigned(m), again ? " (retry)" : "");
        if (again) retry_at_ = now_ + kRetrySeconds;
        else entries_[m].state = State::Bad;
        dropBlock();
        return;
    }
    DebrisBlock layout;
    if (!debrisBlockLayout(block_, dm.pack_bytes, dm.texture_count, &layout)) {
        app::logf("debris block bad model=%u", unsigned(m));
        entries_[m].state = State::Bad;
        dropBlock();
        return;
    }
    // Make room for the estimate (pack_bytes) just before the upload, so a refused request evicted nothing.
    while (residentBytes() + need(m) > kBudget) {
        const int v = victim(piles, m);
        if (v < 0) break;
        evict(uint32_t(v), false);
    }
    if (residentBytes() + need(m) > kBudget) {  // the rest is pinned or nearer by now: try again later
        dropBlock();
        retry_at_ = now_ + kRetrySeconds;
        return;
    }
    uint32_t gpu = 0;
    if (!debrisUpload(storage(m), block_, layout, r, &gpu)) {
        app::logf("debris upload failed model=%u", unsigned(m));
        entries_[m].state = State::Bad;
        dropBlock();
        return;
    }
    dropBlock();
    entries_[m].state = State::Resident;
    entries_[m].gpu_bytes = entries_[m].real_bytes = gpu;
    entries_[m].last_used = ++clock_;
    // The estimate was pack_bytes; the real size is known now. Evict others until the budget holds again.
    while (residentBytes() > kBudget) {
        const int v = victim(piles, m);
        if (v < 0) break;
        evict(uint32_t(v), false);
    }
    if (residentBytes() > kBudget) {  // the others stay: it goes, and its real size keeps it from being read for nothing
        if (gpu > kBudget) app::logf("debris model=%u too large gpu=%u", unsigned(m), unsigned(gpu));
        evict(m, gpu > kBudget);
    }
}

void DebrisCache::startRead(const DebrisPool& piles) {
    int best = -1;
    for (uint32_t m = 0; m < table_->model_count; ++m)
        if (entries_[m].state == State::Absent && entries_[m].distance < kFar &&
            (best < 0 || entries_[m].distance < entries_[best].distance)) best = int(m);
    if (best < 0) return;
    const uint32_t m = uint32_t(best);
    const dsf::DebrisModel& dm = table_->models[m];
    if (dm.pack_bytes == 0 || dm.pack_bytes > kBudget) {  // can never fit
        app::logf("debris pack_bytes=%u model=%u never fits", unsigned(dm.pack_bytes), unsigned(m));
        entries_[m].state = State::Bad;
        return;
    }
    if (!fits(m, piles)) return;  // skip this update (nothing evicted)
    void* mem = g_alloc ? g_alloc(dm.pack_bytes) : malloc(dm.pack_bytes);
    if (!mem) {
        retry_at_ = now_ + kRetrySeconds;
        return;
    }
    block_ = static_cast<uint8_t*>(mem);
    if (!debrisPortRequest(port_, dm.pack_offset, dm.pack_bytes, block_)) {
        dropBlock();
        retry_at_ = now_ + kRetrySeconds;
        return;
    }
    reading_ = int32_t(m);
}

void DebrisCache::update(const Vec3& player, const BreakableSystem& breakables, const DebrisPool& piles,
                         Renderer* r, float dt) {
    if (!table_ || !port_) return;
    if (dt > 0) now_ += dt;
    measure(player, breakables);
    if (reading_ >= 0) {
        finishRead(piles, r);
        if (reading_ >= 0) return;  // still pending
    }
    if (now_ < retry_at_) return;
    startRead(piles);
}

}  // namespace ds::runtime
