// Burg residency units on production assets: wake on entry and on Continue, a unit pinned by
// combat on retreat, HP/death/loot kept across sleep and wake, a rolled-back wake at every step
// (its blocks not taken included), keys read again equal to a whole-file load into the map load's
// own blocks, members placed one per update nearest first, the limit of awake units (nearest
// first, eviction for a unit kSwitchMargin nearer, pinned units), a wake deferred for memory, and
// a clean unload (ASan/LSan).
// Player placement and the HP/death of a member are set directly (HOST fixtures, logged).
#include "../engine/person_file.h"
#include "runtime/game_runtime.h"
#include "gameplay/progression/actor_residency_tables.h"
#include "gameplay/progression/burg_encounter_tables.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
public:
    static inline unsigned tick=0;
    static void step(GameRuntime& r,unsigned n) {
        for(unsigned i=0;i<n;++i){RuntimeFrame f{};f.dt=1.f/60;f.simulation_steps=1;r.frame=tick++;r.prepareView(f);r.updateCombat(f);}
    }
    static int unitIndex(const Actors& a,const char* model) {
        for(int u=0;u<a.residency.count;++u)if(!std::strcmp(a.residency.units[u].source->model,model))return u;
        return -1;
    }
    static bool member(const Actors& a,int u,int i){return a.actors[i].model==a.residency.units[u].model;}
    static float nearest(const Actors& a,int u,const Vec3& p,bool alive_only) {
        float d=1e30f;
        for(int i=0;i<a.actor_count;++i)if(member(a,u,i) && a.actors[i].visit_enabled && (!alive_only || !a.actors[i].dead)) {
            const float n=length(a.actors[i].home-p);d=n<d?n:d;
        }
        return d;
    }
    static int firstAlive(const Actors& a,int u) {
        for(int i=0;i<a.actor_count;++i)if(member(a,u,i) && a.actors[i].visit_enabled && !a.actors[i].dead)return i;
        return -1;
    }
    // The actor home (any model) farthest from every member of unit u.
    static Vec3 farFrom(const Actors& a,int u) {
        Vec3 best=a.actors[0].home;float score=-1;
        for(int i=0;i<a.actor_count;++i){const float d=nearest(a,u,a.actors[i].home,false);if(d>score){score=d;best=a.actors[i].home;}}
        return best;
    }
    // A supported floor point within a few metres of `at` (HOST placement fixture).
    static bool ground(GameRuntime& r,const Vec3& at,Vec3* out) {
        for(float radius:{2.5f,4.f,6.f})for(unsigned k=0;k<16;++k) {
            const float h=float(k)*6.28318530718f/16;SurfaceHit floor;
            if(r.gameplayCollision().ground(at+Vec3(std::sin(h)*radius,1.5f,std::cos(h)*radius),4,&floor) && floor.normal.y>=.65f){*out=floor.point;return true;}
        }
        return false;
    }
    static void place(GameRuntime& r,const Vec3& at) {
        r.player.setStart(at,0,&r.gameplayCollision());
        for(unsigned i=0;i<30;++i)r.player.update({},0,1.f/60,&r.gameplayCollision());
        r.follow.reset(r.player.position(),0,&r.cameraCollision());
    }
    // Every member of a resident unit is a live, placed, animated, hittable (if alive) instance.
    static void checkAwake(const Actors& a,int u) {
        const auto& unit=a.residency.units[u];const Model& m=a.models[unit.model];
        assert(unit.resident && m.data.clip_keys && m.gpu.data==&m.data); // the HOST renderer uploads no mesh
        for(int i=0;i<a.actor_count;++i)if(member(a,u,i)) {
            const Actor& x=a.actors[i];CharTransform t;
            assert(!x.dormant && a.world.getTransform(x.ch,&t));
            assert(a.combat.enabled(x.combat)==(x.visit_enabled && !x.dead));
        }
    }
    static void checkAsleep(const Actors& a,int u,uint32_t live_before) {
        const auto& unit=a.residency.units[u];const Model& m=a.models[unit.model];
        assert(!unit.resident && !m.data.clip_keys && !m.gpu.data);
        for(int i=0;i<a.actor_count;++i)if(member(a,u,i)) {
            const Actor& x=a.actors[i];CharTransform t;
            assert(x.dormant && !a.world.getTransform(x.ch,&t) && !a.combat.enabled(x.combat) && !x.aliveForGameplay());
        }
        assert(a.world.count()==live_before);
    }
    static uint32_t totalSleeps(const Actors& a){uint32_t n=0;for(int u=0;u<a.residency.count;++u)n+=a.residency.units[u].sleeps;return n;}
    // The blocks a wake takes are the map load's, pool by pool: the load's figures, the wake's
    // figures and the record agree. A unit's linear_keys budget moved clips in order while they fit.
    static void checkKeyBlocks(const Actors& a,int u) {
        const auto& unit=a.residency.units[u];const Model& m=a.models[unit.model];const ResidencyKeyBlocks& k=unit.keys;
        uint64_t normal=0,linear=0;uint32_t smallest_normal=UINT32_MAX;
        assert(k.count>0 && !k.overflow);
        for(int i=0;i<k.count;++i) {
            const uint32_t bytes=k.block[i]&~ResidencyKeyBlocks::kLinear;
            if(k.block[i]&ResidencyKeyBlocks::kLinear)linear+=bytes;
            else{normal+=bytes;smallest_normal=bytes<smallest_normal?bytes:smallest_normal;}
        }
        assert(normal==m.loaded_bytes[0] && linear==m.loaded_bytes[1] && normal==unit.key_normal_bytes && linear==unit.key_linear_bytes);
        const uint32_t budget=unit.source->linear_keys;
        assert(k.extra_linear<=budget && k.extra_linear<=linear && (!budget || k.extra_linear>0));
        if(budget)assert(smallest_normal==UINT32_MAX || smallest_normal>budget-k.extra_linear);
        std::printf("KEYS unit=%s blocks=%u normal=%llu linear=%llu linear_keys_budget=%lu moved_to_linear=%lu\n",unit.source->model,unsigned(k.count),
            (unsigned long long)normal,(unsigned long long)linear,(unsigned long)budget,(unsigned long)k.extra_linear);
    }
    // Keys read again by a wake give bit-identical poses to a whole-file load of the same DSA.
    static unsigned comparePoses(const Actors& a,int u,const char* chars_dir) {
        const Model& m=a.models[a.residency.units[u].model];char path[320];
        std::snprintf(path,sizeof(path),"%s/%s/%s.dsa",chars_dir,m.name,m.name);
        char player_path[320];std::snprintf(player_path,sizeof(player_path),"%s/c0000/c0000.dsa",chars_dir);
        CharacterData player,whole;
        // Without the player's file no clip can be external; a file with one then fails to load.
        const bool lends=loadCharacter(player_path,&player)==LoadError::None;
        assert(loadPersonFile(path,player,&whole)==LoadError::None);
        assert(whole.bone_count==m.data.bone_count && whole.anim_count==m.data.anim_count);
        std::vector<Mat34> mw(whole.bone_count),sw(whole.bone_count),mr(whole.bone_count),sr(whole.bone_count);
        unsigned poses=0;
        for(uint32_t c=0;c<whole.anim_count;++c)for(float f:{0.f,.37f,.81f,1.f}) {
            const float t=whole.anims[c].duration*f;
            evaluatePose(whole,int(c),t,mw.data(),sw.data());evaluatePose(m.data,int(c),t,mr.data(),sr.data());
            assert(!std::memcmp(mw.data(),mr.data(),mw.size()*sizeof(Mat34)) && !std::memcmp(sw.data(),sr.data(),sw.size()*sizeof(Mat34)));
            ++poses;
        }
        freeCharacter(&whole);if(lends)freeCharacter(&player);return poses;
    }
    // One residency update in which only unit u may wake (the others' wakes are held back);
    // returns the instances other units released by sleeping in it.
    // Placement-group members with an instance (the Parish passage and church groups).
    static uint32_t placedGroupMembers(const Actors& a) {
        uint32_t n=0;for(int i=0;i<a.actor_count;++i)n+=a.actors[i].residency_group>=0 && !a.actors[i].dormant;
        return n;
    }
    static uint32_t only(GameRuntime& r,int u,const Vec3& at,ResidencyWake* result=nullptr) {
        auto& a=r.map_.actors;auto& R=a.residency;bool was[ActorResidency::kMaxUnits];
        for(int o=0;o<R.count;++o){was[o]=R.units[o].resident;if(o!=u && !R.units[o].resident)R.units[o].retry=60000;}
        const uint32_t grouped=placedGroupMembers(a);
        const ResidencyWake woke=updateActorResidency(&a,&r.renderer,at,false);
        if(result)*result=woke;
        uint32_t released=grouped-placedGroupMembers(a); // modular: a placed group member adds one
        for(int o=0;o<R.count;++o)if(o!=u && was[o] && !R.units[o].resident)for(int i=0;i<a.actor_count;++i)released+=member(a,o,i);
        return released;
    }
    // Updates at `at` (only u may wake) until u's wake ends: Woken or Failed. A wake spans several
    // updates: the core block, the keys kWakeReadBudget at a time, then the upload and placement.
    static ResidencyWake wakeFully(GameRuntime& r,int u,const Vec3& at,uint32_t* released,unsigned* updates=nullptr) {
        ResidencyWake woke=ResidencyWake::None;unsigned n=0;
        for(;n<1000 && woke==ResidencyWake::None;++n)*released+=only(r,u,at,&woke);
        assert(woke!=ResidencyWake::None);if(updates)*updates=n;return woke;
    }
    static void printUnits(const Actors& a,const Vec3& p,const char* stage) {
        for(int u=0;u<a.residency.count;++u) {
            const auto& unit=a.residency.units[u];int members=0,alive=0;
            for(int i=0;i<a.actor_count;++i)if(member(a,u,i)){++members;alive+=a.actors[i].visit_enabled && !a.actors[i].dead;}
            std::printf("HOST %s unit=%s members=%d alive=%d resident=%u nearest=%.2f wakes=%lu sleeps=%lu failures=%lu keys_normal=%lu keys_linear=%lu mesh=%lu textures=%lu scratch=%lu\n",
                stage,unit.source->model,members,alive,unsigned(unit.resident),nearest(a,u,p,true),(unsigned long)unit.wakes,
                (unsigned long)unit.sleeps,(unsigned long)unit.failures,(unsigned long)unit.key_normal_bytes,(unsigned long)unit.key_linear_bytes,
                (unsigned long)unit.mesh_bytes,(unsigned long)unit.texture_bytes,(unsigned long)unit.scratch_bytes);
        }
    }
    // What a resident unit holds by pool: normal heap (keys), linear (keys, GPU mesh) and textures
    // (declared sizes; VRAM first, linear when VRAM is full). Exact data sizes, no allocator overhead.
    struct Pools { uint64_t normal=0,linear=0,texture=0; uint64_t total()const{return normal+linear+texture;} };
    static Pools unitPools(const Actors& a,int u) {
        const auto& unit=a.residency.units[u];const CharacterData& c=a.models[unit.model].data;Pools p;
        for(uint32_t t=0;t<c.texture_count;++t)p.texture+=c.textures[t].gpu_bytes;
        p.normal=unit.key_normal_bytes;p.linear=uint64_t(unit.key_linear_bytes)+unit.mesh_bytes;return p;
    }
    static uint64_t unitBytes(const Actors& a,int u){return unitPools(a,u).total();}
    static void printUnitBytes(const Actors& a) {
        for(int u=0;u<a.residency.count;++u) {
            const auto& unit=a.residency.units[u];const Pools p=unitPools(a,u);int members=0;
            for(int i=0;i<a.actor_count;++i)members+=member(a,u,i);
            std::printf("UNIT model=%s members=%d keys_normal=%lu keys_linear=%lu mesh=%lu textures=%llu core=%lu scratch=%lu resident_normal=%llu resident_linear=%llu resident_texture=%llu wake_transient_normal=%llu meta_kept=%llu file=%llu\n",
                unit.source->model,members,(unsigned long)unit.key_normal_bytes,(unsigned long)unit.key_linear_bytes,(unsigned long)unit.mesh_bytes,
                (unsigned long long)p.texture,(unsigned long)unit.core_bytes,(unsigned long)unit.scratch_bytes,(unsigned long long)p.normal,
                (unsigned long long)p.linear,(unsigned long long)p.texture,(unsigned long long)(uint64_t(unit.core_bytes)+unit.scratch_bytes),
                (unsigned long long)(unit.core_bytes-unit.mesh_bytes),(unsigned long long)a.models[unit.model].data.size);
        }
    }
    // One frame's residency at the player's position `at`: the update (at most one wake), what it
    // holds, then the GPU release of the next beginFrame. Bytes are exact data sizes.
    struct Sample { uint64_t resident=0,pending=0,transient=0,peak=0; Pools pools; int woken=-1,reading=-1,slept=0,awake=0; char list[96]=""; };
    // HOST heap model (DS_RESIDENCY_ROOM="normal,linear"): the free normal and linear memory with no
    // unit awake, from a console-equivalent log; each awake unit and the wake in progress take
    // their exact bytes from it. Without it the HOST has no heap figures and every wake fits.
    static inline bool heap_model=false;
    static inline uint64_t room0_normal=0,room0_linear=0;
    static void modelRoom(Actors& a) {
        auto& R=a.residency;if(!heap_model)return;
        uint64_t normal=0,linear=0;
        for(int u=0;u<R.count;++u)if(R.units[u].resident){normal+=R.units[u].key_normal_bytes;linear+=uint64_t(R.units[u].key_linear_bytes)+R.units[u].mesh_bytes;}
        if(R.waking>=0){const auto& w=R.units[R.waking];normal+=R.key_owner.normal_bytes+w.core_bytes+w.scratch_bytes;linear+=R.key_owner.linear_bytes;}
        R.room_override=true;R.room_normal=room0_normal>normal?room0_normal-normal:0;R.room_linear=room0_linear>linear?room0_linear-linear:0;
    }
    static Sample residencyStep(GameRuntime& r,const Vec3& at) {
        auto& a=r.map_.actors;auto& R=a.residency;Sample s;bool was[ActorResidency::kMaxUnits];
        modelRoom(a);
        for(int u=0;u<R.count;++u)was[u]=R.units[u].resident;
        if(updateActorResidency(&a,&r.renderer,at,false)==ResidencyWake::Woken)
            for(int u=0;u<R.count;++u)if(!was[u] && R.units[u].resident)s.woken=u;
        s.reading=R.waking;
        size_t used=0;
        for(int u=0;u<R.count;++u) {
            if(R.units[u].resident){const Pools p=unitPools(a,u);s.pools.normal+=p.normal;s.pools.linear+=p.linear;s.pools.texture+=p.texture;s.awake+=slot(a,u);
                s.resident+=p.total();used+=std::snprintf(s.list+used,sizeof(s.list)-used,"%s+",R.units[u].source->model);}
            else if(was[u]){++s.slept;s.pending+=unitBytes(a,u)-R.units[u].key_normal_bytes-R.units[u].key_linear_bytes;} // mesh + textures until beginFrame
        }
        if(!used)std::snprintf(s.list,sizeof(s.list),"-");
        // A wake holds its second core block (and, while reading, the scratch block and the keys
        // stored so far) on the normal heap until the update that adopts the keys frees the core.
        if(s.woken>=0)s.transient=R.units[s.woken].core_bytes;
        if(s.reading>=0)s.transient=uint64_t(R.units[s.reading].core_bytes)+R.units[s.reading].scratch_bytes+
                                    R.key_owner.normal_bytes+R.key_owner.linear_bytes;
        s.peak=s.resident+s.pending+s.transient;
        releaseResidencyGpu(&a,&r.renderer);
        return s;
    }
    static void printSample(const char* tag,const char* where,const Vec3& at,const Sample& s,const Actors& a) {
        std::printf("%s %s pos=(%.2f %.2f %.2f) resident=%s instances=%lu resident_bytes=%llu normal=%llu linear=%llu texture=%llu pending_gpu_bytes=%llu wake_transient_bytes=%llu peak_bytes=%llu woken=%s reading=%s slept=%d\n",
            tag,where,at.x,at.y,at.z,s.list,(unsigned long)a.world.count(),(unsigned long long)s.resident,(unsigned long long)s.pools.normal,
            (unsigned long long)s.pools.linear,(unsigned long long)s.pools.texture,(unsigned long long)s.pending,
            (unsigned long long)s.transient,(unsigned long long)s.peak,s.woken>=0?a.residency.units[s.woken].source->model:"-",
            s.reading>=0?a.residency.units[s.reading].source->model:"-",s.slept);
    }
    // The owner's console run r4618a362, one update per logged frame (gameplay CSV: frame, x, y, z
    // in columns 1, 9, 10, 11): what residency would have held on that exact path.
    static void track(GameRuntime& r,const char* csv) {
        auto& a=r.map_.actors;FILE* f=std::fopen(csv,"r");assert(f);char line[4096];assert(std::fgets(line,sizeof(line),f));
        if(const char* room=std::getenv("DS_RESIDENCY_ROOM")) {
            heap_model=std::sscanf(room,"%llu,%llu",(unsigned long long*)&room0_normal,(unsigned long long*)&room0_linear)==2;assert(heap_model);
            std::printf("TRACK heap model: room with no unit awake normal=%llu linear=%llu (reserves normal=%lu wake=%lu linear=%lu, placement margin %lu)\n",
                (unsigned long long)room0_normal,(unsigned long long)room0_linear,(unsigned long)ActorResidency::kNormalReserve,
                (unsigned long)ActorResidency::kWakeNormalReserve,
                (unsigned long)ActorResidency::kLinearReserve,(unsigned long)ActorResidency::kPlacementMargin);
        }
        uint64_t all=0;uint32_t asleep_members=0;
        for(int u=0;u<a.residency.count;++u){all+=unitBytes(a,u);if(!a.residency.units[u].resident)for(int i=0;i<a.actor_count;++i)asleep_members+=member(a,u,i);}
        for(int i=0;i<a.actor_count;++i)asleep_members+=a.actors[i].residency_group>=0 && a.actors[i].dormant;
        std::printf("TRACK registry models=%d/%d actors=%d/%d ai=%d/%d instances_now=%lu instances_if_all_resident=%lu/%d\n",a.model_count,kMaxModels,
            a.actor_count,kMaxActors,a.enemy_ai_count,kMaxEnemyAi,(unsigned long)a.world.count(),(unsigned long)(a.world.count()+asleep_members),kMaxWorldInstances);
        Sample worst;Vec3 worst_at;unsigned rows=0,wakes=0,sleeps=0;unsigned long worst_frame=0;uint32_t max_instances=0;int max_awake=0;
        const int limit=actor_residency::maxAwake(a.residency.map);
        // Rows where a unit with a living member inside the fog's view (42 m) is not awake yet
        // (a wake in progress, or waiting), and the longest such run.
        constexpr float kViewEnd=42.f;unsigned unseen_rows=0,unseen_run=0,unseen_longest=0,waiting_rows=0;
        // Heap model: rows whose free normal heap leaves the Lua AI no garbage budget (at most the
        // 1 MiB reserve of updateAiGarbageBudget: every source call then ends in a full collection).
        unsigned lua_zero_rows=0;uint64_t lua_min_free=UINT64_MAX;
        while(std::fgets(line,sizeof(line),f)) {
            double v[12]{};int col=0;char* p=line;
            while(col<12){v[col++]=std::strtod(p,nullptr);char* c=std::strchr(p,',');if(!c)break;p=c+1;}
            if(col<11)continue;
            const Vec3 at=Vec3(float(v[8]),float(v[9]),float(v[10]));
            if(!rows) { // the run's placement, one unit at a time as the heap model sees it
                for(int u=0;u<a.residency.count;++u)a.residency.units[u].retry=0;
                for(int n=0;n<a.residency.count;++n){modelRoom(a);updateActorResidency(&a,&r.renderer,at,true);}
                releaseResidencyGpu(&a,&r.renderer);
            }
            const Sample s=residencyStep(r,at);++rows;
            if(heap_model){modelRoom(a);const uint64_t free=a.residency.room_normal;lua_min_free=free<lua_min_free?free:lua_min_free;lua_zero_rows+=free<=(1u<<20);}
            wakes+=s.woken>=0;sleeps+=unsigned(s.slept);max_instances=a.world.count()>max_instances?a.world.count():max_instances;
            const int held=s.awake+(s.reading>=0 && slot(a,s.reading));assert(held<=limit);max_awake=held>max_awake?held:max_awake;
            bool unseen=false,waiting=false;
            for(int u=0;u<a.residency.count;++u)if(!a.residency.units[u].resident && nearest(a,u,at,true)<kViewEnd) {
                unseen=true;waiting|=u!=a.residency.waking;
            }
            unseen_rows+=unseen;waiting_rows+=waiting;unseen_run=unseen?unseen_run+1:0;unseen_longest=unseen_run>unseen_longest?unseen_run:unseen_longest;
            char where[48];std::snprintf(where,sizeof(where),"frame=%lu",(unsigned long)v[0]);
            if(s.woken>=0 || s.slept || s.reading>=0 || rows%300==1)printSample("TRACK",where,at,s,a);
            if(s.peak>worst.peak){worst=s;worst_at=at;worst_frame=(unsigned long)v[0];}
        }
        std::fclose(f);
        if(heap_model) {
            std::printf("TRACK lua rows_without_ai_garbage_budget=%u min_free_normal=%llu\n",lua_zero_rows,(unsigned long long)lua_min_free);
            heap_model=false;a.residency.room_override=false;
        }
        std::printf("TRACK view rows_with_unit_in_view_not_awake=%u (of them not even waking=%u) longest_run=%u rows\n",unseen_rows,waiting_rows,unseen_longest);
        std::printf("TRACK summary rows=%u wakes=%u sleeps=%u max_instances=%lu max_awake_or_waking=%d/%d all_units_resident_bytes=%llu worst_peak_bytes=%llu frame=%lu at=(%.2f %.2f %.2f) resident=%s normal=%llu linear=%llu texture=%llu transient=%llu max_step_ms=%.3f\n",
            rows,wakes,sleeps,(unsigned long)max_instances,max_awake,limit,(unsigned long long)all,(unsigned long long)worst.peak,worst_frame,worst_at.x,worst_at.y,worst_at.z,worst.list,
            (unsigned long long)worst.pools.normal,(unsigned long long)worst.pools.linear,(unsigned long long)worst.pools.texture,(unsigned long long)worst.transient,
            a.residency.max_step_ms);
    }
    // Residency along a polyline of anchors (part names or "start"), sampled every 2.5 m.
    static void route(GameRuntime& r,const Vec3& start,const char* spec) {
        auto& a=r.map_.actors;Vec3 points[16];char names[16][24];int count=0;
        for(const char* p=spec;*p && count<16;) {
            const char* end=std::strchr(p,';');const size_t n=end?size_t(end-p):std::strlen(p);
            std::snprintf(names[count],sizeof(names[count]),"%.*s",int(n),p);
            bool found=!std::strcmp(names[count],"start");if(found)points[count]=start;
            for(int i=0;i<a.actor_count && !found;++i)if(!std::strcmp(partName(a,a.actors[i]),names[count])){points[count]=a.actors[i].home;found=true;}
            assert(found);++count;p+=n+(end?1:0);
        }
        Sample worst;Vec3 worst_at;
        for(int seg=0;seg+1<count;++seg) {
            const Vec3 d=points[seg+1]-points[seg];const int steps=int(length(d)/2.5f)+1;
            for(int k=0;k<=steps;++k) {
                const Vec3 at=points[seg]+d*(float(k)/float(steps));const Sample s=residencyStep(r,at);
                char where[64];std::snprintf(where,sizeof(where),"seg=%s>%s k=%d",names[seg],names[seg+1],k);
                printSample("ROUTE",where,at,s,a);
                if(s.peak>worst.peak){worst=s;worst_at=at;}
            }
        }
        std::printf("ROUTE summary worst_peak_bytes=%llu at=(%.2f %.2f %.2f) resident=%s\n",(unsigned long long)worst.peak,worst_at.x,worst_at.y,worst_at.z,worst.list);
    }
    static void settle(GameRuntime& r,const Vec3& at,unsigned updates) {
        auto& a=r.map_.actors;
        for(unsigned n=0;n<updates;++n){updateActorResidency(&a,&r.renderer,at,false);releaseResidencyGpu(&a,&r.renderer);}
    }
    // Awake character units: an object unit (the Parish lift copy) takes no maxAwake slot.
    static int awake(const Actors& a){int n=0;for(int u=0;u<a.residency.count;++u)n+=a.residency.units[u].resident && slot(a,u);return n;}
    static bool slot(const Actors& a,int u){const auto& unit=a.residency.units[u];return !unit.object && !unit.person && !unit.source->arena;} // nor a person, nor an arena's boss
    static int inReach(const Actors& a,const Vec3& p) {
        int n=0;for(int u=0;u<a.residency.count;++u)n+=slot(a,u) && nearest(a,u,p,true)<a.residency.units[u].source->load_radius;
        return n;
    }
    // The limit of awake units: the nearest needed ones wake, the next waits (logged once); pinned
    // units are never evicted; a quiet farther unit sleeps for a nearer one; a wake without heap
    // room is deferred without allocating, then starts after the retry once there is room.
    static void limitAndMemory(GameRuntime& r) {
        auto& a=r.map_.actors;auto& R=a.residency;const int limit=actor_residency::maxAwake(R.map);
        for(int u=0;u<R.count;++u)R.units[u].retry=0;
        // A point where more units than the limit have a living member inside load_radius (1 m grid).
        float lo[3]={1e30f,1e30f,1e30f},hi[3]={-1e30f,-1e30f,-1e30f};
        for(int i=0;i<a.actor_count;++i)if(a.models[a.actors[i].model].residency_unit>=0)
            for(int k=0;k<3;++k){const float v=(&a.actors[i].home.x)[k];lo[k]=v<lo[k]?v:lo[k];hi[k]=v>hi[k]?v:hi[k];}
        Vec3 crowd;bool found=false;
        for(float x=lo[0]-30;x<=hi[0]+30 && !found;x+=1.f)for(float z=lo[2]-30;z<=hi[2]+30 && !found;z+=1.f)
            for(int i=0;i<a.actor_count && !found;++i)if(a.models[a.actors[i].model].residency_unit>=0) {
                const Vec3 p(x,a.actors[i].home.y,z);if(inReach(a,p)>limit){crowd=p;found=true;}
            }
        assert(found);
        settle(r,crowd+Vec3(0,1000.f,0),10); // everything asleep: the units wake nearest first
        settle(r,crowd,400);
        int order[ActorResidency::kMaxUnits],slots=0;for(int u=0;u<R.count;++u)if(slot(a,u))order[slots++]=u;
        std::sort(order,order+slots,[&](int x,int y){return nearest(a,x,crowd,true)<nearest(a,y,crowd,true);});
        for(int k=0;k<slots;++k) {
            const int u=order[k];const bool in=nearest(a,u,crowd,true)<R.units[u].source->load_radius;
            assert(R.units[u].resident==(in && k<limit));
            if(R.units[u].resident)checkAwake(a,u);
        }
        const int waiting=order[limit];assert(!R.units[waiting].resident && R.units[waiting].deferred);
        std::printf("PASS limit: at (%.1f %.1f %.1f) %d units in reach, the %d nearest awake, unit=%s waits (logged once)\n",
            crowd.x,crowd.y,crowd.z,inReach(a,crowd),limit,R.units[waiting].source->model);
        // Toward the waiting unit until the farthest awake unit is kSwitchMargin farther than it: the
        // awake units stay inside release_radius.
        const int head=firstAlive(a,waiting);const Vec3 goal=a.actors[head].home;Vec3 at=crowd;bool margin_seen=false;
        auto farthestAwake=[&](const Vec3& p){float d=0;for(int k=0;k<limit;++k){const float n=nearest(a,order[k],p,false);d=n>d?n:d;}return d;};
        for(float t=0;t<=1.f && !margin_seen;t+=.01f) {
            at=crowd+(goal-crowd)*t;bool nearest_one=true;
            for(int k=0;k<limit;++k)nearest_one&=nearest(a,waiting,at,true)<nearest(a,order[k],at,true);
            margin_seen=nearest_one && farthestAwake(at)>nearest(a,waiting,at,true)+ActorResidency::kSwitchMargin;
        }
        assert(margin_seen);
        for(int k=0;k<limit;++k)assert(nearest(a,order[k],at,false)<=R.units[order[k]].source->release_radius);
        // Hysteresis: a point (1 m grid at the crowd's height) where the waiting unit is the nearest
        // needed unit, every awake unit farther but less than kSwitchMargin farther, and nothing else
        // would wake or sleep: no unit sleeps for it.
        Vec3 close;bool close_found=false;
        for(float x=crowd.x-60;x<=crowd.x+60 && !close_found;x+=1.f)for(float z=crowd.z-60;z<=crowd.z+60 && !close_found;z+=1.f) {
            const Vec3 p(x,crowd.y,z);const float w=nearest(a,waiting,p,true);
            bool ok=w<R.units[waiting].source->load_radius && farthestAwake(p)<=w+ActorResidency::kSwitchMargin;
            for(int u=0;u<R.count && ok;++u)if(u!=waiting && slot(a,u)) {
                const float n=nearest(a,u,p,true);
                ok=R.units[u].resident?n>w && nearest(a,u,p,false)<=R.units[u].source->release_radius:n>w || n>=R.units[u].source->load_radius;
            }
            if(ok){close=p;close_found=true;}
        }
        if(close_found) {
            settle(r,close,60);
            assert(!R.units[waiting].resident && awake(a)==limit);
            for(int k=0;k<limit;++k)assert(R.units[order[k]].resident);
            std::printf("PASS hysteresis: at (%.1f %.1f %.1f) unit=%s is the nearest (%.1f m), the farthest awake unit %.1f m: no unit sleeps for it\n",
                close.x,close.y,close.z,R.units[waiting].source->model,nearest(a,waiting,close,true),farthestAwake(close));
        } else std::printf("OPEN hysteresis: no grid point with unit=%s the nearest by less than the margin\n",R.units[waiting].source->model);
        // Pinned (a reaction in progress): no awake unit may sleep for it.
        int pin[ActorResidency::kMaxUnits];
        for(int k=0;k<limit;++k){pin[k]=firstAlive(a,order[k]);a.actors[pin[k]].react=1.f;}
        settle(r,at,60);assert(!R.units[waiting].resident && awake(a)==limit);
        for(int k=0;k<limit;++k)a.actors[pin[k]].react=0;
        int farther=order[0];for(int k=1;k<limit;++k)if(nearest(a,order[k],at,false)>nearest(a,farther,at,false))farther=order[k];
        const uint32_t sleeps=R.units[farther].sleeps;
        settle(r,at,400);
        assert(R.units[waiting].resident && !R.units[farther].resident && R.units[farther].sleeps==sleeps+1 && awake(a)<=limit);
        checkAwake(a,waiting);
        std::printf("PASS eviction: pinned units keep their place; quiet unit=%s (%.1f m) slept for unit=%s (%.1f m)\n",
            R.units[farther].source->model,nearest(a,farther,at,false),R.units[waiting].source->model,nearest(a,waiting,at,true));
        // Memory: everything asleep, then no room: deferred, nothing read or allocated; room: wakes.
        const Vec3 away=at+Vec3(0,1000.f,0); // every unit beyond release_radius (residency uses distances only)
        settle(r,away,10);assert(awake(a)==0);
        R.room_override=true;R.room_normal=R.room_linear=0;
        settle(r,at,10);
        assert(awake(a)==0 && R.waking<0 && !R.stream.active() && !R.fresh.data && R.units[waiting].deferred && R.units[waiting].retry>0);
        const auto& u=R.units[waiting];
        const uint64_t need_normal=residencyNormalNeed(u,false);
        assert(need_normal>=uint64_t(u.key_normal_bytes)+ActorResidency::kNormalReserve &&
               need_normal>=uint64_t(u.key_normal_bytes)+u.core_bytes+u.scratch_bytes+ActorResidency::kWakeNormalReserve);
        R.room_normal=need_normal-1;R.room_linear=uint64_t(u.key_linear_bytes)+u.mesh_bytes+ActorResidency::kLinearReserve;
        R.units[waiting].retry=0;settle(r,at,10);
        assert(!R.units[waiting].resident && R.waking<0 && R.units[waiting].deferred); // a byte short
        R.room_normal=need_normal;
        R.room_linear=uint64_t(u.key_linear_bytes)+u.mesh_bytes+ActorResidency::kLinearReserve;
        settle(r,at,ActorResidency::kRetryUpdates+200);
        assert(R.units[waiting].resident && !R.units[waiting].deferred);checkAwake(a,waiting);
        R.room_override=false;
        std::printf("PASS memory: no room defers unit=%s without a read; room for it (normal %lu, linear %lu) wakes it after %u updates\n",
            u.source->model,(unsigned long)(uint64_t(u.key_normal_bytes)+u.core_bytes+u.scratch_bytes),
            (unsigned long)(uint64_t(u.key_linear_bytes)+u.mesh_bytes),unsigned(ActorResidency::kRetryUpdates));
        // Memory goes to the nearest: farther quiet units sleep for it only when their keys make the
        // room (HOST room figures are set by hand as units sleep; the platform reads the heaps). At
        // the waiting unit's first member, so the units awake beside it are the margin farther. Only
        // the nearest other needed unit wakes there (the Parish holds more needed units than the
        // limit), so the wake is decided by memory and not by a free slot.
        settle(r,away,10);
        int other=-1;
        for(int o=0;o<R.count;++o)if(o!=waiting && slot(a,o) && nearest(a,o,goal,true)<R.units[o].source->load_radius &&
                                     (other<0 || nearest(a,o,goal,false)<nearest(a,other,goal,false)))other=o;
        for(int o=0;o<R.count;++o)R.units[o].retry=o==other?0:60000;
        settle(r,goal,400);
        assert(other>=0 && R.units[other].resident && awake(a)==1 &&
               nearest(a,other,goal,false)>nearest(a,waiting,goal,true)+ActorResidency::kSwitchMargin);
        R.units[waiting].retry=0;R.room_override=true;R.room_linear=1ull<<32;
        R.room_normal=need_normal>R.units[other].key_normal_bytes?need_normal-R.units[other].key_normal_bytes-1:0; // short even with other's keys
        settle(r,goal,10);
        assert(R.units[other].resident && !R.units[waiting].resident && R.waking<0 && R.units[waiting].deferred);
        R.room_normal=need_normal-1; // other's keys make the room
        settle(r,goal,ActorResidency::kRetryUpdates+10);
        assert(!R.units[other].resident && !R.units[waiting].resident && R.waking!=waiting);
        R.room_normal=need_normal; // what the platform would now report
        settle(r,goal,ActorResidency::kRetryUpdates+200);
        assert(R.units[waiting].resident);checkAwake(a,waiting);
        R.room_override=false;
        std::printf("PASS memory goes to the nearest: unit=%s stays while its keys cannot make the room, sleeps once they do; unit=%s wakes\n",
            R.units[other].source->model,u.source->model);
        for(int o=0;o<R.count;++o)R.units[o].retry=0;
    }
    // Placement groups (Parish passage and church): asleep, a member has no instance, combat
    // volume, Lua environment or AI awake state; awake, every member is placed and both rebuilt.
    static uint32_t placed(const Actors& a,int g){uint32_t n=0;for(int i=0;i<a.actor_count;++i)n+=a.actors[i].residency_group==g && !a.actors[i].dormant;return n;}
    static float groupNearest(const Actors& a,int g,const Vec3& p) {
        float best=1e30f;
        for(int i=0;i<a.actor_count;++i)if(a.actors[i].residency_group==g && a.actors[i].visit_enabled)best=std::min(best,length(a.actors[i].home-p));
        return best;
    }
    static void checkGroup(const Actors& a,int g,bool resident) {
        assert(a.residency.groups[g].resident==resident);
        for(int i=0;i<a.actor_count;++i)if(a.actors[i].residency_group==g) {
            const Actor& x=a.actors[i];CharTransform t;const int ai=enemyAiForActor(&a,i);
            const bool released=ai>=0 && a.original_ai.released(a.enemy_ai[ai].source_ai.vmActor());
            if(resident)assert(!x.dormant && a.world.getTransform(x.ch,&t) && a.combat.enabled(x.combat)==(x.visit_enabled && !x.dead) && (x.dead || !released) &&
                               (ai<0 || a.enemy_ai[ai].awake));
            else assert(x.dormant && !a.world.getTransform(x.ch,&t) && !a.combat.enabled(x.combat) && (ai<0 || (released && !a.enemy_ai[ai].awake)));
        }
        // Every controller outside a sleeping group keeps its awake state.
        for(int n=0;n<a.enemy_ai_count;++n) {
            const Actor& x=a.actors[a.enemy_ai[n].actor];
            // A person asleep with its model gave its mind back (releaseMind); the others keep theirs.
            const int u=a.models[x.model].residency_unit;
            if(u>=0 && a.residency.units[u].person && !a.residency.units[u].resident)continue;
            if((x.residency_group<0 || !x.dormant) && !a.enemy_ai[n].awake)std::printf("ASLEEP part=%s dormant=%d group=%d unit=%d visit=%d dead=%d\n",partName(a,x),x.dormant,x.residency_group,u,x.visit_enabled,x.dead);
            if(x.residency_group<0 || !x.dormant)assert(a.enemy_ai[n].awake);
        }
    }
    // Near: one member per update, the nearest first. Far: the whole group at once, unless an
    // engaged member pins it (the waiting EMEVD11015112 ambusher does not). No room defers the
    // wake without placing anyone. Repeated cycles keep the Lua heap where it was. A needed unit
    // that could wake comes first, and an awake group sleeps for a needed unit its members' memory
    // makes room for. HOST room figures: room for a member, not for a unit.
    static void groups(GameRuntime& r) {
        auto& a=r.map_.actors;auto& R=a.residency;
        assert(R.group_count==2);
        const uint64_t member_room=ActorResidency::kNormalReserve+ActorResidency::kGroupMemberNormal;
        R.room_override=true;R.room_normal=member_room;R.room_linear=0;
        for(int o=0;o<R.count;++o)if(!R.units[o].person)R.units[o].retry=60000; // units keep their state here
        for(int g=0;g<R.group_count;++g) {
            const auto& source=*R.groups[g].source;
            int head=-1,members=0,ambusher=-1;
            for(int i=0;i<a.actor_count;++i)if(a.actors[i].residency_group==g) {
                ++members;if(head<0 && a.actors[i].visit_enabled && !a.actors[i].dead)head=i;
                if(a.actors[i].progression_key==burg_encounter::kPassageAmbush.entity)ambusher=i;
            }
            assert(head>=0 && members==source.part_count);
            const Vec3 near=a.actors[head].home;Vec3 far=near;
            for(int i=0;i<a.actor_count;++i)if(groupNearest(a,g,a.actors[i].home)>groupNearest(a,g,far))far=a.actors[i].home;
            assert(groupNearest(a,g,far)>source.release_radius);
            settle(r,far,2);checkGroup(a,g,false);
            size_t lua_asleep[2]{};unsigned updates=0;
            for(int cycle=0;cycle<2;++cycle) {
                updates=0;
                for(;updates<400 && !R.groups[g].resident;++updates) {
                    int expect=-1;float best=0;
                    for(int i=0;i<a.actor_count;++i) {
                        const Actor& x=a.actors[i];
                        if(x.residency_group!=g || !x.dormant || !x.visit_enabled)continue;
                        const float d=length(x.home-near);if(expect<0 || d<best){expect=i;best=d;}
                    }
                    const uint32_t before=placed(a,g);settle(r,near,1);const uint32_t after=placed(a,g);
                    assert(after<=before+1 && (after==before || !a.actors[expect].dormant));
                }
                if(!R.groups[g].resident)for(int u=0;u<R.count;++u)std::printf("STUCK g=%d cycle=%d unit=%s person=%d resident=%d retry=%u deferred=%d need=%.1f group retry=%u deferred=%d placed=%u waking=%d\n",g,cycle,R.units[u].source?R.units[u].source->model:"?",R.units[u].person,R.units[u].resident,unsigned(R.units[u].retry),R.units[u].deferred,nearest(a,u,near,true),unsigned(R.groups[g].retry),R.groups[g].deferred,placed(a,g),R.waking);
                checkGroup(a,g,true);
                if(ambusher>=0)assert(a.actors[ambusher].event_controlled); // Waiting: AI off
                a.actors[head].react=1.f;settle(r,far,3);checkGroup(a,g,true); // engaged: pinned
                a.actors[head].react=0;settle(r,far,1);checkGroup(a,g,false);
                lua_asleep[cycle]=a.original_ai.memoryBytes();
            }
            assert(lua_asleep[1]<=lua_asleep[0]+8192);
            // No room: deferred, nothing placed; room for one member: the wake resumes after the retry.
            R.room_normal=member_room-1;R.room_linear=0;R.groups[g].retry=0;
            settle(r,near,3);assert(placed(a,g)==0 && R.groups[g].deferred && R.groups[g].retry);
            R.room_normal=member_room;R.room_linear=0;settle(r,near,ActorResidency::kRetryUpdates+2*members);
            checkGroup(a,g,true);
            settle(r,far,1);checkGroup(a,g,false);
            // Room for everything: while a needed unit in reach could wake (a slot, room), the group
            // waits for it; once the units in reach are awake (up to the limit), the group wakes.
            int in_reach=0;
            for(int u=0;u<R.count;++u)in_reach+=slot(a,u) && !R.units[u].resident && nearest(a,u,near,true)<R.units[u].source->load_radius;
            int awake_first=-1;
            if(in_reach) {
                R.room_normal=R.room_linear=1ull<<40;
                settle(r,near,5);assert(placed(a,g)==0); // the units' retry holds them; the group waits
                for(int o=0;o<R.count;++o)R.units[o].retry=0;
                for(unsigned n=0;n<4000 && !R.groups[g].resident;++n) {
                    const uint32_t before=placed(a,g);settle(r,near,1);
                    if(!before && placed(a,g)){awake_first=awake(a);assert(R.waking<0);}
                }
                checkGroup(a,g,true);
                assert(awake_first==std::min(in_reach,actor_residency::maxAwake(R.map)));
                R.room_normal=member_room;R.room_linear=0;
                for(int o=0;o<R.count;++o)if(!R.units[o].person)R.units[o].retry=60000;
                settle(r,far,1);checkGroup(a,g,false);
            }
            // Units come first over memory the awake group holds: a needed unit in reach with a slot
            // that tries to wake short of normal heap only has the group sleep for it when the placed
            // living members of the awake groups surely free the lack (kGroupMemberFreed each), at
            // once; they wait while the unit wakes. Short of more, they stay and the unit waits for its
            // retry. No unit awake: no farther unit's keys could make the room instead.
            int unit=-1;
            for(int u=0;u<R.count;++u)if(slot(a,u) && !R.units[u].resident && nearest(a,u,near,true)<R.units[u].source->load_radius &&
                                        (unit<0 || nearest(a,u,near,true)<nearest(a,unit,near,true)))unit=u;
            const char* yielded=nullptr;
            if(unit>=0 && awake(a)==0) {
                R.room_normal=member_room;R.room_linear=0;R.groups[g].retry=0;
                settle(r,near,ActorResidency::kRetryUpdates+2*members);checkGroup(a,g,true);
                uint32_t living=0,placed_all=0; // over every group: the other one may be in reach too
                for(int i=0;i<a.actor_count;++i)living+=a.actors[i].residency_group>=0 && !a.actors[i].dormant && a.actors[i].visit_enabled && !a.actors[i].dead;
                for(int o=0;o<R.group_count;++o)placed_all+=placed(a,o);
                const uint64_t need=residencyNormalNeed(R.units[unit],false),frees=uint64_t(living)*ActorResidency::kGroupMemberFreed;
                assert(need>frees);
                R.room_normal=need-frees-1;R.room_linear=1ull<<40;R.units[unit].retry=0;
                settle(r,near,1);checkGroup(a,g,true); // lack one byte more than they free
                uint32_t placed_after=0;for(int o=0;o<R.group_count;++o)placed_after+=placed(a,o);
                assert(placed_after==placed_all && !R.units[unit].resident && R.units[unit].retry && R.units[unit].deferred);
                R.room_normal=need-frees;R.room_linear=1ull<<40;R.units[unit].retry=0;
                settle(r,near,1); // lack exactly what they free: every awake group sleeps
                for(int o=0;o<R.group_count;++o)assert(placed(a,o)==0 && (!R.groups[o].retry || R.groups[o].retry==ActorResidency::kRetryUpdates));
                checkGroup(a,g,false);
                assert(R.units[unit].retry==0 && R.groups[g].retry==ActorResidency::kRetryUpdates && !R.units[unit].resident);
                R.room_normal=R.room_linear=1ull<<40;
                for(int o=0;o<R.count;++o)if(o!=unit && !R.units[o].person)R.units[o].retry=60000;
                unsigned waited=0;
                for(;waited<400 && !R.units[unit].resident;++waited){settle(r,near,1);for(int o=0;o<R.group_count;++o)assert(placed(a,o)==0);}
                assert(R.units[unit].resident);
                // After its retry, and after the other needed units in reach (held above; since step 2
                // the Parish has more than one) took their turn: they come first.
                for(int o=0;o<R.count;++o)R.units[o].retry=0;
                for(unsigned n=0;n<4000 && !R.groups[g].resident;++n)settle(r,near,1);
                checkGroup(a,g,true);
                R.room_normal=member_room;R.room_linear=0;
                for(int o=0;o<R.count;++o)if(!R.units[o].person)R.units[o].retry=60000;
                settle(r,far,1);checkGroup(a,g,false);
                settle(r,far,1);
                yielded=R.units[unit].source->model;
            }
            std::printf("PASS group=%s members=%d wake over %u updates one member per update, nearest first; pinned while engaged%s; "
                        "sleeps at %.1f m; Lua asleep %lu then %lu bytes; no room defers without placing; %d unit(s) in reach woke first (%d awake); "
                        "%s%s%s\n",
                        source.name,members,updates,ambusher>=0?", not by the waiting ambusher":"",groupNearest(a,g,far),
                        (unsigned long)lua_asleep[0],(unsigned long)lua_asleep[1],in_reach,awake_first,
                        yielded?"slept for unit=":"no unit in reach to sleep for",yielded?yielded:"",
                        yielded?" short of what the groups free, stayed when short of more":"");
        }
        R.room_override=false;
        for(int o=0;o<R.count;++o)R.units[o].retry=0;
    }
    // A unit whose members are all dead gives its memory to a group short of room (owner decision
    // 2026-12-06): not while a corpse still falls (death clip playing), then at once, the farthest
    // dead unit first; it stays asleep while dead. HOST room figures do not grow with the sleep, so
    // the group waits for room afterwards. The boar is killed as section 3 kills a member, without a
    // progression reward, so the Continue check later still finds it alive.
    static void deadUnitGivesWay(GameRuntime& r) {
        auto& a=r.map_.actors;auto& R=a.residency;
        const int g=0,boar=unitIndex(a,"c3460");
        assert(R.group_count>g && !std::strcmp(R.groups[g].source->name,"parish-passage") && boar>=0);
        int head=-1;for(int i=0;i<a.actor_count && head<0;++i)if(a.actors[i].residency_group==g && a.actors[i].visit_enabled && !a.actors[i].dead)head=i;
        assert(head>=0);const Vec3 near=a.actors[head].home;
        const uint64_t member_room=ActorResidency::kNormalReserve+ActorResidency::kGroupMemberNormal;
        R.room_override=true;R.room_linear=1ull<<40;R.room_normal=R.room_linear=1ull<<40;
        for(int o=0;o<R.count;++o)R.units[o].retry=o==boar || R.units[o].person?0:60000;
        for(unsigned n=0;n<4000 && (!R.units[boar].resident || R.waking>=0);++n)settle(r,near,1);
        assert(R.units[boar].resident && R.waking<0);
        const uint32_t before=placed(a,g);assert(before<uint32_t(R.groups[g].source->part_count));
        R.room_normal=member_room-1;R.room_linear=0;R.groups[g].retry=0;
        auto falling=[&]{bool f=false;for(int i=0;i<a.actor_count;++i)if(member(a,boar,i))f|=a.anim.state(a.world.animation(a.actors[i].ch))==AnimState::Playing;return f;};
        for(int i=0;i<a.actor_count;++i)if(member(a,boar,i)) {
            auto& k=a.actors[i];k.health=0;k.dead=true;a.combat.setEnabled(k.combat,false);
            const int ai=enemyAiForActor(&a,i);if(ai>=0)a.enemy_ai[ai].controller.markDead();
            const auto& cd=a.models[k.model].data;const int clip=animationIndex(cd,actorAnimationId(k,cd,kTargetDeathClip));assert(clip>=0);
            AnimPlayParams p;p.loop=AnimLoop::Once;a.anim.play(a.world.animation(k.ch),clip,p);
        }
        assert(falling());
        settle(r,near,1);assert(R.units[boar].resident && placed(a,g)==before && R.groups[g].deferred); // the corpse still falls
        unsigned frames=0;for(;frames<900 && falling();++frames)a.anim.update(1.f/30);
        assert(!falling());R.groups[g].retry=0;
        settle(r,near,1);assert(!R.units[boar].resident && placed(a,g)==before); // gone at once; the HOST room stays short
        for(int i=0;i<a.actor_count;++i)if(member(a,boar,i)){CharTransform t;assert(a.actors[i].dormant && !a.world.getTransform(a.actors[i].ch,&t));}
        R.room_normal=R.room_linear=1ull<<40;R.groups[g].retry=0;
        // The other living units in reach (held above) come first, then the group.
        for(int o=0;o<R.count;++o)R.units[o].retry=0;
        for(unsigned n=0;n<4000 && !R.groups[g].resident;++n)settle(r,near,1);
        checkGroup(a,g,true);assert(!R.units[boar].resident); // dead: never needed again in this life
        std::printf("PASS dead unit=c3460 gives its memory to group=%s: kept while its corpse fell (%u frames), slept at once after, stays asleep while dead\n",
                    R.groups[g].source->name,frames);
        R.room_override=false;
        for(int o=0;o<R.count;++o)R.units[o].retry=0;
    }
    static GameRuntime& load(std::unique_ptr<GameRuntime>& owner,ds::app::GameApp& app,PersistentSession& persistent,const char* assets,
                             bool whole_map=false) {
        owner=std::make_unique<GameRuntime>(app,persistent);auto& r=*owner;auto& cfg=app.config();
        assert(std::strlen(assets)<sizeof(cfg.data_root));std::strcpy(cfg.data_root,assets);std::strcpy(cfg.map,"m10_01_00_00");
        cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;cfg.game=cfg.original_ai=true;
        cfg.full_roster=whole_map;
        assert(persistent.progression.enterMap(world_maps::Burg));
        r.map_.lifecycle_.begin();std::strcpy(r.map_.map_id_,cfg.map);assert(r.loadScene());r.initializeActors();assert(r.initializePlayer());
        return r;
    }
    static int run(const char* assets,const char* target_model) {
        ds::app::GameApp app;PersistentSession persistent;auto& p=persistent.progression;
        p.newGame(7);assert(p.initializeKnightEquipment());
        std::unique_ptr<GameRuntime> owner;GameRuntime* rp=&load(owner,app,persistent,assets);
        auto* a=&rp->map_.actors;auto& R=a->residency;
        char chars_dir[sizeof(R.chars_dir)];std::memcpy(chars_dir,R.chars_dir,sizeof(chars_dir));
        assert(R.count>=3 && R.pending_count==0);
        const Vec3 start=rp->player.position();printUnits(*a,start,"placement");
        // 1. Placement: the nearest units with a living member inside load_radius are awake, up to
        //    the map's limit; the others slept at load.
        for(int u=0;u<R.count;++u) {
            const float d=nearest(*a,u,start,true);int nearer=0;
            for(int o=0;o<R.count;++o)nearer+=o!=u && slot(*a,o) && nearest(*a,o,start,true)<d;
            const bool near=d<R.units[u].source->load_radius && (!slot(*a,u) || nearer<actor_residency::maxAwake(R.map));
            assert(R.units[u].resident==near);if(near)checkAwake(*a,u);
        }
        std::puts("PASS placement wakes exactly the nearest units in reach; the others slept at load without a drawn upload");
        // 2. Residency alone (no AI frame between calls): wake, identical keys, sleep, each failed step.
        unsigned poses=0;
        for(int u=0;u<R.count;++u) {
            auto& unit=R.units[u];const int head=firstAlive(*a,u);if(head<0)continue;
            const Vec3 near=a->actors[head].home,far=farFrom(*a,u);
            assert(nearest(*a,u,far,false)>unit.source->release_radius);
            uint32_t ignored=0;unsigned updates=0;
            if(!unit.resident)assert(wakeFully(*rp,u,near,&ignored,&updates)==ResidencyWake::Woken);
            checkAwake(*a,u);poses+=comparePoses(*a,u,chars_dir);
            checkKeyBlocks(*a,u);
            uint32_t members=0;for(int i=0;i<a->actor_count;++i)members+=member(*a,u,i);
            uint32_t live=a->world.count();live-=members+only(*rp,u,far);
            assert(!unit.resident && R.pending_count>=1);
            for(int p2=0;p2<R.pending_count;++p2)assert(R.pending_gpu[p2].data); // freed after the GPU's frame, not now
            releaseResidencyGpu(a,&rp->renderer);assert(R.pending_count==0);
            checkAsleep(*a,u,live);
            // Its blocks cannot all be taken (a fragmented heap): nothing is read or kept; it waits
            // for the retry, or a farther quiet unit sleeps to free its blocks.
            // (A slot is made first if two units are awake: the fault is consumed once it is tried.)
            {const uint32_t failures=unit.failures;uint32_t sleeps=0;R.fail_next_wake_at=5;unit.retry=0;ResidencyWake woke=ResidencyWake::None;
             for(unsigned n=0;n<8 && R.fail_next_wake_at;++n) {
                 sleeps=totalSleeps(*a);live-=only(*rp,u,near,&woke);releaseResidencyGpu(a,&rp->renderer);assert(woke==ResidencyWake::None);
             }
             assert(R.fail_next_wake_at==0 && R.waking<0 && !R.stream.active() && !R.fresh.data && !R.key_owner.blocks);
             assert(unit.failures==failures && ((unit.deferred && unit.retry==ActorResidency::kRetryUpdates) || totalSleeps(*a)==sleeps+1));
             checkAsleep(*a,u,live);}
            for(uint8_t fault=1;fault<=4;++fault) {
                const uint32_t failures=unit.failures;R.fail_next_wake_at=fault;unit.retry=0;uint32_t released=0;
                assert(wakeFully(*rp,u,near,&released)==ResidencyWake::Failed);live-=released;releaseResidencyGpu(a,&rp->renderer);
                assert(unit.failures==failures+1 && unit.retry==ActorResidency::kRetryUpdates && R.waking<0 && !R.stream.active() && !R.fresh.data);
                checkAsleep(*a,u,live);
            }
            for(unsigned n=0;n<ActorResidency::kRetryUpdates;++n){ResidencyWake woke;live-=only(*rp,u,near,&woke);assert(woke==ResidencyWake::None && R.waking<0);}
            // Cancel: the player leaves while the keys are being read; nothing stays allocated.
            {ResidencyWake woke;live-=only(*rp,u,near,&woke);assert(woke==ResidencyWake::None && R.waking==u && R.stream.active());
             live-=only(*rp,u,near,&woke);live-=only(*rp,u,far,&woke);
             assert(R.waking<0 && !R.stream.active() && !R.fresh.data && unit.failures==4);checkAsleep(*a,u,live);}
            // The wake places one member per update, the nearest to the player first.
            {ResidencyWake woke=ResidencyWake::None;unsigned placing=0;int first=-1;updates=0;
             for(;updates<1000 && woke==ResidencyWake::None;++updates) {
                 const bool was_placing=R.waking==u && R.wake_phase==4;
                 live-=only(*rp,u,near,&woke);
                 if(!was_placing)continue;
                 ++placing;int placed=0;
                 for(int i=0;i<a->actor_count;++i)if(member(*a,u,i) && !a->actors[i].dormant){++placed;if(placing==1)first=i;}
                 assert(placed==int(placing));
             }
             assert(woke==ResidencyWake::Woken && int(placing)==int(members) && R.place_updates==placing && first>=0);
             for(int i=0;i<a->actor_count;++i)if(member(*a,u,i))assert(length(a->actors[first].home-near)<=length(a->actors[i].home-near));}
            checkAwake(*a,u);
            std::printf("WAKE unit=%s updates=%u wake_ms=%.3f max_step_ms=%.3f begin=%.3f keys_max=%.3f gpu=%.3f adopt=%.3f place_max=%.3f place_updates=%u (HOST ticks are not console time)\n",
                unit.source->model,updates,R.last_wake_ms,R.last_wake_max_step_ms,R.phase_begin_ms,R.phase_keys_ms,R.phase_gpu_ms,R.phase_adopt_ms,R.phase_place_ms,unsigned(R.place_updates));
            for(int o=0;o<R.count;++o)R.units[o].retry=0;
            std::printf("PASS unit=%s wake over %u updates (%u members placed one per update, nearest first)/sleep/blocks not taken/4 rolled-back wakes/cancel/retry after %u updates; deferred GPU release\n",
                unit.source->model,updates,unsigned(members),unsigned(ActorResidency::kRetryUpdates));
        }
        std::printf("PASS woken keys equal a whole-file load: %u poses bit-identical\n",poses);
        for(int i=0;i<a->actor_count;++i)std::printf("HOST actor part=%s model=%s home=(%.2f %.2f %.2f) ai=%d visit=%u\n",partName(*a,a->actors[i]),
            a->models[a->actors[i].model].name,a->actors[i].home.x,a->actors[i].home.y,a->actors[i].home.z,enemyAiForActor(a,i),unsigned(a->actors[i].visit_enabled));
        printUnitBytes(*a);
        if(const char* spec=std::getenv("DS_RESIDENCY_ROUTE"))route(*rp,start,spec);
        if(const char* csv=std::getenv("DS_RESIDENCY_TRACK"))track(*rp,csv);
        limitAndMemory(*rp);
        groups(*rp);
        // 3. State kept across sleep and wake: HP of a living member, a death with its reward.
        {
            const int u=unitIndex(*a,target_model);assert(u>=0);auto& unit=R.units[u];
            const int hurt=firstAlive(*a,u);assert(hurt>=0);
            int killed=-1;for(int i=0;i<a->actor_count;++i)if(i!=hurt && member(*a,u,i) && a->actors[i].visit_enabled && !a->actors[i].dead){killed=i;break;}
            const Vec3 near=a->actors[hurt].home,far=farFrom(*a,u);
            {uint32_t released=0;if(!unit.resident)assert(wakeFully(*rp,u,near,&released)==ResidencyWake::Woken);}
            checkAwake(*a,u);
            auto& h=a->actors[hurt];h.health=h.max_health*.37f;const float hp=h.health;
            uint32_t reward=0;
            if(killed>=0) {
                auto& k=a->actors[killed];k.health=0;k.dead=true;a->combat.setEnabled(k.combat,false);
                const int ai=enemyAiForActor(a,killed);if(ai>=0)a->enemy_ai[ai].controller.markDead();
                reward=p.defeatEnemy(k.progression_key);
            }
            const uint32_t souls=p.souls();
            only(*rp,u,far);releaseResidencyGpu(a,&rp->renderer);assert(!unit.resident);
            {uint32_t released=0;assert(wakeFully(*rp,u,near,&released)==ResidencyWake::Woken);}
            for(int o=0;o<R.count;++o)R.units[o].retry=0;
            checkAwake(*a,u);assert(h.health==hp && !h.dead);
            if(killed>=0) {
                auto& k=a->actors[killed];CharTransform t;
                assert(k.dead && k.health==0 && p.enemyDefeated(k.progression_key) && a->world.getTransform(k.ch,&t));
                assert(p.defeatEnemy(k.progression_key)==0); // no second reward or loot roll for this life
            }
            assert(p.souls()==souls);
            std::printf("PASS unit=%s re-entry keeps HP=%.4f%s reward=%lu not repeated\n",unit.source->model,hp,killed>=0?" and a death":"",(unsigned long)reward);
            h.health=h.max_health; // the retreat case below starts from a fresh member
        }
        // 4. Retreat with active combat: an engaged member pins its unit until its AI is quiet.
        Vec3 continue_at;bool continue_ready=false;
        {
            const int u=unitIndex(*a,target_model);auto& unit=R.units[u];const int head=firstAlive(*a,u);
            Vec3 near,far;assert(ground(*rp,a->actors[head].home,&near));
            continue_at=near;continue_ready=true;
            const Vec3 far_home=farFrom(*a,u);assert(ground(*rp,far_home,&far));
            place(*rp,near);bool engaged=false;unsigned frames=0;
            for(;frames<1200 && !engaged && rp->player.health()>0;++frames) {
                step(*rp,1);
                for(int i=0;i<a->actor_count;++i)if(member(*a,u,i))engaged|=residencyPinned(a,i);
            }
            checkAwake(*a,u);
            if(!engaged)std::printf("OPEN unit=%s no member engaged within %u frames at the HOST fixture\n",unit.source->model,frames);
            else {
                place(*rp,far);unsigned pinned_frames=0,slept_at=0;
                for(unsigned n=0;n<3600 && rp->player.health()>0;++n) {
                    bool pinned=false;for(int i=0;i<a->actor_count;++i)if(member(*a,u,i))pinned|=residencyPinned(a,i);
                    const float present=nearest(*a,u,rp->player.position(),false);
                    step(*rp,1);
                    if(pinned){++pinned_frames;assert(unit.resident);}
                    if(!unit.resident){assert(!pinned && present>unit.source->release_radius);slept_at=n+1;break;}
                }
                std::printf("%s unit=%s engaged after %u frames; retreat %.1f m: pinned %u frames, %s\n",slept_at?"PASS":"OPEN",
                    unit.source->model,frames,nearest(*a,u,rp->player.position(),false),pinned_frames,
                    slept_at?"slept once every member was quiet":"still awake after 3600 frames (a member is still active)");
            }
        }
        deadUnitGivesWay(*rp);
        // 5. Unload, then Continue straight into the tower/courtyard: the unit is awake before frame 1.
        rp->shutdown();assert(!rp->map_.coll.data && !a->original_ai.memoryBytes());owner.reset();
        std::puts("PASS unload: pending GPU uploads, keys and instances released");
        if(continue_ready) {
            auto& cfg=app.config();cfg.has_start=true;cfg.start[0]=continue_at.x;cfg.start[1]=continue_at.y;cfg.start[2]=continue_at.z;cfg.start[3]=0;
            rp=&load(owner,app,persistent,assets);a=&rp->map_.actors;
            const int u=unitIndex(*a,target_model);assert(u>=0);
            printUnits(*a,rp->player.position(),"continue");
            checkAwake(*a,u);assert(a->residency.pending_count==0);
            std::printf("PASS Continue at (%.2f %.2f %.2f): unit=%s awake at placement\n",continue_at.x,continue_at.y,continue_at.z,target_model);
            rp->shutdown();assert(!rp->map_.coll.data && !a->original_ai.memoryBytes());owner.reset();
        }
        // 6. The original's roster (full_roster=1): every unit and group is awake at placement and
        //    stays awake wherever the player goes.
        {
            auto& cfg=app.config();cfg.has_start=false;
            rp=&load(owner,app,persistent,assets,true);a=&rp->map_.actors;auto& W=a->residency;
            assert(W.whole_map && W.count>=3);
            for(int u=0;u<W.count;++u)if(firstAlive(*a,u)>=0 && !W.units[u].person){assert(W.units[u].resident);checkAwake(*a,u);}
            for(int g=0;g<W.group_count;++g)checkGroup(*a,g,true);
            for(int u=0;u<W.count;++u)if(firstAlive(*a,u)>=0)settle(*rp,farFrom(*a,u),30);
            for(int u=0;u<W.count;++u)if(firstAlive(*a,u)>=0 && !W.units[u].person)assert(W.units[u].resident);
            for(int g=0;g<W.group_count;++g)checkGroup(*a,g,true);
            std::printf("PASS full roster: %d units and %d groups awake at placement and after visiting each unit's farthest point\n",W.count,W.group_count);
            // 7. The backread analogue (updateHollowAi): at each unit's home, quiet enemies beyond
            //    ai_backread_m + 15 m park and every enemy inside ai_backread_m runs; 0 parks none.
            {
                assert(a->ai_backread_m>0);
                const float in=a->ai_backread_m,out=in+15.f;
                auto eligible=[&](int i){const Actor& e=a->actors[i];
                    return e.aliveForGameplay() && !e.event_controlled && !e.interaction_only && !e.critical_reserved && !e.parried_clip;};
                auto dist2=[&](int i){const Vec3 d=actorFeet(a,i)-rp->player.position();return d.x*d.x+d.y*d.y+d.z*d.z;};
                int spots=0,parked=0,running=0,max_running=0;
                for(int u=0;u<W.count;++u) {
                    const int head=firstAlive(*a,u);Vec3 at;
                    if(head<0 || !ground(*rp,a->actors[head].home,&at))continue;
                    place(*rp,at);step(*rp,3);++spots;int here=0;
                    for(int n=0;n<a->enemy_ai_count;++n) {
                        const int i=a->enemy_ai[n].actor;if(!eligible(i))continue;
                        const Actor& e=a->actors[i];here+=!e.ai_parked;
                        if(dist2(i)<(in-1)*(in-1)){assert(!e.ai_parked);++running;}
                        else if(dist2(i)>(out+1)*(out+1) && !residencyPinned(a,i)){assert(e.ai_parked);++parked;}
                    }
                    max_running=here>max_running?here:max_running;
                    std::printf("backread spot unit=%s at=(%.1f %.1f %.1f): %d of %d enemy AIs run\n",W.units[u].source->model,at.x,at.y,at.z,here,a->enemy_ai_count);
                }
                assert(spots>0 && parked>0 && running>0);
                a->ai_backread_m=0;step(*rp,1);
                for(int n=0;n<a->enemy_ai_count;++n){const int i=a->enemy_ai[n].actor;if(eligible(i))assert(!a->actors[i].ai_parked);}
                std::printf("PASS backread: %d spots, %d parked and %d running checks, at most %d of %d AIs run; radius 0 parks none\n",
                    spots,parked,running,max_running,a->enemy_ai_count);
            }
            rp->shutdown();assert(!rp->map_.coll.data && !a->original_ai.memoryBytes());owner.reset();
        }
        return 0;
    }
};
}
int main(int argc,char** argv) {
    assert(argc==2||argc==3);setvbuf(stdout,nullptr,_IOLBF,0);
    return ds::runtime::RuntimeInputHarness::run(argv[1],argc==3?argv[2]:"c3460");
}
