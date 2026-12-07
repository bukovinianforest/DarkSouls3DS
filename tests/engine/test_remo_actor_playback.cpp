#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "engine/anim/character.h"
#include "engine/anim/animation.h"
#include "engine/scene/character_world.h"
#include "gameplay/cutscene/remo_actor_playback.h"

using namespace ds;
using namespace ds::gameplay;

namespace {
size_t live_pose_buffers = 0;
bool reject_pose_allocation = false;
void* allocatePoseBuffer(size_t bytes) {
    if (reject_pose_allocation) return nullptr;
    void* p = std::malloc(bytes);
    if (p) ++live_pose_buffers;
    return p;
}
void releasePoseBuffer(void* p) {
    if (p) { --live_pose_buffers; std::free(p); }
}

std::vector<uint8_t> readFile(const std::string& path) {
    std::vector<uint8_t> data;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return data;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size > 0) {
        data.resize(static_cast<size_t>(size));
        if (std::fread(data.data(), 1, data.size(), f) != data.size()) data.clear();
    }
    std::fclose(f);
    return data;
}

uint32_t crc32(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
}  // namespace

void runRemoActorPlaybackTests(const char* gameplay_map, int* checks, int* failures) {
#define DCHECK(c) do { ++*checks; if (!(c)) { ++*failures; std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); } } while (0)
    DCHECK(gameplay_map != nullptr);
    if (!gameplay_map) return;
    const std::string base(gameplay_map);
    const std::string dca_path = base + "/cutscene_180101.dca";
    const std::string dsa_path = base + "/chars/c2500/c2500.dsa";
    std::vector<uint8_t> sidecar = readFile(dca_path);
    DCHECK(!sidecar.empty());
    if (sidecar.empty()) return;
    CharacterData character{};
    DCHECK(loadCharacter(dsa_path.c_str(), &character) == LoadError::None);
    if (!character.data) return;

    // A console build has exceptions disabled: allocation failure must remain a
    // recoverable load failure, and shutdown must really release the large DCA.
    {
        RemoActorPlayback checked(allocatePoseBuffer, releasePoseBuffer);
        reject_pose_allocation = true;
        DCHECK(!checked.load(dca_path.c_str(), 30, 1810105, &character));
        DCHECK(checked.allocationFailed() && !checked.loaded() && checked.residentBytes() == 0);
        DCHECK(!checked.loadData(sidecar.data(), sidecar.size(), 30, 1810105, &character));
        DCHECK(checked.allocationFailed() && live_pose_buffers == 0);
        reject_pose_allocation = false;
        DCHECK(checked.load(dca_path.c_str(), 30, 1810105, &character));
        DCHECK(!checked.allocationFailed() && live_pose_buffers == 1);
        checked.shutdown();
        checked.shutdown();
        DCHECK(live_pose_buffers == 0 && checked.residentBytes() == 0 && !checked.loaded());
        DCHECK(!checked.select(30, 1810105, &character));
        DCHECK(!checked.loadData(sidecar.data(), sidecar.size() - 1, 30, 1810105, &character));
        DCHECK(live_pose_buffers == 0 && checked.residentBytes() == 0);
        DCHECK(checked.loadData(sidecar.data(), sidecar.size(), 30, 1810105, &character));
        reject_pose_allocation = true;
        DCHECK(!checked.load(dca_path.c_str(), 30, 1810105, &character));
        DCHECK(checked.allocationFailed() && !checked.loaded() && live_pose_buffers == 0);
        reject_pose_allocation = false;
        DCHECK(checked.loadData(sidecar.data(), sidecar.size(), 30, 1810105, &character));
    }
    DCHECK(live_pose_buffers == 0); // destruction without an explicit shutdown

    RemoActorPlayback actor;
    DCHECK(actor.loadData(sidecar.data(), sidecar.size(), 30, 1810105, &character));
    DCHECK(actor.loaded() && actor.cutId() == 30 && actor.entityId() == 1810105);
    DCHECK(actor.boneCount() == 51 && actor.sampleCount() == 66);
    DCHECK(std::fabs(actor.duration() - 65.0f / 30.0f) < 0.002f);

    std::vector<Mat34> skin(character.bone_count);
    CharTransform root0{}, root1{}, root_mid{};
    DCHECK(actor.sample(0.0f, &root0, skin.data(), character.bone_count));
    DCHECK(std::fabs(root0.position.x - -13.096804f) < 0.002f);
    DCHECK(std::fabs(root0.position.y - 190.886638f) < 0.002f);
    DCHECK(std::fabs(root0.position.z - 46.265694f) < 0.002f);
    std::vector<Mat34> pose0 = skin;
    DCHECK(actor.sample(1.0f, &root_mid, skin.data(), character.bone_count));
    DCHECK(std::fabs(root_mid.position.y - 184.9f) < 1.0f);  // source root descends during this cut
    bool animated = false;
    for (size_t i = 0; i < skin.size() && i < pose0.size(); ++i)
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
                animated |= std::fabs(skin[i].m[r][c] - pose0[i].m[r][c]) > 1e-3f;
    DCHECK(animated);  // verifies skeletal motion, not only changing the actor root
    DCHECK(actor.sample(actor.duration(), &root1, skin.data(), character.bone_count));
    DCHECK(root1.position.y < root0.position.y - 5.0f);
    DCHECK(actor.select(40, 1810105, &character));
    DCHECK(actor.loaded() && actor.cutId() == 40 && actor.sampleCount() == 106);
    DCHECK(actor.sample(0.0f, &root0, skin.data(), character.bone_count));
    DCHECK(actor.select(60, 1810105, &character));
    DCHECK(actor.loaded() && actor.cutId() == 60 && actor.sampleCount() == 261);
    DCHECK(actor.sample(actor.duration(), &root1, skin.data(), character.bone_count));
    DCHECK(actor.select(30, 1810105, &character));
    DCHECK(!actor.sample(std::numeric_limits<float>::infinity(), &root1, skin.data(), character.bone_count));
    DCHECK(!actor.sample(0.0f, &root1, skin.data(), character.bone_count - 1));

    const uint32_t cut0010_entities[3] = {1810101, 1810107, 1810108};
    const char* cut0010_roots[3] = {"c2500_0000", "c2500_0006", "c2500_0007"};
    for (int i = 0; i < 3; ++i) {
        const std::string actor_path = base + "/cutscene_180101_0010_" + cut0010_roots[i] + ".dca";
        RemoActorPlayback cut0010_actor;
        DCHECK(cut0010_actor.load(actor_path.c_str(), 10, cut0010_entities[i], &character));
        DCHECK(cut0010_actor.loaded() && cut0010_actor.cutId() == 10 &&
               cut0010_actor.entityId() == cut0010_entities[i]);
        DCHECK(cut0010_actor.sampleCount() == 1551 && cut0010_actor.boneCount() == 51);
        std::vector<Mat34> cut_skin(character.bone_count);
        CharTransform cut_root{};
        DCHECK(cut0010_actor.sample(0.0f, &cut_root, cut_skin.data(), character.bone_count));
        const std::vector<Mat34> first_pose = cut_skin;
        DCHECK(cut0010_actor.sample(cut0010_actor.duration() * 0.5f, &cut_root, cut_skin.data(),
                                    character.bone_count));
        bool cut_animated = false;
        for (size_t b = 0; b < cut_skin.size(); ++b)
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c)
                    cut_animated |= std::fabs(cut_skin[b].m[r][c] - first_pose[b].m[r][c]) > 1e-3f;
        DCHECK(cut_animated);
    }

    // The source REMO Player root has no MSB entity ID; DCA entity zero binds only this exact root
    // to the active c0000 avatar, whose converted default outfit is the Knight.
    CharacterData knight{};
    const std::string knight_path = base + "/chars/c0000/c0000.dsa";
    DCHECK(loadCharacter(knight_path.c_str(), &knight) == LoadError::None);
    if (knight.data) {
        const std::string player_path = base + "/cutscene_180101_player.dca";
        RemoActorPlayback player_actor;
        DCHECK(player_actor.load(player_path.c_str(), 10, 0, &knight));
        DCHECK(player_actor.loaded() && player_actor.entityId() == 0 &&
               std::strcmp(player_actor.rootName(), "c0000_0000") == 0);
        DCHECK(player_actor.sampleCount() == 1551 && player_actor.boneCount() == 60);
        std::vector<Mat34> knight_skin(knight.bone_count);
        CharTransform knight_root{};
        DCHECK(player_actor.sample(0.0f, &knight_root, knight_skin.data(), knight.bone_count));
        const std::vector<Mat34> player_pose0 = knight_skin;
        DCHECK(player_actor.sample(player_actor.duration() * 0.5f, &knight_root, knight_skin.data(),
                                   knight.bone_count));
        bool player_animated = false;
        for (size_t b = 0; b < knight_skin.size(); ++b)
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c)
                    player_animated |= std::fabs(knight_skin[b].m[r][c] - player_pose0[b].m[r][c]) > 1e-3f;
        DCHECK(player_animated);
        DCHECK(player_actor.select(20, 0, &knight) && player_actor.sampleCount() == 121);
        DCHECK(!player_actor.select(50, 0, &knight));
        DCHECK(player_actor.select(60, 0, &knight) && player_actor.sampleCount() == 261);
    }
    freeCharacter(&knight);

    CharacterData knight_instance{};
    DCHECK(loadCharacter(knight_path.c_str(), &knight_instance) == LoadError::None);
    if (knight_instance.data) {
        const std::string npc_path = base + "/cutscene_180101_c0000_0003.dca";
        RemoActorPlayback npc_actor;
        DCHECK(npc_actor.load(npc_path.c_str(), 30, 6024, &knight_instance));
        DCHECK(npc_actor.sampleCount() == 66 && npc_actor.boneCount() == 60);
        DCHECK(npc_actor.select(40, 6024, &knight_instance) && npc_actor.sampleCount() == 106);
        DCHECK(npc_actor.select(50, 6024, &knight_instance) && npc_actor.sampleCount() == 171);
    }
    freeCharacter(&knight_instance);

    RemoActorPlayback missing;
    DCHECK(!missing.loadData(sidecar.data(), sidecar.size(), 30, 1810106, &character));
    std::vector<uint8_t> corrupt = sidecar;
    corrupt[4] = 0xFF; // versions1 and2 are supported; reject a genuinely unknown version
    RemoActorPlayback bad_version;
    DCHECK(!bad_version.loadData(corrupt.data(), corrupt.size(), 30, 1810105, &character));
    corrupt = sidecar;
    corrupt.back() ^= 0x80;
    RemoActorPlayback bad_crc;
    DCHECK(!bad_crc.loadData(corrupt.data(), corrupt.size(), 30, 1810105, &character));
    corrupt = sidecar;
    const uint32_t invalid_offset = 0xFFFFFFF0u;
    std::memcpy(corrupt.data() + sizeof(dsf::CutsceneActorHeader) + 32, &invalid_offset, sizeof(invalid_offset));
    const uint32_t fixed_crc = crc32(corrupt.data() + sizeof(dsf::CutsceneActorHeader),
                                     corrupt.size() - sizeof(dsf::CutsceneActorHeader));
    std::memcpy(corrupt.data() + offsetof(dsf::CutsceneActorHeader, payload_crc32), &fixed_crc, sizeof(fixed_crc));
    RemoActorPlayback bad_bounds;
    DCHECK(!bad_bounds.loadData(corrupt.data(), corrupt.size(), 30, 1810105, &character));

    // CharacterWorld uses the caller-owned external pose without altering normal AnimSystem state.
    AnimationSystem animations;
    DCHECK(animations.init());
    CharacterWorld world;
    DCHECK(world.init(&animations, 4, 2));
    const int model = world.addModel(&character, "c2500");
    DCHECK(model >= 0);
    const CharHandle handle = world.create(model, root_mid);
    DCHECK(handle);
    DCHECK(world.setExternalSkinMatrices(handle, skin.data(), character.bone_count));
    DCHECK(!world.setExternalSkinMatrices(handle, skin.data(), character.bone_count - 1));
    CharView view;
    view.eye = root_mid.position + Vec3(0, 0, -10);
    view.frustum.build(view.eye, 3.14159265f, 0.0f, 1.5707963f, 1.0f, 0.1f, 100.0f);
    view.draw_distance = 100.0f;
    view.px_per_unit = 100.0f;
    world.updateVisibility(view);
    CharDrawItem item{};
    DCHECK(world.buildDrawList(&item, 1) == 1);
    DCHECK(item.skin == skin.data());
    world.shutdown();
    animations.shutdown();

    actor.shutdown();
    DCHECK(!actor.loaded());
    DCHECK(!actor.sample(0.0f, &root1, skin.data(), character.bone_count));
    freeCharacter(&character);
#undef DCHECK
}
