// Breakable props in the actual CPU runtime: the Burg scene, collision, player controller, combat
// update, BreakableSystem, save worker and MapSession teardown are linked from production. GPU and
// DSP are host stand-ins (runtime_burg_platform.cpp), the debris pack is served from memory by the
// host debris port, and the map's AudioSystem plays the real sounds.dsb into a recording backend.
// Asset preconditions, all unpatched outputs of the converter's pack step (breakables overlay) in
// <assets>/maps/m10_01_00_00/:
//   breakables.dbk        the table; its scene and collision CRCs must match the bundle's scene.dsm and
//                         collision.dsc (loadBreakables turns breakables off otherwise and the cases fail)
//   breakables/debris.dpk the debris models (the roll case needs the jar's pile)
//   collision.dsc/.bvh    with the prop parts and the Parish gate sweep (the player binding needs it)
//   sounds.dsb            with the TAE type 3 break sounds of the jars (no "not played" line allowed)
// Without breakables.dbk every case prints SKIP and the run passes. reload_keeps_broken reads the save
// roll_breaks_barrel wrote, so run them in that order (as "all" does) in one work dir.
//   breakables_world_tests <assets> <work dir>
//       [all|roll_breaks_barrel|reload_keeps_broken|camera_ignores_table|melee_breaks_jar|kick_breaks_jar
//        |arrow_breaks_crate|firebomb_blast_breaks_crates|npc_walks_into_barrel]
// The last three need no extra assets. npc_walks_into_barrel runs with the Burg population (the other
// cases run with dev_burg_no_npcs=1).
#include "runtime/game_runtime.h"
#include "breakable_debris_port_host.h"
#include "engine/assets/breakable_file.h"
#include "gameplay/character/bow_source_tables.h"
#include "gameplay/combat/moveset_source_tables.h"
#include "gameplay/combat/player_bombs.h"
#include "gameplay/progression/burg_source_tables.h"
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <string>
#include <unistd.h>
#include <vector>
namespace host_graphics {size_t liveBytes();}
using namespace ds;using namespace ds::gameplay;
namespace {
void require(bool ok,const char* what) {
    if(ok)return;
    std::fflush(stdout);std::fprintf(stderr,"BREAKABLES REQUIRE FAILED: %s\n",what);std::fflush(stderr);std::abort();
}
// The runtime logs through stdout on the host: a span of it goes to a file, to count log lines.
struct StdoutCapture {
    int saved=-1;std::string path;
    void begin(const std::string& p) {
        std::fflush(stdout);path=p;saved=dup(1);
        const int fd=open(p.c_str(),O_CREAT|O_TRUNC|O_WRONLY,0644);require(saved>=0 && fd>=0,"stdout capture");
        dup2(fd,1);close(fd);
    }
    std::string end() {
        std::fflush(stdout);dup2(saved,1);close(saved);saved=-1;
        std::string text;FILE* f=std::fopen(path.c_str(),"rb");require(f,"captured stdout");
        char buf[4096];size_t n;while((n=std::fread(buf,1,sizeof(buf),f))>0)text.append(buf,n);std::fclose(f);
        std::fwrite(text.data(),1,text.size(),stdout);  // keep the evidence in the test output
        return text;
    }
};
unsigned countLines(const std::string& text,const char* prefix,std::string* first=nullptr) {
    unsigned n=0;size_t at=0;
    while(at<text.size()) {
        size_t end=text.find('\n',at);if(end==std::string::npos)end=text.size();
        if(text.compare(at,std::strlen(prefix),prefix)==0){if(!n && first)*first=text.substr(at,end-at);++n;}
        at=end+1;
    }
    return n;
}
Vec3 rotate(const float q[4],const float v[3]) {  // quaternion x,y,z,w
    const Vec3 u(q[0],q[1],q[2]),p(v[0],v[1],v[2]);const float w=q[3];
    return u*(2*dot(u,p))+p*(w*w-dot(u,u))+cross(u,p)*(2*w);
}
Vec3 boxCentre(const dsf::BreakableRecord& r){return vec3(r.position)+rotate(r.rotation,r.box_center);}
int recordOf(const BreakableTable& t,int32_t entity) {
    for(uint32_t i=0;i<t.record_count;++i)if(t.records[i].entity_id==entity)return int(i);
    return -1;
}
bool bit(const uint8_t* bits,uint32_t i){return bits && (bits[i>>3]&(1u<<(i&7)));}
// The DSP boundary: accepts every start, so AudioSystem::play is true exactly when the event resolves
// in the bank and is in range of the listener.
struct RecordingAudio : AudioBackend {
    uint32_t starts=0,last_sample=~0u;
    uint32_t voiceCount()const override{return 16;}
    bool upload(const SoundBankData&)override{return true;}
    void release()override{}
    bool start(uint32_t,uint32_t sample,float,float)override{++starts;last_sample=sample;return true;}
    void setGains(uint32_t,float,float)override{}
    void stop(uint32_t)override{}
    bool playing(uint32_t)const override{return false;}
};
} // namespace

