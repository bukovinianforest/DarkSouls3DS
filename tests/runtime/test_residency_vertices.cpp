// HOST: the vertices of a waking model on a linear heap that breaks up, through the production map load and actor
// residency of a converted bundle. Not a console or Azahar witness.
//   residency_vertices_tests ROOT   (needs maps m10_01_00_00 and m10_00_00_00)
// residency_wake_thread_tests is the same file with a thread that reads the wakes, as on the console: frames then come at
// any moment of its work, and linear memory must stay the main thread's.
// The upper Burg (a hand-written map: its people and the lift's copy sleep by distance) and the Depths (a roster map).
#include "runtime/actor_integration.h"
#include "runtime/game_runtime.h"
#include "../renderer/linear_pool_model.h"
#include "../engine/person_file.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
using namespace ds;using namespace ds::gameplay;
namespace runtime_host { extern int character_textures_from_memory; }
static int checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);}}while(0)
namespace {
// libctru's placement (first fit, freed neighbours join) over real memory.
struct Heap final : runtime_host::LinearHeap {
    static constexpr uint32_t kBytes=64u<<20,kBase=0x14000000u;
    test::LinearPoolModel pool{kBytes,kBase};
    uint8_t* memory=static_cast<uint8_t*>(std::aligned_alloc(4096,kBytes));
    std::vector<void*> filler;uint32_t calls=0;
    Heap(){assert(memory);runtime_host::linear_heap=this;}
    ~Heap(){runtime_host::linear_heap=nullptr;std::free(memory);}
    void* allocate(size_t bytes,size_t alignment) override {
        assert(!ds::runtime::WakeWorker::here());++calls;const uint32_t at=pool.allocate(uint32_t(bytes),uint32_t(alignment));return at?memory+(at-kBase):nullptr;
    }
    bool release(void* block) override {
        auto* p=static_cast<uint8_t*>(block);
        if(p<memory || p>=memory+kBytes)return false;
        assert(!ds::runtime::WakeWorker::here());
        const bool owned=pool.release(address(p));assert(owned);(void)owned;return true;
    }
    u32 freeBytes()const override{return pool.freeBytes();}
    uint32_t address(const void* p)const{return kBase+uint32_t(static_cast<const uint8_t*>(p)-memory);}
    // Many holes of `hole` bytes (a multiple of 128) and none larger.
    void breakUp(uint32_t hole) {
        while(void* p=allocate(hole,128))filler.push_back(p);
        std::vector<void*> kept;
        for(void* p:filler)if(pool.releaseBlock(address(p),128)<=hole)release(p);else kept.push_back(p);
        filler=kept;assert(pool.largest(128)==hole);
    }
    // One more filler block goes: two holes and the block between them join.
    void openHole(){assert(!filler.empty());release(filler.back());filler.pop_back();}
    // Every hole is taken.
    void fill(){while(const uint32_t n=pool.largest(128))filler.push_back(allocate(n,128));}
    void clear(){for(void* p:filler)release(p);filler.clear();}
};
}
namespace ds::runtime {
class RuntimeInputHarness {
    Heap heap;ds::app::GameApp app;PersistentSession persistent;std::unique_ptr<GameRuntime> runtime;
    GameRuntime& r(){return *runtime;}
    Actors& a(){return runtime->map_.actors;}
    ActorResidency& R(){return a().residency;}
    int u=-1;Vec3 near_;uint32_t asleep=0; // the unit under test, its place, and the live bytes while it sleeps
    ResidencyUnitState& unit(){return R().units[u];}
    static constexpr uint32_t kScimitar=400000,kScimitarPack=28;

