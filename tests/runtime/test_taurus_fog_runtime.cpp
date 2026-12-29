// Production map/player/interaction/progression paths; offline placements and completion are
// HOST fixtures, never HID/native victory evidence.
#include "runtime/game_runtime.h"
#include "runtime/actor_integration.h"
#include "gameplay/boss/taurus_encounter.h"
#include "gameplay/boss/taurus_passage_source.h"
#include <cassert>
#include <memory>
#include <vector>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
public:
    static int run(const char* assets,const char* mode,const char* save_path) {
        ds::app::GameApp app;PersistentSession persistent;
        auto owner=std::make_unique<GameRuntime>(app,persistent);auto& r=*owner;auto& m=r.map_;auto& c=app.config();
        assert(std::strlen(assets)<sizeof(c.data_root));std::strcpy(c.data_root,assets);std::strcpy(c.map,"m10_01_00_00");
        c.async=c.sound=c.ui=c.title_screen=c.anim_lod=false;c.game=true;c.original_ai=true;
        auto& p=persistent.progression;p.newGame(7);assert(p.initializeKnightEquipment());assert(p.enterMap(world_maps::Burg));
        const bool completed=!std::strcmp(mode,"completed"),missing=!std::strcmp(mode,"missing");
        if(completed) {
            AsylumSaveData saved;assert(AsylumSaveCodec::loadFile(save_path,&saved));assert(p.restore(saved.progression));
            assert(p.flag(taurus_source::kDefeated));persistent.save_data=saved;persistent.progression_save_loaded=true;
            std::strcpy(persistent.checkpoint_map_,c.map);
        }
        m.lifecycle_.begin();std::strcpy(m.map_id_,c.map);assert(r.loadScene());r.initializeActors();
        const Vec3 before=r.player.position();const bool placed=r.initializePlayer();
        if(missing) {
            assert(!placed);assert(length(r.player.position()-before)==0);
            assert(!p.flag(taurus_source::kDefeated));r.shutdown();
            std::puts("TAURUS_FOG missing required collision rejected before placement, cleanup reached");return 0;
        }
        assert(placed);
        const auto find=[&](const char* name){int part=-1;for(uint32_t i=0;i<m.coll.part_count;++i)if(!std::strcmp(m.coll.parts[i].name,name)){assert(part<0);part=int(i);}return part;};
        const int entry=find("o1405_0000"),exit=find("o1406_0000");
        struct BarrierQuery {const CollisionData* data;int part;};
        BarrierQuery barrier_query{&m.coll,entry};CollisionFilter barrier_filter;
        barrier_filter.user=&barrier_query;barrier_filter.accept=[](uint32_t triangle,void* user) {
            const auto& q=*static_cast<const BarrierQuery*>(user);return q.data->triangles[triangle].part==q.part;
        };
        const auto separated=[&](){const auto feet=r.player.position();const auto& s=r.player.settings();
            return !m.col_query.anyOverlapCapsule(feet+Vec3(0,s.radius,0),feet+Vec3(0,s.height-s.radius,0),s.radius,barrier_filter);};
        const bool admission_only=!std::strcmp(mode,"admission");
        if(!admission_only){assert(entry>=0&&exit>=0);assert(m.world.partEnabled(entry)==!completed&&m.world.partEnabled(exit)==!completed);}
        const auto place=[&](Vec3 feet,float yaw){r.player.setStart(feet,yaw,&r.gameplayCollision());for(unsigned i=0;i<120;++i)r.player.update({},0,1.f/60,&r.gameplayCollision());assert(r.player.grounded());};
        const auto press=[&](uint32_t down){GameRuntime::Frame frame{};frame.down=down;frame.dt=1.f/60;r.updateLockAndInteractions(frame);};
        const Vec3 source_anchor(52.40999985f,17.16279411f,118.48999786f);
        place(source_anchor,-1.42635444f);press(0);
        bool inside=false;assert(m.actors.original_ai.data()->contains(1012898,r.player.position(),inside)&&inside);
        // Opposite facing remains a source-line refusal even inside the region.
        assert(!m.actors.taurus_fog_hint);
        for(unsigned i=0;i<30;++i){RuntimeFrame f{};f.dt=1.f/60;f.frame_ms=1000.f/60;assert(r.updatePlayer(f));} // the people's script sets its saved flags
        const auto revision=p.revision();const auto feet=r.player.position();
        for(unsigned i=0;i<3;++i){press(KEY_A);assert(r.player.actionClipId()!=7410);assert(p.revision()==revision);assert(length(r.player.position()-feet)==0);}
        place(source_anchor,1.71523821f);
        unsigned tick=0;
        const auto advance=[&](unsigned count){for(unsigned i=0;i<count;++i){RuntimeFrame f{};f.dt=1.f/60;f.frame_ms=1000.f/60;r.frame=++tick;assert(r.updatePlayer(f));assert(r.player.grounded());}};
        if(!completed) {
            press(0);assert(m.actors.taurus_fog_hint);
            auto& data=const_cast<CharacterData&>(playerView(&m.actors)); // the weapon pack view since 4ac9a03
            auto& base=m.actors.models[m.actors.player_model].data;const auto count=data.anim_count,base_count=base.anim_count;data.anim_count=base.anim_count=0;
            press(0);assert(!m.actors.taurus_fog_hint);press(KEY_A);assert(!m.player_passage.active());
            data.anim_count=count;if(&base!=&data)base.anim_count=base_count;
            const int anim=animationIndex(data,7410);assert(anim>=0);
            CharacterController::ActionClip clip;assert(actionClip(data,7410,&clip));assert(sourceActionWindows(data,unsigned(anim),&clip));
            assert(GroundedActionPassage::supports(taurus_fog_source::kEntry,data,unsigned(anim),clip));
            auto invalid=clip;invalid.windows[0].end=invalid.windows[0].start;
            const auto serial=r.player.actionSerial();
            assert(!m.player_passage.begin(r.player,invalid,true,r.gameplayCollision()));
            assert(!m.player_passage.active()&&r.player.actionSerial()==serial);
            assert(!m.player_passage.begin(r.player,clip,false,r.gameplayCollision()));
            auto unsupported=clip;unsupported.distance[20]=1000;
            assert(!m.player_passage.begin(r.player,unsupported,true,r.gameplayCollision()));
            assert(!m.player_passage.active()&&r.player.actionSerial()==serial&&length(r.player.position()-source_anchor)<.01f);
            assert(r.player.resumeHealth(.5f)); // offline HOST health fixture, before action admission
            press(KEY_A);assert(r.player.actionClipId()==7410&&m.player_passage.exempt());
            assert(m.player_passage.ignoresBodies());
            const auto accepted=r.player.actionSerial();
            SurfaceHit camera;const Vec3 eye=source_anchor+Vec3(0,1,0),forward(-.9895875f,0,.143932f);
            assert(r.gameplayCollision().raycast(eye,forward,2,&camera)&&camera.part==entry);
            assert(r.cameraCollision().raycast(eye,forward,2,&camera)&&camera.part==entry);
            CollisionHit npc;assert(m.col_query.raycast(eye,forward,2,{},&npc)&&npc.surface.part==entry);
            assert(!r.playerMotionCollision().raycast(eye,forward,2,&camera));
            assert(m.world.partEnabled(entry)&&m.world.partEnabled(exit));
            assert(r.player.invulnerable());
            HitInfo hit;hit.damage=50;hit.unblockable=true;assert(r.player.hit(hit)==HitResult::Ignored);
            for(unsigned i=0;i<80;++i){press(KEY_A);advance(1);assert(r.player.actionSerial()==accepted);}
            assert(r.player.position().x<51.85f&&r.player.position().x>51.14f); // inside capsule envelope
            r.paused=true;const auto paused=r.player.position();const auto time=r.player.stateTime();advance(6);
            assert(length(r.player.position()-paused)==0&&r.player.stateTime()==time&&m.player_passage.exempt());r.paused=false;
            auto& effects=persistent.player_.effects();auto poison=effects.snapshot();
            poison.ailments[0].effect=5251;poison.ailments[0].remaining=100;poison.ailments[0].tick_wait=0;
            assert(effects.restore(poison));advance(1);
            assert(r.player.state()==CharacterState::Dead&&r.player.health()==0&&!m.player_passage.active());
            assert(separated());
            assert(m.world.partEnabled(entry)&&m.world.partEnabled(exit));
            const auto death_revision=p.revision();assert(death_revision==revision); // fog owner has no death receipt
            effects.reset();
            place(source_anchor,1.71523821f);press(KEY_A);advance(90);assert(m.player_passage.active());
            assert(r.player.cancelAction(7410));r.synchronizePlayerPassage();
            assert(!m.player_passage.active()&&r.player.grounded()&&r.player.health()==r.player.maxHealth());
            assert(separated());
            // A new placement/action serial cannot inherit or be cancelled by the old owner.
            place(source_anchor,1.71523821f);press(KEY_A);assert(m.player_passage.active());
            place(source_anchor,1.71523821f);const auto new_serial=r.player.actionSerial();r.synchronizePlayerPassage();
            assert(!m.player_passage.active()&&r.player.actionSerial()==new_serial);
            if(!std::strcmp(mode,"unload")) {
                press(KEY_A);advance(85);assert(m.player_passage.active());r.shutdown();
                assert(!m.player_passage.active()&&!m.player_passage.bound()&&r.player.actionClipId()!=7410&&!m.world.valid());
                std::puts("PASS owned passage canceled before map query/DSC teardown");return 0;
            }
            press(KEY_A);advance(190);
            assert(!m.player_passage.active()&&r.player.actionClipId()!=7410&&r.player.position().x<50.5f);
            assert(p.revision()==revision&&!p.flag(taurus_source::kBattle)&&!p.flag(taurus_source::kEntranceSeen));
            assert(m.world.partEnabled(entry)&&m.world.partEnabled(exit));
            std::printf("TAURUS_PASSAGE normal source7410 grounded end=%.9f %.9f %.9f HP=%.9f; repeated/paused/death/cancel/stale controls passed\n",
                r.player.position().x,r.player.position().y,r.player.position().z,r.player.health());
            if(admission_only){r.shutdown();assert(!m.player_passage.active()&&!m.player_passage.bound());return 0;}
        } else {press(0);assert(!m.actors.taurus_fog_hint);press(KEY_A);assert(r.player.actionClipId()!=7410);}
        place(source_anchor,1.71523821f);
        // An enabled object blocks ordinary controller movement on the real support floor.
        if(!completed) {
            const auto start=r.player.position();
            for(unsigned i=0;i<180;++i){PlayerInput input;input.move_x=-1;r.player.update(input,0,1.f/60,&r.gameplayCollision());}
            assert(r.player.position().x>51.6f&&r.player.position().x<start.x);
            // This side approach satisfies the source predicate, but its root
            // route hits the unrelated h1117B1 wall. The preflight must refuse
            // without enabling an exemption or advancing the action identity.
            assert(lineActionGeometry(taurus_fog_source::kEntry,r.player.position(),r.player.yaw())&&separated());
            press(0);assert(m.actors.taurus_fog_hint);const auto blocked_serial=r.player.actionSerial();
            press(KEY_A);assert(!m.player_passage.active()&&r.player.actionSerial()==blocked_serial);
            place(source_anchor,1.71523821f);
            for(unsigned i=0;i<180;++i){PlayerInput input;input.move_z=1;r.player.update(input,1.71523821f,1.f/60,&r.gameplayCollision());}
            // Normal forward contact is clear of that wall. Its capsule may
            // overlap the rotated box's AABB without touching the box itself.
            assert(lineActionGeometry(taurus_fog_source::kEntry,r.player.position(),r.player.yaw())&&separated());
            press(0);assert(m.actors.taurus_fog_hint);press(KEY_A);assert(m.player_passage.active());advance(190);
            assert(!m.player_passage.active()&&r.player.position().x<50&&separated());
            const auto reward_before=p.souls();assert(finishTaurusEncounter(p,r.player.position()));
            assert(p.souls()==reward_before+taurus_source::kSouls);
            const auto once=p.revision();const auto rng=p.snapshot().loot_rng;
            assert(!finishTaurusEncounter(p,r.player.position()));assert(p.revision()==once&&p.snapshot().loot_rng==rng);
            GameRuntime::Frame frame{};r.map_module_.get().beforeNpcUpdate(r,frame);
            assert(!m.world.partEnabled(entry)&&!m.world.partEnabled(exit));
            AsylumSaveData saved;saved.progression=p.snapshot();saved.checkpoint_valid=true;
            saved.checkpoint_entity=1012962;saved.checkpoint_position=source_anchor;saved.checkpoint_yaw=1.71523821f;
            assert(AsylumSaveCodec::saveFile(save_path,saved));
            AsylumSaveData decoded;assert(AsylumSaveCodec::loadFile(save_path,&decoded));assert(p.restore(decoded.progression));
            for(unsigned i=0;i<3;++i){assert(p.restore(decoded.progression));r.map_module_.get().beforeNpcUpdate(r,frame);assert(!m.world.partEnabled(entry)&&!m.world.partEnabled(exit));}
            assert(p.souls()==saved.progression.souls&&p.snapshot().loot_rng==rng);
            r.player.kill();r.map_module_.get().actorsReset(r);
            assert(!m.world.partEnabled(entry)&&!m.world.partEnabled(exit));
            std::printf("TAURUS_FOG fixture completion once souls=%u save_codec=%u snapshot=%u path=%s\n",p.souls(),AsylumSaveCodec::kVersion,saved.progression.version,save_path);
        } else {
            const auto start=r.player.position();
            for(unsigned i=0;i<120;++i){PlayerInput input;input.move_x=-1;r.player.update(input,0,1.f/60,&r.gameplayCollision());}
            assert(r.player.position().x<50.5f&&r.player.position().x<start.x);
            assert(!finishTaurusEncounter(p,r.player.position()));
            std::printf("TAURUS_FOG separate load from actual HOST fixture save, no phantom entry barrier souls=%u\n",p.souls());
        }
        // Taurus entry/exit, then the Bell Gargoyle entry/exit (still up: flag 3 is not set here),
        // then the two walls of light (EMEVD 11010090: the map's script shows each until its first crossing).
        RuntimeFrame visual;r.map_module_.get().prepareVisuals(r,visual);assert(visual.fog_gates.count==6);
        assert(!visual.fog_gates.instances[0].enabled&&!visual.fog_gates.instances[1].enabled);
        assert(visual.fog_gates.instances[2].enabled&&visual.fog_gates.instances[3].enabled);
        assert(visual.fog_gates.instances[4].enabled&&visual.fog_gates.instances[5].enabled);
        assert(visual.fog_gates.instances[4].entity==1011701&&visual.fog_gates.instances[5].entity==1011703);
        r.shutdown();assert(!m.world.valid()&&m.coll.data==nullptr);
        std::puts("PASS Taurus passage/collision/state/restore/cleanup HOST; no native or hardware claim");return 0;
    }
};
}
int main(int argc,char** argv){assert(argc==4);return ds::runtime::RuntimeInputHarness::run(argv[1],argv[2],argv[3]);}