namespace ds::runtime {
class RuntimeInputHarness {
public:
    struct Fixture {
        const char* assets=nullptr;std::string work;
        BreakableTable table{};
        std::vector<uint8_t> pack;
    };
    struct World {
        ds::app::GameApp app;PersistentSession persistent;RecordingAudio sound;std::unique_ptr<GameRuntime> runtime;
        unsigned frames=0;
    };
    static void configure(World& w,const char* assets,const std::string& save,bool npcs=false) {
        auto& c=w.app.config();
        require(std::strlen(assets)<sizeof(c.data_root),"asset root capacity");
        std::snprintf(c.data_root,sizeof(c.data_root),"%s",assets);std::strcpy(c.map,"m10_01_00_00");
        c.async=c.sound=c.ui=c.title_screen=false;c.game=true;c.original_ai=true;c.dev_burg_no_npcs=!npcs;
        require(save.size()<sizeof(w.persistent.progression_save_path),"save path capacity");
        std::snprintf(w.persistent.progression_save_path,sizeof(w.persistent.progression_save_path),"%s",save.c_str());
        w.persistent.progression_save_enabled=true;
    }
    // Source-valid Burg checkpoint, as the integrated Burg harness: first journey done, Burg bonfire rested.
    static void newProgression(ProgressionState& p) {
        p.newGame(7);require(p.initializeKnightEquipment(),"Knight equipment");
        require(p.setFlag(16)&&p.setFlag(11810000)&&p.setFlag(11020001)&&p.enterMap(1001),"first journey history");
        require(BonfireController().interact(burg_source::kBonfire,p)==BonfireController::Result::Rested,"Burg checkpoint");
    }
    static GameRuntime& open(World& w) {
        auto& c=w.app.config();
        w.runtime=std::make_unique<GameRuntime>(w.app,w.persistent);auto& r=*w.runtime;auto& m=r.map_;
        require(m.lifecycle_.begin(),"map owner begins");std::strcpy(m.map_id_,c.map);
        require(r.loadScene(),"source scene/collision/navigation");
        r.initializeActors();require(r.initializePlayer(),"player binding");
        r.frame_start=svcGetSystemTick();
        return r;
    }
    static void close(World& w) {
        auto& r=*w.runtime;auto& m=r.map_;
        r.shutdown();
        require(!m.actors.model_count && !m.coll.data && host_graphics::liveBytes()==0,"actor/collision/geometry owners release");
        require(debris_host::live==0,"every uploaded debris model was freed");
        w.runtime.reset();
    }
    // The map's sound bank behind the recording backend (cfg.sound stays off: no DSP on the host). The
    // listener goes where updateAudio would put it, at the player's head; MapSession::closeSound frees it.
    static void attachSound(World& w,const char* assets) {
        auto& m=w.runtime->map_;
        const std::string path=std::string(assets)+"/maps/m10_01_00_00/sounds.dsb";
        require(loadSoundBank(path.c_str(),&m.sound_bank)==LoadError::None,"sounds.dsb loads");
        require(m.audio.init(&w.sound,&m.sound_bank),"map audio on the recording backend");
        listen(w);
    }
    static void listen(World& w){auto& r=*w.runtime;r.map_.audio.setListener(r.player.position()+Vec3(0,1.6f,0),r.player.yaw());}
    // The break sound of `rec` started: no miss line in the break's log, the event is in the bank, and the
    // backend saw a start.
    static void requireBreakSound(World& w,const dsf::BreakableRecord& rec,const std::string& log,uint32_t starts_before,
                                  const char* what) {
        auto& m=w.runtime->map_;std::string miss;
        const unsigned misses=countLines(log,"breakable sound event=",&miss);
        const int event=m.audio.findEvent(3,rec.sound_event,dsf::kSoundAnyMaterial);
        std::printf("BREAK_SOUND %s event=3/%lu bank_index=%d starts=%lu->%lu misses=%u%s%s\n",what,(unsigned long)rec.sound_event,
                    event,(unsigned long)starts_before,(unsigned long)w.sound.starts,misses,misses?" line=":"",miss.c_str());
        require(rec.sound_event!=0 && event>=0,"the break sound event is in sounds.dsb");
        require(misses==0 && w.sound.starts>starts_before,"the break sound started (no \"not played\" line)");
    }
    static void step(World& w,u32 down,u32 held,u32 up,circlePosition circle) {
        auto& r=*w.runtime;
        // The world layout swaps A and B (worldButtons, f5dbafd): the cases name the action's key.
        runtime_hid_host::down=ds::app::worldButtons(down);runtime_hid_host::held=ds::app::worldButtons(held);runtime_hid_host::up=ds::app::worldButtons(up);runtime_hid_host::circle=circle;
        runtime_hid_host::advance(1./30);r.frame=w.frames++;GameRuntime::Frame f;
        require(r.pollInput(f),"runtime HID poll");require(r.updatePlayer(f),"player step");
        r.prepareView(f);r.updateCombat(f);
    }
    // A floor spot `distance` from the prop whose straight line to it at knee and chest height meets the
    // prop's own collision part first (`intact`), or meets nothing on the way (a removed part).
    static bool standingSpot(GameRuntime& r,const dsf::BreakableRecord& rec,float distance,Vec3* feet,float* yaw,
                             bool intact=true,int first=0) {
        const Vec3 base=vec3(rec.position);
        for(int k=first;k<16;++k) {
            const float a=float(k)*6.2831853f/16;const Vec3 out(std::sin(a),0,std::cos(a));
            const Vec3 spot=base+out*distance;
            SurfaceHit ground;
            if(!r.gameplayCollision().ground(spot+Vec3(0,1.0f,0),2.0f,&ground) || ground.normal.y<0.65f ||
               std::fabs(ground.point.y-base.y)>0.3f)continue;
            bool clear=true;
            for(float h:{0.4f,0.9f}) {
                SurfaceHit hit;const Vec3 from(spot.x,ground.point.y+h,spot.z);
                const bool met=r.gameplayCollision().raycast(from,out*-1.0f,distance,&hit);
                if(intact ? (!met || hit.part!=int(rec.coll_part)) : met)clear=false;
            }
            if(!clear)continue;
            *feet=Vec3(spot.x,ground.point.y,spot.z);*yaw=std::atan2(out.x,out.z);  // faces -out: towards the prop
            if(first>=0)last_spot=k;
            return true;
        }
        return false;
    }
    static inline int last_spot=0;  // direction index of the last standingSpot result
    // A horizontal ray through the prop's box centre: true when it meets the prop's collision part.
    static bool rayMeetsPart(const WorldCollision& collision,const dsf::BreakableRecord& rec,float* distance=nullptr) {
        const Vec3 centre=boxCentre(rec);
        for(int k=0;k<8;++k) {
            const float a=float(k)*6.2831853f/8;const Vec3 out(std::sin(a),0,std::cos(a));
            SurfaceHit hit;
            if(collision.raycast(centre+out*1.6f,out*-1.0f,3.2f,&hit) && hit.part==int(rec.coll_part)) {
                if(distance)*distance=hit.distance;
                return true;
            }
        }
        return false;
    }