    RuntimeInputHarness(const char* root,const char* map,const char* model) {
        runtime=std::make_unique<GameRuntime>(app,persistent);auto& c=app.config();auto& p=persistent.progression;
        assert(std::strlen(root)<sizeof(c.data_root));std::strcpy(c.data_root,root);std::strcpy(c.map,map);
        c.async=c.sound=c.ui=c.title_screen=c.anim_lod=false;c.game=c.original_ai=true;
        p.newGame(7);assert(p.initializeKnightEquipment());assert(p.enterMap(world_maps::id(map)));
        assert(p.add(inventoryKey(ItemKind::Weapon,kScimitar),1));
        auto& m=r().map_;assert(m.lifecycle_.begin());std::strcpy(m.map_id_,map);
        assert(r().loadScene());r().initializeActors();assert(r().initializePlayer());
        // The console's heaps do not hold the Depths' whole roster; the HOST has no heap figures to tell.
        if(!world_maps::is(map,world_maps::Burg))R().whole_map=false;
        for(u=0;u<R().count && std::strcmp(unit().source->model,model);++u){}
        assert(u<R().count);
        if(unit().object)near_=(unit().object_min+unit().object_max)*.5f;
        else for(int i=0;i<a().actor_count;++i)
            if(a().actors[i].model==unit().model && a().actors[i].visit_enabled && !a().actors[i].dead)near_=a().actors[i].rest();
        for(int i=0;i<60;++i)update(away());
        // The other units that sleep by distance have nobody to wake for.
        for(int o=0;o<R().count;++o)if(o!=u && !R().units[o].resident) {
            R().units[o].object_min=R().units[o].object_max=Vec3(0,9000,0);
            for(int i=0;i<a().actor_count;++i)if(a().actors[i].model==R().units[o].model)a().actors[i].visit_enabled=false;
        }
        for(BossActor* boss:{&a().taurus_boss,&a().gargoyles[0].boss,&a().gargoyles[1].boss,&a().gargoyle_statue})
            if(boss->active())a().world.setVisible(boss->handle(),false);
        update(away());
        asleep=heap.pool.liveBytes();
        assert(!unit().resident && R().waking<0 && unit().mesh_bytes);
        std::printf("-- %s %s mesh=%u keys_linear=%u\n",map,model,unit().mesh_bytes,unit().key_linear_bytes);
    }
    // One gameplay update and the next frame's release point.
    void update(const Vec3& player,bool all=false) {
        // Two of three updates find the thread's work done; HOST timing decides about the third.
        if(++updates_%3)R().worker.wait();
        updateActorResidency(&a(),&r().renderer,player,all);R().objects_placed=false;releaseResidencyGpu(&a(),&r().renderer);
    }
    unsigned updates_=0;
    Vec3 away()const{return near_+Vec3(0,2000,0);}
    bool starts(int updates){for(int i=0;i<updates && R().waking!=u;++i)update(near_);return R().waking==u;}
    bool wakes(int updates){for(int i=0;i<updates && !unit().resident;++i)update(near_);return unit().resident;}
    bool sleeps(){for(int i=0;i<8;++i)update(away());return !unit().resident && R().waking<0 && heap.pool.liveBytes()==asleep;}
    // What preloadMap leaves the streamed world: free linear bytes less those kept for the wakes.
    int64_t room(){return int64_t(linearSpaceFree())+residencyObjectHeld(&a())-residencyLinearReserve(&a());}

