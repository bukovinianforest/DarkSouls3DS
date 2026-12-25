// Linux HOST only. Link with -Wl,--wrap=write -Wl,--wrap=rename; run with a scratch directory.
// Save-slot guard for DSAS envelope 24 (snapshot 25): a primary, .bak or .tmp written by a newer
// build is never overwritten, archived or "recovered" over; a v21 copy still loads; a file of a build in
// development (envelope 22 with an earlier layout) is named as one and kept; ENOSPC and a process
// killed mid-write or mid-rotation keep the previous valid save. Ported from the 2026-11-22 DSAS v10
// roadmap probe. Every check is counted and the probe continues after a failure, so a run against
// code without the guard lists exactly which checks fail. Compiles against main with or without
// the guard (the guard's result name is compared as text).
#include "engine/core/crc32.h"
#include "gameplay/progression/save_location.h"
#include "gameplay/progression/save_queue.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {
using namespace ds::gameplay;
using Codec = AsylumSaveCodec;
enum class Fault { None, NoSpace, PartialWrite, AfterRotation };
Fault fault = Fault::None;
unsigned checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; \
    std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

bool readBytes(const std::string& path, std::string* out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out->assign(std::istreambuf_iterator<char>(in), {});
    return true;
}
std::string bytesOf(const std::string& path) {
    std::string s;
    return readBytes(path, &s) ? s : std::string("<missing>");
}
bool exists(const std::string& path) { return access(path.c_str(), F_OK) == 0; }

void put(const std::string& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary);
    out << bytes;
    out.close();
    CHECK(out);
}

std::set<std::string> listing(const std::string& dir) {
    std::set<std::string> names;
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) if (e->d_name[0] != '.') names.insert(e->d_name);
        closedir(d);
    }
    return names;
}

std::string freshDir(const std::string& root, const char* tag) {
    std::string dir = root + "/" + tag + "-XXXXXX";
    if (!mkdtemp(dir.data())) { std::perror("mkdtemp"); std::exit(2); }
    return dir;
}

void putU16(std::string& d, unsigned at, unsigned v) { d[at] = char(v); d[at + 1] = char(v >> 8); }
void resign(std::string& data) {
    const unsigned size = unsigned(data.size()) - 12;
    putU16(data, 6, size);
    const auto crc = ds::crc32(data.data() + 12, size);
    for (unsigned i = 0; i < 4; ++i) data[8 + i] = char(crc >> (8 * i));
}

// Recreate an envelope-21 file (snapshot 22). What came after it only appends the chosen great arrow and bolt
// and the count of kills beyond the first 128, then (envelope 24) the count of worn items.
std::string previous(std::string data) {
    static_assert(Codec::kVersion == 24, "this probe derives v21 from the v24 layout");
    constexpr unsigned kAppended = 4 * (bow_source::kAmmoKinds - 1) + 2 + 2;
    if (!(data.size() > 41 + kAppended && data[4] == 24 && data[37] == 25)) {
        CHECK(!"unexpected v24 layout"); return data;
    }
    data.resize(data.size() - kAppended);
    data[4] = 21;  // envelope
    data[37] = 22; // snapshot version inside the payload
    resign(data);
    return data;
}
// An envelope-22 file: the last layout of the builds in development, or the one before it (no count of further kills).
std::string development(std::string data, bool last) {
    data.resize(data.size() - (last ? 2 : 4));
    data[4] = 22;
    data[37] = 23;
    resign(data);
    return data;
}

// A file a newer build could write: valid magic, the next envelope, a layout this build cannot know.
std::string newerFile(const std::string& current, bool prefix_only) {
    std::string newer = current;
    newer[4] = char(Codec::kVersion + 1);
    if (prefix_only) return newer.substr(0, 6); // a newer build's .tmp interrupted after the header
    newer.resize(Codec::kMaxEncodedBytes + 64, 'x');
    return newer;
}

void interrupt(const char* path, const AsylumSaveData& data, Fault when) {
    std::fflush(stdout);
    const pid_t pid = fork();
    if (pid < 0) { std::perror("fork"); std::exit(2); }
    if (!pid) {
        fault = when;
        Codec::saveFile(path, data);
        _exit(1);
    }
    int status = 0;
    CHECK(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 77);
}

AsylumSaveData baseSave(ProgressionState& state, uint32_t souls) {
    state.newGame();
    CHECK(state.initializeKnightEquipment());
    state.addSouls(souls);
    AsylumSaveData data{};
    data.progression = state.snapshot();
    return data;
}

bool loadable(SaveMigration m) {
    return m == SaveMigration::Existing || m == SaveMigration::Recovered || m == SaveMigration::Migrated ||
           m == SaveMigration::NewGame;
}