    static int rollBreaksBarrel(Fixture& fx) {
        const int index=recordOf(fx.table,1011502);require(index>=0,"jar 1011502 in the table");
        const auto& rec=fx.table.records[index];
        require(rec.coll_part!=dsf::kNoCollPart,"jar 1011502 has a collision part");
        World w;configure(w,fx.assets,fx.work+"/roll.sav");newProgression(w.persistent.progression);
        auto& r=open(w);auto& m=r.map_;auto& p=w.persistent.progression;
        const Vec3 start=r.player.position();const float start_yaw=r.player.yaw();
        uint32_t bytes=0;const uint8_t* bits=p.brokenBits(1001,fx.table.table_hash,&bytes);
        require(bits && bytes*8>=fx.table.record_count && !bit(bits,uint32_t(index)),"fresh save: jar intact");
        require(rayMeetsPart(r.gameplayCollision(),rec),"intact jar blocks the player");
        require(m.breakables.on && !r.hiddenTreasureEnabled(0),"intact jar: corpse treasure 1011652 disabled");
        Vec3 feet;float yaw;require(standingSpot(r,rec,2.0f,&feet,&yaw),"floor spot 2 m from the jar, line clear");
        require(r.player.shortMove(feet,yaw,&r.gameplayCollision()),"player placed at the jar");
        r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
        std::printf("ROLL_FIXTURE jar=1011502 index=%d part=%u feet=(%.4f %.4f %.4f) yaw=%.4f\n",
                    index,rec.coll_part,feet.x,feet.y,feet.z,yaw);
        for(int i=0;i<20;++i)step(w,0,0,0,{});  // settle; the debris cache streams the nearest prop's model
        attachSound(w,fx.assets);const uint32_t sound_before=w.sound.starts;
        // Stick towards the jar in the follow camera's frame (pollInput maps it as on the console).
        const Vec3 c=boxCentre(rec);Vec3 d(c.x-r.player.position().x,0,c.z-r.player.position().z);d=normalize(d);
        const Vec3 f=forwardFromAngles(r.follow.orbitYaw(),0);
        const circlePosition stick{s16(std::lround(dot(d,cross(f,Vec3(0,1,0)))*150)),s16(std::lround(dot(d,f)*150))};
        StdoutCapture capture;capture.begin(fx.work+"/roll.log");
        bool rolled=false;unsigned n=0;
        step(w,KEY_B,KEY_B,0,stick);step(w,0,0,KEY_B,stick);
        for(;n<75;++n) {
            step(w,0,0,0,n<6?stick:circlePosition{});
            rolled|=r.player.state()==CharacterState::Rolling;
        }
        const std::string log=capture.end();
        std::string line;const unsigned lines=countLines(log,"breakable map=",&line);
        std::printf("ROLL_RESULT rolled=%u lines=%u line=\"%s\"\n",unsigned(rolled),lines,line.c_str());
        require(rolled,"the B tap rolled the player");
        bits=p.brokenBits(1001,fx.table.table_hash,&bytes);
        require(bit(bits,uint32_t(index)),"roll_breaks_barrel: the jar's bit is set");
        require(m.world.partRemoved(rec.coll_part) && !rayMeetsPart(r.gameplayCollision(),rec),"roll_breaks_barrel: collision part removed");
        require(lines==1,"roll_breaks_barrel: exactly one break log line");
        char expect[96];std::snprintf(expect,sizeof(expect),"breakable map=m10_01_00_00 index=%d entity=1011502 model=o1155 source=roll atk_obj=1",index);
        require(line.compare(0,std::strlen(expect),expect)==0,"roll_breaks_barrel: log line names the jar, the roll and atkObj 1");
        // EMEVD 11010400 slot 2: the corpse treasure inside the jar is enabled by the break.
        require(r.hiddenTreasureEnabled(0) && !r.hiddenTreasureEnabled(1) && !r.hiddenTreasureEnabled(2),
                "roll_breaks_barrel: treasure 1011652 enabled, the other two stay disabled");
        require(countLines(log,"hidden treasure enabled corpse=1011652 lot=1010040")==1,"roll_breaks_barrel: treasure log line");
        requireBreakSound(w,rec,log,sound_before,"roll_breaks_barrel");
        // Debris: the jar's model streamed in during the settle frames, so its pile spawned.
        unsigned piles=0;for(uint32_t k=0;k<DebrisPool::kPiles;++k)piles+=m.breakables.piles.active(int(k));
        std::printf("ROLL_DEBRIS piles=%u resident_models=%u skin_bones=%u\n",piles,m.breakables.cache.residentCount(),
                    m.breakables.skin_bones);
        require(line.find(" pile=-1 ")==std::string::npos && line.find("debris_resident=1")!=std::string::npos && piles==1,
                "roll_breaks_barrel: one debris pile from the resident model");
        // The mesh goes at the frame boundary (render), not inside the update.
        require(m.breakables.hide_count==1,"roll_breaks_barrel: the jar's mesh waits for the frame boundary");
        r.flushBreakableHides();
        require(m.breakables.hide_count==0,"roll_breaks_barrel: frame boundary hides the jar");
        {
            const auto& sd=m.scene.data();unsigned resident=0,masked=0;
            for(uint32_t k=0;k<rec.run_count;++k) {
                const auto& run=fx.table.runs[rec.first_run+k];
                const auto& b=sd.batches[run.batch];const uint8_t* blob=m.scene.cellBlob(run.cell,b.lod);
                if(!blob)continue;++resident;
                const uint16_t* idx=reinterpret_cast<const uint16_t*>(blob+b.index_offset)+run.first_index;
                bool degenerate=true;for(uint32_t i=1;i<run.index_count;++i)degenerate&=idx[i]==idx[0];
                masked+=degenerate;
            }
            std::printf("ROLL_MESH runs=%u resident=%u masked=%u\n",rec.run_count,resident,masked);
            require(resident>0 && masked==resident,"roll_breaks_barrel: every resident run of the jar is degenerate");
        }
        // Pick the treasure up: ItemLotParam 1010040 -> goods 500 x1, getItemFlagId 51010040.
        {
            const Vec3 point(5.5f,38.12f,-114.65f);
            Vec3 away(feet.x-point.x,0,feet.z-point.z);away=normalize(away);
            require(r.player.shortMove(point+away*1.0f,std::atan2(away.x,away.z),&r.gameplayCollision()),"player at the corpse");
            for(int i=0;i<10;++i)step(w,0,0,0,{});
            std::printf("TREASURE_HINT hint=%d feet=(%.3f %.3f %.3f)\n",m.breakable_treasure_hint,r.player.position().x,
                        r.player.position().y,r.player.position().z);
            require(m.breakable_treasure_hint==0,"roll_breaks_barrel: pick-up hint at the corpse");
            const uint32_t before=p.quantity(ItemKind::Goods,500);
            StdoutCapture pick;pick.begin(fx.work+"/pick.log");
            step(w,KEY_A,KEY_A,0,{});step(w,0,0,KEY_A,{});
            const std::string picked=pick.end();
            require(p.flag(51010040) && p.quantity(ItemKind::Goods,500)==before+1,"roll_breaks_barrel: lot 1010040 awarded once");
            require(countLines(picked,"hidden treasure part=o0500_0004 corpse=1011652 lot=1010040 flag=51010040 item=500 count=1 result=0")==1,
                    "roll_breaks_barrel: pick-up log line");
            for(int i=0;i<3;++i)step(w,0,0,0,{});
            require(m.breakable_treasure_hint<0,"roll_breaks_barrel: collected treasure offers no pick-up");
        }
        // The jar's pile comes to rest by the player and stays; once the player is farther than the debris
        // cache's radius (15 m) the resting pile is retired and nothing pins its model any more.
        {
            auto& b=m.breakables;int pile=-1;
            for(uint32_t k=0;k<DebrisPool::kPiles;++k)if(b.piles.active(int(k)))pile=int(k);
            require(pile>=0 && b.pile_record[pile]==uint32_t(index),"far_pile_released: the jar's pile is live");
            unsigned settle=0;
            for(;settle<300 && !b.piles.sleeping(pile);++settle)step(w,0,0,0,{});
            step(w,0,0,0,{});
            require(b.piles.sleeping(pile) && b.piles.active(pile),"far_pile_released: the pile rests and stays while the player is near");
            const uint16_t model=b.piles.model(pile);
            const Vec3 jar=vec3(rec.position);
            bool far=length(start-jar)>DebrisCache::kRadius+1.0f && r.player.shortMove(start,start_yaw,&r.gameplayCollision());
            for(float radius:{18.0f,22.0f,26.0f,30.0f})for(int k=0;!far && k<16;++k) {
                const float a=float(k)*6.2831853f/16;const Vec3 spot=jar+Vec3(std::sin(a),0,std::cos(a))*radius;
                SurfaceHit ground;
                if(r.gameplayCollision().ground(spot+Vec3(0,5.0f,0),10.0f,&ground) && ground.normal.y>=0.65f)
                    far=r.player.shortMove(Vec3(spot.x,ground.point.y,spot.z),0,&r.gameplayCollision());
            }
            require(far,"far_pile_released: player placed beyond the debris radius");
            r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
            const float distance=length(r.player.position()-jar);
            StdoutCapture capture;capture.begin(fx.work+"/release.log");
            step(w,0,0,0,{});
            const std::string released=capture.end();
            unsigned pinning=0;
            for(uint32_t k=0;k<DebrisPool::kPiles;++k)pinning+=b.piles.active(int(k)) && b.piles.model(int(k))==model;
            std::printf("RELEASE_RESULT pile=%d model=%u settle_frames=%u distance=%.2f active=%u pinning=%u lines=%u\n",pile,
                        unsigned(model),settle,distance,unsigned(b.piles.active(pile)),pinning,countLines(released,"debris pile released pile="));
            require(distance>DebrisCache::kRadius && !b.piles.active(pile),"far_pile_released: the resting pile beyond 15 m is retired");
            require(pinning==0,"far_pile_released: no pile pins the jar's debris model");
            require(countLines(released,"debris pile released pile=")==1,"far_pile_released: one release log line");
            std::puts("PASS far_pile_released");
        }
        r.saveProgression(true);require(w.persistent.save_worker.stop(),"save worker joined");
        require(!w.persistent.save_worker.failures(),"save written");
        close(w);
        std::puts("PASS roll_breaks_barrel");
        return 0;
    }