    // No hole for the vertices: nothing is read or taken, and the wake begins as soon as one exists. From then on the
    // block is the wake's: the streamed world may take every other hole.
    void broken() {
        const uint32_t failed=unit().failures,woken=unit().wakes;
        heap.breakUp((unit().mesh_bytes-1)&~127u);
        const uint32_t live=heap.pool.liveBytes(),calls=heap.calls;bool idle=true;
        for(int i=0;i<300;++i){update(near_);idle&=R().waking<0 && heap.pool.liveBytes()==live;}
        CHECK(idle);CHECK(!unit().resident && unit().failures==failed && unit().deferred);
        CHECK(heap.calls-calls<=300/4); // a refused look now and then, no allocation in every update
        heap.openHole();CHECK(starts(8));
        CHECK(heap.pool.liveBytes()>=live-((unit().mesh_bytes-1)&~127u)+unit().mesh_bytes);
        heap.fill();CHECK(wakes(600));
        CHECK(unit().failures==failed && unit().wakes==woken+1 && !unit().deferred);
        heap.clear();CHECK(sleeps());
    }
    // A wait for memory that ends without a hole for the block becomes a wait for the block, told apart in the log.
    void reasons() {
        R().room_override=true;R().room_normal=R().room_linear=0;update(near_);
        CHECK(!unit().resident && unit().deferred==1 && unit().retry==ActorResidency::kRetryUpdates);
        heap.breakUp((unit().mesh_bytes-1)&~127u);R().room_normal=R().room_linear=1ull<<32;unit().retry=0;update(near_);
        CHECK(!unit().resident && unit().deferred==2 && unit().retry<ActorResidency::kRetryUpdates);
        R().room_override=false;heap.clear();CHECK(wakes(600) && !unit().deferred);CHECK(sleeps());
    }
    // The placement on such a heap leaves the unit to the updates of play.
    void placement() {
        heap.breakUp((unit().mesh_bytes-1)&~127u);const uint32_t live=heap.pool.liveBytes(),failed=unit().failures;
        update(near_,true);CHECK(!unit().resident && R().waking<0 && unit().failures==failed && heap.pool.liveBytes()==live);
        heap.openHole();CHECK(wakes(600));heap.clear();CHECK(sleeps());
    }
    // Every way a wake ends gives the block back.
    void leaks() {
        CHECK(starts(8));CHECK(sleeps());                                   // the player left
        for(uint8_t step=1;step<=5;++step) {                                // it failed
            R().fail_next_wake_at=step;const uint32_t failed=unit().failures;
            for(int i=0;i<600 && R().fail_next_wake_at;++i)update(near_);
            CHECK(!R().fail_next_wake_at && !unit().resident && unit().failures==failed+(step<5));
            CHECK(sleeps());unit().retry=0;
        }
        CHECK(starts(8));CHECK(wakes(600));CHECK(sleeps());                 // and it woke
    }
    // What a wake read is the file: every clip's pose, the vertices and every texture.
    void contents() {
        const int memory=runtime_host::character_textures_from_memory;CHECK(wakes(600));
        const Model& m=a().models[unit().model];const std::string dir=residencyDir(R(),unit());
        CharacterData player,whole;
        loadCharacter((dir+"/../../../chars/c0000/c0000.dsa").c_str(),&player);
        assert(loadPersonFile((dir+"/"+m.name+"/"+m.name+".dsa").c_str(),player,&whole)==LoadError::None);
        assert(whole.anim_count==m.data.anim_count && whole.bone_count==m.data.bone_count);
        std::vector<Mat34> mw(whole.bone_count),sw(mw),mr(mw),sr(mw);bool same=true;
        for(uint32_t c=0;c<whole.anim_count;++c)for(float f:{0.f,.37f,.81f}) {
            const float t=whole.anims[c].duration*f;
            evaluatePose(whole,int(c),t,mw.data(),sw.data());evaluatePose(m.data,int(c),t,mr.data(),sr.data());
            same&=!std::memcmp(sw.data(),sr.data(),sw.size()*sizeof(Mat34));
        }
        CHECK(same);CHECK(m.gpu.data==&m.data && m.gpu.vdat && !std::memcmp(m.gpu.vdat,whole.vdat,whole.vdat_size));
        uint32_t bytes=whole.vdat_size;for(uint32_t t=0;t<whole.texture_count;++t)bytes+=whole.textures[t].gpu_bytes;
        CHECK(m.gpu.gpu_bytes==bytes);
        CHECK(runtime_host::character_textures_from_memory-memory==(WakeWorker::kThread?int(whole.texture_count):0));
        freeCharacter(&whole);freeCharacter(&player);CHECK(sleeps());
    }
    // The arena's seal ends the wake: the bytes it gives the streamed world are free, and nothing looks for a block.
    void seal() {
        R().whole_map=false;for(int i=0;i<60;++i)update(away());asleep=heap.pool.liveBytes(); // the whole roster sleeps then
        R().sealed=true;const uint32_t credit=residencySealedCredit(&a());R().sealed=false;
        CHECK(starts(8));R().sealed=true;R().worker.wait();update(near_);
        CHECK(R().waking<0 && heap.pool.liveBytes()==asleep && residencySealedCredit(&a())==credit);
        const uint32_t calls=heap.calls;for(int i=0;i<100;++i)update(near_);
        CHECK(heap.calls==calls && !unit().resident);
        R().sealed=false;CHECK(wakes(600));CHECK(sleeps());
    }
    // A preload of the same map (a cutscene, a sent player) finds the same room whether the unit sleeps, wakes or is awake.
    void budget() {
        const int64_t free=room();const int64_t slack=64*128; // the blocks' alignment
        CHECK(starts(8));CHECK(std::llabs(room()-free)<=slack);
        CHECK(wakes(600));CHECK(std::llabs(room()-free)<=slack);CHECK(sleeps());
    }
    // Another weapon class loads beside the wake.
    void classChange() {
        auto& packs=a().weapon_packs;CHECK(starts(8));CHECK(!packs.ready(kScimitarPack));
        ds::ui::UIAction action;action.type=ds::ui::UIActionType::EquipItem;action.slot=0;action.item={ds::ui::ItemSpace::Weapon,kScimitar};
        CHECK(r().changePlayerEquipment(action));
        for(int i=0;i<600 && !(unit().resident && packs.ready(kScimitarPack));++i){update(near_);r().streamWeaponPacks();r().commitWeaponPacks();}
        CHECK(unit().resident && packs.ready(kScimitarPack) && !packs.failed(kScimitarPack));
        for(int i=0;i<5;++i)update(away());
    }
    // The map ends while the wake holds its blocks.
    void end(){CHECK(starts(8));r().shutdown();CHECK(!heap.pool.liveCount());}
public:
    static int run(const char* root) {
        const char* const units[][2]={{"m10_01_00_00","o1460"},{"m10_01_00_00","n6300"},{"m10_00_00_00","n6130"}};
        for(const auto& c:units) {
            RuntimeInputHarness h(root,c[0],c[1]);
            h.contents();h.broken();h.reasons();h.placement();h.leaks();h.budget();h.classChange();h.seal();h.end();
        }
        std::printf("residency vertices: %d checks, %d failed\n",checks,failures);
        return failures?1:0;
    }
};
}
int main(int argc,char** argv) {
    if(argc!=2){std::fprintf(stderr,"usage: residency_vertices_tests ROOT\n");return 2;}
    return ds::runtime::RuntimeInputHarness::run(argv[1]);
}
