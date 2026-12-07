// Host tests of the engine core building blocks (src/engine/core) and the umbrella header.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "engine/engine.h"  // also checks that the whole platform-independent API compiles together

using namespace ds;

namespace {

int g_checks = 0, g_failures = 0;
#define CCHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

float fromBits(uint32_t u) {
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

// The bitwise CRC the gameplay loaders used before they switched to core/crc32.h.
uint32_t referenceCrc(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

void testFinite() {
    // isFinite depends only on the exponent: every sign/exponent pair with edge and middle mantissas
    // must agree with std::isfinite (this file is built without -ffast-math).
    const uint32_t mantissas[] = {0u, 1u, 0x2AAAAAu, 0x400000u, 0x7FFFFEu, 0x7FFFFFu};
    uint32_t disagreements = 0;
    for (uint32_t se = 0; se < 512; se++)
        for (uint32_t m : mantissas) {
            float f = fromBits((se << 23) | m);
            if (isFinite(f) != bool(std::isfinite(f))) disagreements++;
        }
    // and a strided sweep over the whole 32-bit space
    for (uint64_t u = 0; u <= 0xFFFFFFFFull; u += 65521) {
        float f = fromBits(uint32_t(u));
        if (isFinite(f) != bool(std::isfinite(f))) disagreements++;
    }
    CCHECK(disagreements == 0);
    CCHECK(isFinite(0.0f) && isFinite(-0.0f) && isFinite(3.4e38f) && isFinite(1e-45f));
    CCHECK(!isFinite(INFINITY) && !isFinite(-INFINITY) && !isFinite(NAN));
    CCHECK(isFinite(Vec3(1, 2, 3)) && !isFinite(Vec3(1, NAN, 3)) && !isFinite(Vec3(0, 0, -INFINITY)));
    const float ok[3] = {1, 2, 3}, bad[3] = {1, 2, NAN};
    CCHECK(allFinite(ok, 3) && !allFinite(bad, 3) && allFinite(bad, 2) && allFinite(nullptr, 0));
}

void testCrc32() {
    const char* check = "123456789";  // the standard CRC-32 check value
    CCHECK(crc32(check, 9) == 0xCBF43926u);
    CCHECK(crc32(nullptr, 0) == 0u);
    std::vector<uint8_t> bytes(4099);
    uint32_t x = 0x12345678u;
    for (auto& b : bytes) {
        x = x * 1664525u + 1013904223u;
        b = uint8_t(x >> 24);
    }
    bool same = true;
    for (size_t n : {size_t(0), size_t(1), size_t(7), size_t(64), size_t(1000), bytes.size()})
        same = same && crc32(bytes.data(), n) == referenceCrc(bytes.data(), n);
    CCHECK(same);
    // chaining: crc(a + b) == crc(b, crc(a))
    CCHECK(crc32(bytes.data() + 1000, 3099, crc32(bytes.data(), 1000)) == crc32(bytes.data(), bytes.size()));
    // compile-time table
    static_assert(detail::kCrc32Table.v[1] == 0x77073096u, "CRC-32 table");
    static_assert(detail::kCrc32Table.v[255] == 0x2D02EF8Du, "CRC-32 table");
}

struct TestTag;
using TestHandle = SlotHandle<TestTag>;
struct TestSlot {
    uint16_t gen = 1;
    bool live = false;
    int payload = 0;
};

void testHandles() {
    using namespace handle_slots;
    TestSlot slots[3];
    TestHandle none;
    CCHECK(!none && find(slots, 3, none) == nullptr);
    CCHECK(find(static_cast<TestSlot*>(nullptr), 3, TestHandle{makeId(0, 1)}) == nullptr);

    slots[1].payload = 7;
    acquire(slots[1]);  // resets the record, keeps the generation, marks it live
    CCHECK(slots[1].live && slots[1].gen == 1 && slots[1].payload == 0);
    TestHandle h = handleOf<TestHandle>(slots, 1);
    CCHECK(h && h.id == ((1u << 16) | 2u) && slotOf(h.id) == 1 && genOf(h.id) == 1);
    CCHECK(find(slots, 3, h) == &slots[1]);
    CCHECK(find(slots, 1, h) == nullptr);  // slot outside the given capacity
    // a handle naming a free slot or another generation is rejected
    CCHECK(find(slots, 3, TestHandle{makeId(0, 1)}) == nullptr);
    CCHECK(find(slots, 3, TestHandle{makeId(1, 2)}) == nullptr);
    CCHECK(find(slots, 3, TestHandle{0xFFFFFFFFu}) == nullptr);

    release(slots[1]);  // destroy: every earlier handle becomes stale
    CCHECK(!slots[1].live && slots[1].gen == 2 && find(slots, 3, h) == nullptr);
    acquire(slots[1]);
    TestHandle h2 = handleOf<TestHandle>(slots, 1);
    CCHECK(h2 != h && find(slots, 3, h2) == &slots[1] && find(slots, 3, h) == nullptr);

    // generation wraps past 0xFFFF to 1, never to 0
    CCHECK(nextGen(0xFFFFu) == 1 && nextGen(1) == 2);
    slots[2].gen = 0xFFFFu;
    acquire(slots[2]);
    release(slots[2]);
    CCHECK(slots[2].gen == 1);
    CCHECK(makeId(kMaxSlots - 1, 0xFFFFu) == 0xFFFFFFFEu);  // the largest id; 0xFFFF in the low half is never a slot
}

}  // namespace

void runCoreTests(int* checks, int* failures) {
    g_checks = g_failures = 0;
    testFinite();
    testCrc32();
    testHandles();
    printf("core: %d checks, %d failures\n", g_checks, g_failures);
    *checks += g_checks;
    *failures += g_failures;
}