    static int reloadKeepsBroken(Fixture& fx) {
        const int index=recordOf(fx.table,1011502);require(index>=0,"jar 1011502 in the table");
        const auto& rec=fx.table.records[index];
        World w;configure(w,fx.assets,fx.work+"/reload.sav");
        AsylumSaveData saved{};
        require(AsylumSaveCodec::loadFile((fx.work+"/roll.sav").c_str(),&saved),"roll_breaks_barrel save (run it first)");
        require(w.persistent.progression.restore(saved.progression),"saved progression restores");
        w.persistent.save_data=saved;
        StdoutCapture capture;capture.begin(fx.work+"/reload.log");
        auto& r=open(w);auto& m=r.map_;auto& p=w.persistent.progression;
        Vec3 feet;float yaw;
        // The jar's part is gone: a floor spot 2 m away with nothing on the line to where it stood.
        require(standingSpot(r,rec,2.0f,&feet,&yaw,false),"reload_keeps_broken: clear floor spot 2 m from the jar");
        require(r.player.shortMove(feet,yaw,&r.gameplayCollision()),"player placed at the jar");
        r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
        for(int i=0;i<150;++i)step(w,0,0,0,{});  // streams the cells around the jar
        const std::string log=capture.end();
        uint32_t bytes=0;const uint8_t* bits=p.brokenBits(1001,fx.table.table_hash,&bytes);
        require(bit(bits,uint32_t(index)),"reload_keeps_broken: the jar's bit survives the save");
        const int other=recordOf(fx.table,1011503);require(other>=0 && !bit(bits,uint32_t(other)),"other jars stay intact");
        require(m.world.partRemoved(rec.coll_part) && !rayMeetsPart(r.gameplayCollision(),rec),"reload_keeps_broken: part gone");
        // Every resident run of the jar is masked (degenerate triangles), and at least one is resident.
        const auto& sd=m.scene.data();unsigned resident=0,masked=0;
        for(uint32_t k=0;k<rec.run_count;++k) {
            const auto& run=fx.table.runs[rec.first_run+k];
            const auto& b=sd.batches[run.batch];const uint8_t* blob=m.scene.cellBlob(run.cell,b.lod);
            if(!blob)continue;++resident;
            const uint16_t* idx=reinterpret_cast<const uint16_t*>(blob+b.index_offset)+run.first_index;
            bool degenerate=true;for(uint32_t i=1;i<run.index_count;++i)degenerate&=idx[i]==idx[0];
            masked+=degenerate;
        }
        std::printf("RELOAD_RESULT runs=%u resident=%u masked=%u break_lines=%u\n",rec.run_count,resident,masked,
                    countLines(log,"breakable map="));
        require(resident>0,"reload_keeps_broken: the jar's cells are resident");
        require(masked==resident,"reload_keeps_broken: every resident run of the jar is masked");
        require(countLines(log,"breakable map=")==0,"a saved break is not broken again");
        require(r.hiddenTreasureEnabled(0) && !r.hiddenTreasureEnabled(1),"reload_keeps_broken: treasure 1011652 enabled from the saved bit");
        require(p.flag(51010040),"reload_keeps_broken: the collected treasure stays collected");
        require(w.persistent.save_worker.stop(),"save worker joined");
        close(w);
        std::puts("PASS reload_keeps_broken");
        return 0;
    }

