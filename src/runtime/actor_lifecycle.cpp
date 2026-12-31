#include "actor_integration.h"
#include "segmented_key_owner.h"
#include "source_boss.h"
#include "people_actions.h"
#include "gameplay/character/locomotion_source_tables.h"
#include "gameplay/character/creation_motion_source_tables.h"
#include "gameplay/progression/map_speakers.h"
#include "gameplay/progression/optional_encounters.h"
#include "gameplay/progression/actor_residency_tables.h"
#include "gameplay/progression/source_object_transform.h"
#include "gameplay/progression/world_maps.h"
#include "app/app_platform.h"
#include "visuals/treasure_source_tables.h"
#include "player_files.h"
#include <new>
#include <malloc.h>
namespace ds::runtime {
using namespace ds::app;

namespace {
struct ContextKeys {
    const CharacterData* source=nullptr;
    uint32_t next=0;
    size_t linear_bytes=0,normal_bytes=0;
    bool player=false,compact=false;
    size_t extra_linear=0;              // a residency unit's linear_keys budget still unused
    ResidencyKeyBlocks* record=nullptr; // a residency unit's blocks, for its wakes
};
bool contextMotion(uint32_t id,bool player) {
    // Phase2.7's five additional source player motions follow the existing
    // linear-key policy too. Retaining them on normal heap prevented source
    // lighting/Taurus Lua allocations on repeated Burg visits (C6 evidence).
    // IDs are model-local: Hollow7000-family keys are not new player keys.
    if(player && ds::gameplay::locomotion_source::additionalClip(id))return true;
    // New class keys join the same established owner as earlier added moves.
    // Without admission they crowd normal-heap REMO actors/draw-list startup.
    // Of this generated list only 915100 (Target Shield, a91) is still in c0000: the class clips
    // live in the weapon packs (wp_aNN.dsa), whose keys the pack owner allocates.
    if(player && ds::gameplay::creation_motion_source::additionalClip(id))return true;
    if(player)switch(id){case 7000:case 7001:case 7002:case 7005:case 7521:return true;}
    // Keep all newly converted2H keys on the established segmented linear
    // owner. Retaining this242048B family on normal heap starved the source
    // Burg lighting allocation; optional geometry admission handles linear
    // pressure before the SDK allocator without discarding source keys.
    switch(id){case 100000:case 100200:case 100201:case 100202:case 100203:case 100500:return true;}
    // The Knight's a23 context clips (233100..234900) left c0000 for the a23 weapon pack, whose
    // keys the pack owner allocates in linear memory (loadPlayerWeaponPacks).
    switch(id) {
        case 485100:case 680:case 690:case 695:case 696:case 697:
        case 30:case 40:case 86:case 91:case 5:case 104:case 150:case 151:case 152:
        case 2050:case 12050:case 22050:
        case 2100:case 12100:case 2510:case 12510:return true;
        default:return false;
    }
}
void* allocateContextKeys(size_t bytes,void* user) {
    auto& owner=*static_cast<ContextKeys*>(user);const auto& data=*owner.source;
    // cloneSegmentedCharacter allocates once per distinct source key range.
    while(owner.next<data.anim_count) {
        const uint32_t index=owner.next++;const auto& clip=data.anims[index];
        bool shared=clip.flags&dsf::kAnimExternal; // the donor's: no block here
        for(uint32_t i=0;i<index;++i)shared|=sharesKeys(data.anims[i],clip);
        if(shared)continue;
        const uint64_t expected=owner.compact || (clip.flags&dsf::kAnimCompactKeys)?compactClipKeyBytes(data,index):
                                uint64_t(clip.frame_count)*data.info->track_count*sizeof(dsf::AnimKey);
        if(bytes!=expected)return nullptr;
        bool linear=contextMotion(clip.id,owner.player);const size_t requested=bytes+sizeof(AmbushKeyBlock);
        // A unit's linear_keys budget moves further clips to linear memory, in clip order, while
        // each fits in what is left of it.
        const bool extra=!linear && requested<=owner.extra_linear;
        if(extra){linear=true;owner.extra_linear-=requested;}
        auto* block=static_cast<AmbushKeyBlock*>(linear?linearAlloc(requested):std::malloc(requested));
        if(!block)return nullptr;block->linear=linear;
        (linear?owner.linear_bytes:owner.normal_bytes)+=requested;
        if(auto* record=owner.record) {
            if(record->count<ResidencyKeyBlocks::kMax)record->block[record->count++]=uint32_t(requested)|(linear?ResidencyKeyBlocks::kLinear:0);
            else record->overflow=true;
            if(extra)record->extra_linear+=uint32_t(requested);
        }
        return block+1;
    }
    return nullptr;
}
// A residency wake hands its reader the blocks reserveResidentModelKeys took, in the map load's
// order: each clip's keys go to the pool they were in and take exactly the bytes they took then.
void* allocateWakeKeys(size_t bytes,void* user) {
    auto& owner=*static_cast<ResidencyKeyOwner*>(user);
    if(!owner.blocks || owner.next>=owner.blocks->count)return nullptr;
    if(bytes+sizeof(AmbushKeyBlock)!=(owner.blocks->block[owner.next]&~ResidencyKeyBlocks::kLinear))return nullptr;
    void* block=owner.reserved[owner.next];owner.reserved[owner.next++]=nullptr; // the reader owns it now
    return static_cast<AmbushKeyBlock*>(block)+1;
}
// The blocks of the wake in progress, for the hooks of its reader that have no context.
ResidencyKeyOwner* waking_blocks=nullptr;
// Linear blocks its thread gave back (releaseWakeBlock), linked through their headers.
AmbushKeyBlock* given_back=nullptr;
// The reader's core and scratch blocks, as reserveResidentModelKeys took them.
void* reservedBlock(void*& block,uint32_t held,size_t bytes) {
    if(!block || bytes>held)return nullptr;
    void* taken=static_cast<AmbushKeyBlock*>(block)+1;block=nullptr;return taken;
}
void* allocateWakeCore(size_t bytes) { return reservedBlock(waking_blocks->core,waking_blocks->core_bytes,bytes); }
void* allocateWakeScratch(size_t bytes) { return reservedBlock(waking_blocks->scratch,waking_blocks->scratch_bytes,bytes); }
// Every block of a wake goes back through here: linear memory has no lock, so what the thread frees of it waits.
void releaseWakeBlock(void* keys) {
    if(keys && WakeWorker::here()) {
        auto* block=static_cast<AmbushKeyBlock*>(keys)-1;
        if(block->linear){std::memcpy(block->reserved,&given_back,sizeof(given_back));given_back=block;return;}
    }
    releaseAmbushKeys(keys);
}
// The whole file at `path` in a malloc block, or null.
uint8_t* readWhole(const char* path,uint32_t* bytes) {
    FILE* f=fopen(path,"rb");
    if(!f)return nullptr;
    long size=0;uint8_t* data=nullptr;
    if(!fseek(f,0,SEEK_END) && (size=ftell(f))>0 && !fseek(f,0,SEEK_SET) && (data=static_cast<uint8_t*>(std::malloc(size_t(size)))) &&
       fread(data,1,size_t(size),f)!=size_t(size)){std::free(data);data=nullptr;}
    fclose(f);
    *bytes=data?uint32_t(size):0;return data;
}
// One piece of a wake's work: on its thread, or on the main thread when nothing waits for a frame.
void runResidentRead(void* context) {
    auto& R=*static_cast<ActorResidency*>(context);auto& read=R.read;
    if(read.kind==ResidencyRead::Kind::Texture){read.file=readWhole(read.path,&read.bytes);return;}
    if(read.kind==ResidencyRead::Kind::Open) {
        // The streamed reader holds one clip at a time: the whole-file linear copy of a map load
        // need not fit beside the streamed world. Its compact choice is the map load's. Its key
        // blocks are the ones reserveResidentModelKeys took.
        read.result=R.stream.begin(read.path,allocateWakeKeys,releaseWakeBlock,&R.key_owner,allocateWakeScratch,releaseWakeBlock,
                                   read.donor,true,allocateWakeCore,releaseWakeBlock);
        return;
    }
    read.result=R.stream.step(read.budget,&R.fresh,&read.done);
    // Every reserved block handed out: the file has the clips its map load had.
    if(read.result==LoadError::None && read.done && R.key_owner.blocks && R.key_owner.next!=R.key_owner.blocks->count)read.result=LoadError::BadReference;
    if(read.result==LoadError::None && read.done && R.vertices) {
        if(R.fresh.vdat_size>R.vertices_bytes)read.result=LoadError::BadReference;
        else std::memcpy(R.vertices,R.fresh.vdat,R.fresh.vdat_size);
    }
}
const Model* loadedModel(const Actors* A,const char* name) {
    for(int i=0;i<A->model_count;++i)if(!strcmp(A->models[i].name,name))return &A->models[i];
    return nullptr;
}
// The clips of a human of the roster that the player's file has (kAnimExternal) use its keys.
const CharacterData* personKeyDonor(const Actors* A,const char* name) {
    if(!gameplay::map_encounter::usesModel(name) || name[0]!='n')return nullptr;
    const Model* player=loadedModel(A,"c0000");
    return player?&player->data:nullptr;
}
// owned (optional, a context-key load): normal and linear key bytes, then the file size.
// extra_linear_keys and record (a residency unit's context-key load): its linear_keys budget, and
// where its key blocks are recorded.
LoadError loadFragmentedBurgCharacter(const char* path,CharacterData* out,bool context_keys=false,bool ambush_keys=false,bool player_keys=false,size_t normal_key_budget=512u<<10,const CharacterData* key_donor=nullptr,bool compact_keys=false,uint32_t* owned=nullptr,size_t extra_linear_keys=0,ResidencyKeyBlocks* record=nullptr) {
    FILE* file=std::fopen(path,"rb");if(!file)return LoadError::FileNotFound;
    long size=0;LoadError result=LoadError::Truncated;uint8_t* bytes=nullptr;
    if(!std::fseek(file,0,SEEK_END) && (size=std::ftell(file))>=long(sizeof(dsf::FileHeader)) && uint64_t(size)<=UINT32_MAX) {
        bytes=static_cast<uint8_t*>(linearAlloc(size_t(size)));
        if(!bytes)result=LoadError::OutOfMemory;
        else if((result=readAt(file,0,bytes,uint32_t(size)))==LoadError::None) {
            CharacterData source;
            if((result=parseCharacter(bytes,uint32_t(size),&source))==LoadError::None) {
                const uint32_t key_bytes=uint32_t(uint64_t(source.key_count)*sizeof(dsf::AnimKey));
                const auto heap=mallinfo();
                logf("DSA clone stage=before-core file=%s allocator=malloc core_bytes=%lu key_bytes=%lu mesh_bytes=%lu clips=%lu normal_used=%lu arena_free=%lu linear_free=%lu",
                    path,(unsigned long)(source.size-key_bytes),(unsigned long)key_bytes,(unsigned long)source.vdat_size,
                    (unsigned long)source.anim_count,(unsigned long)heap.uordblks,(unsigned long)heap.fordblks,(unsigned long)linearSpaceFree());
                ContextKeys owner{&source};
                owner.player=player_keys;owner.compact=compact_keys;
                owner.extra_linear=extra_linear_keys;owner.record=record;
                if(record)*record=ResidencyKeyBlocks();
                uint32_t compact_saved=0;
                if(ambush_keys) {
                    // Preserve the existing c2550 ownership policy even when a
                    // contiguous normal-heap source blob would not fit. Decode
                    // once from the temporary linear owner, then retain exactly
                    // the same keys/budget as the ordinary successful path.
                    // Critical receiving clip2500 uses the previously accepted
                    // all-linear ambush budget; legacy assets retain512 KiB on
                    // normal heap. No fallback may silently change this owner.
                    size_t remaining=animationIndex(source,2500)>=0?0:normal_key_budget;
                    const size_t budget=remaining;
                    uint32_t borrowed=0;
                    result=cloneSegmentedCharacter(source,out,allocateAmbushKeys,releaseAmbushKeys,&remaining,key_donor,&borrowed,compact_keys,&compact_saved);
                    logf("Burg ambush source owner=mixed result=%s bytes=%lu normal_key_bytes=%lu temporary_linear=%ld",
                        loadErrorString(result),(unsigned long)(uint64_t(source.key_count)*sizeof(dsf::AnimKey)),
                        (unsigned long)(budget-remaining),size);
                    if(key_donor)logf("Burg shared animation keys: file=%s result=%s borrowed_bytes=%lu",
                        path,loadErrorString(result),(unsigned long)borrowed);
                } else result=context_keys?cloneSegmentedCharacter(source,out,allocateContextKeys,releaseAmbushKeys,&owner,key_donor,nullptr,compact_keys,&compact_saved):cloneSegmentedCharacter(source,out);
                if(context_keys)logf("context animation ownership file=%s result=%s new_linear=%lu retained_normal=%lu temporary=%ld extra_linear=%lu blocks=%u",
                    path,loadErrorString(result),(unsigned long)owner.linear_bytes,(unsigned long)owner.normal_bytes,size,
                    (unsigned long)(record?record->extra_linear:0),unsigned(record?record->count:0));
                if(owned && context_keys && result==LoadError::None)
                    {owned[0]=uint32_t(owner.normal_bytes);owned[1]=uint32_t(owner.linear_bytes);owned[2]=uint32_t(size);}
                if(compact_keys)logf("compact animation keys: file=%s result=%s saved_bytes=%lu",
                    path,loadErrorString(result),(unsigned long)compact_saved);
            }
        }
    }
    std::fclose(file);linearFree(bytes);
    logf("Burg fragmented DSA: file=%s bytes=%ld result=%s temporary_linear_released=1 heap=%lu free=%lu linear=%lu",
         path,size,loadErrorString(result),(unsigned long)mallinfo().uordblks,(unsigned long)mallinfo().fordblks,(unsigned long)linearSpaceFree());
    return result;
}
// An object of a map without a hand-written module: each clip through one scratch block, stored losslessly without its
// constant tracks.
LoadError loadStreamedObject(const char* path,CharacterData* out) {
    uint32_t saved=0;
    const LoadError result=loadSegmentedCharacter(path,out,[](size_t bytes,void*){return std::malloc(bytes);},std::free,nullptr,
        linearAlloc,linearFree,nullptr,nullptr,true,&saved);
    if(saved>=64u<<10)logf("compact animation keys: file=%s result=%s saved_bytes=%lu",path,loadErrorString(result),(unsigned long)saved);
    return result;
}
// The bridge models' ambush owner (no normal-heap budget, every key block linear) without the
// whole-file linear copy: Hellkite's 9.7 MB file beside its 6.7 MB of compact keys left 300 KB of
// linear memory at the peak. Each clip is read from the file through one scratch block the size of
// the largest clip and stored exactly as the cloned path stores it.
LoadError loadStreamedBridgeCharacter(const char* path,CharacterData* out,bool compact_keys) {
    size_t remaining=0;uint32_t saved=0,scratch=0;
    const LoadError result=loadSegmentedCharacter(path,out,allocateAmbushKeys,releaseAmbushKeys,&remaining,
        linearAlloc,linearFree,nullptr,nullptr,compact_keys,&saved,&scratch);
    if(compact_keys)logf("compact animation keys: file=%s result=%s saved_bytes=%lu",path,loadErrorString(result),(unsigned long)saved);
    logf("Burg streamed DSA: file=%s result=%s scratch_linear=%lu key_bytes=%lu heap=%lu free=%lu linear=%lu",
         path,loadErrorString(result),(unsigned long)scratch,
         (unsigned long)(result==LoadError::None?uint64_t(out->key_count)*sizeof(dsf::AnimKey):0),
         (unsigned long)mallinfo().uordblks,(unsigned long)mallinfo().fordblks,(unsigned long)linearSpaceFree());
    return result;
}
// WeaponPackAllocator::free_bytes over the pack key budget: what the key blocks (the normal budget
// while the normal heap has room, then linear memory) and the linear scratch block can still get. It
// gates the retry of a pack load that failed out of memory. No allocation, no file read (mallinfo
// walks the heap's free lists). UINT32_MAX (unknown) on the HOST, which has no heap figures, as the
// actor residency's admission check.
uint32_t weaponPackFreeBytes(void* context) {
    const auto* budget=static_cast<const PackKeyBudget*>(context);
    const uint64_t capacity=envGetHeapSize();
    if(!budget || !capacity)return UINT32_MAX;
    const uint64_t used=uint64_t(mallinfo().uordblks),heap=capacity>used?capacity-used:0;
    const uint64_t normal=budget->remaining<heap?budget->remaining:heap,total=normal+linearSpaceFree();
    return total<UINT32_MAX?uint32_t(total):UINT32_MAX-1;
}
// Hellkite's tail (c3431) ships a byte-identical copy of the dragon's texture: whichever of the two
// loads second uses the first one's GPU texture. Both stay loaded together and are freed together.
// The Bell Gargoyle's severed tail (c5352) ships a copy of c5350's texture too (Task 3: 43,669 B,
// byte-identical); it loads at the roof wake, always after c5350, and is freed before it, so it only
// borrows (c5350 never borrows from it).
// The player's weapon class packs (chars/c0000/wp_aNN.dsa) at map load: the requests of the active
// hands, then a synchronous load and the first view. Keys take kWeaponPackNormalKeyBytes of normal
// heap, then linear memory (allocatePackKeys; c0000's and Solaire's keys use other owners), each clip
// read through a linear scratch block like the streamed bridge loads. A failed class is not fatal:
// its weapon is refused ("Weapon not ready"; "Not enough memory" while a load that failed out of
// memory waits for its retry, gated by weaponPackFreeBytes) and the game goes on. The equipped parts' meshes upload
// here too, before the map's geometry budget reads linear memory (Burg: runtime_preload.cpp), so the
// budget accounts for them and the first frame reads nothing from SD.
void loadPlayerWeaponPacks(Actors* A,Renderer* r,const char* chars_dir,const CharacterData& base,const ProgressionState* progression) {
    char dir[192];
    if(std::snprintf(dir,sizeof(dir),"%s/c0000",chars_dir)>=int(sizeof(dir))){logf("weapon packs: directory too long");return;}
    WeaponPackAllocator allocator;
    allocator.allocate_keys=allocatePackKeys;allocator.release_keys=releasePackKeys;
    allocator.context=&A->weapon_pack_key_budget;
    allocator.allocate_scratch=linearAlloc;allocator.release_scratch=linearFree;
    allocator.free_bytes=weaponPackFreeBytes;
    A->weapon_packs.configure(dir,allocator);  // frees the last map's packs into the old budget first
    A->weapon_pack_key_budget=PackKeyBudget();
    A->weapon_pack_key_budget.limit=A->weapon_pack_key_budget.remaining=kWeaponPackNormalKeyBytes;
    A->weapon_pack_settled_claim=0;  // preloadMap's claim settles it on this map's packs
    A->weapon_packs_active=true;
    std::memset(A->weapon_class_missing,0,sizeof(A->weapon_class_missing));
    const uint8_t right=progression?weaponPackGroup(progression->weapon()):0,left=progression?weaponPackGroup(progression->shield()):0;
    A->weapon_packs.want(right,left);
    if(!A->reaction_pack){A->weapon_packs.pin(kReactionPack);A->reaction_pack=true;}
    if(progression){requestPlayerCastPack(A,*progression);requestPlayerRollPack(A,*progression);}
    const uint64_t started=ticks();
    A->weapon_packs.loadNow(base);
    if(progression) {
        syncPlayerWeaponPackGpu(A,r,progression->weapon(),progression->shield());
        syncPlayerWeaponRigs(A,r,progression->weapon(),progression->shield());
        uint32_t armor[4];for(unsigned i=0;i<4;++i)armor[i]=progression->equipped(EquipmentSlot(i+4));
        syncPlayerArmorPacks(A,r,armor);
    }
    const auto memory=A->weapon_packs.memory();const auto heap=mallinfo();
    const PackKeyBudget& keys=A->weapon_pack_key_budget;
    logf("player weapon packs stage=map-load right=%u ready=%u failed=%u left=%u ready=%u failed=%u packs=%lu key_bytes=%lu normal_key_budget=%lu normal_key_bytes=%lu linear_key_bytes=%lu core_bytes=%lu view_bytes=%lu view_clips=%lu ms=%.1f heap=%lu arena_free=%lu linear_free=%lu",
         unsigned(right),unsigned(right && A->weapon_packs.ready(right)),unsigned(right && A->weapon_packs.failed(right)),
         unsigned(left),unsigned(left && A->weapon_packs.ready(left)),unsigned(left && A->weapon_packs.failed(left)),
         (unsigned long)memory.packs,(unsigned long)memory.key_bytes,(unsigned long)keys.limit,(unsigned long)keys.normal_bytes,
         (unsigned long)keys.linear_bytes,(unsigned long)memory.core_bytes,(unsigned long)memory.view_bytes,
         (unsigned long)A->weapon_packs.view().anim_count,msSince(started),(unsigned long)heap.uordblks,(unsigned long)heap.fordblks,
         (unsigned long)linearSpaceFree());
}
const Model* characterTextureDonor(const Actors* A,const char* name) {
    if(!strcmp(name,"c3430"))return loadedModel(A,"c3431");
    if(!strcmp(name,"c3431"))return loadedModel(A,"c3430");
    if(!strcmp(name,"c5352"))return loadedModel(A,"c5350");
    return nullptr;
}
}
int loadModel(Actors* A, Renderer* r, const char* dir, const char* name, uint32_t* max_bones) {
    if (A->model_count >= A->model_capacity) return -1;
    Model& m = A->models[A->model_count];
    snprintf(m.name, sizeof(m.name), "%.15s", name);
    char mdir[256], path[300];
    snprintf(mdir, sizeof(mdir), "%s/%s", dir, m.name);
    char appearance[40];
    if(!strcmp(name,"c0000") && !playerAppearanceFile(appearance,sizeof(appearance),A->player_hair,A->player_face))return -1;
    char donor_dir[256]="";  // the other folder a texture may lie in
    if(!strcmp(name,"c0000")) {  // the player's files lie in the map's folder or in the one all maps share
        char map_player[256],file[48];
        snprintf(map_player,sizeof(map_player),"%s",mdir);snprintf(file,sizeof(file),"%s.dsa",appearance);
        if(!playerFileDir(map_player,file,mdir,sizeof(mdir)))return -1;
        // A map's own c0000 (the Parish lever) still wears the shared textures.
        if(!sharedPlayerDir(map_player,donor_dir,sizeof(donor_dir)))donor_dir[0]=0;
    }
    snprintf(path, sizeof(path), "%s/%s.dsa", mdir, !strcmp(name,"c0000")?appearance:m.name);
    auto memory_stage=[&](const char* stage) {
        const auto heap=mallinfo();const auto anim=A->anim.memory();
        logf("NPC memory stage=%s model=%s data=%lu gpu=%lu anim_owned=%lu heap=%lu arena_free=%lu linear_free=%lu vram_free=%lu normal_capacity=%lu normal_arena=%lu",
            stage,name,(unsigned long)m.data.size,(unsigned long)m.gpu.gpu_bytes,(unsigned long)anim.total(),
            (unsigned long)heap.uordblks,(unsigned long)heap.fordblks,(unsigned long)linearSpaceFree(),(unsigned long)vramSpaceFree(),(unsigned long)envGetHeapSize(),(unsigned long)heap.arena);
    };
    memory_stage("before-model");
    // The Phase2 native rejection measured Lua startup at31127856 B with576 B
    // arena free. Keep only the additional context/reaction keys on the existing
    // explicit linear owner. Original keys, geometry and GPU owners are retained.
    // Decode from a temporary linear blob so cloning never duplicates all keys
    // on the already tight normal heap. This happens once per map model load.
    // A residency unit (actor_residency_tables.h) sleeps by releasing per-clip key blocks, so a
    // newly listed model joins this segmented owner too (the Parish knight and boar).
    const bool roster=gameplay::map_encounter::active()!=nullptr;
    // The people of a hand-written map load as its enemies' units do, whatever the rest of that map does.
    const bool visitor=gameplay::map_encounter::visitsModel(name);
    const auto* unit_source=A->fragmented_character_loads || visitor?residencyUnitFor(A->residency,name):nullptr;
    const bool residency_unit=unit_source!=nullptr;
    ResidencyKeyBlocks* key_record=residency_unit?&A->residency.loading:nullptr;
    const size_t extra_linear_keys=residency_unit?unit_source->linear_keys:0;
    A->residency.loading_model=-1;
    const bool context_keys=!strcmp(name,"c0000") || !strcmp(name,"c2500") ||
                            !strcmp(name,"c2540") || !strcmp(name,"c2792") || residency_unit;
    // RC3.1 native NCCH: the restored roster plus live Taurus exhausted the
    // Old3DS normal heap during Lua attachment (only14/33 NPCs admitted).
    // Reuse the existing per-clip mixed owner for Taurus too. Its512 KiB
    // normal budget retains every original key; the remaining keys use linear
    // memory with the same recorded allocator and symmetric map cleanup.
    // The first bridge native load measured only22KiB arena free before
    // lighting/preload. Reuse the existing segmented linear-key owner for the
    // two added models; no mesh/texture/GPU ownership or source key is removed.
    // A boss of a data-driven map loads the same way: Quelaag's 7.8 MB file as one block left Blighttown no heap to boot.
    const bool bridge_keys=roster?!residency_unit && sourceBossModel(A,name):
                           A->fragmented_character_loads && (!strcmp(name,"c3430") || !strcmp(name,"c1201"));
    // Old 3DS console, full Burg roster: Solaire's copy of the keys exhausted the
    // normal heap. 52 of its clips are byte-identical to the Knight's and borrow them;
    // the rest use the linear key owner. No source key or clip changes.
    const bool solaire_keys=A->fragmented_character_loads && !roster && !strcmp(name,"n6001");
    const Model* knight=solaire_keys?loadedModel(A,"c0000"):nullptr;
    // 40 of the 52 clips Solaire shares with the Knight stay in c0000 and 12 moved to the a23 pack
    // (233000..234600). When the a23 pack is in the view he borrows from c0000 and that pack through a
    // view of just the two, held only for this load, and pins a23 for his lifetime (unpinned in
    // freeActors). Otherwise he borrows the c0000 clips and keeps his own copy of the other 12.
    CompositeCharacter solaire_donor;
    const CharacterData* key_donor=knight?&knight->data:personKeyDonor(A,name);
    const bool person=!knight && key_donor;
    // The pin taken by this load: every failure of this load releases it (a pin of an earlier, live
    // Solaire stays with him until freeActors).
    bool pinned_here=false;
    auto releasePin=[&]{if(pinned_here){A->weapon_packs.unpin(23);A->solaire_pack_pin=false;pinned_here=false;}};
    if(knight && A->weapon_packs_active && A->weapon_packs.pack(23)) {
        const CharacterData* a23=A->weapon_packs.pack(23);
        const LoadError donor=solaire_donor.build(knight->data,&a23,1);
        if(donor==LoadError::None){A->weapon_packs.pin(23);A->solaire_pack_pin=pinned_here=true;key_donor=&solaire_donor.view();}
        logf("Solaire key donor: c0000 + a23 pack result=%s view_bytes=%lu pinned=%u",loadErrorString(donor),
             (unsigned long)solaire_donor.memoryBytes(),unsigned(A->solaire_pack_pin));
    } else if(knight)logf("Solaire key donor: c0000 only (a23 pack not in the view); his a23 clips use own keys");
    const size_t normal_key_budget=bridge_keys||solaire_keys?0:512u<<10;
    const bool ambush_keys=bridge_keys || solaire_keys || (A->fragmented_character_loads && !roster && !residency_unit &&
                           (!strcmp(name,"c2550") || !strcmp(name,"c2250") || !strcmp(name,"c5350")));
    // The expanded Crestfallen motion set must use the existing segmented
    // owner too: repeated Firelink visits can fragment normal heap despite
    // sufficient aggregate free bytes. Keep every source clip and mesh.
    const bool neutral_keys=!visitor && (!strcmp(name,"n6270") || !strcmp(name,"n6001"));
    const bool player_keys=!strcmp(name,"c0000");
    // Player keys are identical across maps. Retaining dense constant tracks in
    // Asylum/Firelink wastes both heaps before REMO/streaming starts (2.94 MB in
    // the current 161-clip player). Reuse Burg's lossless representation and the
    // same per-clip allocator; do not keep a second player/animation owner.
    const bool compact_keys=A->fragmented_character_loads || player_keys || visitor;
    // The clips of an object move a few of its bones: the turning bridge of Anor Londo holds 3 MB of keys,
    // and 54 KB of them are not the same constant again.
    const bool object_keys=roster && name[0]=='o';
    // Bridge and object keys stream per clip; a file that path declines for a reason other than memory still
    // loads through the whole-file path below.
    LoadError err=bridge_keys?loadStreamedBridgeCharacter(path,&m.data,compact_keys):
                  object_keys?loadStreamedObject(path,&m.data):LoadError::None;
    if(!(bridge_keys || object_keys) || (err!=LoadError::None && err!=LoadError::OutOfMemory))
        err = context_keys || ambush_keys || neutral_keys?loadFragmentedBurgCharacter(path,&m.data,context_keys,ambush_keys,player_keys,normal_key_budget,key_donor,compact_keys,m.loaded_bytes,extra_linear_keys,key_record):loadCharacter(path, &m.data);
    solaire_donor.reset(); // the borrowed blocks are c0000's and the pinned pack's, not the view's
    if(err!=LoadError::None)releasePin();
    if(err==LoadError::OutOfMemory && A->fragmented_character_loads && name[0]=='c')
        err=loadFragmentedBurgCharacter(path,&m.data,context_keys,ambush_keys,player_keys,normal_key_budget,nullptr,compact_keys,m.loaded_bytes,extra_linear_keys,key_record);
    if (err != LoadError::None) {
        logf("character %s: %s", path, loadErrorString(err));
        return -1;
    }
    m.residency_unit=-1;
    m.key_owner=context_keys && !ambush_keys && !neutral_keys && !bridge_keys && m.data.clip_keys &&
                (person || !m.data.borrowed_clip_keys) ? ModelKeyOwner::Context : ModelKeyOwner::Other;
    if(key_record && m.key_owner==ModelKeyOwner::Context)A->residency.loading_model=A->model_count;
    memory_stage("after-data");
    // The reviewed zero-poise kick reaction is required in this asset version.
    // Missing source receiving motion must not silently become an idle pose.
    // Original c2500 has a00/a01_2050; c2550/c2540 only a00_2050.
    // The shared actorAnimationId resolver selects the available source family.
    const unsigned kick_variants=roster?0:!strcmp(name,"c2500")?2:(!strcmp(name,"c2550")||!strcmp(name,"c2540"))?1:0;
    for(unsigned v=0;v<kick_variants;++v)if(animationIndex(m.data,2050+10000*v)<0){
        logf("character %s: required source kick receiving clip=%lu missing",name,(unsigned long)(2050+10000*v));
        freeCharacter(&m.data);releasePin();return -1;
    }
    const Model* texture_donor=characterTextureDonor(A,name);
    if(texture_donor)snprintf(donor_dir,sizeof(donor_dir),"%s/%s",dir,texture_donor->name);
    if (!r->loadCharacter(m.data, mdir, &m.gpu, texture_donor?&texture_donor->gpu:nullptr, donor_dir)) {
        logf("character %s: out of GPU memory", m.name);
        freeCharacter(&m.data);
        releasePin();  // as a data failure: never held until map unload
        return -1;
    }
    memory_stage("after-gpu");
    uint32_t ready_textures=0;
    if(m.gpu.tex_ok)for(uint32_t i=0;i<m.data.texture_count;++i)ready_textures+=m.gpu.tex_ok[i]!=0;
    logf("character texture residency: model=%s observed=%u declared=%lu ready=%lu missing=%lu gpu_bytes=%lu",
        name,unsigned(m.gpu.tex_ok!=nullptr),(unsigned long)m.data.texture_count,(unsigned long)ready_textures,
        (unsigned long)(m.gpu.tex_ok?m.data.texture_count-ready_textures:0),(unsigned long)m.gpu.gpu_bytes);
    if(texture_donor) {
        uint32_t shared=0,shared_bytes=0;
        for(uint32_t i=0;m.gpu.tex_ok && i<m.data.texture_count;++i)
            if(m.gpu.tex_ok[i]==2){++shared;shared_bytes+=m.data.textures[i].gpu_bytes;}
        logf("character texture shared: model=%s donor=%s shared=%lu bytes=%lu",name,texture_donor->name,
             (unsigned long)shared,(unsigned long)shared_bytes);
    }

    // Every successful upload has an independent GPU vertex/index owner.
    // Compact CPU staging before animation/scene registration can borrow it.
    // Keep source metadata, keys, root motion, TAE and combat volumes intact.
    {
        const auto before=m.data.vdat_size;
        const auto released=releaseCharacterUploadData(&m.data);
        logf("Burg character upload owner model=%s cpu_mesh=%lu released=%lu gpu_mesh=%lu heap=%lu arena_free=%lu",
             name,(unsigned long)before,(unsigned long)released,(unsigned long)m.gpu.gpu_bytes,
             (unsigned long)mallinfo().uordblks,(unsigned long)mallinfo().fordblks);
    }
    m.world_model = A->world.addModel(&m.data, m.name);
    if (m.world_model < 0) {
        logf("character %s: animation model registration failed", m.name);
        r->freeCharacter(&m.gpu);
        freeCharacter(&m.data);
        releasePin();
        return -1;
    }
    memory_stage("after-animation-register");
    if ((m.data.attack_count || m.data.dummy_count) &&
        !trackVolumeBones(A->anim,A->world.animationModel(m.world_model),m.data))
        logf("character %s: could not track all source combat/audio dummy bones",m.name);
    m.treasure_bone=-1;
    for(const auto& source:visuals::treasure_source::kDummies)if(!strcmp(source.model,m.name)) {
        const int model=A->world.animationModel(m.world_model);
        const int bone=A->anim.findBone(model,source.bone);
        if(bone>=0 && A->anim.trackBone(model,bone)){m.treasure_bone=bone;m.treasure_local=vec3(source.local);}
        break;
    }
    *max_bones = m.data.bone_count > *max_bones ? m.data.bone_count : *max_bones;
    return A->model_count++;
}

int loadGargoyleTail(Actors* A,Renderer* r,const char* map_dir) {
    if(A->gargoyle_tail_model>=0)return A->gargoyle_tail_model;
    if(A->gargoyle_model<0)return -1;
    char dir[192];snprintf(dir,sizeof(dir),"%s/chars",map_dir);
    if(A->model_count>=A->model_capacity) {
        logf("Bell Gargoyle tail c5352 refused: model registry full (%d)",A->model_capacity);return -1;
    }
    if(A->world.count()>=A->world.capacity())return -1; // no read without a free instance (the caller logs)
    uint32_t bones=0;
    const uint64_t started=ticks();
    ++A->gargoyle_tail_reads;
    const int mi=loadModel(A,r,dir,"c5352",&bones);
    if(mi<0){logf("Bell Gargoyle tail c5352 load failed (file or memory)");return -1;}
    Model& m=A->models[mi];
    // The skinning scratch was sized at the map load for the largest skeleton then.
    const bool fits=m.data.bone_count<=A->models[A->gargoyle_model].data.bone_count;
    CharTransform t;
    const CharHandle h=fits?A->world.create(m.world_model,t):CharHandle();
    if(!h) {
        logf("Bell Gargoyle tail c5352 rejected: bones=%lu (c5350 %lu) instance=%u",(unsigned long)m.data.bone_count,
             (unsigned long)A->models[A->gargoyle_model].data.bone_count,unsigned(fits));
        A->gargoyle_tail_model=mi;freeGargoyleTail(A,r);return -1;
    }
    A->world.setName(h,"c5352_0000");A->world.setVisible(h,false);
    A->anim.setForcedLod(A->world.animation(h),0);
    A->gargoyle_tail=h;A->gargoyle_tail_model=mi;
    logf("Bell Gargoyle tail c5352 loaded model=%d bones=%lu clips=%lu core=%lu gpu=%lu ms=%.1f heap=%lu linear=%lu",mi,
         (unsigned long)m.data.bone_count,(unsigned long)m.data.anim_count,(unsigned long)m.data.size,(unsigned long)m.gpu.gpu_bytes,
         msSince(started),(unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree());
    return mi;
}

void freeGargoyleTail(Actors* A,Renderer* r) {
    const int mi=A->gargoyle_tail_model;
    if(mi<0 || mi>=A->model_count)return;
    Model& m=A->models[mi];
    A->world.removeModel(m.world_model); // destroys the c5352 instance
    r->freeCharacter(&m.gpu);            // the shared texture stays c5350's (tex_ok 2 is not deleted)
    freeCharacter(&m.data);
    m=Model();m.world_model=-1;m.name[0]=0;
    if(mi==A->model_count-1)--A->model_count; // nothing else loads a model during play
    A->gargoyle_tail=CharHandle();A->gargoyle_tail_model=-1;
    logf("Bell Gargoyle tail c5352 freed heap=%lu linear=%lu",(unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree());
}

void boundResidentModel(const Actors* A,int model,ResidencyUnitState* unit) {
    const Model& m=A->models[model];const CharacterData& c=m.data;const uint32_t tracks=c.info->track_count;
    uint64_t normal=0,linear=0,textures=0;uint32_t largest=0;
    for(uint32_t i=0;i<c.anim_count;++i) {
        const auto& clip=c.anims[i];bool shared=clip.flags&dsf::kAnimExternal;
        for(uint32_t j=0;j<i;++j)shared|=sharesKeys(c.anims[j],clip);
        if(shared)continue;
        const uint32_t bytes=clip.frame_count*tracks*uint32_t(sizeof(dsf::AnimKey));largest=bytes>largest?bytes:largest;
        (contextMotion(clip.id,false)?linear:normal)+=bytes+sizeof(AmbushKeyBlock);
    }
    for(uint32_t t=0;t<c.texture_count;++t)textures+=c.textures[t].gpu_bytes;
    const uint64_t keys=uint64_t(c.key_count)*sizeof(dsf::AnimKey);
    // The map load's own figures when it has them: compact keys as stored, the whole file's core
    // (the retained metadata is smaller) and the uploaded mesh (its CPU copy may be released).
    const bool loaded=m.loaded_bytes[2]>keys;
    unit->key_normal_bytes=loaded?m.loaded_bytes[0]:uint32_t(normal);unit->key_linear_bytes=loaded?m.loaded_bytes[1]:uint32_t(linear);
    unit->scratch_bytes=largest;unit->texture_bytes=uint32_t(textures);
    unit->mesh_bytes=m.gpu.gpu_bytes>textures?uint32_t(m.gpu.gpu_bytes-textures):c.vdat_size;
    unit->core_bytes=uint32_t((loaded?m.loaded_bytes[2]:c.size)-keys); // size counts the file's keys
}

bool reserveResidentModelKeys(Actors* A,int u) {
    auto& R=A->residency;const ResidencyUnitState& unit=R.units[u];const ResidencyKeyBlocks& keys=unit.keys;
    auto& owner=R.key_owner;releaseResidencyReservation(&owner);owner=ResidencyKeyOwner();owner.blocks=&keys;
    // Largest first, so the large blocks take the large holes: the reader's core and scratch blocks, then the keys.
    auto normal=[](uint32_t bytes) {
        auto* block=static_cast<AmbushKeyBlock*>(std::malloc(bytes+sizeof(AmbushKeyBlock)));
        if(block)block->linear=0;
        return block;
    };
    owner.core_bytes=unit.core_bytes;owner.scratch_bytes=unit.scratch_bytes;
    owner.core=normal(unit.core_bytes);owner.scratch=owner.core?normal(unit.scratch_bytes):nullptr;
    const char* failed=!owner.core?"core":!owner.scratch?"scratch":nullptr;uint32_t failed_bytes=!owner.core?unit.core_bytes:unit.scratch_bytes;
        for(int n=0;n<keys.count && !failed;++n) {
        int pick=-1;
        for(int i=0;i<keys.count;++i)if(!owner.reserved[i] && (pick<0 || (keys.block[i]&~ResidencyKeyBlocks::kLinear)>(keys.block[pick]&~ResidencyKeyBlocks::kLinear)))pick=i;
        const bool linear=keys.block[pick]&ResidencyKeyBlocks::kLinear;const uint32_t bytes=keys.block[pick]&~ResidencyKeyBlocks::kLinear;
        auto* block=static_cast<AmbushKeyBlock*>(linear?linearAlloc(bytes):std::malloc(bytes));
        if(!block){failed=linear?"linear-keys":"normal-keys";failed_bytes=bytes;break;}
        block->linear=linear;owner.reserved[pick]=block;
        (linear?owner.linear_bytes:owner.normal_bytes)+=bytes;
    }
    if(failed) {
        const auto heap=mallinfo();
        logf("Burg residency reserve unit=%s result=fail block=%s bytes=%lu taken_normal=%lu taken_linear=%lu heap=%lu arena_free=%lu linear_free=%lu",
            A->models[unit.model].name,failed,(unsigned long)failed_bytes,(unsigned long)owner.normal_bytes,(unsigned long)owner.linear_bytes,
            (unsigned long)heap.uordblks,(unsigned long)heap.fordblks,(unsigned long)linearSpaceFree());
        releaseResidencyReservation(&owner);owner=ResidencyKeyOwner();
        return false;
    }
    return true;
}

uint32_t moveResidentModelKeys(Actors* A,int u,uint64_t room) {
    ResidencyUnitState& unit=A->residency.units[u];ResidencyKeyBlocks& record=unit.keys;
    Model& m=A->models[unit.model];CharacterData& c=m.data;
    if(!unit.resident || m.key_owner!=ModelKeyOwner::Context || !c.clip_keys)return 0;
    uint32_t moved=0;int n=0; // n: the record's block of the clip, one per distinct key range in clip order
    for(uint32_t i=0;i<c.anim_count;++i) {
        const dsf::AnimKey* keys=c.clip_keys[i];
        bool shared=!keys || (c.borrowed_clip_keys && c.borrowed_clip_keys[i]);
        for(uint32_t j=0;j<i && !shared;++j)shared=c.clip_keys[j]==keys;
        if(shared)continue;
        if(n>=record.count)break;
        uint32_t& entry=record.block[n++];const uint32_t bytes=entry&~ResidencyKeyBlocks::kLinear;
        auto* from=reinterpret_cast<AmbushKeyBlock*>(const_cast<dsf::AnimKey*>(keys))-1;
        if(!from->linear || !(entry&ResidencyKeyBlocks::kLinear) || bytes>room)continue;
        auto* to=static_cast<AmbushKeyBlock*>(std::malloc(bytes));
        if(!to)break;
        std::memcpy(to,from,bytes);to->linear=0;
        rebindClipKeys(&c,i,to+1);
        linearFree(from);
        entry=bytes;room-=bytes;moved+=bytes;
    }
    unit.key_normal_bytes+=moved;unit.key_linear_bytes-=moved;
    m.loaded_bytes[0]+=moved;m.loaded_bytes[1]-=moved;
    if(record.extra_linear>unit.key_linear_bytes)record.extra_linear=unit.key_linear_bytes;
    return moved;
}

void releaseResidencyReservation(ResidencyKeyOwner* owner) {
    for(void** block:{&owner->core,&owner->scratch}){std::free(*block);*block=nullptr;}
    if(!owner->blocks)return;
    for(int i=0;i<owner->blocks->count;++i)if(owner->reserved[i]){releaseAmbushKeys(static_cast<AmbushKeyBlock*>(owner->reserved[i])+1);owner->reserved[i]=nullptr;}
}

bool readResident(Actors* A,ResidencyRead::Kind kind,uint32_t byte_budget,bool here) {
    auto& R=A->residency;auto& read=R.read;
    if(R.waking<0 || R.worker.busy())return false;
    const ResidencyUnitState& unit=R.units[R.waking];const Model& m=A->models[unit.model];
    if(m.key_owner!=ModelKeyOwner::Context || !R.key_owner.blocks)return false;
    read=ResidencyRead();read.kind=kind;read.budget=byte_budget;read.before=R.stream.bytesRead();
    if(kind==ResidencyRead::Kind::Texture)snprintf(read.path,sizeof(read.path),"%s/%s/%s.t3x",residencyDir(R,unit),m.name,m.data.textures[R.next_texture].file);
    else snprintf(read.path,sizeof(read.path),"%s/%s/%s.dsa",residencyDir(R,unit),m.name,m.name);
    read.donor=personKeyDonor(A,m.name);waking_blocks=&R.key_owner;
    if(here || !R.worker.run(runResidentRead,&R))runResidentRead(&R);
    return true;
}

LoadError finishResidentRead(Actors* A,bool* done) {
    auto& R=A->residency;auto& read=R.read;
    freeGivenBack();
    const auto kind=read.kind;read.kind=ResidencyRead::Kind::None;*done=read.done;
    if(kind==ResidencyRead::Kind::Open) {
        logf("Burg residency keys stage=begin file=%s result=%s read=%lu scratch=%lu heap=%lu linear_free=%lu",read.path,loadErrorString(read.result),
            (unsigned long)R.stream.bytesRead(),(unsigned long)R.stream.scratchBytes(),(unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree());
    } else if(kind==ResidencyRead::Kind::Keys && (read.result!=LoadError::None || read.done)) {
        if(read.result==LoadError::None) {
            auto& unit=R.units[R.waking];
            unit.key_normal_bytes=uint32_t(R.key_owner.normal_bytes);unit.key_linear_bytes=uint32_t(R.key_owner.linear_bytes);
            unit.scratch_bytes=R.stream.scratchBytes();unit.mesh_bytes=R.fresh.vdat_size;
            unit.core_bytes=uint32_t(R.fresh.size-uint64_t(R.fresh.key_count)*sizeof(dsf::AnimKey)); // size counts the file's keys
        }
        logf("Burg residency keys stage=read result=%s step_read=%lu normal=%lu linear=%lu compact_saved=%lu scratch=%lu heap=%lu linear_free=%lu",
            loadErrorString(read.result),(unsigned long)(R.stream.bytesRead()-read.before),(unsigned long)R.key_owner.normal_bytes,
            (unsigned long)R.key_owner.linear_bytes,(unsigned long)R.stream.compactSaved(),(unsigned long)R.stream.scratchBytes(),
            (unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree());
    }
    return read.result;
}

void freeGivenBack() {
    while(given_back) {
        AmbushKeyBlock* block=given_back;
        std::memcpy(&given_back,block->reserved,sizeof(given_back));linearFree(block);
    }
}

void loadDoors(Actors* A, Renderer* r, DIR* d, const char* dir, const Config& cfg, CollisionWorld* collision,
               const ProgressionState* progression, uint32_t* max_bones) {
    if (!A->doors.init(&A->world, &A->anim, collision, kMaxDoors)) {
        logf("doors: door system init failed");
        return;
    }
    uint32_t bound = 0;
    // The objects of a map run by its event script: the module poses, opens and hides them.
    const uint32_t world_id = world_maps::id(cfg.map);
    const bool scripted = world_id && !world_maps::hasModule(world_id);
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        int mi = loadModel(A, r, dir, e->d_name, max_bones);
        if (mi < 0) continue;
        const Model& m = A->models[mi];
        if (!strcmp(m.name, "o8530")) {
            const int anim_model = A->world.animationModel(m.world_model);
            const int clip = A->anim.findClip(anim_model, 0);
            AnimClipInfo ci{};
            A->asylum_boulder_root_bone = A->anim.findBone(anim_model, "o1330_00");
            if (clip >= 0 && A->anim.clipInfo(anim_model, clip, &ci)) A->asylum_boulder_duration = ci.duration;
            if (A->asylum_boulder_root_bone < 0 || A->asylum_boulder_duration <= 0.0f)
                logf("rolling boulder source binding incomplete: bone=%d clip0 duration=%.3f",
                     A->asylum_boulder_root_bone, A->asylum_boulder_duration);
        }
        if (scripted || (m.data.instance_count && A->scriptObject(m.data.instances[0].name))) {
            uint32_t created = 0;
            for (uint32_t i = 0; i < m.data.instance_count; i++) {
                const dsf::CharInstance& in = m.data.instances[i];
                CharTransform t;
                t.position = vec3(in.pos);
                quatFromYaw(in.yaw, t.rotation);
                const CharHandle ch = A->world.create(m.world_model, t);
                if (!ch) break;
                A->world.setDrawGroups(ch, in.draw_groups);
                A->world.setName(ch, in.name);
                created++;
            }
            logf("script object model %s: %lu of %lu instances, %.1f KiB GPU", m.name, (unsigned long)created,
                 (unsigned long)m.data.instance_count, m.gpu.gpu_bytes / 1024.0f);
            continue;
        }
        uint32_t placed = 0;
        int lift_instance = -1;  // o1460_0000, when this model is the lift
        for (uint32_t i = 0; i < m.data.instance_count; i++) {
            const dsf::CharInstance& in = m.data.instances[i];
            CharTransform t;
            t.position = vec3(in.pos);
            quatFromYaw(in.yaw, t.rotation);
            const bool source_rotation=sourceObjectRotation(world_maps::id(cfg.map),uint32_t(in.entity_id),in.name,t.rotation);
            CharHandle ch = A->world.create(m.world_model, t);
            if (!ch) break;
            A->world.setDrawGroups(ch, in.draw_groups);
            A->world.setName(ch, in.name);
            if(source_rotation)logf("source chest MSB rotation entity=%ld part=%s quaternion=(%.9f %.9f %.9f %.9f) before DoorSystem binding",
                (long)in.entity_id,in.name,t.rotation[0],t.rotation[1],t.rotation[2],t.rotation[3]);
            if (!strcmp(m.name,"o8549")) {
                if (strcmp(in.name,"o8549_0000") || in.entity_id!=-1) {
                    A->world.destroy(ch);logf("REMO-only o8549: source binding rejected");continue;
                }
                A->remo_only_object=ch;A->world.setVisible(ch,false);++placed;
                continue; // no standalone animation, gameplay interaction, AI or collision action
            }
            if (!strcmp(m.name, "o0500")) {
                const AnimHandle ah = A->world.animation(ch);
                const int clip = A->anim.findClip(A->anim.modelOf(ah),10); // MSB o0500_0000.default_animation
                AnimPlayParams p;
                p.loop = AnimLoop::Once; p.speed = 0.0f; p.start_time = 0.0f;
                if (in.entity_id != kStartingTreasureEntity || strcmp(in.name,"o0500_0000") ||
                    clip < 0 || !A->anim.play(ah,clip,p)) {
                    A->world.destroy(ch);
                    logf("starting corpse: source entity/name/animation 10 binding failed");
                    continue;
                }
                A->starting_cell_corpse = ch;
                A->world.setVisible(ch,!progression || !progression->flag(kAsylumCompletionFlag));
                placed++;
                logf("starting corpse: entity 1811600 part o0500_0000 MSB clip 10 at %.3f %.3f %.3f yaw %.3f; visible=%u",
                     in.pos[0],in.pos[1],in.pos[2],in.yaw,unsigned(A->world.visible(ch)));
                continue; // treasure prop, not a door, NPC, combat target or REMO stand-in
            }
            if (!strcmp(m.name, "o8530") && (in.entity_id == 1811215 || in.entity_id == 1811216)) {
                AnimClipInfo ci{};
                const AnimHandle ah = A->world.animation(ch);
                // This object is driven by a gameplay event and its bone transform is also used
                // for the source wall contact check. It must keep sampling even when the camera
                // frustum culls the rolling ball or its parked replacement.
                A->anim.setForcedLod(ah, 0);
                if (!A->anim.clipInfo(A->anim.modelOf(ah), A->anim.findClip(A->anim.modelOf(ah), 0), &ci)) {
                    A->world.destroy(ch);
                    logf("rolling boulder entity %lu: source clip 0 missing", (unsigned long)in.entity_id);
                    continue;
                }
                AnimPlayParams p;
                p.loop = AnimLoop::Once;
                p.speed = 0.0f;
                p.start_time = in.entity_id == 1811216 && progression && progression->flag(11810211)
                                   ? ci.duration : 0.0f;
                if (!A->anim.play(ah, A->anim.findClip(A->anim.modelOf(ah), 0), p)) {
                    A->world.destroy(ch);
                    logf("rolling boulder entity %lu: source clip 0 could not be initialized",
                         (unsigned long)in.entity_id);
                    continue;
                }
                const bool complete = progression && progression->flag(11810211);
                if (in.entity_id == 1811215) A->asylum_boulder_moving = ch;
                else A->asylum_boulder_parked = ch;
                A->world.setVisible(ch, in.entity_id == 1811215 ? !complete : complete);
                placed++;
                logf("rolling boulder instance entity %lu loaded at %.2f %.2f %.2f clip 0 duration %.2f visible=%u",
                     (unsigned long)in.entity_id, in.pos[0], in.pos[1], in.pos[2], ci.duration,
                     unsigned(A->world.visible(ch)));
                continue;
            }
            if (!strcmp(m.name,"o1208")) {
                const auto ah=A->world.animation(ch);const int clip=A->anim.findClip(A->anim.modelOf(ah),0);AnimClipInfo ci;
                const bool completed=progression && progression->flag(11010100);
                AnimPlayParams p;p.loop=AnimLoop::Once;p.speed=0;
                if(in.entity_id!=1011149 || strcmp(in.name,"o1208") || clip<0 || !A->anim.clipInfo(A->anim.modelOf(ah),clip,&ci)) {
                    A->world.destroy(ch);logf("source ladder1011149: object identity/clip0 unavailable");continue;
                }
                p.start_time=completed?ci.duration:0;
                if(!A->anim.play(ah,clip,p)){A->world.destroy(ch);logf("source ladder1011149: rest pose rejected");continue;}
                A->anim.setForcedLod(ah,0);A->source_shortcut_ladder=ch;++placed;
                logf("source ladder1011149: source clip0 duration=%.6f restored_end=%u collision=original-HKX-unchanged",ci.duration,unsigned(completed));
                continue; // event-owned prop, never a generic DoorSystem door
            }
            if (!strcmp(m.name,"o1460")) {
                // The Firelink lift (m10_02, driven by FirelinkModule) or its posed copy in the Parish
                // doorway (m10_01, BurgModule): an event-owned object, never a DoorSystem door.
                if (in.entity_id!=1021000 || strcmp(in.name,"o1460_0000") || A->world.valid(A->lift)) {
                    A->world.destroy(ch);logf("source lift1021000: object identity rejected part=%s entity=%ld",in.name,(long)in.entity_id);continue;
                }
                A->lift=ch;++placed;lift_instance=int(i);
                logf("source lift1021000: o1460_0000 at %.3f %.3f %.3f; event-owned pose (map module)",in.pos[0],in.pos[1],in.pos[2]);
                continue;
            }
            int door = A->doors.add(ch, !strcmp(m.name,"o0110")); // source chest body collision remains enabled
            bound += door >= 0 && A->doors.collisionPart(door) >= 0 ? 1 : 0;
            placed++;
        }
        logf("door model %s: %lu instances, %lu batches, %.1f KiB GPU", m.name, (unsigned long)placed,
             (unsigned long)m.data.batch_count, m.gpu.gpu_bytes / 1024.0f);
        // m10_01's lift copy (actor_residency_tables kUnits) sleeps until the player's placement
        // wakes it near the lift room; m10_02 drives its lift every frame and lists none.
        if (lift_instance >= 0 && placed == 1)
            sleepObjectAtLoad(A, r, A->residency.map, mi, uint32_t(lift_instance), &A->lift, dir);
    }
    uint32_t opened = cfg.doors_open ? A->doors.openAll() : 0;
    logf("doors: %lu (%lu bound to collision parts)%s", (unsigned long)A->doors.count(), (unsigned long)bound,
         opened ? ", all opened (doors=open)" : "");
}

// Lower than kSettleGap is the usual play of a placement; no enemy of the maps falls farther than kSettleReach.
constexpr float kSettleGap=.35f,kSettleReach=8;
void loadActors(Actors* A, Renderer* r, const char* map_dir, const Config& cfg, CollisionWorld* collision,
                const ProgressionState* progression) {
    A->hellkite_model=A->hellkite_tail_model=-1;A->hellkite_ai_attached=false;
    A->hellkite_controller=AsylumDemonController{};A->hellkite_ai=OriginalBoss{};
    char ai_path[256];
    // The generic maps' enemies (no hand-written module): their file, or none.
    const uint32_t world_id=world_maps::id(cfg.map);
    const bool generic_map=world_id && !world_maps::hasModule(world_id);
    snprintf(ai_path,sizeof(ai_path),"%s/encounters.dse",map_dir);
    const LoadError roster_error=(generic_map || A->people) && cfg.chars && cfg.original_ai ? map_encounter::load(ai_path,world_id) : LoadError::FileNotFound;
    const auto* roster=map_encounter::active();
    const auto* people=roster?nullptr:map_encounter::loaded(); // of a hand-written map
    A->people=people!=nullptr;
    int roster_placed=0,people_placed=0,people_models=0;
    // A person's model is needed: the map's script lets one who wears it in.
    const auto personComes=[&](const char* model) {
        for(uint32_t i=0;people && i<people->count;++i)
            if(!strcmp(people->npcs[i].model,model) && !A->personAway(people->npcs[i].entity))return true;
        return false;
    };
    if(people) {
        for(uint32_t i=0;i<people->count;++i)people_placed+=!A->personAway(people->npcs[i].entity);
        people_models=people_placed;
        logf("map people: %s listed=%lu here=%d",cfg.map,(unsigned long)people->count,people_placed);
        A->enemy_ai.reserve(std::min(kResidentEnemyAi+people_placed,kMaxEnemyAi));
    } else if(!generic_map && roster_error!=LoadError::FileNotFound)logf("map people: none (%s)",loadErrorString(roster_error));
    if(roster) {
        for(uint32_t i=0;i<roster->count;++i)
            roster_placed+=map_encounter::placed(roster->rows[i].flags) && !(roster->rows[i].flags&dsf::kEncounterBoss);
        createSourceBosses(A,progression);
        logf("map encounters: %s enemies=%lu placed=%d attacks=%lu bullets=%lu lots=%lu",cfg.map,(unsigned long)roster->count,
             roster_placed,(unsigned long)roster->attack_count,(unsigned long)roster->shot_count,(unsigned long)roster->lot_count);
        A->enemy_ai.reserve(std::min(roster_placed,kMaxEnemyAi));
        if(roster_placed>A->enemy_ai.size())logf("map encounters: %d enemies above the %d controllers; the last loaded stay out",roster_placed-A->enemy_ai.size(),A->enemy_ai.size());
    } else if(generic_map)logf("map encounters: none (%s)",loadErrorString(roster_error));
    snprintf(ai_path,sizeof(ai_path),"%s/ai/original.dai",cfg.data_root);
    if(cfg.original_ai) {
        // Taurus and the two Bell Gargoyles share this source VM, attached after the ordinary NPCs.
        const uint32_t capacity=world_maps::is(cfg.map,world_maps::Burg)?uint32_t(kResidentEnemyAi+4):
            roster?uint32_t(std::clamp(roster_placed,1,A->enemy_ai.size())+sourceBossMinds(A)):24u;
        if(A->original_ai.load(ai_path,capacity+uint32_t(people_placed))) {
            logf("original AI: bounded actor capacity=%lu",(unsigned long)capacity+people_placed);
            logf("original AI: %lu source records loaded; original Lua 5.0 bytecode",(unsigned long)A->original_ai.records());
            snprintf(ai_path,sizeof(ai_path),"%s/ai/original.aip",cfg.data_root);
            if(A->original_ai.loadData(ai_path,world_maps::sceneName(world_id))) {
                const auto* data=A->original_ai.data();
                logf("original AI: source profiles map=%s actors=%lu regions=%lu",cfg.map,
                     (unsigned long)data->bindingCount(),(unsigned long)data->regionCount());
            } else logf("original AI: source profiles unavailable: %s",A->original_ai.error());
        }
        else logf("original AI: %s; retaining accepted source-table controllers",A->original_ai.error());
    }
    const bool burg=world_maps::is(cfg.map,world_maps::Burg);
    A->fragmented_character_loads=burg || roster;
    A->residency.reset();A->residency.map=uint16_t(world_maps::id(cfg.map));A->residency.whole_map=cfg.full_roster && !roster;
    A->ai_backread_m=cfg.ai_backread_m;
    const bool firelink=world_maps::is(cfg.map,world_maps::Firelink);
    const bool asylum=world_maps::is(cfg.map,world_maps::Asylum);
    const bool asylum_revisit=asylum && progression && firstAsylumJourneyCompleted(*progression);
    const bool oscar_revisit=asylum && progression && oscarVisitState(*progression)==OscarVisitState::Hollow;
    A->oscar_bindings_ready=!oscar_revisit;
    A->asylum_return_bindings_ready=true;
    const bool source_encounters=burg || firelink || roster;
    bool roster_ready=true; // a generic map has no module to refuse: its log says what is missing
    bool& bindings_ready=roster ? roster_ready : burg ? A->burg_bindings_ready : firelink ? A->firelink_bindings_ready : A->asylum_return_bindings_ready;
    char dir[192], obj_dir[192];
    snprintf(dir, sizeof(dir), "%s/chars", map_dir);
    snprintf(obj_dir, sizeof(obj_dir), "%s/objs", map_dir);
    DIR* d = cfg.chars ? opendir(dir) : nullptr;
    DIR* od = opendir(obj_dir);
    if (!d && !od) {
        logf("characters: none (%s missing)", cfg.chars ? dir : "chars=0");
        return;
    }
    AnimSystemConfig acfg;
    // A hand-written map keeps the tables its memory was measured with.
    A->model_capacity = generic_map ? kMaxModels : std::min(kModuleModels+people_models,kMaxModels);
    acfg.max_instances = generic_map ? kMaxWorldInstances : kModuleInstances+uint32_t(people_placed);
    acfg.max_models = uint32_t(A->model_capacity);
    if (!A->anim.init(acfg) || !A->world.init(&A->anim, acfg.max_instances, acfg.max_models)) {
        logf("characters: animation/character world init failed");
        if (d) closedir(d);
        if (od) closedir(od);
        return;
    }
    uint32_t max_bones = 0;
    if(cfg.dev_burg_no_npcs && world_maps::is(cfg.map,world_maps::Burg))
        logf("Burg development: NPC spawning disabled; source placements retained in scene metadata; Knight enabled");
    // The player, the bosses and what the module adds come on top of the roster.
    A->combat.init(std::min<uint32_t>(CombatWorld::kMaxCombatants, std::max(128, roster_placed + 32)), ProjectilePool::kHitBatchCapacity);
    if (od) {  // first: doors are part of the map (left out of its static geometry), not optional actors
        loadDoors(A, r, od, obj_dir, cfg, collision, progression, &max_bones);
        closedir(od);
    }
    // Solaire borrows the Knight's identical keys, so in Burg the Knight loads first
    // whatever order the card's directory lists them in.
    // The people of a hand-written map wait for the player too: they borrow his clips.
    bool solaire_deferred=false,directory_done=false,people_turn=false;
    // A map without its own chars/c0000 plays the shared player: first, as if the folder were listed.
    char map_player[224];
    struct stat player_folder;
    // The humans of a generic map play clips of the player's file, so there it comes first in any case.
    bool shared_player=d && snprintf(map_player,sizeof(map_player),"%s/c0000",dir)<int(sizeof(map_player)) &&
        (generic_map || stat(map_player,&player_folder)!=0) && playerFileExists(map_player,"c0000.dsa");
    while (d) {
        const bool player_entry=shared_player;
        shared_player=false;
        dirent* entry=player_entry || directory_done?nullptr:readdir(d);
        if(!entry && !player_entry && !directory_done && people && !people_turn) {
            people_turn=true;closedir(d);d=opendir(dir);     // libctru has no rewinddir for the SD card
            continue;
        }
        if(!player_entry)directory_done=!entry;
        if(!entry && !player_entry && !solaire_deferred)break;
        const char* name=player_entry?"c0000":entry?entry->d_name:"n6001";
        if(player_entry)logf("player: %s",map_player);
        else if(generic_map && entry && !strcmp(name,"c0000") && loadedModel(A,"c0000"))continue;
        else if(!entry)solaire_deferred=false;
        else if(burg && !strcmp(name,"n6001") && !loadedModel(A,"c0000")){solaire_deferred=true;continue;}
        if (name[0] == '.') continue;
        const bool person_model=people && entry && !player_entry && map_encounter::visitsModel(name);
        if(people && entry && !player_entry && (person_model!=people_turn || (person_model && !personComes(name))))continue;
        if(A->model_count>=A->model_capacity){logf("character registry capacity: model=%s capacity=%d; source activation must reject missing required actors",name,A->model_capacity);continue;}
        if(!strcmp(name,"n6024") && !oscar_revisit && !roster)continue;
        // A generic map loads the player and its roster's models only.
        if(generic_map && strcmp(name,cfg.player) && strcmp(name,"c0000") && !map_encounter::usesModel(name) && !sourceBossModel(A,name))continue;
        if(world_maps::is(cfg.map,world_maps::Asylum) && !strcmp(name,"c2232") && progression && progression->flag(16)) {
            // Source11810001 permanently defeats this actor. It was previously
            // loaded, skinned and then hidden, even on a completed return visit.
            // Do not retain its large animation allocation beside hostile Oscar.
            logf("Asylum Demon resource omitted: persistent source defeat flag16; no live actor");continue;
        }
        if(burg && !strcmp(name,"c2250") && progression && progression->flag(taurus_source::kDefeated))continue;
        // EMEVD 11010001 leaves both Gargoyles and the statue disabled once flag 3 is set.
        if(burg && !strcmp(name,"c5350") && progression && progression->flag(bell_gargoyle_source::kDefeated))continue;
        if(burg && !strcmp(name,"n6001") && progression && progression->flag(1005))continue;
        if(burg && (!strcmp(name,"c3430") || !strcmp(name,"c3431")) && progression && progression->flag(hellkite_source::kDead))continue;
        // The severed tail loads at the roof wake under the roof claim (loadGargoyleTail), never with the map.
        if(burg && !strcmp(name,"c5352"))continue;
        if(burg && !strcmp(name,"c2792") && (cfg.dev_burg_no_npcs || cfg.dev_burg_encounter))continue;
        if(burg && !strcmp(name,"c2792") && progression && progression->enemyDefeated(optional_encounter::kBlackKnight))continue;
        // A Parish special's model is needed while one of its one-time placements lives.
        bool parish_model=false,parish_alive=false;
        for(const auto& n:parish_special::kNpcs)if(!strcmp(n.model,name)) {
            parish_model=true;parish_alive|=!progression || !progression->enemyDefeated(n.key);
        }
        if(burg && parish_model && !parish_alive)continue;
        if(asylum && !strcmp(name,"c2792")) {
            bool needed=false;
            if(asylum_revisit)for(const auto& n:asylum_return_source::kNpcs)
                needed|=!progression->enemyDefeated(n.key);
            if(!needed)continue; // Source inactive first visit or both permanent deaths.
        }
        const bool speaker=(burg && map_speakers::byModel(world_maps::Burg,name)) || person_model;
        if(speaker && (cfg.dev_burg_no_npcs || cfg.dev_burg_encounter))continue;
        if(burg && !speaker && strcmp(name,cfg.player) && strcmp(name,"c2250") && strcmp(name,"c5350") && strcmp(name,"c2792") && strcmp(name,"n6001") && strcmp(name,"c3430") && strcmp(name,"c3431")) {
            const unsigned bit=!strcmp(name,"c2540")?1u:!strcmp(name,"c2500")?2u:0u;
            if(!strcmp(name,"c2550") || !strcmp(name,"c1201") || parish_model) {if(cfg.dev_burg_no_npcs || cfg.dev_burg_encounter)continue;}
            else if(cfg.dev_burg_no_npcs || !(unsigned(cfg.dev_burg_npc_models)&bit))continue;
        }
        int model_index = loadModel(A, r, dir, name, &max_bones);
        if (model_index < 0) continue;
        Model& m = A->models[model_index];
        // The equipped classes' packs load with the player, before the first gameplay frame and
        // before Solaire, who borrows a23 keys.
        if(!strcmp(name,"c0000") && !strcmp(cfg.player,"c0000"))loadPlayerWeaponPacks(A,r,dir,m.data,progression);
        if(burg && !strcmp(name,"c3431")) {A->hellkite_tail_model=model_index;continue;}
        if(burg && !strcmp(name,"c3430")) {
            A->hellkite_model=model_index;
            logf("Hellkite source model reserved for BurgModule: bones=%lu clips=%lu instances=%lu",(unsigned long)m.data.bone_count,(unsigned long)m.data.anim_count,(unsigned long)m.data.instance_count);
            continue;
        }
        spawnSourceBosses(A,model_index);
        if(burg && !strcmp(m.name,"c2250")) {
            for(uint32_t i=0;i<m.data.instance_count;++i) {
                const auto& in=m.data.instances[i];if(in.entity_id!=int(taurus_source::kEntity))continue;
                A->taurus_model=model_index;
                if(!A->taurus_boss.spawn(&A->world,&A->anim,&A->combat,model_index,vec3(in.pos),in.yaw)) {
                    logf("Taurus source BossActor spawn failed; no generic fallback");break;
                }
                A->world.setName(A->taurus_boss.handle(),"Taurus Demon");
                A->taurus_boss.setAttacksEnabled(false);A->taurus_boss.setHittable(false);
                A->taurus_boss.playClip(9001,true,0);
                logf("Taurus source loaded entity=1010700 model=c2250 hp=%lu radius=%.3f height=%.3f clips=%lu",
                    (unsigned long)m.data.combat->hp,m.data.combat->body_radius,m.data.combat->body_height,(unsigned long)m.data.anim_count);
            }
            sleepUnitAtLoad(A,r,A->residency.map,model_index,dir);
            continue; // exclusively BossActor; never enters Hollow controllers/attack slots
        }
        if(burg && !strcmp(m.name,"c5350")) {
            A->gargoyle_model=model_index;
            for(uint32_t i=0;i<m.data.instance_count;++i) {
                const auto& in=m.data.instances[i];
                const uint32_t entity=uint32_t(in.entity_id);
                BossActor* boss=entity==bell_gargoyle_source::kFirst?&A->gargoyles[0].boss:
                    entity==bell_gargoyle_source::kSecond?&A->gargoyles[1].boss:
                    entity==bell_gargoyle_source::kStatue?&A->gargoyle_statue:nullptr;
                if(!boss)continue;
                if(!boss->spawn(&A->world,&A->anim,&A->combat,model_index,vec3(in.pos),in.yaw)) {
                    logf("Bell Gargoyle source BossActor spawn failed entity=%lu; no generic fallback",(unsigned long)entity);continue;
                }
                A->world.setName(boss->handle(),entity==bell_gargoyle_source::kStatue?"Gargoyle statue":"Bell Gargoyle");
                boss->setAttacksEnabled(false);boss->setHittable(false);
                boss->playClip(bell_gargoyle_source::kStandbyClip,true,0);
                logf("Bell Gargoyle source loaded entity=%lu model=c5350 hp=%lu radius=%.3f height=%.3f clips=%lu linear=%lu heap=%lu",
                    (unsigned long)entity,(unsigned long)m.data.combat->hp,m.data.combat->body_radius,m.data.combat->body_height,
                    (unsigned long)m.data.anim_count,(unsigned long)linearSpaceFree(),(unsigned long)mallinfo().uordblks);
            }
            sleepUnitAtLoad(A,r,A->residency.map,model_index,dir);
            continue; // exclusively BossActor, like Taurus
        }
        if (!strcmp(m.name, "c2232")) {
            // The Asylum Demon is exclusively driven by BossActor. Keep the converted MSB placement
            // and do not create a Hollow-sized Actor, generic combatant, or legacy NPC attack slot.
            for (uint32_t i = 0; i < m.data.instance_count; ++i) {
                const dsf::CharInstance& in = m.data.instances[i];
                if (in.entity_id != 1810800) continue;
                A->asylum_boss_model = model_index;
                A->asylum_boss_home = vec3(in.pos);
                A->asylum_boss_home_yaw = in.yaw;
                // Exact MSB positions of regions 1812305 and 1812300, converted by the same
                // MSB-to-runtime convention as the rest of the game.
                A->asylum_boss_standby = msbPointToRuntime(3.59f, 226.15f, -36.62f);
                A->asylum_boss_spawned = A->asylum_boss.spawn(&A->world, &A->anim, &A->combat, model_index,
                                                              A->asylum_boss_home, A->asylum_boss_home_yaw);
                if (A->asylum_boss_spawned) {
                    A->world.setName(A->asylum_boss.handle(), "Asylum Demon");
                    A->world.setVisible(A->asylum_boss.handle(), false);
                    A->asylum_boss.setAttacksEnabled(false);
                    A->asylum_boss.setHittable(false);
                    // source data of c2232.dsa (CMB1 NpcParam hp, converted clips), not the controller's state
                    const CharacterData* bd = A->asylum_boss.data();
                    logf("boss c2232 entity 1810800 reserved for BossActor at %.2f %.2f %.2f; source asset: NpcParam "
                         "HP %lu (CMB1), %lu clips",
                         A->asylum_boss_home.x, A->asylum_boss_home.y, A->asylum_boss_home.z,
                         bd->combat ? (unsigned long)bd->combat->hp : 0ul, (unsigned long)bd->anim_count);
                } else {
                    logf("boss c2232 entity 1810800: BossActor spawn failed; generic NPC fallback is disabled");
                }
            }
            if (A->asylum_boss_model < 0) logf("boss c2232 loaded but MSB entity 1810800 is missing");
            logf("character %s reserved; %lu instances excluded from generic Actor initialization", m.name,
                 (unsigned long)m.data.instance_count);
            continue;
        }
        // Player avatar: the configured model (default c0000 dressed by the converter), else c2500.
        const bool configured = !strcmp(m.name, cfg.player);
        if ((configured || (!strcmp(m.name, "c2500") && A->player_model < 0)) &&
            (A->player_model < 0 || strcmp(A->models[A->player_model].name, cfg.player) != 0)) {
            free(A->player_skin);free(A->player_left_skin);
            A->player_skin = static_cast<Mat34*>(malloc(sizeof(Mat34) * m.data.bone_count));
            A->player_left_skin = static_cast<Mat34*>(malloc(sizeof(Mat34) * m.data.bone_count));
            A->player_model = A->player_skin ? model_index : -1;
            A->left_hand_bone = A->right_hand_bone = -1;
            if (A->player_left_skin && !leftHandFrame(m.data, &A->left_hand_frame, &A->left_hand_bone, &A->right_hand_bone))
                A->left_hand_bone = A->right_hand_bone = -1;
        }
        for (uint32_t i = 0; i < m.data.instance_count && A->actor_count < kMaxActors; i++) {
            if (cfg.char_limit > 0 && A->actor_count >= cfg.char_limit) break;
            const dsf::CharInstance& in = m.data.instances[i];
            const auto* optional=burg ? black_knights::byPart(world_maps::Burg,in.name) :
                asylum_revisit ? black_knights::byPart(world_maps::Asylum,in.name) : nullptr;
            if(asylum && !strcmp(m.name,"c2792") && !optional) {
                logf("Asylum return NPC binding rejected: unknown part=%s entity=%ld",in.name,long(in.entity_id));
                bindings_ready=false;continue;
            }
            if(optional && progression && progression->enemyDefeated(optional->key))continue;
            const auto* parish=burg ? parish_special::byPart(in.name) : nullptr;
            if(parish && progression && progression->enemyDefeated(parish->key))continue; // one-time death
            const auto* roster_source=map_encounter::byPart(in.name);
            if(roster_source && people && A->personAway(in.entity_id))continue;
            if(roster && !roster_source && strcmp(m.name,cfg.player))continue;
            if(roster_source && !map_encounter::placed(map_encounter::flags(roster_source->key)))continue;
            if(roster_source && map_encounter::boss(roster_source->key))continue; // spawnSourceBosses
            const auto* burg_source=roster_source ? roster_source : optional ? optional : parish ? parish : burg ? (burg_encounter::byPart(in.name)?burg_encounter::byPart(in.name):burg_ambush_source::byPart(in.name)) : firelink ? firelink_encounter::byPart(in.name) :
                oscar_revisit && in.entity_id==6024 && !strcmp(m.name,"n6024") ? sourceHumanoidEncounter(6024) : nullptr;
            if(firelink && !roster_source && in.entity_id==6270 && !strcmp(m.name,"n6270"))burg_source=sourceHumanoidEncounter(6270);
            if(burg && in.entity_id==6001 && !strcmp(m.name,"n6001"))burg_source=sourceHumanoidEncounter(6001);
            if(burg && !speaker && (!burg_source || (!optional && !parish && !sourceHumanoid(burg_source->key) && !burg_ambush_source::byKey(burg_source->key) && !burgNpcSelected(*burg_source,unsigned(cfg.dev_burg_npc_models),cfg.dev_burg_encounter))))continue;
            if(burg && (optional || parish) && (cfg.dev_burg_no_npcs || cfg.dev_burg_encounter))continue;
            if(burg_source && !burgInstanceMatches(*burg_source,m.name,in.entity_id,in.reserved)) {
                logf("Burg NPC source binding rejected part=%s entity=%ld mask=%lu",in.name,(long)in.entity_id,(unsigned long)in.reserved);
                bindings_ready=false;continue;
            }
            Actor& a = A->actors[A->actor_count];
            a = Actor();   // the last map had another enemy in this place
            CharTransform t;
            t.position = vec3(in.pos);
            quatFromYaw(in.yaw, t.rotation);
            // Some places in the game's files lie metres above the floor: its gravity puts them down before anyone comes.
            if(RayHit floor;collision && roster_source && (map_encounter::flags(roster_source->key)&dsf::kEncounterSettles) &&
               collision->raycastDown(t.position+Vec3(0,.5f,0),.5f+kSettleReach,&floor) && t.position.y-floor.point.y>kSettleGap)
                t.position.y=floor.point.y;
            a.ch = A->world.create(m.world_model, t);
            if (!a.ch) break;
            // The Burrowers (NpcParam 339000-339003) lie under it, the upper part of the body out of the ground.
            if(const auto* npc=roster_source?sourceNpcVariant(roster_source->key):nullptr;collision && npc && npc->npc/1000==339)
                if(RayHit above;!collision->raycastDown(t.position+Vec3(0,.5f,0),1.5f,&above) &&
                   collision->raycastDown(t.position+Vec3(0,burg_source->height,0),burg_source->height,&above) && above.normal.y>.6f) {
                    a.sunk=above.point.y-t.position.y;
                    logf("place under the floor: %s entity=%ld %.2f m",in.name,(long)in.entity_id,a.sunk);
                }
            A->world.setDrawGroups(a.ch, in.draw_groups);
            A->world.setDisplayMask(a.ch, in.reserved);
            A->world.setName(a.ch, in.name);
            a.model = model_index;
            a.instance = int(i);
            a.entity_id = in.entity_id;
            a.progression_key = burg_source ? burg_source->key : uint32_t(in.entity_id);
            a.nature = gameplay::weapon_versus::natureOf(a.progression_key);
            a.demo_cycle = !cfg.game;
            a.clip = a.demo_cycle ? (m.data.anim_count ? int(i % m.data.anim_count) : -1) :
                animationIndex(m.data, actorIdleAnimationId(a,m.data,true));
            a.until = 1e9f;
            a.helper = roster_source && (map_encounter::flags(roster_source->key)&dsf::kEncounterHelper);
            a.combat = A->combat.initialized() ? A->combat.add(CombatantDesc{burg_source?burg_source->radius:.35f, burg_source?burg_source->height:1.7f, uint8_t(a.helper?0:1)}, t.position) : -1;
            a.health = A->rules.npc_health;
            a.max_health = a.health;a.health_feedback.reset();
            a.home = t.position;
            a.home_yaw = in.yaw;
            a.blade = npcBlade(m.data, in.reserved);
            a.react = 0;
            a.dead = false;
            a.visit_enabled = true;
            a.held = roster_source && (map_encounter::flags(roster_source->key)&dsf::kEncounterHeld);
            a.friendly = a.interaction_only = roster_source && (map_encounter::flags(roster_source->key)&dsf::kEncounterFriendly);
            a.event_controlled = a.held;
            if(a.held)A->combat.setEnabled(a.combat,false);
            a.engaged = a.friendly;
            if (a.clip >= 0) {
                AnimPlayParams p;
                p.loop = AnimLoop::Loop;
                p.start_time = a.demo_cycle ? 0.37f * float(i) : 0.0f;
                A->anim.play(A->world.animation(a.ch), a.clip, p);
                a.until = std::fmax(2.0f * m.data.anims[a.clip].duration, 3.0f) - p.start_time;
            }
            A->actor_count++;
            if(source_encounters)logBurgActorMemory(*A,"instance-created");
        }
        logf("character %s: %lu bones, %lu batches, %lu animations, %lu events, %lu instances, %.1f KiB GPU", m.name,
             (unsigned long)m.data.bone_count, (unsigned long)m.data.batch_count, (unsigned long)m.data.anim_count,
             (unsigned long)m.data.event_count, (unsigned long)m.data.instance_count, m.gpu.gpu_bytes / 1024.0f);
        if(firelink)logBurgActorMemory(*A,"model-loaded");
        if(burg)logf("Burg resource stage=model name=%s data=%lu gpu=%lu bones=%lu clips=%lu actors=%d heap=%lu linear_free=%lu vram_free=%lu lua=%lu",
            m.name,(unsigned long)m.data.size,(unsigned long)m.gpu.gpu_bytes,(unsigned long)m.data.bone_count,
            (unsigned long)m.data.anim_count,A->actor_count,(unsigned long)mallinfo().uordblks,
            (unsigned long)linearSpaceFree(),(unsigned long)vramSpaceFree(),(unsigned long)A->original_ai.memoryBytes());
        // A listed unit sleeps until the player's placement wakes what is near (one model's keys
        // at a time, never every unit's together). Its actors keep slots, state and AI binding.
        // A boss of the roster is a member too: it stays in the world while its model is away (sleepSourceBoss).
        sleepUnitAtLoad(A,r,A->residency.map,model_index,dir);
    }
    if (d) closedir(d);
    A->scratch_model = static_cast<Mat34*>(malloc(sizeof(Mat34) * (max_bones ? max_bones : 1)));
    logf("characters: %d models, %d animated instances", A->model_count, A->actor_count);
    // The example NPC rule: actors whose model has the attack clips (with blade windows) and who hold a
    // weapon; the clips' lengths come from the first such model.
    NpcAttackSettings ns;
    int attackers = 0;
    for (int i = 0; i < A->actor_count; i++) {
        Actor& a = A->actors[i];
        const CharacterData& cd = A->models[a.model].data;
        const auto* profile = asylum_source::firstVisitHollow(a.entity_id);
        const bool unarmed = profile && profile->npc == 250020;
        a.ranged = profile && profile->npc == 250021;
        const uint32_t bow_clips[3]={23000,23001,23000};
        const uint32_t* source_clips = a.ranged ? bow_clips : unarmed ? kNpcUnarmedAttackClips : kNpcSwordAttackClips;
        if(a.ranged)a.blade=-1; // a bow mesh is never a melee blade
        const auto* variant=sourceNpcVariant(a.progression_key);
        if(variant && (variant->goal==255002 || variant->goal==255006)){a.ranged=true;a.blade=-1;}
        const bool passive=variant && variant->goal==250004;
        const bool sword=variant && variant->goal==250000;
        const bool torch=variant && variant->goal==250001;
        const bool heavy=variant && variant->goal==255001;
        const auto* burg_source=sourceEncounter(a.progression_key);
        const bool dual_variant=crossbow_variant_source::supports(A->original_ai.data()?
            A->original_ai.data()->bindingByPart(cd.instances[a.instance].name):nullptr);
        const bool source_melee=sword || torch || heavy || burg_source;
        // One enemy missing its data is withdrawn alone on a roster map too.
        const bool parish=!map_encounter::byKey(a.progression_key) && parish_special::byKey(a.progression_key)!=nullptr;
        // A human strikes with what it holds; a clip its model lacks is no choice of its own AI script.
        const auto* person=people::byKey(a.progression_key);
        if(person) {
            a.attack_count=0;
            for(unsigned k=0;k<person->motion_count;++k) {
                const uint32_t id=person->motions[k].clip;float from,to;
                const int clip=animationIndex(cd,id);
                bool listed=false;
                for(int j=0;j<a.attack_count;++j)listed|=a.attack_clips[j]==id;
                if(listed || clip<0 || !attackWindow(cd,clip,&from,&to) || !hasMappedAttackWindow(cd,clip))continue;
                a.attack_seconds[a.attack_count]=cd.anims[clip].duration;a.attack_clips[a.attack_count++]=id;
            }
        }
        const bool rostered=map_encounter::byKey(a.progression_key)!=nullptr;
        const bool harmless=rostered && burg_source && !(person?a.attack_count:burg_source->count); // no attack clip of its goal's family
        if(!person)a.attack_count=dual_variant?10:burg_source ? burg_source->count : sword ? 9 : torch ? 7 : heavy ? 7 : 3;
        bool ok = !passive && !harmless && (a.blade >= 0 || unarmed || a.ranged || source_melee) && a.combat >= 0;
        for (int k = 0; k < a.attack_count && ok && !person; k++) {
            const uint32_t logical=heavy && k==6 ? 3009u : 3000u+uint32_t(k);
            a.attack_clips[k] = dual_variant ? (k<4?23000u+uint32_t(k):13000u+uint32_t(k-4)) :
                burg_source ? burg_source->clips[k] : source_melee ? actorAnimationId(a,cd,logical) : source_clips[k];
            const int ai = animationIndex(cd, a.attack_clips[k]);
            float w0, w1;
            int dummy=-1;
            NpcProjectileEvent projectile;
            // Every Parish attack needs its real hit window, except the boar's source threat 3003
            // (GOAL_COMMON_NonspinningAttack): its clip carries no hit event, only the two effects.
            ok = ai >= 0 && (npcProjectileWindow(cd,ai,&projectile) || (a.ranged && !(dual_variant&&k>=4) ? arrowWindow(cd,ai,&w0,&dummy) :
                attackWindow(cd, ai, &w0, &w1) && (!(unarmed || source_melee) || hasMappedAttackWindow(cd, ai))) ||
                parishNoncontactAttack(a.progression_key,cd,ai) || rostered); // the converter lists those that strike nobody too
            if (ok) a.attack_seconds[k] = cd.anims[ai].duration;
        }
        bool motion=true; // a passive source NPC (goal 250004, the Parish altar hollows) never attacks
        if(rostered)motion=animationIndex(cd,actorAnimationId(a,cd,0))>=0;
        else if(burg_source && !sourceHumanoid(a.progression_key))for(uint32_t id:{0u,200u,2000u,2004u,2200u})
            motion=motion && (animationIndex(cd,actorAnimationId(a,cd,id))>=0 ||
                              (a.progression_key==gameplay::parish_gate::kBoar && id==kTargetLightFlinch)); // the boar alone has none; actor_combat skips it
        ok=ok && motion;
        a.can_attack = ok;
        if(burg_source && !ok && !((passive || harmless) && motion)) {
            if(parish || rostered) {
                // Not in the base Burg roster: withdrawn alone, so its unit never wakes.
                a.visit_enabled=false;A->world.setVisible(a.ch,false);A->combat.setEnabled(a.combat,false);
                logf("Burg residency required actor unavailable part=%s key=%lu: missing source TAE/attack binding (map data); withdrawn",
                     burg_source->part,(unsigned long)a.progression_key);
            } else {bindings_ready=false;logf("Burg NPC rejected part=%s: missing source TAE/attack binding",burg_source->part);}
        }
        if (!ok) continue;
        attackers++;
        if (ns.attack_count<a.attack_count) {
            ns.attack_count = a.attack_count;
            for (int k = 0; k < a.attack_count; k++) ns.attack_seconds[k] = a.attack_seconds[k];
        }
    }
    static const int32_t eligible_hollows[12] = {1810101, 1810102, 1810103, 1810104, 1810106, 1810107,
                                                  1810108, 1810110, 1810111, 1810112, 1810201, 1810202};
    int32_t burg_keys[kMaxEnemyAi]{};int burg_count=0;
    const int ai_capacity=A->enemy_ai.size();
    if(burg && !cfg.dev_burg_no_npcs)for(const auto& n:burg_encounter::kNpcs)
        if(burgNpcSelected(n,unsigned(cfg.dev_burg_npc_models),cfg.dev_burg_encounter) && burg_count<ai_capacity)burg_keys[burg_count++]=int32_t(n.key);
    if(burg && !cfg.dev_burg_no_npcs && !cfg.dev_burg_encounter)for(const auto& n:burg_ambush_source::kNpcs)
        if(burg_count<ai_capacity)burg_keys[burg_count++]=int32_t(n.key);
    if(burg && !cfg.dev_burg_no_npcs && !cfg.dev_burg_encounter)for(const auto& n:optional_encounter::kNpcs)
        if((!progression || !progression->enemyDefeated(n.key)) && burg_count<ai_capacity)burg_keys[burg_count++]=int32_t(n.key);
    if(burg && !cfg.dev_burg_no_npcs && !cfg.dev_burg_encounter)for(const auto& n:parish_special::kNpcs)
        if((!progression || !progression->enemyDefeated(n.key)) && burg_count<ai_capacity)burg_keys[burg_count++]=int32_t(n.key);
    if(firelink)for(const auto& n:firelink_encounter::kNpcs)
        if(burg_count<ai_capacity)burg_keys[burg_count++]=int32_t(n.key);
    if(firelink && !people && burg_count<ai_capacity)burg_keys[burg_count++]=6270;
    const int before_people=burg_count;
    if(roster || people)for(int i=0;i<A->actor_count && burg_count<ai_capacity;++i)
        if(map_encounter::byKey(A->actors[i].progression_key))burg_keys[burg_count++]=int32_t(A->actors[i].progression_key);
    const int people_listed=people?burg_count-before_people:0;
    if(burg && (!progression || !progression->flag(1005)) && burg_count<ai_capacity)burg_keys[burg_count++]=6001;
    const int ordinary_ai_requested = source_encounters ? burg_count : cfg.enemy_ai_all > 0 ? (cfg.enemy_ai_all > 12 ? 12 : cfg.enemy_ai_all) : cfg.enemy_ai_count;
    uint32_t return_keys[2]{};int return_count=0;
    if(asylum_revisit)for(const auto& n:asylum_return_source::kNpcs)
        if(!progression->enemyDefeated(n.key))return_keys[return_count++]=n.key;
    const int return_start=ordinary_ai_requested+(oscar_revisit?1:0);
    const int ai_requested=return_start+return_count;
    if(ai_requested>ai_capacity) {
        bindings_ready=false;logf("source NPC activation rejected: AI requested=%d capacity=%d",ai_requested,ai_capacity);return;
    }
    int withdrawn=0; // Parish actors withdrawn with diagnostics instead of failing the map
    int people_idle=0;bool people_ready=true; // the same for the people of a hand-written map: nobody of them fails it
    for (int n = 0; n < ai_requested && A->enemy_ai_count < ai_capacity; n++) {
        const int32_t wanted = n>=return_start ? int32_t(return_keys[n-return_start]) :
            oscar_revisit && n==ordinary_ai_requested ? 6024 : source_encounters ? burg_keys[n] : cfg.enemy_ai_all > 0 ? eligible_hollows[n] : cfg.enemy_ai_entities[n];
        const bool required=source_encounters || asylum_return_source::byKey(uint32_t(wanted));
        const bool rostered=map_encounter::byKey(uint32_t(wanted))!=nullptr;
        int& withdrawn_here=rostered && people?people_idle:withdrawn;
        bool& ready=rostered && people?people_ready:bindings_ready;
        if (wanted <= 0) continue;
        int actor = -1;
        for (int i = 0; i < A->actor_count; i++)
            if (A->actors[i].progression_key == uint32_t(wanted)) { actor = i; break; }
        const bool parish=rostered || parish_special::byKey(uint32_t(wanted));
        if (actor < 0) {
            logf("enemy AI: configured entity %ld not loaded", (long)wanted);
            if(parish){++withdrawn_here;logf("Burg residency required actor unavailable key=%ld: model not loaded; withdrawn",(long)wanted);}
            else if(required)ready=false;
            continue;
        }
        Actor& a = A->actors[actor];
        if(parish && !a.visit_enabled){++withdrawn_here;continue;} // withdrawn at its binding, with diagnostics
        const auto* variant=sourceNpcVariant(a.progression_key);
        const bool passive=variant && variant->goal==250004;
        const bool harmless=rostered && !a.attack_count;
        const bool person=people::byKey(a.progression_key)!=nullptr;
        if(harmless && !person && a.friendly) {a.engaged=true;++withdrawn_here;continue;} // it only talks
        if ((!a.can_attack && !passive && !harmless) || a.combat<0 || (!rostered && strcmp(A->models[a.model].name, "c2500") != 0 && strcmp(A->models[a.model].name, "c2550") != 0 && strcmp(A->models[a.model].name,"c2540")!=0 && strcmp(A->models[a.model].name,"c1201")!=0 && !black_knights::profile(a.progression_key) && !parish_special::byKey(a.progression_key) && !sourceHumanoid(a.progression_key))) {
            logf("enemy AI: entity %ld rejected; no verified attack-volume binding for this equipment", (long)wanted);
            if(required)ready=false;
            continue;
        }
        EnemyAiRuntime& ai = A->enemy_ai[A->enemy_ai_count];
        // A rejected candidate leaves it to the next one in this slot; unload frees every slot's.
        if(!acquireEnemyAiAwake(ai)) {
            logf("enemy AI: entity %ld rejected; no heap for its path and TAE state",(long)wanted);
            if(required)ready=false;
            continue;
        }
        HollowAiSettings ai_settings = asylumHollowAiSettings(a.progression_key);
        ai_settings.require_source_plan=burg || rostered || black_knights::profile(a.progression_key)!=nullptr || sourceHumanoid(a.progression_key);
        if(variant && A->original_ai.records() && ai.source_ai.attach(A->original_ai,uint32_t(a.entity_id),variant->goal,variant->think,ai_settings.attack_range,variant->admirer,world_maps::sceneName(world_id),required || sourceHumanoid(a.progression_key) ? partName(*A,a):nullptr)) {
            ai.source_ai.configure(ai_settings);
            if(sourceHumanoid(a.progression_key))ai_settings.source_body_radius=sourceEncounter(a.progression_key)->radius;
            logf("original AI: entity=%ld think=%lu goal=%lu original-script provider enabled",(long)a.progression_key,(unsigned long)variant->think,(unsigned long)variant->goal);
        } else {
            if(variant && A->original_ai.records())logf("original AI: entity=%ld unavailable: %s",(long)a.progression_key,A->original_ai.error());
            if(person) {a.can_attack=false;a.friendly=a.interaction_only=a.engaged=true;++withdrawn_here;continue;}
            if(required || sourceHumanoid(a.progression_key)){ready=false;A->combat.setEnabled(a.combat,false);a.can_attack=false;continue;}
        }
        for(int k=0;k<a.attack_count;++k) {
            const uint32_t logical=required ? (a.attack_clips[k]>=variant->offset+3000 ? a.attack_clips[k]-variant->offset : a.attack_clips[k]) : ai_settings.melee==HollowMeleePolicy::Heavy && k==6 ? 3009u : 3000u+uint32_t(k);
            // A passive source NPC (goal 250004, the Parish altar hollows) binds no attack clips.
            if(logical>=3000 && logical<(rostered?3015u:3010u))ai_settings.melee_clips[logical-3000]=a.attack_clips[k];
        }
        for(int k=0;k<a.attack_count;++k)if(a.attack_clips[k]%10000==700)ai_settings.roll_clip=a.attack_clips[k];
        ai.source_ai.setRoll(ai_settings.roll_clip!=0);
        ai.route=nullptr;ai.route_at=0;ai.route_back=false;
        if(variant)for(const auto& way:gameplay::patrol_source::kRoutes)
            if(world_maps::is(world_maps::sceneName(world_id),way.map) && !std::strcmp(way.part,partName(*A,a)))ai.route=&way;
        if (!ai.controller.init(ai_settings)) {
            logf("enemy AI: invalid settings for entity %ld", (long)wanted);
            if(required)ready=false;
            continue;
        }
        ai.actor = actor;
        a.ai_slot = int16_t(A->enemy_ai_count);
        if(crossbow_variant_source::supports(A->original_ai.data()?
           A->original_ai.data()->bindingByPart(A->models[a.model].data.instances[a.instance].name):nullptr)) {
            if(!ai.variant_action.configure(crossbow_variant_source::kProfile,A->models[a.model].data) ||
               !syncNpcVariant(A,ai)) {
                ready=false;a.can_attack=false;A->combat.setEnabled(a.combat,false);
                logf("source weapon transition unavailable part=%s; encounter rejected",
                     A->models[a.model].data.instances[a.instance].name);continue;
            }
        }
        if(sourceHumanoid(a.progression_key)) {
            const auto& cd=A->models[a.model].data;float duration[4]{};
            const uint32_t ids[]={40,86,91,30};bool ready=sourceHumanoidResourceReady(cd,a.progression_key);
            for(unsigned k=0;k<4;++k) {const int i=animationIndex(cd,ids[k]);if(i<0)ready=false;else duration[k]=cd.anims[i].duration;}
            if(!ready || !ai.equipment.configure(duration[0],duration[1],duration[2],duration[3])) {
                a.can_attack=false;A->combat.setEnabled(a.combat,person);
                if(person){a.friendly=a.interaction_only=a.engaged=true;++withdrawn_here;}
                logf("humanoid source transition assets unavailable entity=%ld; encounter rejected",long(a.progression_key));continue;
            }
        }
        if(ai_settings.melee==HollowMeleePolicy::Heavy) {
            const auto& cd=A->models[a.model].data;
            const auto& profile=npc_action_source::kHeavyHeal;
            const uint32_t ids[3]={profile.startup,profile.success,profile.blocked};
            float durations[3]{};bool valid_action=true;
            for(int phase=0;phase<3;++phase) {
                const int clip=animationIndex(cd,ids[phase]);
                if(clip<0){valid_action=false;continue;}
                durations[phase]=cd.anims[clip].duration;
                unsigned effects=0;
                const auto& anim=cd.anims[clip];const dsf::TaeEvent* events=characterClipEvents(cd,uint32_t(clip));
                for(uint32_t e=0;events && e<anim.event_count;++e) {
                    const auto& event=events[e];
                    if(event.type!=302)continue;
                    ++effects;uint32_t effect=0;
                    if(event.param_size>=4)memcpy(&effect,event.params,4);
                    if(phase!=1 || effect!=profile.effect || std::fabs(event.start-profile.effect_time)>0.00001f)
                        valid_action=false;
                }
                if(effects!=unsigned(phase==1))valid_action=false;
            }
            if(!valid_action || !ai.action.configure(profile,durations))
                logf("AI action entity=%ld disabled: required ESD heal clips/TAE missing",(long)a.progression_key);
            else logf("AI action entity=%ld original 3200->3210/3220 available; effect=%lu at %.3f",(long)a.progression_key,
                      (unsigned long)profile.effect,profile.effect_time);
            }
        if(ai_settings.melee==HollowMeleePolicy::Heavy || ((required || sourceHumanoid(a.progression_key)) && variant && variant->guard>0 &&
            (!rostered || person || animationIndex(A->models[a.model].data,combat_source::kNpcGuardClip)>=0))) {
            const auto& cd=A->models[a.model].data;
            ai.guard_skin=static_cast<Mat34*>(malloc(sizeof(Mat34)*cd.bone_count));
            ai.guard_mask=static_cast<uint8_t*>(malloc(cd.bone_count));
            int spine=-1;
            for(uint32_t b=0;b<cd.bone_count;++b)if(!strncmp(cd.bones[b].name,kGuardLayerBone,sizeof(cd.bones[b].name))) {spine=int(b);break;}
            if(!ai.guard_skin || !ai.guard_mask || !boneSubtreeMask(cd,spine,ai.guard_mask) ||
               animationIndex(cd,sourceHumanoid(a.progression_key)?100:combat_source::kNpcGuardClip)<0) {
                free(ai.guard_skin);free(ai.guard_mask);ai.guard_skin=nullptr;ai.guard_mask=nullptr;
                logf("AI guard entity=%ld unavailable: pose resources or source clip missing",(long)a.progression_key);
                if(required)ready=false;
            } else {
                const auto* source=sourceEncounter(a.progression_key);
                if(sourceHumanoid(a.progression_key))ai.guard.resetHumanoid(variant);
                else ai.guard.reset(variant,source?source->guard_start:combat_source::kNpcGuardStart,source?source->guard_end:combat_source::kNpcGuardEnd);
            }
        }
        else if(person)ai.guard.resetHumanoid(variant); // its stamina; it has nothing to guard with
        ai.person_action.reset();ai.weapon_slot=0;
        ai.controller.reset(a.home);
        ai.use_tae_attack_driver = !a.ranged && a.can_attack; // preserve each original TAE window, including multi-hit clips
        a.engaged = true;
        const int idle = animationIndex(A->models[a.model].data, actorIdleAnimationId(a,A->models[a.model].data,true));
        if (idle >= 0) {
            AnimPlayParams idle_params;
            idle_params.loop = AnimLoop::Loop;
            A->anim.play(A->world.animation(a.ch), idle, idle_params);
        }
        a.health = asylumHollowHp(a.progression_key);
        a.max_health = a.health;a.health_feedback.reset();
        if(rostered || black_knights::profile(a.progression_key)||sourceHumanoid(a.progression_key))a.poise.reset(variant->poise);
        A->enemy_ai_count++;
        if(a.progression_key==6024)A->oscar_bindings_ready=ai.guard_skin && ai.guard_mask && ai.equipment.ready();
        if(asylum_return_source::byKey(a.progression_key))logf("Asylum return NPC active part=%s entity=%ld npc=%lu goal=%lu HP=%.0f guard=%d",
            partName(*A,a),long(a.entity_id),(unsigned long)variant->npc,(unsigned long)variant->goal,a.health,ai.guard_skin!=nullptr);
        if(burg)logf("Burg NPC active part=%s source_entity=%ld key=%lu model=%s npc=%lu think=%lu goal=%lu attacks=%u",
            partName(*A,a),(long)a.entity_id,(unsigned long)a.progression_key,A->models[a.model].name,
            (unsigned long)variant->npc,(unsigned long)variant->think,(unsigned long)variant->goal,unsigned(a.attack_count));
        logf("enemy AI: %s entity %ld at %.2f %.2f %.2f, HP %.0f; per-entity controller enabled",
             partName(*A,a), (long)a.progression_key, a.home.x, a.home.y, a.home.z, a.health);
        if(variant && variant->idle_clip)
            logf("enemy MSB idle entity=%ld source_clip=%lu available=%u",(long)a.progression_key,
                 (unsigned long)variant->idle_clip,unsigned(animationIndex(A->models[a.model].data,variant->idle_clip)>=0));
    }
    int people_minds=0;
    for(int i=0;people && i<A->actor_count;++i)people_minds+=map_encounter::byKey(A->actors[i].progression_key) && A->actors[i].ai_slot>=0;
    if(people)logf("map people: here=%d minds=%d talk_only=%d ready=%u lua=%lu heap=%lu linear_free=%lu",people_placed,people_minds,people_idle,
        unsigned(people_ready),(unsigned long)A->original_ai.memoryBytes(),(unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree());
    if(source_encounters && A->enemy_ai_count-people_minds+withdrawn!=burg_count-people_listed)bindings_ready=false;
    if(roster || people)for(int i=0;i<A->actor_count;++i)if(Actor& a=A->actors[i];map_encounter::byKey(a.progression_key)) {
        resetStance(A,a);
        if(a.stances)playIdle(A,a,0);
    }
    // An event of the map makes these appear (maps/scripted_module.h).
    if(roster || people)for(int i=0;i<A->actor_count;++i)if(Actor& a=A->actors[i];map_encounter::flags(a.progression_key)&dsf::kEncounterHidden) {
        a.visit_enabled=false;A->world.setVisible(a.ch,false);A->combat.setEnabled(a.combat,false);
    }
    // Placement groups drop their Lua environments until the player comes near (Parish church).
    sleepGroupsAtLoad(A);
    if(roster) {
        constexpr uint32_t kRosterGeometry=16u<<20;
        A->residency.whole_map=residencyFitsWhole(A,kRosterGeometry);
        logf("map encounters: placed=%d actors=%d controllers=%d withdrawn=%d models=%s lua=%lu heap=%lu linear_free=%lu",roster_placed,burg_count,
            A->enemy_ai_count,withdrawn,A->residency.whole_map?"resident":"by-distance",(unsigned long)A->original_ai.memoryBytes(),(unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree());
    }
    if(firelink)logf("Firelink encounters: expected=%d enabled=%d valid=%u",burg_count,A->enemy_ai_count,unsigned(bindings_ready));
    if(burg)logf("Burg resource stage=AI expected=%d enabled=%d valid=%u lua=%lu heap=%lu linear_free=%lu vram_free=%lu",
        burg_count,A->enemy_ai_count,unsigned(A->burg_bindings_ready),(unsigned long)A->original_ai.memoryBytes(),
        (unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree(),(unsigned long)vramSpaceFree());
    if(source_encounters || oscar_revisit || asylum_revisit)logBurgActorMemory(*A,"all-AI-ready");
    if (attackers && A->npc_attacks.init(A->actor_count, ns)) {
        for (int i = 0; i < A->actor_count; i++) {
            if (!A->actors[i].can_attack) continue;
            A->npc_attacks.setAttackCount(i,A->actors[i].attack_count);
            for (int k = 0; k < A->actors[i].attack_count; k++) A->npc_attacks.setAttackSeconds(i, k, A->actors[i].attack_seconds[k]);
            if(A->actors[i].ranged) {
                const auto* profile=asylum_source::firstVisitHollow(A->actors[i].entity_id);
                const float reach=profile ? profile->eye_distance : 10.0f;
                A->npc_attacks.setAttackRange(i,reach,reach,8);
            }
        }
        logf("npc attacks: %d of %d actors (source-bound clip sets, reach %.1f m, legacy cooldown %.1f-%.1f s, at most %d at once; original GOAL owns recovery)",
             attackers, A->actor_count, ns.reach, ns.cooldown_min, ns.cooldown_max, ns.max_attackers);
    } else
        logf("npc attacks: none (no actor with attack clips and a weapon)");
}

void logCombatDecision(bool enabled,uint32_t entity,CombatPressure& p,const CombatDecisionSample& s,float dt,
                       const OriginalGoalPlan& queue,uint8_t cursor) {
    if(!enabled)return;
    const bool new_queue=!p.decision_seen || s.decisions!=p.previous_decision.decisions || s.responses!=p.previous_decision.responses;
    if(!p.decisionChanged(s,dt))return;
    logf("combat_decision entity=%lu sim=%.3f state=%u goal=%lu child=%lu animation=%lu reason=%s owner=%s admission=%s distance=%.3f angle=%.3f los=%u fov=%u deadline=%.3f decisions=%lu responses=%lu windows=%lu completed=%lu result=%d frame=%lu",
        (unsigned long)entity,s.seconds,s.state,(unsigned long)s.goal,(unsigned long)s.child,(unsigned long)s.animation,
        combatDelayName(s.delay),combatDelayOwner(s.delay),npcAdmissionName(s.admission),s.distance,s.angle,
        unsigned(s.los),unsigned(s.fov),s.remaining,(unsigned long)s.decisions,(unsigned long)s.responses,
        (unsigned long)s.windows,(unsigned long)s.completed_goal,s.result,(unsigned long)s.frame);
    if(new_queue)for(unsigned i=0;i<queue.count;++i) {
        const auto& g=queue.goals[i];
        logf("combat_goal entity=%lu sim=%.3f decision=%lu response=%lu index=%u decoded=%u goal=%lu life=%.3f params=%u p0=%.3f p1=%.3f p2=%.3f p3=%.3f p4=%.3f nil=%u bool=%u",
            (unsigned long)entity,s.seconds,(unsigned long)s.decisions,(unsigned long)s.responses,i,unsigned(i<cursor),
            (unsigned long)g.id,g.life,unsigned(g.count),g.params[0],g.params[1],g.params[2],g.params[3],g.params[4],
            unsigned(g.nil_mask),unsigned(g.boolean_mask));
    }
}

void logCombatPressure(bool enabled,uint32_t entity,const CombatPressure& p,const OriginalGoalCounters& goals,
                       uint32_t decisions,uint32_t interrupts,uint32_t responses) {
    if(!enabled)return;
    logf("combat_pressure entity=%lu target_visible=%.3f on_screen=%.3f idle_visible=%.3f opportunities=%lu opportunity_seconds=%.3f admissions=%lu animations=%lu animation_failures=%lu tae_windows=%lu",
        (unsigned long)entity,p.visible_seconds,p.draw_visible_seconds,p.idle_visible_seconds,(unsigned long)p.opportunities,p.opportunity_seconds,
        (unsigned long)p.admissions,(unsigned long)p.animation_starts,(unsigned long)p.animation_failures,(unsigned long)p.hit_windows);
    logf("combat_pressure entity=%lu decisions=%lu interrupts=%lu responses=%lu queued=%lu decoded=%lu repeated=%lu completed=%lu failed=%lu cancelled=%lu losses=%lu slot_seconds=%.3f nav_failure_seconds=%.3f attack_to_decision_mean=%.3f attack_to_decision_max=%.3f",
        (unsigned long)entity,(unsigned long)decisions,(unsigned long)interrupts,(unsigned long)responses,
        (unsigned long)goals.queued,(unsigned long)goals.decoded,(unsigned long)goals.repeated,(unsigned long)p.goals_completed,(unsigned long)p.goals_failed,
        (unsigned long)p.goals_interrupted,(unsigned long)p.losses,p.slot_seconds,p.nav_failure_seconds,p.decision_gaps?p.total_decision_gap_seconds/p.decision_gaps:0,p.max_decision_gap_seconds);
    logf("combat_pressure entity=%lu damage=%.3f punished_attack=%lu punished_item=%lu blocks=%lu guard_breaks=%lu",
        (unsigned long)entity,p.damage,(unsigned long)p.punished_attacks,(unsigned long)p.punished_items,(unsigned long)p.blocks,(unsigned long)p.guard_breaks);
    for(unsigned i=0;i<16;++i)if(p.state_seconds[i]>0)
        logf("combat_pressure entity=%lu state=%s seconds=%.3f",(unsigned long)entity,
            entity==1810800?asylumDemonStateName(AsylumDemonState(i)):hollowAiStateName(HollowAiState(i)),p.state_seconds[i]);
    for(unsigned i=0;i<unsigned(CombatDelay::Count);++i)if(p.delay_seconds[i]>0)
        logf("combat_pressure entity=%lu reason=%s owner=%s seconds=%.3f",(unsigned long)entity,
            combatDelayName(CombatDelay(i)),combatDelayOwner(CombatDelay(i)),p.delay_seconds[i]);
    for(unsigned i=0;i<unsigned(NpcAdmission::Count);++i)if(p.rejections[i])
        logf("combat_pressure entity=%lu rejection=%s episodes=%lu",(unsigned long)entity,npcAdmissionName(NpcAdmission(i)),(unsigned long)p.rejections[i]);
    for(unsigned i=0;i<24;++i)if(goals.choices[i]||p.played[i])
        logf("combat_pressure entity=%lu clip=%u source_choices=%lu played=%lu",(unsigned long)entity,3000+i,
            (unsigned long)goals.choices[i],(unsigned long)p.played[i]);
}

void freeActors(Actors* A, Renderer* r) {
    cancelPlayerBackstab(A,nullptr,"map-unload");
    for(int n=0;n<A->enemy_ai_count;++n) {
        const auto& ai=A->enemy_ai[n];
        logCombatPressure(A->combat_pressure,A->actors[ai.actor].progression_key,ai.pressure,ai.source_ai.goalCounters(),
            ai.source_ai.decisions(),ai.source_ai.interruptCalls(),ai.source_ai.interruptResponses());
        logf("original AI summary entity=%ld decisions=%lu unsupported=%lu interrupt_calls=%lu responses=%lu if_calls=%lu if_failures=%lu",(long)A->actors[ai.actor].progression_key,
             (unsigned long)ai.source_ai.decisions(),(unsigned long)ai.source_ai.unsupported(),
             (unsigned long)ai.source_ai.interruptCalls(),(unsigned long)ai.source_ai.interruptResponses(),
             (unsigned long)ai.source_ai.ifCalls(),(unsigned long)ai.source_ai.ifFailures());
    }
    logf("original AI summary boss_decisions=%lu interrupt_calls=%lu responses=%lu lua_bytes=%lu",(unsigned long)A->original_boss.decisions(),
         (unsigned long)A->original_boss.interruptCalls(),(unsigned long)A->original_boss.interruptResponses(),(unsigned long)A->original_ai.memoryBytes());
    if(A->combat_pressure)logf("combat_pressure group peak=%lu over_limit_frames=%lu limit=%d",
        (unsigned long)A->pressure_group_peak,(unsigned long)A->pressure_group_over_limit,A->npc_attacks.settings().max_attackers);
    if(A->combat_pressure)for(unsigned i=0;i<4;++i)
        logf("combat_pressure group active=%u seconds=%.3f",i,A->pressure_slot_seconds[i]);
    logCombatPressure(A->combat_pressure,1810800,A->boss_pressure,A->original_boss.goalCounters(),A->original_boss.decisions(),
        A->original_boss.interruptCalls(),A->original_boss.interruptResponses());
    free(A->player_skin);
    free(A->player_left_skin);
    A->player_left_skin = nullptr;
    free(A->guard_mask);
    A->guard_mask = nullptr;
    free(A->player_pose);
    A->player_pose = nullptr;
    A->player_pose_shown = false;
    A->demo.stop();
    A->nav_demo.stop();
    A->api_demo.stop();
    logf("Taurus AI summary decisions=%lu If=%lu error=%s",(unsigned long)A->taurus_ai.decisions(),(unsigned long)A->taurus_ai.ifCalls(),A->taurus_ai.error()?A->taurus_ai.error():"none");
    A->taurus_nav_query.shutdown();A->taurus_nav_path={};A->taurus_nav_point=0;
    A->taurus_boss.release();A->taurus_model=-1;
    for(auto& g:A->gargoyles) {
        if(g.bound)logf("Bell Gargoyle AI summary decisions=%lu If=%lu error=%s",(unsigned long)g.ai.decisions(),(unsigned long)g.ai.ifCalls(),g.ai.error()?g.ai.error():"none");
        g.boss.release();g.bound=g.dead=false;
    }
    A->gargoyle_statue.release();A->gargoyle_model=-1;
    releaseSourceBosses(A);
    A->gargoyle_tail=CharHandle();A->gargoyle_tail_model=-1; // its model and instance go with the others below
    A->asylum_boss.release();
    A->asylum_boss_spawned = false;
    A->doors.shutdown();
    shutdownActorResidency(A,r);
    A->world.shutdown();
    for(int i=0;i<A->enemy_ai_count;++i) {
        free(A->enemy_ai[i].guard_skin);free(A->enemy_ai[i].guard_mask);
        A->enemy_ai[i].guard_skin=nullptr;A->enemy_ai[i].guard_mask=nullptr;
    }
    for(int i=0;i<A->enemy_ai.size();++i)releaseEnemyAiAwake(A->enemy_ai[i]); // the slot past the count: a rejected candidate's
    A->enemy_ai_count=0;
    A->enemy_ai.release();
    A->anim.shutdown();
    // Solaire's borrowed a23 keys go with his model below; the packs and their view go first, while
    // the c0000 model they are built over still exists. The requests stay for the next map's load.
    if(A->solaire_pack_pin){A->weapon_packs.unpin(23);A->solaire_pack_pin=false;}
    if(A->cast_pack){A->weapon_packs.unpin(A->cast_pack);A->cast_pack=0;}
    if(A->reaction_pack){A->weapon_packs.unpin(kReactionPack);A->reaction_pack=false;}
    if(A->death_pack){A->weapon_packs.unpin(A->death_pack);A->death_pack=0;}
    if(A->guard_pack){A->weapon_packs.unpin(A->guard_pack);A->guard_pack=0;A->guard_family=0;}
    if(A->roll_pack){A->weapon_packs.unpin(loadout_source::kNimblePack);A->roll_pack=false;}
    requestPlayerSparePack(A,false);
    releasePlayerWeaponPackGpu(A,r,true);  // map teardown waited for the GPU; the packs still exist
    A->weapon_packs.releaseAll();A->weapon_packs_active=false;
    for (int i = 0; i < A->model_count; i++) {
        r->freeCharacter(&A->models[i].gpu);
        freeCharacter(&A->models[i].data);
    }
    free(A->scratch_model);
    A->scratch_model = nullptr;
    A->player_skin = nullptr;
    A->player_model = A->player_anim = -1;
    A->model_count = A->actor_count = 0;
    A->asylum_boss_model = -1;
    A->focus = -1;
    A->door_hint = A->ladder_hint = -1;
    A->source_shortcut_ladder={};
    A->lift={};
    A->combat.shutdown();A->traps=MapTraps();
    A->player_combat = -1;
    A->attack = PlayerAttack();
    A->visible = 0;
    map_encounter::unload();
}

bool EnemyAiTable::reserve(int count) {
    release();
    const int more=count-kResidentEnemyAi;
    if(more<=0)return true;
    more_=new(std::nothrow) EnemyAiRuntime[more];
    if(!more_)return false;
    more_count_=more;
    return true;
}

void resetEnemyAiRuntime(Actors* A,EnemyAiRuntime& ai) {
    endCharm(A,ai.actor);
    ai.action.reset();ai.equipment.reset();ai.heard_left=0;
    ai.person_action.reset();ai.weapon_slot=0;holdPersonWeapon(A,A->actors[ai.actor],0);
    ai.route_at=0;ai.route_back=false;
    ai.blocked_attack_pending=ai.evasion_failed_pending=ai.guard_reacting=ai.action_rejected_pending=false;
    ai.source_memory_decision=0;
    ai.combat_events_pending=0;
    ai.attack_hit_pending=false;
    ai.navigation_failed_pending=false;
    if(ai.guard_skin) {
        const auto* source=sourceEncounter(A->actors[ai.actor].progression_key);
        if(sourceHumanoid(A->actors[ai.actor].progression_key))ai.guard.resetHumanoid(sourceNpcVariant(A->actors[ai.actor].progression_key));
        else ai.guard.reset(sourceNpcVariant(A->actors[ai.actor].progression_key),source?source->guard_start:combat_source::kNpcGuardStart,source?source->guard_end:combat_source::kNpcGuardEnd);
    }
    A->world.setExternalSkinMatrices(A->actors[ai.actor].ch,nullptr,0);
    ai.attack_prev_time=ai.root_prev_time=0;
    ai.output = HollowAiOutput();
    ai.path_phase = 0;
    ai.path_valid = false;
    ai.fall.active = false;
    ai.waypoint = 1;
    ai.replan = ai.stuck = 0.0f;
    ai.body_hold = 0.0f;
    ai.rejected_approach_slots = 0;
    ai.approach_slot = 0;
    ai.approach_radius = 0.0f;
    ai.approach_slot_valid = ai.approach_no_slot = ai.goal_anchor_valid = false;
    ai.start_failure_cached = false;
    ai.goal_failure.clear();
    ai.los_cached = false;
    ai.last_blocked = false;
    ai.last_separated = false;
}

bool acquireEnemyAiAwake(EnemyAiRuntime& ai) {
    if(!ai.awake)ai.awake=new(std::nothrow)EnemyAiAwakeState();
    return ai.awake!=nullptr;
}
void releaseEnemyAiAwake(EnemyAiRuntime& ai) {
    delete ai.awake;ai.awake=nullptr;
}

// At its placement, whole and idle.
static void standActor(Actors* A,int i) {
    Actor& a = A->actors[i];
    const CharacterData& cd = A->models[a.model].data;
    endNpcSwing(A, a);
    const int variant_ai=enemyAiForActor(A,i);
    if(variant_ai>=0 && A->enemy_ai[variant_ai].variant_action.ready()) {
        auto& ai=A->enemy_ai[variant_ai];ai.variant_action.reset();
        if(!syncNpcVariant(A,ai)){a.dead=true;A->combat.setEnabled(a.combat,false);return;}
    }
    if(a.stances)resetStance(A,a);
    CharTransform t;
    t.position = a.home;
    quatFromYaw(a.home_yaw, t.rotation);
    A->world.setTransform(a.ch, t);
    A->combat.setPosition(a.combat, a.home);
    a.revival=Actor::Revival::None;a.shut=a.unbound=false;
    A->combat.setEnabled(a.combat, !a.untouchable);
    A->world.setVisible(a.ch, true);
    a.health = enemyAiForActor(A, i) >= 0 ? asylumHollowHp(a.progression_key) : A->rules.npc_health;
    a.max_health=a.health;a.health_feedback.reset();a.ailments.reset();a.talisman=0;
    if(const auto* source=sourcePoiseEncounter(a.progression_key))a.poise.reset(source->profile.poise);
    a.react = 0;
    a.dead = a.engaged = false;a.parried_clip=0;
    a.attacked_by_player=false;a.relocated=false;
    a.arrow_emitted=false;
    a.clip = a.demo_cycle ? (cd.anim_count ? a.instance % int(cd.anim_count) : -1) :
        animationIndex(cd, actorIdleAnimationId(a,cd,true));
    a.until = 1e9f;
    if (a.clip >= 0) {
        AnimPlayParams p;
        p.loop = AnimLoop::Loop;
        p.start_time = a.demo_cycle ? 0.37f * float(a.instance) : 0.0f;
        A->anim.play(A->world.animation(a.ch), a.clip, p);
        a.until = std::fmax(2.0f * cd.anims[a.clip].duration, 3.0f) - p.start_time;
    }
    if(a.dormant || a.held)A->combat.setEnabled(a.combat,false); // its unit's wake places and enables it
    if (enemyAiForActor(A, i) >= 0) {
        a.engaged = true;
        const int idle = animationIndex(cd, actorIdleAnimationId(a,cd,true));
        if (idle >= 0) {
            AnimPlayParams p;
            p.loop = AnimLoop::Loop;
            A->anim.play(A->world.animation(a.ch), idle, p);
        }
    }
}

void reviveActor(Actors* A,int i) {
    A->actors[i].visit_enabled=true;
    standActor(A,i);
    const int n=enemyAiForActor(A,i);
    if(n<0)return;
    A->enemy_ai[n].controller.reset(A->actors[i].home);
    resetEnemyAiRuntime(A,A->enemy_ai[n]);
}

void respawnActors(Actors* A, const ProgressionState* progression) {
    cancelPlayerBackstab(A,nullptr,"respawn-or-rest");
    const uint64_t reset_started=ticks();
    A->projectiles.reset(A->combat);A->soul_masses.reset();
    resetSourceBosses(A);
    A->asylum_boss_hit_pending=false;
    A->boss_health_feedback.reset();
    for (int i = 0; i < A->actor_count; i++) {
        Actor& a = A->actors[i];
        if(a.interaction_only && !a.friendly)continue;
        if(!a.visit_enabled) {
            endNpcSwing(A,a);A->world.setVisible(a.ch,false);A->combat.setEnabled(a.combat,false);
            A->anim.stop(A->world.animation(a.ch));
            continue; // rest/death cannot resurrect an enemy absent from this visit
        }
        // Source one-time deaths (Parish guard 6010, boar, tower knight) persist through
        // their flags across rest/death, as the knights and humanoids already do.
        if((black_knights::profile(a.progression_key)||sourceHumanoid(a.progression_key)||ProgressionState::oneTimeEnemy(a.progression_key)) &&
           progression && progression->enemyDefeated(a.progression_key)) {
            endNpcSwing(A,a);a.dead=true;a.health=0;
            A->world.setVisible(a.ch,false);A->combat.setEnabled(a.combat,false);
            A->anim.stop(A->world.animation(a.ch));continue;
        }
        if (a.entity_id == 6023 && progression &&
            (progression->flag(1073) || progression->flag(1061) || progression->flag(1062))) {
            endNpcSwing(A, a);
            A->world.setVisible(a.ch, false);
            A->combat.setEnabled(a.combat, false);
            a.dead = true;
            continue; // Oscar's source state persists across rest/death; his corpse lot is one-time.
        }
        standActor(A,i);
    }
    A->npc_attacks.reset();
    A->last_hit_shown = -1;
    A->ai_nav_owner = -1;
    A->ai_nav_cursor = 0;
    const float actors_wall_ms=msSince(reset_started);
    const uint64_t ai_started=ticks();
    for (int n = 0; n < A->enemy_ai_count; n++) {
        EnemyAiRuntime& ai = A->enemy_ai[n];
        if (ai.actor < 0 || ai.actor >= A->actor_count) continue;
        // A sleeping group member has no Lua environment; placeMember resets it on its wake.
        if (A->actors[ai.actor].dormant && A->actors[ai.actor].residency_group >= 0) continue;
        const uint64_t controller_started=ticks();
        ai.controller.reset(A->actors[ai.actor].home);
        const float controller_wall_ms=msSince(controller_started);
        resetEnemyAiRuntime(A,ai);
        logf("enemy AI entity %ld reset at original MSB spawn after player respawn controller_wall_ms=%.3f",
             (long)A->actors[ai.actor].progression_key,controller_wall_ms);
    }
    logf("respawn actors timing actors=%d ai=%d actors_wall_ms=%.3f ai_wall_ms=%.3f total_wall_ms=%.3f",
         A->actor_count,A->enemy_ai_count,actors_wall_ms,msSince(ai_started),msSince(reset_started));
}

} // namespace ds::runtime