void compatibility(const std::string& root) {
    const std::string dir = freshDir(root, "v21"), path = dir + "/asylum_progress.bin";
    const char* file = path.c_str();
    ProgressionState state;
    AsylumSaveData data = baseSave(state, 345), loaded{};
    CHECK(Codec::saveFile(file, data));
    const std::string original = bytesOf(path), legacy = previous(original);
    put(path, legacy);
    const auto m = prepareAsylumSave(dir.c_str(), file, &loaded, false);
    std::printf("v21 copy: prepare=%s snapshot=%u souls=%u\n", saveMigrationName(m),
                unsigned(loaded.progression.version), unsigned(loaded.progression.souls));
    CHECK(m == SaveMigration::Existing);
    CHECK(loaded.progression.souls == 345 && bytesOf(path) == legacy);
    CHECK(Codec::saveFile(file, loaded) && bytesOf(path) == original && bytesOf(path + ".bak") == legacy);
    std::puts("case v21: read-only load of a v21 copy, explicit save keeps the exact v21 bytes as .bak");
}

// No released build wrote envelope 22; the builds in development did, with more than one layout under the number.
void developmentSaves(const std::string& root) {
    const std::string dir = freshDir(root, "development"), path = dir + "/asylum_progress.bin";
    const char* file = path.c_str();
    ProgressionState state;
    AsylumSaveData data = baseSave(state, 345), loaded{};
    CHECK(Codec::saveFile(file, data));
    const std::string original = bytesOf(path);
    put(path, development(original, true));
    CHECK(prepareAsylumSave(dir.c_str(), file, &loaded, false) == SaveMigration::Existing && loaded.progression.souls == 345);

    const std::string old = development(original, false);
    put(path, old);
    const auto before = listing(dir);
    const auto m = prepareAsylumSave(dir.c_str(), file, &loaded, false);
    const char* why = saveRefusalText(m);
    std::printf("development layout: prepare=%s text=%s\n", saveMigrationName(m), why ? why : "(none)");
    CHECK(!std::strcmp(saveMigrationName(m), "development-build-save-preserved") && why && std::strstr(why, "test build"));
    CHECK(!Codec::loadFile(file, &loaded) && bytesOf(path) == old && listing(dir) == before);
    // New Game sets it aside and starts, as with a damaged one.
    CHECK(archiveAsylumSave(file) && !exists(path) && listing(dir).size() == before.size());
    // A damaged file of that number, and any other envelope, stay "damaged".
    std::string damaged = old;
    damaged[60] = char(damaged[60] ^ 1);
    put(path, damaged);
    CHECK(!std::strcmp(saveMigrationName(prepareAsylumSave(dir.c_str(), file, &loaded, false)), "corrupt-save-preserved"));
    std::string short21 = previous(original);
    short21.resize(short21.size() - 3);
    resign(short21);
    put(path, short21);
    CHECK(!std::strcmp(saveMigrationName(prepareAsylumSave(dir.c_str(), file, &loaded, false)), "corrupt-save-preserved"));
    std::puts("case development: the last layout loads, an earlier one is named and kept, New Game archives it");
}

void newer(const std::string& root) {
    static const char* const names[] = {"primary", ".bak", ".tmp"};
    for (unsigned i = 0; i < 3; ++i) {
        const std::string dir = freshDir(root, names[i][0] == '.' ? names[i] + 1 : names[i]);
        const std::string path = dir + "/asylum_progress.bin";
        const char* file = path.c_str();
        ProgressionState state;
        AsylumSaveData data = baseSave(state, 345), loaded{};
        CHECK(Codec::saveFile(file, data));
        const std::string original = bytesOf(path), legacy = previous(original);
        const std::string upgraded = newerFile(original, false);
        const std::string primary = i == 0 ? upgraded : original;
        const std::string backup = i == 1 ? upgraded : legacy;
        const std::string pending = i == 2 ? newerFile(original, true) : std::string("partial");
        put(path, primary);
        put(path + ".bak", backup);
        put(path + ".tmp", pending);
        const auto before = listing(dir);
        const auto inspected = inspectAsylumSave(dir.c_str(), file, &loaded, false);
        const auto prepared = prepareAsylumSave(dir.c_str(), file, &loaded, false);
        AsylumSaveData via_load{};
        const bool load = Codec::loadFile(file, &via_load);
        data.progression = state.snapshot();
        const bool saved = Codec::saveFile(file, data);
        const bool archived = archiveAsylumSave(file);
        const bool created = commitCreatedSave(file, data);
        ProgressionSaveQueue queue;
        CHECK(queue.init(file) && queue.submit(data, 1) && queue.serviceOne());
        std::printf("newer %s: inspect=%s prepare=%s loadFile=%d saveFile=%d archive=%d commitCreated=%d "
                    "queue_failures=%u written=%u\n", names[i], saveMigrationName(inspected),
                    saveMigrationName(prepared), load, saved, archived, created,
                    unsigned(queue.failures()), unsigned(queue.writtenRevision()));
        CHECK(!loadable(inspected) && !std::strcmp(saveMigrationName(inspected), "newer-version-preserved"));
        CHECK(!loadable(prepared) && !std::strcmp(saveMigrationName(prepared), "newer-version-preserved"));
        CHECK(!load);
        CHECK(!saved);
        CHECK(!archived);
        CHECK(!created);
        CHECK(queue.failures() == 1 && queue.writtenRevision() == 0);
        CHECK(bytesOf(path) == primary);
        CHECK(bytesOf(path + ".bak") == backup);
        CHECK(bytesOf(path + ".tmp") == pending);
        const auto after = listing(dir);
        CHECK(after == before); // no .corrupt-N, .newgame-NN, .create or other new entry
        if (after != before) for (const auto& n : after) if (!before.count(n)) std::printf("  new entry: %s\n", n.c_str());
        std::printf("case newer %s: Continue, recovery, New Game archive, creation and save writes refused, bytes unchanged\n", names[i]);
    }
}