    // R (light attack) at jar 1011503: the blade capsule of the swing breaks it (AtkParam_Pc atkObj of
    // the equipped attack > defense 0) and enables the corpse treasure 1011653.
    static int meleeBreaksJar(Fixture& fx) {
        const int index=recordOf(fx.table,1011503);require(index>=0,"jar 1011503 in the table");
        const auto& rec=fx.table.records[index];
        World w;configure(w,fx.assets,fx.work+"/melee.sav");newProgression(w.persistent.progression);
        auto& r=open(w);auto& m=r.map_;auto& p=w.persistent.progression;
        require(!r.hiddenTreasureEnabled(1),"intact jar: corpse treasure 1011653 disabled");
        // The first spot in sword reach with a clear line to the jar where the player can stand.
        Vec3 feet;float yaw;bool placed=false;
        for(float distance:{1.2f,1.4f,1.6f})
            for(int k=0;!placed && k<16 && standingSpot(r,rec,distance,&feet,&yaw,true,k);k=last_spot+1)
                placed=r.player.shortMove(feet,yaw,&r.gameplayCollision());
        require(placed,"player placed in sword reach of the jar");
        r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
        for(int i=0;i<20;++i)step(w,0,0,0,{});
        attachSound(w,fx.assets);const uint32_t sound_before=w.sound.starts;
        std::printf("MELEE_FIXTURE jar=1011503 index=%d part=%u feet=(%.4f %.4f %.4f) yaw=%.4f\n",
                    index,rec.coll_part,r.player.position().x,r.player.position().y,r.player.position().z,r.player.yaw());
        StdoutCapture capture;capture.begin(fx.work+"/melee.log");
        bool attacked=false;
        step(w,KEY_R,KEY_R,0,{});step(w,0,0,KEY_R,{});
        for(int n=0;n<60;++n){step(w,0,0,0,{});attacked|=r.player.state()==CharacterState::Acting;}
        const std::string log=capture.end();
        std::string line;const unsigned lines=countLines(log,"breakable map=",&line);
        std::printf("MELEE_RESULT attacked=%u lines=%u line=\"%s\"\n",unsigned(attacked),lines,line.c_str());
        require(attacked,"the R tap started an attack");
        uint32_t bytes=0;const uint8_t* bits=p.brokenBits(1001,fx.table.table_hash,&bytes);
        require(bit(bits,uint32_t(index)),"melee_breaks_jar: the jar's bit is set");
        require(m.world.partRemoved(rec.coll_part),"melee_breaks_jar: collision part removed");
        require(lines==1 && line.find(" entity=1011503 ")!=std::string::npos && line.find(" source=melee ")!=std::string::npos,
                "melee_breaks_jar: one log line naming the jar and the melee source");
        require(r.hiddenTreasureEnabled(1) && !r.hiddenTreasureEnabled(0),"melee_breaks_jar: treasure 1011653 enabled");
        requireBreakSound(w,rec,log,sound_before,"melee_breaks_jar");
        require(w.persistent.save_worker.stop(),"save worker joined");
        close(w);
        std::puts("PASS melee_breaks_jar");
        return 0;
    }

    // A + R (the port's kick chord) at jar 1011504: TAE307 body sphere on dummy 5 with the kick's own
    // AtkParam_Pc row (2000410 one-handed; atkObj 10 > defense 0) breaks it and enables treasure 1011654.
    static int kickBreaksJar(Fixture& fx) {
        const int index=recordOf(fx.table,1011504);require(index>=0,"jar 1011504 in the table");
        const auto& rec=fx.table.records[index];
        require(rec.defense==0,"jar 1011504 has defense 0");
        World w;configure(w,fx.assets,fx.work+"/kick.sav");newProgression(w.persistent.progression);
        auto& r=open(w);auto& m=r.map_;auto& p=w.persistent.progression;
        require(!r.hiddenTreasureEnabled(2),"intact jar: corpse treasure 1011654 disabled");
        Vec3 feet;float yaw;bool placed=false;
        for(float distance:{0.9f,1.0f,1.1f,1.2f})
            for(int k=0;!placed && k<16 && standingSpot(r,rec,distance,&feet,&yaw,true,k);k=last_spot+1)
                placed=r.player.shortMove(feet,yaw,&r.gameplayCollision());
        require(placed,"player placed in kick reach of the jar");
        r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
        for(int i=0;i<20;++i)step(w,0,0,0,{});
        attachSound(w,fx.assets);const uint32_t sound_before=w.sound.starts;
        std::printf("KICK_FIXTURE jar=1011504 index=%d part=%u defense=%u feet=(%.4f %.4f %.4f) yaw=%.4f\n",index,rec.coll_part,
                    unsigned(rec.defense),r.player.position().x,r.player.position().y,r.player.position().z,r.player.yaw());
        StdoutCapture capture;capture.begin(fx.work+"/kick.log");
        bool kicked=false;unsigned clip=0,atk_obj=0;
        step(w,KEY_A|KEY_R,KEY_A|KEY_R,0,{});step(w,0,0,KEY_A|KEY_R,{});
        for(int n=0;n<60;++n) {
            step(w,0,0,0,{});
            if(m.actors.attack.kick && !kicked){kicked=true;clip=unsigned(m.actors.attack.clip);atk_obj=m.actors.attack.atk_obj;}
        }
        const std::string log=capture.end();
        std::string line;const unsigned lines=countLines(log,"breakable map=",&line);
        std::printf("KICK_RESULT kicked=%u clip=%u atk_obj=%u lines=%u line=\"%s\"\n",unsigned(kicked),clip,atk_obj,lines,line.c_str());
        require(kicked && moveset_source::kick(clip) && atk_obj==10,"the A+R chord started a source kick with atkObj 10");
        uint32_t bytes=0;const uint8_t* bits=p.brokenBits(1001,fx.table.table_hash,&bytes);
        require(bit(bits,uint32_t(index)),"kick_breaks_jar: the jar's bit is set");
        require(m.world.partRemoved(rec.coll_part),"kick_breaks_jar: collision part removed");
        require(lines==1 && line.find(" entity=1011504 ")!=std::string::npos && line.find(" source=melee atk_obj=10")!=std::string::npos,
                "kick_breaks_jar: one log line naming the jar, the melee source and atkObj 10");
        require(r.hiddenTreasureEnabled(2) && !r.hiddenTreasureEnabled(0) && !r.hiddenTreasureEnabled(1),
                "kick_breaks_jar: treasure 1011654 enabled");
        requireBreakSound(w,rec,log,sound_before,"kick_breaks_jar");
        require(w.persistent.save_worker.stop(),"save worker joined");
        close(w);
        std::puts("PASS kick_breaks_jar");
        return 0;
    }


    // ---- Task 11b: projectiles, blast, NPCs ----
    // The frame loop of the cases below: `frames` updates with no input, the log captured to `path`.
    static std::string run(World& w,unsigned frames,const std::string& path) {
        StdoutCapture capture;capture.begin(path);
        for(unsigned n=0;n<frames;++n)step(w,0,0,0,{});
        return capture.end();
    }
    // A defense-0 prop (hp 1) with a collision part and no hidden treasure, reachable from a floor spot.
    static bool plainProp(const Fixture& fx,uint32_t i) {
        const auto& rec=fx.table.records[i];
        return rec.defense==0 && rec.hp<=1 && rec.coll_part!=dsf::kNoCollPart && rec.entity_id!=1011502 &&
               rec.entity_id!=1011503 && rec.entity_id!=1011504;
    }
    static ProjectileSpec playerArrowSpec() {
        const auto* ammo=bow_source::ammo(2000000);require(ammo,"arrow ammo 2000000");
        ProjectileSpec spec;
        spec.speed=ammo->speed;spec.acceleration=ammo->acceleration;spec.max_speed=ammo->max_speed;spec.gravity=ammo->gravity;
        spec.range=ammo->range;spec.far_acceleration=ammo->far_acceleration;spec.far_gravity=ammo->far_gravity;
        spec.lifetime=ammo->lifetime;spec.radius=ammo->radius;spec.source_bullet=ammo->bullet;
        spec.source_physical=ammo->physical;spec.damage=spec.source_physical;
        spec.impact_attack=ammo->attack;  // what emitPlayerArrow sets
        return spec;
    }

