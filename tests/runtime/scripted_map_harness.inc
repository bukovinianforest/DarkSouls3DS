// What the programs that play converted maps on the host share: this file twice, first the fixtures, then (inside
// `class RuntimeInputHarness {`) the helpers.
#ifndef SCRIPTED_MAP_HARNESS
#define SCRIPTED_MAP_HARNESS
#include "gameplay/character/bomb_source_tables.h"
#include "gameplay/progression/item_catalog.h"
#include "runtime/game_runtime.h"
#include "runtime/actor_integration.h"
#include "runtime/maps/scripted_map.h"
#include "runtime/maps/scripted_module.h"
#include "runtime/source_boss.h"
#include "visuals/map_effects_file.h"
#include "gameplay/combat/crestfallen_source_tables.h"
#include "gameplay/combat/people_source.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
using namespace ds;
using namespace ds::gameplay;
#define REQUIRE(x) do { if(!(x)){std::fprintf(stderr,"%s:%d REQUIRE %s\n",__FILE__,__LINE__,#x);std::exit(1);} } while(0)
// Scripts of the later maps take the player to another place; no geometry reloads here.
namespace runtime_host { extern bool allow_cinematic_frames; }
namespace {
// The DSP boundary: sixteen voices that play until they are stopped.
struct RecordingVoices : AudioBackend {
    struct { bool on=false,loop=false;uint32_t sample=0;float left=0,right=0; } voice[16];
    uint32_t loops=0;
    uint32_t voiceCount()const override{return 16;}
    bool upload(const SoundBankData&)override{return true;}
    void release()override{for(auto& v:voice)v.on=false;}
    bool start(uint32_t i,uint32_t sample,float left,float right)override{voice[i]={true,false,sample,left,right};return true;}
    bool startLoop(uint32_t i,uint32_t sample,float left,float right)override{++loops;voice[i]={true,true,sample,left,right};return true;}
    void setGains(uint32_t i,float left,float right)override{voice[i].left=left;voice[i].right=right;}
    void stop(uint32_t i)override{voice[i].on=false;}
    bool playing(uint32_t i)const override{return voice[i].on;}
};
struct RecordingRegions : StreamBackend {
    int stream[3]={-1,-1,-1};
    uint32_t slotCount()const override{return 3;}
    bool start(uint32_t slot,uint32_t s,uint32_t)override{stream[slot]=int(s);return true;}
    void stop(uint32_t slot)override{stream[slot]=-1;}
    void setGains(uint32_t,const float*)override{}
    void pump()override{}
};
}
#else
    struct Boot {
        ds::app::GameApp app;
        PersistentSession persistent;
        std::unique_ptr<GameRuntime> r;
        ds::visuals::StrikesData strikes;              // no surfaces here to load it: the feed runs on the map's own file
        ~Boot() { if(r)r->map_.shutdown();ds::visuals::freeStrikes(&strikes); }
        const ScriptedMap& script() const {
            const auto* s=static_cast<TalkModule&>(r->map_module_.get()).script();REQUIRE(s);return *s;
        }
    };
    template<class Prepare> static std::unique_ptr<Boot> boot(const char* root,const char* map,const Vec3* start,Prepare prepare) {
        auto b=std::make_unique<Boot>();
        b->r=std::make_unique<GameRuntime>(b->app,b->persistent);
        auto& r=*b->r;auto& m=r.map_;auto& c=b->app.config();auto& p=b->persistent.progression;
        REQUIRE(std::strlen(root)<sizeof(c.data_root));
        std::strcpy(c.data_root,root);std::strcpy(c.map,map);
        c.async=c.sound=c.ui=c.title_screen=c.anim_lod=false;c.game=true;c.original_ai=true;
        if(start){c.has_start=true;c.start[0]=start->x;c.start[1]=start->y;c.start[2]=start->z;c.start[3]=0;}
        p.newGame(7);
        REQUIRE(p.enterMap(world_maps::id(map)));
        prepare(p);
        REQUIRE(m.lifecycle_.begin());std::strcpy(m.map_id_,c.map);
        REQUIRE(r.loadScene());r.initializeActors();REQUIRE(r.initializePlayer());
        char looks[320];std::snprintf(looks,sizeof(looks),"%s/maps/%s/strikes.dfa",root,map);
        const LoadError struck=ds::visuals::loadStrikes(looks,&b->strikes);
        REQUIRE(struck==LoadError::None || struck==LoadError::FileNotFound);
        if(b->strikes.book_count){m.strikes.bind(&b->strikes);m.actors.strikes=&m.strikes;}
        r.map_module_.get().activated(r);
        return b;
    }
    static void packs(GameRuntime& r) { r.streamWeaponPacks();r.commitWeaponPacks(); }
    static void frame(GameRuntime& r,uint32_t down=0,uint32_t up=0,s16 stick=0,uint32_t held=0) {   // `stick`: the pad's up, away from the camera
        runtime_hid_host::down=down;runtime_hid_host::held=down|held;runtime_hid_host::up=up;runtime_hid_host::circle={0,stick};
        runtime_hid_host::advance(1.f/30);++r.frame;GameRuntime::Frame f;
        REQUIRE(r.pollInput(f));REQUIRE(r.updatePlayer(f));r.prepareView(f);r.updateCombat(f);packs(r);
        // No scene is shown here: the one before a journey counts as seen.
        // The Asylum's first visit is the one map without a script.
        if(world_maps::id(r.cfg.map)!=world_maps::Asylum)
        if(auto* script=const_cast<ScriptedMap*>(static_cast<TalkModule&>(r.map_module_.get()).script());script && script->leaving())script->takeScene();
        releaseResidencyGpu(&r.map_.actors,&r.renderer); // no frame is drawn here: what beginFrame does
    }
    static void frames(GameRuntime& r,float seconds) { for(int i=0;i<int(seconds*30+.5f);++i)frame(r); }
    static bool tryPlace(GameRuntime& r,Vec3 feet,Vec3 facing) {
        r.player.setStart(feet+Vec3(0,.1f,0),std::atan2(-facing.x,-facing.z),&r.gameplayCollision());
        for(int i=0;i<60 && !r.player.grounded();++i)r.player.update({},0,1.f/60,&r.gameplayCollision());
        (void)r.player.takeLandedHeight();
        return r.player.grounded();
    }
    static void place(GameRuntime& r,Vec3 feet,Vec3 facing=Vec3(0,0,-1)) { REQUIRE(tryPlace(r,feet,facing)); }
    static Vec3 world(const dsf::EventObject& o,const float (&p)[3],bool point) {
        CharTransform t;std::memcpy(t.rotation,o.rotation,sizeof(t.rotation));
        if(point)t.position=Vec3(o.position[0],o.position[1],o.position[2]);
        return applyMat34(transformMatrix(t),Vec3(p[0],p[1],p[2]));
    }
    // Stands `off` metres from the dummy along its forward, looking `look` times that forward.
    static void before(Boot& b,int row,int dummy,float off,float look,float height=0) {
        const auto& d=b.script().data();const auto& o=d.objects[uint32_t(row)];
        const auto* at=d.dummy(o,dummy);REQUIRE(at);
        const Vec3 f=events::flatUnit(world(o,at->forward,false));
        place(*b.r,world(o,at->position,true)+f*off+Vec3(0,height,0),f*look);
    }
    static int row(Boot& b,int32_t entity) { const int i=b.script().data().object(entity);REQUIRE(i>=0);return i; }
    static bool blocks(Boot& b,int part) { REQUIRE(part>=0);return b.r->map_.world.partEnabled(uint32_t(part)); }
    static int part(Boot& b,const char* name) {
        auto& m=b.r->map_;
        for(uint32_t i=0;i<m.coll.part_count;++i)if(!std::strncmp(m.coll.parts[i].name,name,16))return int(i);
        return -1;
    }
    static Actor& actor(Boot& b,int32_t entity) {
        auto& A=b.r->map_.actors;
        for(int i=0;i<A.actor_count;++i)if(A.actors[i].entity_id==entity)return A.actors[i];
        std::fprintf(stderr,"no actor %ld\n",long(entity));REQUIRE(false);
    }
    static Vec3 feet(Boot& b,int32_t entity) {
        CharTransform t;const Actor& a=actor(b,entity);
        return b.r->map_.actors.world.getTransform(a.ch,&t)?t.position:a.rest();
    }
    static Vec3 region(Boot& b,int32_t entity) {
        const auto* r=b.script().data().region(entity);REQUIRE(r);
        return Vec3(r->position[0],r->position[1],r->position[2]);
    }
    static int volumeOf(const SourceBoss& d,unsigned group) {
        const auto& data=*d.actor.data();
        for(uint32_t i=0;i<data.body_volume_count;++i)if((data.body_volumes[i].flags&255)==group)return int(i);
        return -1;
    }
    static void noEnemies(GameRuntime& r,int32_t but=0) {
        for(int i=0;i<r.map_.actors.actor_count;++i){Actor& a=r.map_.actors.actors[i];if(but && a.entity_id==but)continue;a.visit_enabled=false;r.map_.actors.combat.setEnabled(a.combat,false);}
    }
    static Vec3 objectPoint(Boot& b,int32_t entity,int32_t dummy) {
        const int o=row(b,entity);const auto* d=b.script().data().dummy(b.script().data().objects[uint32_t(o)],dummy);REQUIRE(d);
        Vec3 at,way;b.script().posedPoint(uint32_t(o),*d,&at,&way);return at;
    }
    static float floorUnder(Boot& b,const Vec3& p,float reach) {
        SurfaceHit hit;
        return b.r->gameplayCollision().ground(p,reach,&hit)?hit.point.y:-1e9f;
    }
    static bool until(Boot& b,float seconds,const std::function<bool()>& done) {
        auto& r=*b.r;
        for(int i=0;i<int(seconds*30);++i){if(done())return true;r.player.heal(r.player.maxHealth());frame(r);}
        return done();
    }
    static void refusedStarts(const char* root,const char* map,uint32_t allowed) {
        auto b=boot(root,map,nullptr,[](ProgressionState&){});const auto& m=b->script().machine();
        uint32_t none=0;
        for(uint32_t i=0;i<m.count();++i) {
            if(m.verdict(i)==events::Verdict::Runs || m.verdict(i)==events::Verdict::Partial)continue;
            events::Call c;m.fetch(i,m.blocker(i),&c);
            std::printf("REFUSED event=%lu slot=%ld kind=%u[%02u]\n",(unsigned long)c.event,(long)c.slot,unsigned(c.category),unsigned(c.index));++none;
        }
        std::printf("REFUSED %u of %u\n",unsigned(none),unsigned(m.count()));
        REQUIRE(none<=allowed);
    }
    static bool hint(Boot& b) { return b.r->map_.script_hint!=nullptr; }
    static void where(Boot& b,const char* what) {
        const auto& p=b.r->player;const Vec3 at=p.position();
        std::printf("test %s: player=(%.2f %.2f %.2f) yaw=%.2f state=%d clip=%u hint=%s\n",what,at.x,at.y,at.z,p.yaw(),int(p.state()),
                    unsigned(p.actionClipId()),b.r->map_.script_hint?b.r->map_.script_hint:"-");
    }
    // The world layout reads the physical B button as "use" (worldButtons).
    static bool press(Boot& b) { frame(*b.r);where(b,"press");const bool offered=hint(b);frame(*b.r,KEY_B);where(b,"pressed");return offered; }
#endif