void faults(const std::string& root) {
    const std::string dir = freshDir(root, "faults"), path = dir + "/asylum_progress.bin";
    const char* file = path.c_str();
    ProgressionState state;
    AsylumSaveData data = baseSave(state, 345), loaded{};
    CHECK(Codec::saveFile(file, data));
    const std::string original = bytesOf(path);
    CHECK(Codec::saveFile(file, data) && bytesOf(path + ".bak") == original);
    state.addSouls(1);
    data.progression = state.snapshot();
    ProgressionSaveQueue queue;
    CHECK(queue.init(file) && queue.submit(data, 1));
    fault = Fault::NoSpace;
    CHECK(queue.serviceOne());
    fault = Fault::None;
    std::printf("ENOSPC: failures=%u written=%u error=%d stage=%s\n", unsigned(queue.failures()),
                unsigned(queue.writtenRevision()), queue.lastError(), Codec::stageName(queue.lastStage()));
    CHECK(queue.failures() == 1 && queue.writtenRevision() == 0 && queue.lastError() == ENOSPC);
    CHECK(bytesOf(path) == original && bytesOf(path + ".bak") == original && !exists(path + ".tmp"));
    std::puts("case ENOSPC: queue recorded the failure, committed revision not advanced, previous save intact");

    interrupt(file, data, Fault::PartialWrite);
    CHECK(!Codec::loadPrimaryFile((path + ".tmp").c_str(), &loaded));
    CHECK(prepareAsylumSave(dir.c_str(), file, &loaded, false) == SaveMigration::Existing);
    CHECK(loaded.progression.souls == 345 && bytesOf(path) == original);
    std::puts("case partial write: process killed mid-write, truncated .tmp rejected, previous primary loads");

    interrupt(file, data, Fault::AfterRotation);
    CHECK(!exists(path) && bytesOf(path + ".bak") == original);
    CHECK(Codec::loadPrimaryFile((path + ".tmp").c_str(), &loaded) && loaded.progression.souls == 346);
    const auto m = prepareAsylumSave(dir.c_str(), file, &loaded, false);
    std::printf("after rotation: prepare=%s souls=%u\n", saveMigrationName(m), unsigned(loaded.progression.souls));
    CHECK(m == SaveMigration::Recovered);
    CHECK(loaded.progression.souls == 345 && bytesOf(path) == original);
    CHECK(queue.submit(data, 2) && queue.serviceOne() && queue.writtenRevision() == 2);
    CHECK(Codec::loadFile(file, &loaded) && loaded.progression.souls == 346 && bytesOf(path + ".bak") == original);
    std::puts("case rotation: process killed after primary -> .bak, last committed save recovered, clean retry");
}
} // namespace

extern "C" ssize_t __real_write(int, const void*, size_t);
extern "C" ssize_t __wrap_write(int fd, const void* data, size_t size) {
    if (fd > 2 && fault == Fault::NoSpace) { errno = ENOSPC; return -1; }
    if (fd > 2 && fault == Fault::PartialWrite) {
        const auto n = __real_write(fd, data, size / 2);
        _exit(n > 0 && size_t(n) < size ? 77 : 1);
    }
    return __real_write(fd, data, size);
}
extern "C" int __real_rename(const char*, const char*);
extern "C" int __wrap_rename(const char* from, const char* to) {
    const int result = __real_rename(from, to);
    if (fault == Fault::AfterRotation && result == 0) _exit(77);
    return result;
}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s SCRATCH_DIR\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, nullptr, _IOLBF, 0);
    std::printf("DSAS kVersion=%u\n", unsigned(Codec::kVersion));
    compatibility(argv[1]);
    developmentSaves(argv[1]);
    newer(argv[1]);
    faults(argv[1]);
    std::printf("%s save_guard checks=%u failed=%u\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures ? 1 : 0;
}