    // A player arrow flying into a defense-0 prop stops on its collision part, and the part's hitPart breaks it
    // (AtkParam_Pc 2000 atkObj 1 > defense 0).
    static int arrowBreaksCrate(Fixture& fx) {
        World w;configure(w,fx.assets,fx.work+"/arrow.sav");newProgression(w.persistent.progression);
        auto& r=open(w);auto& m=r.map_;auto& p=w.persistent.progression;
        int index=-1;Vec3 feet;float yaw=0;
        for(uint32_t i=0;i<fx.table.record_count && index<0;++i)
            if(plainProp(fx,i) && standingSpot(r,fx.table.records[i],2.0f,&feet,&yaw))index=int(i);
        require(index>=0,"arrow_breaks_crate: a defense-0 prop with a clear line from 2 m");
        const auto& rec=fx.table.records[index];
        require(r.player.shortMove(feet,yaw,&r.gameplayCollision()),"player placed");
        r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
        for(int i=0;i<10;++i)step(w,0,0,0,{});
        const Vec3 base=vec3(rec.position);Vec3 out(feet.x-base.x,0,feet.z-base.z);out=normalize(out);
        const Vec3 origin(feet.x,feet.y+0.65f,feet.z);
        require(m.actors.projectiles.spawn(m.actors.combat,m.actors.player_combat,origin,out*-1.0f,playerArrowSpec()),"arrow spawned");
        const std::string log=run(w,40,fx.work+"/arrow.log");
        std::string line;const unsigned lines=countLines(log,"breakable map=",&line);
        std::printf("ARROW_RESULT index=%d entity=%ld lines=%u line=\"%s\" world_hits=%lu\n",index,(long)rec.entity_id,lines,line.c_str(),
                    (unsigned long)m.actors.projectiles.worldHits());
        uint32_t bytes=0;const uint8_t* bits=p.brokenBits(1001,fx.table.table_hash,&bytes);
        require(bit(bits,uint32_t(index)) && m.world.partRemoved(rec.coll_part),"arrow_breaks_crate: the prop's bit is set and its part removed");
        require(lines==1 && line.find(" source=projectile atk_obj=1 ")!=std::string::npos,"arrow_breaks_crate: one log line, source projectile, atkObj 1");
        require(w.persistent.save_worker.stop(),"save worker joined");
        close(w);
        std::puts("PASS arrow_breaks_crate");
        return 0;
    }

    // A firebomb dropped between two touching defense-0 props detonates on one of them; the blast sphere
    // (Bullet 111 child, AtkParam_Pc 1052 atkObj 1, blast_radius 0.4) breaks both.
    static int firebombBlastBreaksCrates(Fixture& fx) {
        World w;configure(w,fx.assets,fx.work+"/bomb.sav");newProgression(w.persistent.progression);
        auto& r=open(w);auto& m=r.map_;auto& p=w.persistent.progression;
        // The closest pair (centres 0.5..1.0 m) with clear air above their midpoint.
        int a=-1,b=-1;float best=1e9f;Vec3 drop;
        for(uint32_t i=0;i<fx.table.record_count;++i) {
            if(!plainProp(fx,i))continue;
            for(uint32_t j=i+1;j<fx.table.record_count;++j) {
                if(!plainProp(fx,j))continue;
                const Vec3 ci=boxCentre(fx.table.records[i]),cj=boxCentre(fx.table.records[j]);
                const float d=length(ci-cj);
                if(d<0.5f || d>=best || d>1.0f)continue;
                const Vec3 mid=(ci+cj)*0.5f;SurfaceHit up;
                const Vec3 top(mid.x,mid.y+0.6f,mid.z);
                if(r.gameplayCollision().raycast(top,Vec3(0,1,0),2.0f,&up))continue;
                best=d;a=int(i);b=int(j);drop=top+Vec3(0,1.8f,0);
            }
        }
        require(a>=0,"firebomb_blast_breaks_crates: two close defense-0 props with clear air");
        const auto& ra=fx.table.records[a];const auto& rb=fx.table.records[b];
        std::printf("BOMB_FIXTURE a=%ld b=%ld centres=%.3f drop=(%.3f %.3f %.3f)\n",(long)ra.entity_id,(long)rb.entity_id,best,drop.x,drop.y,drop.z);
        for(int i=0;i<10;++i)step(w,0,0,0,{});
        const auto* item=bomb_source::item(292);require(item,"firebomb item 292");
        const ProjectileSpec spec=playerBombSpec(*item);
        require(spec.blast_radius>0 && spec.source_attack==1052,"the bomb's blast and its AtkParam_Pc row");
        require(m.actors.projectiles.spawn(m.actors.combat,m.actors.player_combat,drop,Vec3(0,-1,0),spec),"bomb spawned");
        const std::string log=run(w,60,fx.work+"/bomb.log");
        std::string line;const unsigned lines=countLines(log,"breakable map=",&line);
        std::printf("BOMB_RESULT lines=%u first=\"%s\" detonations=%lu\n",lines,line.c_str(),(unsigned long)m.actors.projectiles.detonations());
        uint32_t bytes=0;const uint8_t* bits=p.brokenBits(1001,fx.table.table_hash,&bytes);
        require(m.actors.projectiles.detonations()==1,"firebomb_blast_breaks_crates: the bomb detonated once");
        require(bit(bits,uint32_t(a)) && bit(bits,uint32_t(b)),"firebomb_blast_breaks_crates: both props' bits are set");
        require(m.world.partRemoved(ra.coll_part) && m.world.partRemoved(rb.coll_part),"firebomb_blast_breaks_crates: both parts removed");
        require(lines==2 && countLines(log,"breakable map=m10_01_00_00 index=",nullptr)==2 && line.find(" source=projectile atk_obj=1 ")!=std::string::npos,
                "firebomb_blast_breaks_crates: two log lines, source projectile, atkObj 1");
        require(w.persistent.save_worker.stop(),"save worker joined");
        close(w);
        std::puts("PASS firebomb_blast_breaks_crates");
        return 0;
    }

    // Burg hollow 1010130 is put beside a defense-0 prop and the player right behind it, so the hollow's path
    // to the player runs through the prop; every other actor is off. `attacks`: the hollow may swing (else only
    // its body can touch the prop). Returns the hollow's closest approach to the prop's box centre.
    static float npcWalksInto(Fixture& fx,bool tough,bool attacks,const char* label,bool* broke,std::string* line) {
        World w;configure(w,fx.assets,fx.work+std::string("/npc_")+label+".sav",true);newProgression(w.persistent.progression);
        auto& r=open(w);auto& m=r.map_;auto& A=m.actors;auto& p=w.persistent.progression;
        require(A.enemy_ai_count>0 && m.breakables.on,"npc case: Burg hollows are placed and breakables are on");
        int index=-1;Vec3 spot_h,spot_p;float yaw_h=0,yaw_p=0;
        for(uint32_t i=0;i<fx.table.record_count && index<0;++i) {
            const auto& rec=fx.table.records[i];
            if(!plainProp(fx,i))continue;
            // The hollow stands 2.0 (or 1.5, 1.2) m, the player 0.3 (0.5, 0.4) m beyond the box's wider half extent.
            const float half=std::fmax(rec.box_half[0],rec.box_half[2]);
            const float margins[3][2]={{2.0f,0.3f},{1.5f,0.5f},{1.2f,0.4f}};
            for(const auto& mg:margins) for(int k=0;k<8 && index<0;++k) {
                // standingSpot scans 16 directions from `first`; the opposite direction (+8) must work as well.
                Vec3 f1,f2;float y1,y2;
                if(!standingSpot(r,rec,half+mg[0],&f1,&y1,true,k) || last_spot!=k)continue;
                if(!standingSpot(r,rec,half+mg[1],&f2,&y2,true,k+8) || last_spot!=k+8)continue;
                NavFilter filter;filter.allow_ladder=filter.allow_drop=filter.allow_unknown=false;NavLocateResult at;
                if(locateOnNavmesh(m.navmesh,f1,1,1.5f,.1f,filter,&at)==NavLocate::None ||
                   locateOnNavmesh(m.navmesh,f2,1,1.5f,.1f,filter,&at)==NavLocate::None)continue;  // both on the navmesh
                spot_h=f1;yaw_h=y1;spot_p=f2;yaw_p=y2;index=int(i);
            }
        }
        require(index>=0,"npc case: a prop with clear floor on both sides");
        const auto& rec=fx.table.records[index];
        // No defense-3 prop (a table, models o1000/o1001) lies where a hollow wakes (the hollows of the other
        // regions stay idle when put there), so `tough` raises the barrel's own record to a table's defense 3
        // in the map's loaded table: same prop, same hollow, same path.
        if(tough)const_cast<dsf::BreakableRecord&>(m.breakables.table.records[index]).defense=3;
        int ai_slot=-1;  // a plain encounter hollow (entity 1010130 chased the player in the probe runs)
        for(int j=0;j<A.enemy_ai_count;++j)if(A.actors[A.enemy_ai[j].actor].progression_key==1010130)ai_slot=j;
        require(ai_slot>=0,"npc case: hollow 1010130 is placed");
        // Only that hollow takes part: every other placed actor is switched off for the case.
        for(int j=0;j<A.enemy_ai_count;++j)if(j!=ai_slot)A.actors[A.enemy_ai[j].actor].visit_enabled=false;
        const int hollow=A.enemy_ai[ai_slot].actor;auto& npc=A.actors[hollow];
        npc.can_attack=attacks;  // without attacks only the body can touch the prop
        // Face each other: the hollow looks at the player (yaw towards -out of its side).
        A.world.setPosition(npc.ch,spot_h);A.world.setYaw(npc.ch,yaw_h+3.14159265f);A.combat.setPosition(npc.combat,spot_h);
        require(r.player.shortMove(spot_p,yaw_p,&r.gameplayCollision()),"player placed across the prop");
        r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
        std::printf("NPC_FIXTURE %s index=%d entity=%ld defense=%u key=%ld actor=%d hollow=(%.2f %.2f %.2f) player=(%.2f %.2f %.2f) centre=(%.2f %.2f %.2f)\n",
                    label,index,(long)rec.entity_id,unsigned(m.breakables.table.records[index].defense),(long)npc.progression_key,hollow,spot_h.x,spot_h.y,spot_h.z,
                    spot_p.x,spot_p.y,spot_p.z,boxCentre(rec).x,boxCentre(rec).y,boxCentre(rec).z);
        const Vec3 centre=boxCentre(rec);
        float closest=1e9f;uint32_t bytes=0;
        StdoutCapture capture;capture.begin(fx.work+std::string("/npc_")+label+".log");
        for(int n=0;n<900;++n) {
            step(w,0,0,0,{});
            r.player.heal(r.player.maxHealth());  // the hollow may hit the player: the case is about the prop
            CharTransform t;A.world.getTransform(npc.ch,&t);
            closest=std::fmin(closest,length(Vec3(t.position.x-centre.x,0,t.position.z-centre.z)));
            const uint8_t* bits=p.brokenBits(1001,fx.table.table_hash,&bytes);
            if(bit(bits,uint32_t(index)))break;
        }
        const std::string log=capture.end();
        const uint8_t* bits=p.brokenBits(1001,fx.table.table_hash,&bytes);
        *broke=bit(bits,uint32_t(index));
        countLines(log,"breakable map=",line);
        CharTransform t;A.world.getTransform(npc.ch,&t);
        std::printf("NPC_RESULT %s broke=%u closest=%.3f hollow_end=(%.2f %.2f %.2f) state=%d dormant=%u line=\"%s\"\n",label,unsigned(*broke),closest,
                    t.position.x,t.position.y,t.position.z,int(A.enemy_ai[ai_slot].output.state),unsigned(npc.dormant),line->c_str());
        require(w.persistent.save_worker.stop(),"save worker joined");
        close(w);
        return closest;
    }
    // A hollow walking into a defense-0 prop breaks it by contact; with the prop at defense 3 (a table's) the same
    // walk leaves it standing (NpcContact acts on defense 0 only), and the hollow's blade (atkObj 5) still breaks it.
    static int npcWalksIntoBarrel(Fixture& fx) {
        bool broke=false,kept=true,smashed=false;std::string line,other,swing;
        // Walking only: a defense-0 barrel breaks by contact, a defense-3 table stops the same hollow.
        const float near_barrel=npcWalksInto(fx,false,false,"barrel",&broke,&line);
        require(near_barrel<1.3f,"npc_walks_into_barrel: the hollow walked up to the barrel");
        require(broke && line.find(" source=npc_contact atk_obj=0 ")!=std::string::npos,"npc_walks_into_barrel: the barrel broke by npc contact");
        const float near_table=npcWalksInto(fx,true,false,"table",&kept,&other);
        require(near_table<1.3f,"npc_walks_into_barrel: the hollow walked up to the defense-3 prop");
        require(!kept && other.empty(),"npc_walks_into_barrel: the defense-3 prop stays intact against contact");
        // With attacks on, the hollow's blade (AtkParam_Npc atkObj 5 > defense 3) smashes the same table.
        npcWalksInto(fx,true,true,"table_swing",&smashed,&swing);
        require(smashed && swing.find(" source=npc atk_obj=5 ")!=std::string::npos,"npc_swing_breaks_table: the hollow's attack broke the table (atkObj 5)");
        std::puts("PASS npc_walks_into_barrel (+ npc_swing_breaks_table)");
        return 0;
    }
    static int npcProbe(Fixture& fx) {
        World w;configure(w,fx.assets,fx.work+"/probe.sav",true);newProgression(w.persistent.progression);
        auto& r=open(w);auto& A=r.map_.actors;
        std::printf("PROBE actors=%d ai=%d\n",A.actor_count,A.enemy_ai_count);
        for(int n=0;n<A.enemy_ai_count && n<12;++n) {
            auto& ai=A.enemy_ai[n];auto& a=A.actors[ai.actor];CharTransform t;A.world.getTransform(a.ch,&t);
            std::printf("PROBE ai=%d actor=%d key=%ld name=%s pos=(%.1f %.1f %.1f) dormant=%d visit=%d awake=%d parked=%d\n",n,ai.actor,(long)a.progression_key,
                        A.world.name(a.ch),t.position.x,t.position.y,t.position.z,a.dormant,a.visit_enabled,ai.awake!=nullptr,a.ai_parked);
        }
        return 0;
    }

    static int cameraIgnoresTable(Fixture& fx) {
        World w;configure(w,fx.assets,fx.work+"/camera.sav");newProgression(w.persistent.progression);
        auto& r=open(w);auto& m=r.map_;
        unsigned probed=0;
        for(uint32_t i=0;i<fx.table.record_count;++i) {
            const auto& rec=fx.table.records[i];
            if((rec.flags&dsf::kBrkCamHit) || rec.coll_part==dsf::kNoCollPart)continue;
            require(m.world.partFlags(rec.coll_part)&dsf::kCollPartNoCamera,"isCamHit=0 prop part carries kCollPartNoCamera");
            float player_distance=0;
            if(!rayMeetsPart(r.gameplayCollision(),rec,&player_distance))continue;  // no clear line to this one
            const Vec3 centre=boxCentre(rec);
            for(int k=0;k<8;++k) {
                const float a=float(k)*6.2831853f/8;const Vec3 out(std::sin(a),0,std::cos(a));
                SurfaceHit player_hit,camera_hit;
                if(!r.gameplayCollision().raycast(centre+out*1.6f,out*-1.0f,3.2f,&player_hit) || player_hit.part!=int(rec.coll_part))continue;
                const bool camera=r.cameraCollision().raycast(centre+out*1.6f,out*-1.0f,3.2f,&camera_hit);
                std::printf("CAMERA_PROBE index=%u model=o%04u part=%u player=%.3f camera=%s%.3f camera_part=%d\n",i,unsigned(rec.model),
                            rec.coll_part,player_hit.distance,camera?"":"none ",camera?camera_hit.distance:0.0f,camera?camera_hit.part:-1);
                require(!camera || (camera_hit.part!=int(rec.coll_part) && camera_hit.distance>player_hit.distance),
                        "camera_ignores_table: the camera probe is not shortened by the prop");
                ++probed;break;
            }
        }
        require(probed>0,"camera_ignores_table: at least one isCamHit=0 prop probed");
        require(w.persistent.save_worker.stop(),"save worker joined");
        close(w);
        std::printf("PASS camera_ignores_table probed=%u\n",probed);
        return 0;
    }
};
} // namespace ds::runtime

int main(int argc,char** argv) {
    if(argc<3){std::fprintf(stderr,"usage: %s <assets> <work dir> [case]\n",argv[0]);return 2;}
    using ds::runtime::RuntimeInputHarness;
    RuntimeInputHarness::Fixture fx;fx.assets=argv[1];fx.work=argv[2];
    const std::string which=argc>3?argv[3]:"all";
    const std::string map=std::string(argv[1])+"/maps/m10_01_00_00";
    if(access((map+"/breakables.dbk").c_str(),R_OK)!=0) {
        std::printf("SKIP breakables world tests: %s/breakables.dbk missing (needs the breakables overlay bundle)\n",map.c_str());
        return 0;
    }
    require(ds::loadBreakables((map+"/breakables.dbk").c_str(),&fx.table)==ds::LoadError::None,"breakables.dbk loads");
    if(FILE* f=std::fopen((map+"/breakables/debris.dpk").c_str(),"rb")) {
        std::fseek(f,0,SEEK_END);fx.pack.resize(size_t(std::ftell(f)));std::fseek(f,0,SEEK_SET);
        require(std::fread(fx.pack.data(),1,fx.pack.size(),f)==fx.pack.size(),"debris pack read");std::fclose(f);
    }
    ds::runtime::debris_host::reset();
    ds::runtime::debris_host::pack=fx.pack.data();ds::runtime::debris_host::pack_size=uint32_t(fx.pack.size());
    int rc=0;
    if(which=="all" || which=="roll_breaks_barrel")rc|=RuntimeInputHarness::rollBreaksBarrel(fx);
    if(which=="all" || which=="reload_keeps_broken")rc|=RuntimeInputHarness::reloadKeepsBroken(fx);
    if(which=="all" || which=="camera_ignores_table")rc|=RuntimeInputHarness::cameraIgnoresTable(fx);
    if(which=="all" || which=="melee_breaks_jar")rc|=RuntimeInputHarness::meleeBreaksJar(fx);
    if(which=="all" || which=="kick_breaks_jar")rc|=RuntimeInputHarness::kickBreaksJar(fx);
    if(which=="all" || which=="arrow_breaks_crate")rc|=RuntimeInputHarness::arrowBreaksCrate(fx);
    if(which=="all" || which=="firebomb_blast_breaks_crates")rc|=RuntimeInputHarness::firebombBlastBreaksCrates(fx);
    if(which=="npc_probe")rc|=RuntimeInputHarness::npcProbe(fx);
    if(which=="all" || which=="npc_walks_into_barrel")rc|=RuntimeInputHarness::npcWalksIntoBarrel(fx);
    ds::freeBreakables(&fx.table);
    return rc;
}
