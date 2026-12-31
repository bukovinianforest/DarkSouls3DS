// The event script of a map without a hand-written module on the production load, actor, collision and frame paths, at
// 30 frames a second (HOST fixture). Needs converted maps:
//   scripted_map_runtime_tests <DarkSouls3DS dir> depths
//   scripted_map_runtime_tests <DarkSouls3DS dir> lifts <map>...    rides every lift of each map
//   scripted_map_runtime_tests <DarkSouls3DS dir> handles <map>...  tries every door, lever and button of each map
//   scripted_map_runtime_tests <DarkSouls3DS dir> travels <map>...  stands where the scripts of all maps send the player
//   scripted_map_runtime_tests <DarkSouls3DS dir> treasures <map>...  takes every treasure of each map
//   scripted_map_runtime_tests <DarkSouls3DS dir> mimics <map>...   opens and strikes every mimic of each map
//   scripted_map_runtime_tests <DarkSouls3DS dir> moves <map>...    everybody a script moves comes to rest on a floor
//   scripted_map_runtime_tests <DarkSouls3DS dir> people           the prisoner and the merchant of the Depths, then all of:
//     hunters   beside the hunters of the forest, with all their models awake        dusk    Dusk of Oolacile, from golem to shop
//     covenant  the cat's oath, betrayal and absolution                              altar   an altar that takes an oath
//     golem     the captive each map shows in the golden golem                       lights  what scripts light on objects
//   scripted_map_runtime_tests <DarkSouls3DS dir> magic            Oolacile's sorceries and the soul masses, in the Depths
//   scripted_map_runtime_tests <DarkSouls3DS dir> rings            the rings of backstabs and of rolls
//   scripted_map_runtime_tests <DarkSouls3DS dir> abyss            the ring that lets one walk in the Abyss
//   scripted_map_runtime_tests <DarkSouls3DS dir> people           the prisoner and the merchant of the Depths
//   scripted_map_runtime_tests <DarkSouls3DS dir> speakers <map>...  talks to everybody each map has at the start
//   scripted_map_runtime_tests <DarkSouls3DS dir> firelink         the people of a map with a hand-written module
//   scripted_map_runtime_tests <DarkSouls3DS dir> graveyard        its dead, who rise from the ground
//   scripted_map_runtime_tests <DarkSouls3DS dir> burg             the same in the Undead Burg
//   scripted_map_runtime_tests <DarkSouls3DS dir> sif|butterfly|basin   a boss of Darkroot from its wall to its reward
//   scripted_map_runtime_tests <DarkSouls3DS dir> beatrice         the helper at the butterfly
//   scripted_map_runtime_tests <DarkSouls3DS dir> questions        what AI scripts of ordinary enemies ask of the world
//   scripted_map_runtime_tests <DarkSouls3DS dir> volleys          enemies and bosses that fire several bullets at once
//   scripted_map_runtime_tests <DarkSouls3DS dir> sounds <map>...   hears every place with a short loop of each map
//   scripted_map_runtime_tests <DarkSouls3DS dir> list <map>...     loads each map, lists the events that do not run
// Placements, items and breaks are fixtures; nothing here is console or original-game evidence.
#include "gameplay/progression/spare_items.h"
#include "runtime/maps/platform_pose.h"
#include "scripted_map_harness.inc"
namespace ds::runtime {
class RuntimeInputHarness {
#include "scripted_map_harness.inc"
    static constexpr const char* kDepths="m10_00_00_00";
public:
    static void doors(const char* root) {
        const auto nothing=[](ProgressionState&){};
        {
            // An ObjAct door without a key opens from both sides, once, and stays open after a reload.
            for(int side=0;side<2;++side) {
                auto b=boot(root,kDepths,nullptr,nothing);
                const int door=15,body=part(*b,"o1315_0001"),handle=side?100:101;
                REQUIRE(!std::strncmp(b->script().data().objects[door].part,"o1315_0001",16));
                REQUIRE(blocks(*b,body));
                before(*b,door,handle,1.4f,-1);frame(*b->r);REQUIRE(!hint(*b));   // too far
                before(*b,door,handle,.6f,1);frame(*b->r);REQUIRE(!hint(*b));     // looking away
                before(*b,door,handle,.6f,-1);REQUIRE(press(*b));
                REQUIRE(b->r->player.actionClipId()==(side?7112u:7110u));
                REQUIRE(blocks(*b,body));
                frames(*b->r,2.5f);
                REQUIRE(!blocks(*b,body) && b->persistent.progression.flag(61000501));
                where(*b,"opened");
                before(*b,door,handle,.6f,-1);frame(*b->r);REQUIRE(!hint(*b));
            }
        }
        {
            auto b=boot(root,kDepths,nullptr,[](ProgressionState& p){REQUIRE(p.setFlag(61000501));});
            REQUIRE(!blocks(*b,part(*b,"o1315_0001")) && blocks(*b,part(*b,"o1315_0000")));
        }
        {
            // The ObjAct door that wants goods 2018.
            auto b=boot(root,kDepths,nullptr,nothing);
            const int door=row(*b,1001315),body=part(*b,"o1315_0000");
            before(*b,door,101,.6f,-1);REQUIRE(press(*b));frames(*b->r,2.5f);
            REQUIRE(blocks(*b,body) && !b->persistent.progression.flag(61000500));
            REQUIRE(b->persistent.progression.add(inventoryKey(ItemKind::Goods,2018),1));
            before(*b,door,101,.6f,-1);REQUIRE(press(*b));frames(*b->r,2.5f);
            REQUIRE(!blocks(*b,body) && b->persistent.progression.flag(61000500));
        }
        {
            // The sewer door is an event's own: goods 2007, then the player walks to dummy 120 and pushes.
            auto b=boot(root,kDepths,nullptr,nothing);
            const int door=row(*b,1001200),body=b->script().object(1001200)->part;
            before(*b,door,100,.8f,-1);REQUIRE(press(*b));frames(*b->r,1);
            REQUIRE(blocks(*b,body));
            REQUIRE(b->persistent.progression.add(inventoryKey(ItemKind::Goods,2007),1));
            before(*b,door,100,.8f,-1);REQUIRE(press(*b));
            frame(*b->r);frame(*b->r);
            REQUIRE(b->r->player.actionClipId()==7120);
            frames(*b->r,8);
            REQUIRE(!blocks(*b,body));
        }
        {
            // A door that opens from one side only (dummy 101); the other side only tells so.
            auto b=boot(root,kDepths,nullptr,nothing);
            const int door=row(*b,1001319),body=b->script().object(1001319)->part;
            before(*b,door,100,.8f,-1);REQUIRE(press(*b));frames(*b->r,3);
            REQUIRE(blocks(*b,body));
            before(*b,door,101,.8f,-1);REQUIRE(press(*b));frames(*b->r,4);
            REQUIRE(!blocks(*b,body));
        }
        std::puts("doors: PASS");
    }
    static void objects(const char* root) {
        auto b=boot(root,kDepths,nullptr,[](ProgressionState&){});
        auto& r=*b->r;
        ProgressionState::Snapshot held;int inside=-1;
        {
            // The chest is used from in front and keeps its body.
            const auto* chest=b->script().object(1001650);
            before(*b,row(*b,1001650),100,.5f,-1);REQUIRE(press(*b));
            REQUIRE(r.player.actionClipId()==7521);
            frames(r,2.5f);
            REQUIRE(blocks(*b,chest->part) && chest->clip==0 && !chest->moving);
            // What it holds is on offer only now, once, and it stays empty after a reload.
            const auto& d=b->script().data();
            for(uint32_t i=0;i<d.treasures.count;++i)if(d.treasures[i].entity==1001650)inside=int(i);
            REQUIRE(inside>=0 && (d.treasures[uint32_t(inside)].flags&dsf::kEventTreasureChest));
            const uint32_t lot=d.treasures[uint32_t(inside)].lots[0];
            auto& p=b->persistent.progression;
            REQUIRE(b->script().treasureLeft(uint32_t(inside)) && p.lotDue(lot));
            before(*b,row(*b,1001650),100,.5f,-1);REQUIRE(press(*b));
            REQUIRE(!p.lotDue(lot) && !b->script().treasureLeft(uint32_t(inside)));
            held=p.snapshot();
        }
        {
            // The fog wall: a press beside it moves the player through and it is gone for good.
            const Vec3 side=region(*b,1002600);
            const auto* wall=b->script().object(1001700);
            const Vec3 at(b->script().data().objects[uint32_t(row(*b,1001700))].position[0],side.y,
                          b->script().data().objects[uint32_t(row(*b,1001700))].position[2]);
            place(r,side,events::flatUnit(at-side));
            REQUIRE(press(*b));frames(r,4);
            const Vec3 now=r.player.position();
            std::printf("fog wall: side=(%.2f %.2f) wall=(%.2f %.2f) after=(%.2f %.2f %.2f) blocks=%d\n",side.x,side.z,at.x,at.z,
                        now.x,now.y,now.z,int(blocks(*b,wall->part)));
            REQUIRE(length(now-at)>.5f && events::flatDot(now-at,side-at)<0 && !blocks(*b,wall->part));
        }
        {
            // Without its boss (data converted before BOSSES knew it) the wall must not close the way.
            const bool here=sourceBossOfEntity(&r.map_.actors,1000800)!=nullptr;
            REQUIRE(blocks(*b,b->script().object(1001990)->part)==here);
            visuals::FogGateFrame gates;b->script().fogGates(&gates);
            REQUIRE(gates.count==2);
            for(unsigned i=0;i<gates.count;++i)if(gates.instances[i].entity==1001991)REQUIRE(gates.instances[i].enabled==here);
        }
        {
            int open=0;
            for(uint32_t i=0;i<r.map_.ladders.count();++i)
                open+=r.map_module_.get().ladderOpen(r,r.map_.ladders.ladder(i).foot,false);
            std::printf("ladders: %d of %u open\n",open,unsigned(r.map_.ladders.count()));
            REQUIRE(open>0);
        }
        b.reset();  // one map at a time, as in the game
        b=boot(root,kDepths,nullptr,[&](ProgressionState& q){REQUIRE(q.restore(held));});
        frame(*b->r);
        REQUIRE(!b->script().treasureLeft(uint32_t(inside)) && b->script().object(1001650)->clip==0);
        std::puts("objects: PASS");
    }
    static void enemies(const char* root) {
        auto b=boot(root,kDepths,nullptr,[](ProgressionState&){});
        auto& r=*b->r;
        {
            // Slimes hang from the ceiling until the player walks under them; a rest puts them back.
            Actor& slime=actor(*b,1000100);
            const Vec3 up=feet(*b,1000100);
            REQUIRE(slime.awaiting && !slime.held);
            frames(r,1);REQUIRE(length(feet(*b,1000100)-up)<.01f);
            place(r,region(*b,1002100));frames(r,3);
            const Vec3 down=feet(*b,1000100);
            std::printf("slime: y %.2f -> %.2f\n",up.y,down.y);
            REQUIRE(down.y<up.y-1 && !slime.awaiting);
            place(r,Vec3(-128.15f,-81.1f,20.f));
            respawnActors(&r.map_.actors);r.map_module_.get().actorsReset(r);
            frame(r);
            REQUIRE(length(feet(*b,1000100)-up)<.01f && slime.awaiting);
        }
        {
            // An enemy behind a barrel breaks it and appears when the player comes within 3 m.
            Actor& hidden=actor(*b,1000150);
            REQUIRE(!hidden.visit_enabled);
            auto& breakables=r.map_.breakables;
            REQUIRE(breakables.on && breakables.merged);
            const auto* barrel=b->script().object(1001100);
            REQUIRE(barrel->breakable>=0 && blocks(*b,barrel->part));
            const Vec3 nook=feet(*b,1000150);
            place(r,nook+Vec3(3.4f,0,0));frame(r);frame(r);REQUIRE(!hidden.visit_enabled);
            place(r,nook+Vec3(2.4f,0,0));frames(r,.2f);
            REQUIRE(barrel->destroyed && !blocks(*b,barrel->part) && hidden.visit_enabled);
            place(r,Vec3(-128.15f,-81.1f,20.f));
            respawnActors(&r.map_.actors);r.map_module_.get().actorsReset(r);frame(r);
            REQUIRE(!barrel->destroyed && blocks(*b,barrel->part) && !hidden.visit_enabled);
        }
        {
            // The one that chops at its table does not notice the player before the script lets it.
            Actor& cook=actor(*b,1000200);
            REQUIRE(cook.event_controlled);
        }
        std::puts("enemies: PASS");
    }
    // Barrels, crates and furniture of a map: each stands in the way, a roll breaks what a roll may break, the way is
    // free then, and the save keeps it.
    static void props(const char* root,const char* map) {
        const auto nothing=[](ProgressionState&){};
        ProgressionState::Snapshot kept;unsigned solid=0,broke=0,tough=0;
        {
            auto b=boot(root,map,nullptr,nothing);auto& r=*b->r;auto& B=r.map_.breakables;
            // The Kiln has nothing to break.
            if(!std::strcmp(map,"m18_00_00_00")){REQUIRE(!B.on);std::printf("props %s: none\n",map);return;}
            REQUIRE(B.on && B.debris && B.broken==0);
            const uint32_t own=B.scripted_first<B.table.record_count?B.scripted_first:B.table.record_count;
            REQUIRE(own>0);
            for(uint32_t i=0;i<own;++i) {
                const auto& rec=B.table.records[i];
                REQUIRE(rec.coll_part!=dsf::kNoCollPart && r.map_.world.partEnabled(rec.coll_part) && !B.system.broken(i));
                ++solid;
            }
            const uint8_t roll=1;   // AtkParam_Pc 304
            for(uint32_t i=0;i<own;++i) {
                const auto& rec=B.table.records[i];
                CharTransform t;std::memcpy(t.rotation,rec.rotation,sizeof(t.rotation));
                t.position=Vec3(rec.position[0],rec.position[1],rec.position[2]);
                const Vec3 centre=applyMat34(transformMatrix(t),Vec3(rec.box_center[0],rec.box_center[1],rec.box_center[2]));
                for(int k=0;k<=rec.hp && !B.system.broken(i);++k)B.system.overlapSphere(centre,.05f,roll,BreakSource::PlayerRoll);
                frame(r);
                if(rec.defense>=roll){REQUIRE(!B.system.broken(i));++tough;continue;}
                if(!B.system.broken(i))continue;
                REQUIRE(r.map_.world.partRemoved(rec.coll_part));++broke;
            }
            REQUIRE(broke>0);
            kept=b->persistent.progression.snapshot();
        }
        {
            auto b=boot(root,map,nullptr,[&](ProgressionState& q){REQUIRE(q.restore(kept));});
            auto& B=b->r->map_.breakables;
            REQUIRE(B.on && B.broken==broke);
            for(uint32_t i=0;i<B.table.record_count && i<B.scripted_first;++i)
                if(B.system.broken(i))REQUIRE(b->r->map_.world.partRemoved(B.table.records[i].coll_part));
        }
        std::printf("props %s: solid=%u broken by a roll=%u too hard for it=%u, kept by the save: PASS\n",map,solid,broke,tough);
    }
    // The player rolls into the nearest barrel from a clear spot, with the pad.
    static void rollThroughBarrel(const char* root) {
        auto b=boot(root,kDepths,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});auto& r=*b->r;auto& B=r.map_.breakables;
        unsigned tried=0;
        for(uint32_t i=0;i<B.table.record_count && i<B.scripted_first && tried<6;++i) {
            const auto& rec=B.table.records[i];
            if(rec.defense>=1 || rec.hp>1 || B.system.broken(i))continue;
            const Vec3 at(rec.position[0],rec.position[1],rec.position[2]);
            for(int k=0;k<8;++k) {
                const float a=float(k)*6.2831853f/8;const Vec3 out(std::sin(a),0,std::cos(a));
                SurfaceHit ground,hit;const Vec3 spot=at+out*2.f;
                if(!r.gameplayCollision().ground(spot+Vec3(0,1,0),2,&ground) || std::fabs(ground.point.y-at.y)>.25f)continue;
                if(!r.gameplayCollision().raycast(ground.point+Vec3(0,.4f,0),out*-1.f,2.f,&hit) || hit.part!=int(rec.coll_part))continue;
                if(!tryPlace(r,ground.point,out*-1.f))continue;
                r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
                ++tried;frames(r,.4f);
                // The pad's up is the camera's forward, and the camera stands behind the player.
                const auto push=[&](uint32_t down,uint32_t up,bool stick) {
                    runtime_hid_host::down=down;runtime_hid_host::held=down;runtime_hid_host::up=up;
                    runtime_hid_host::circle.dx=0;runtime_hid_host::circle.dy=stick?150:0;
                    runtime_hid_host::advance(1.f/30);++r.frame;GameRuntime::Frame f;
                    REQUIRE(r.pollInput(f));REQUIRE(r.updatePlayer(f));r.prepareView(f);r.updateCombat(f);
                    releaseResidencyGpu(&r.map_.actors,&r.renderer);
                };
                push(KEY_A,0,true);push(0,KEY_A,true);   // the world layout reads the physical A as "dodge"
                bool rolled=false;
                for(int n=0;n<45;++n){push(0,0,n<4);rolled|=r.player.state()==CharacterState::Rolling;}
                std::printf("roll at prop %u model o%04u: rolled=%d broken=%d\n",unsigned(i),unsigned(rec.model),int(rolled),int(B.system.broken(i)));
                if(!rolled)continue;
                REQUIRE(B.system.broken(i) && r.map_.world.partRemoved(rec.coll_part));
                std::puts("roll through a barrel: PASS");return;
            }
        }
        REQUIRE(false);
    }
    // Enemies whose own place lies up to 1.5 m off the navmesh, their floor free of it: they come for the player all the
    // same, through no wall and over a floor all the way, and go back to about their place when the player is gone.
    static void offMesh(const char* root) {
        struct Stray { const char* map; const char* part; };
        constexpr Stray strays[]={{kDepths,"c1200_0003"},{"m14_00_00_00","c3380_0031"},{"m14_00_00_00","c2810_0012"},{"m10_01_00_00","c2540_0025"},{"m10_01_00_00","c2550_0009"}};
        NavFilter filter;filter.allow_ladder=filter.allow_drop=filter.allow_unknown=false;
        std::unique_ptr<Boot> b;const char* map="";
        for(const auto& s:strays) {
            if(std::strcmp(map,s.map)){b.reset();b=boot(root,map=s.map,nullptr,[](ProgressionState&){});frames(*b->r,1);}
            auto& r=*b->r;auto& m=r.map_;auto& A=m.actors;const auto& floor=r.gameplayCollision();
            EnemyAiRuntime* ai=nullptr;
            for(int j=0;j<A.enemy_ai_count;++j)
                if(const char* name=A.world.name(A.actors[A.enemy_ai[j].actor].ch);name && !std::strcmp(name,s.part))ai=&A.enemy_ai[j];
            REQUIRE(ai);
            const Actor& a=A.actors[ai->actor];const Vec3 home=a.home;CharTransform t;NavLocateResult at;
            REQUIRE(locateOnNavmesh(m.navmesh,home,1.5f,2,.75f,filter,&at)==NavLocate::None);
            Vec3 spot;bool found=false;
            for(float off:{8.f,7.f,6.f,5.f,4.f,3.f})for(int k=0;!found && k<24;++k) {
                const Vec3 q=home+Vec3(std::sin(k*.2618f),0,std::cos(k*.2618f))*off;SurfaceHit under,wall;
                if(locateOnNavmesh(m.navmesh,q,2.5f,3,.1f,filter,&at)==NavLocate::None || !floor.ground(at.point.pos+Vec3(0,.5f,0),1.5f,&under))continue;
                spot=under.point;const Vec3 line=spot-home;
                found=std::fabs(line.y)<=2.5f && !floor.raycast(home+Vec3(0,1.3f,0),normalize(line),length(line),&wall) && tryPlace(r,spot,line*-1.f);
            }
            REQUIRE(found);
            A.world.setYaw(a.ch,std::atan2(spot.x-home.x,spot.z-home.z));
            float moved=0,above=0;Vec3 was=home;
            for(int n=0;n<15*30;++n) {
                r.player.heal(r.player.maxHealth());frame(r);
                REQUIRE(a.aliveForGameplay() && A.world.getTransform(a.ch,&t));
                const Vec3 step=t.position-was;const float far=length(step);SurfaceHit hit;
                REQUIRE(far<.001f || !floor.raycast(was+Vec3(0,1,0),step*(1/far),far,&hit));
                above=std::max(above,floor.ground(t.position+Vec3(0,.5f,0),3,&hit)?t.position.y-hit.point.y:9.f);
                moved=std::max(moved,length(Vec3(t.position.x-home.x,0,t.position.z-home.z)));was=t.position;
            }
            std::printf("off the mesh: %s %s moved=%.2f above=%.2f requests=%u failures=%u\n",s.map,s.part,moved,above,unsigned(ai->nav_requests),unsigned(ai->nav_failures));
            REQUIRE(moved>1 && above<1.5f);
            bool gone=false;
            for(int j=0;j<A.enemy_ai_count && !gone;++j) {
                const Vec3 q=A.actors[A.enemy_ai[j].actor].home;
                gone=length(q-home)>45 && tryPlace(r,q+Vec3(0,.1f,0),Vec3(0,0,1));
            }
            REQUIRE(gone);
            for(int n=0;n<30*30;++n){r.player.heal(r.player.maxHealth());frame(r);}
            REQUIRE(A.world.getTransform(a.ch,&t));
            const float back=length(Vec3(t.position.x-home.x,0,t.position.z-home.z));
            std::printf("off the mesh: %s %s back at %.2f m, state %d\n",s.map,s.part,back,int(ai->output.state));
            REQUIRE(back<2 && ai->output.state==HollowAiState::Idle);
        }
        std::puts("enemies off the mesh: PASS");
    }
    // Pillars (defense 90) that stand within 40 m of a place; `nearest`: the record of the nearest.
    static int pillars(Boot& b,const Vec3& at,int* nearest=nullptr) {
        const auto& B=b.r->map_.breakables;int count=0;float least=40;
        for(uint32_t i=0;i<B.table.record_count;++i) {
            const auto& rec=B.table.records[i];const float d=length(Vec3(rec.position[0],rec.position[1],rec.position[2])-at);
            if(rec.defense!=90 || B.system.broken(i) || d>=40)continue;
            ++count;
            if(d<least){least=d;if(nearest)*nearest=int(i);}
        }
        return count;
    }
    // The blows of a boss (atkObj 100) take down the pillars of its arena: the Asylum Demon goes for a player beside one.
    static void bossProps(const char* root) {
        auto b=boot(root,"m18_01_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& demon=r.map_.actors.asylum_boss;const auto& B=r.map_.breakables;
        REQUIRE(r.map_.actors.asylum_boss_spawned && B.on);
        r.map_.asylum_events.onMapLoad(b->persistent.progression,true);
        place(r,Vec3(3.1f,197.1f,23));frames(r,12);                 // region 1812996: it comes down
        const Vec3 centre=demon.feet();const int before=pillars(*b,centre);int after=before,seconds=0;
        for(;seconds<120 && after==before;++seconds) {
            int i=-1;
            if(seconds%6==0 && pillars(*b,demon.feet(),&i)) {
                const auto& p=B.table.records[i].position;const Vec3 at(p[0],p[1],p[2]),way=events::flatUnit(at-demon.feet());
                const Vec3 side=seconds%12?Vec3(way.z,0,-way.x)*1.6f:way*1.6f;
                if(!tryPlace(r,at+side,way*-1.f))tryPlace(r,at-side,way*-1.f);
            }
            for(int n=0;n<30;++n){r.player.heal(r.player.maxHealth());frame(r);}
            after=pillars(*b,centre);
        }
        std::printf("asylum demon: pillars %d -> %d after %d s\n",before,after,seconds);
        REQUIRE(before>0 && after<before);
        std::puts("boss breaks pillars: PASS");
    }
    // An enemy that looks away hears a roll, minds its place and turns to it; it does not hear a player who stands, walks a
    // little away, or wears the ring that takes the noise.
    static void hearing(const char* root) {
        auto b=boot(root,kDepths,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;
        const auto drive=[&](uint32_t down,uint32_t up,int stick) {
            runtime_hid_host::down=down;runtime_hid_host::held=down;runtime_hid_host::up=up;
            runtime_hid_host::circle.dx=0;runtime_hid_host::circle.dy=stick;
            runtime_hid_host::advance(1.f/30);++r.frame;GameRuntime::Frame f;
            REQUIRE(r.pollInput(f));REQUIRE(r.updatePlayer(f));r.prepareView(f);r.updateCombat(f);
            releaseResidencyGpu(&r.map_.actors,&r.renderer);
        };
        const auto yawOf=[&](CharHandle h){CharTransform at;REQUIRE(A.world.getTransform(h,&at));return 2*std::atan2(at.rotation[1],at.rotation[3]);};
        unsigned turned=0,silent=0,tried=0;
        for(int n=0;n<A.enemy_ai_count && (turned<2 || silent<2);++n) {
            auto& ai=A.enemy_ai[n];auto& a=A.actors[ai.actor];
            const auto* npc=sourceNpcVariant(a.progression_key);const auto* ear=npc?listener(npc->think):nullptr;
            if(!ear || !a.aliveForGameplay() || !a.visit_enabled || a.event_controlled)continue;
            const bool quiet=turned>=2; // the last ones are for the ring
            CharTransform t;REQUIRE(A.world.getTransform(a.ch,&t));
            const Vec3 back=a.home-t.position;if(length(back)>1)continue;
            bool placed=false;
            for(int k=-2;k<=2 && !placed;++k) {
                const float yaw=yawOf(a.ch)+float(M_PI)+float(k)*.35f;const Vec3 out(std::sin(yaw),0,std::cos(yaw));SurfaceHit ground;
                if(!r.gameplayCollision().ground(t.position+out*5.f+Vec3(0,1,0),2,&ground) || std::fabs(ground.point.y-t.position.y)>.5f)continue;
                placed=tryPlace(r,ground.point,out);
            }
            if(!placed)continue;
            if(quiet && p.equipped(EquipmentSlot::Ring1)!=123){REQUIRE(p.add(inventoryKey(ItemKind::Accessory,123),1));REQUIRE(p.equip(EquipmentSlot::Ring1,123));r.refreshPlayerStats(true);}
            ai.controller.reset(a.home);ai.heard_left=0;A.noise.clear();
            r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
            for(int f=0;f<20;++f)drive(0,0,0);
            if(ai.controller.state()!=HollowAiState::Idle || length(actorFeet(&A,ai.actor)-r.player.position())>6)continue;
            REQUIRE(ai.heard_left==0 && A.noise.range==0);
            for(int f=0;f<8;++f)drive(0,0,50);                                   // a walk
            const bool walked=ai.heard_left>0;const float step=A.noise.range;
            for(int f=0;f<10;++f)drive(0,0,0);
            if(ai.controller.state()!=HollowAiState::Idle)continue;
            ++tried;
            const float before=yawOf(a.ch);float loudest=0,held=0;
            drive(KEY_A,0,150);drive(0,KEY_A,150);
            bool seen=false,heard=false,faced=false;float closest=10;
            for(int f=0;f<75;++f) {
                drive(0,0,f<3?150:0);loudest=std::max(loudest,A.noise.range);
                if(ai.heard_left>0){heard=true;held=std::max(held,ai.heard_left);}
                const Vec3 d=(heard?ai.heard_point:r.player.position())-actorFeet(&A,ai.actor);
                if(heard && std::fabs(std::remainder(std::atan2(d.x,d.z)-yawOf(a.ch),6.2831853f))<.35f)faced=true;
                closest=std::min(closest,length(d));
                seen|=ai.controller.state()!=HollowAiState::Idle && ai.controller.state()!=HollowAiState::ReturnHome;
            }
            std::printf("ear %ld think=%u action=%u ring=%d: walk %.2f heard=%d, roll %.2f heard=%d for %.1f s, yaw %.2f -> %.2f faced=%d saw=%d nearest=%.2f\n",long(a.progression_key),
                unsigned(npc->think),unsigned(ear->action),int(quiet),step,int(walked),loudest,int(heard),held,before,yawOf(a.ch),int(faced),int(seen),closest);
            REQUIRE(!walked);
            if(quiet){REQUIRE(!heard && loudest==0);++silent;}
            else if(heard){REQUIRE(loudest>9 && held>9.5f && held<=10.01f && (faced || seen));++turned;}
        }
        std::printf("hearing: %u turned, %u silent of %u tried\n",turned,silent,tried);
        REQUIRE(turned>=2 && silent>=2);
        std::puts("hearing: PASS");
    }
    // The sorceries of Oolacile and the soul masses, cast with their own clips against the Depths' enemies and their own eyes.
    static void caster(ProgressionState& p) {
        REQUIRE(p.initializeKnightEquipment());
        auto s=p.snapshot();s.stats.level=uint16_t(s.stats.level+(50-s.stats.values[1])+(31-s.stats.values[6]));s.stats.values[1]=50;s.stats.values[6]=31;
        REQUIRE(p.restore(s));
        REQUIRE(p.add(inventoryKey(ItemKind::Weapon,1300000),1) && p.equip(EquipmentSlot::LeftHand1,1300000));
        const uint32_t spells[]={3400,3410,3500,3550,3040};
        for(uint32_t id:spells)REQUIRE(p.add(id,1));
        REQUIRE(p.attuneSpells(spells,5));
    }
    static void cast(Boot& b,uint32_t spell) {
        auto& r=*b.r;auto& p=b.persistent.progression;
        for(unsigned i=0;i<p.spellCount();++i)if(p.spell(i)==spell)REQUIRE(p.selectSpell(i));
        REQUIRE(p.selectedSpell()==spell);
        for(int f=0;f<300 && !(r.spell_use.ready(spell,0) && r.player.state()==CharacterState::Idle);++f){frame(r);packs(r);}
        const unsigned left=p.selectedSpellUses();
        REQUIRE(r.spell_use.ready(spell,0) && r.beginSpellCast(0));
        for(int f=0;f<200 && (r.spell_use.active() || r.player.state()!=CharacterState::Idle);++f){frame(r);packs(r);}
        REQUIRE(!r.spell_use.active() && p.selectedSpellUses()==left-1);
    }
    static void magic(const char* root) {
        using Movement=PlayerEffects::Movement;
        {   // Chameleon holds while he stands and walks; no run, and the first roll, blow or guard ends it.
            auto b=boot(root,kDepths,nullptr,caster);auto& r=*b->r;auto& e=b->persistent.player_.effects();
            for(int way=0;way<3;++way) {
                cast(*b,3550);
                REQUIRE(e.disguised() && r.player.combatSettings().sight==0 && r.player.combatSettings().noise==0 && e.movement()==Movement::Walk);
                REQUIRE(!r.beginSpellCast(0));                              // one of its category at a time
                float fastest=0;
                for(int f=0;f<45;++f){frame(r,f?0:KEY_B,0,f<15?60:150);fastest=std::max(fastest,r.player.speed());}
                std::printf("disguise %d: fastest=%.2f state=%d\n",way,fastest,int(r.player.state()));
                REQUIRE(e.disguised());
                frames(r,1);REQUIRE(e.disguised());
                if(way==0){frame(r,KEY_A,0,150);frame(r,0,KEY_A,150);}
                else if(way==1){frame(r,KEY_R);frame(r,0,KEY_R);}
                else {      // the staff in the left hand guards nothing: the knight's shield does
                    ProgressionState knight;REQUIRE(knight.initializeKnightEquipment() && b->persistent.progression.equip(EquipmentSlot::LeftHand1,knight.shield()));
                    frames(r,2);REQUIRE(e.disguised());
                    for(int f=0;f<12;++f)frame(r,KEY_L);
                }
                for(int f=0;f<6;++f)frame(r,0,way==2?KEY_L:0);
                if(way==2)REQUIRE(b->persistent.progression.equip(EquipmentSlot::LeftHand1,1300000));
                REQUIRE(!e.disguised() && r.player.combatSettings().sight==1 && r.player.combatSettings().noise==equippedNoise(b->persistent.progression) && e.movement()==Movement::Free);
                frames(r,2);
            }
            cast(*b,3500);REQUIRE(e.lit() && !e.buff().source);
            cast(*b,3400);REQUIRE(e.coating().goods==3400 && r.playerCoatingFrame().count==0);
            REQUIRE(e.lit());
        }
        // Who sees the player from the front: every enemy of the map that does without a spell, does not with it.
        std::set<uint32_t> seeing;
        for(const uint32_t spell:{0u,3410u,3550u}) {
            auto b=boot(root,kDepths,nullptr,caster);auto& r=*b->r;auto& A=r.map_.actors;auto& e=b->persistent.player_.effects();
            unsigned looked=0,saw=0;
            for(int n=0;n<A.enemy_ai_count;++n) {
                auto& ai=A.enemy_ai[n];auto& a=A.actors[ai.actor];
                if(!sourceNpcVariant(a.progression_key) || !a.aliveForGameplay() || !a.visit_enabled || a.event_controlled || a.friendly)continue;
                if(spell && !seeing.count(uint32_t(a.progression_key)))continue;
                CharTransform t;REQUIRE(A.world.getTransform(a.ch,&t));
                if(length(a.home-t.position)>1)continue;
                const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);const Vec3 out(std::sin(yaw),0,std::cos(yaw));SurfaceHit ground;
                if(!r.gameplayCollision().ground(t.position+out*6.f+Vec3(0,1,0),2,&ground) || std::fabs(ground.point.y-t.position.y)>.5f)continue;
                if(!tryPlace(r,ground.point,out*-1.f))continue;
                for(int k=0;k<A.enemy_ai_count;++k)A.enemy_ai[k].controller.reset(A.actors[A.enemy_ai[k].actor].home);
                e.reset();if(spell)REQUIRE(e.apply(spell));
                r.player.heal(10000);
                bool seen=false;
                for(int f=0;f<20 && !seen;++f){frame(r);seen=ai.controller.targetVisible();}
                ++looked;saw+=seen;
                if(!spell && seen)seeing.insert(uint32_t(a.progression_key));
                if(spell)REQUIRE((spell==3410?e.buff().source==spell:e.disguised()));
                if(looked==8)break;
            }
            std::printf("sight spell=%u: %u looked, %u saw\n",unsigned(spell),looked,saw);
            REQUIRE(looked>=3 && (spell?saw==0:saw>=3));
        }
        {   // Five masses wait on their arch, start two seconds later at whoever stands in front, and strike.
            auto b=boot(root,kDepths,nullptr,caster);auto& r=*b->r;auto& A=r.map_.actors;
            cast(*b,3040);
            const auto& g=A.soul_masses.groups()[0];
            REQUIRE(g.owner==kPlayerHome && g.count==5 && g.waiting==31 && A.projectiles.activeCount()==0);
            for(const auto& at:g.at)REQUIRE(length(at-r.player.position())<2.2f && at.y>r.player.position().y+1);
            int victim=-1;
            for(int n=0;n<A.enemy_ai_count && victim<0;++n) {
                auto& a=A.actors[A.enemy_ai[n].actor];
                if(!seeing.count(uint32_t(a.progression_key)) || !a.aliveForGameplay())continue;
                CharTransform t;REQUIRE(A.world.getTransform(a.ch,&t));
                const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);const Vec3 out(std::sin(yaw),0,std::cos(yaw));SurfaceHit ground;
                if(!r.gameplayCollision().ground(t.position+out*6.f+Vec3(0,1,0),2,&ground) || std::fabs(ground.point.y-t.position.y)>.5f)continue;
                if(tryPlace(r,ground.point,out*-1.f))victim=A.enemy_ai[n].actor;
            }
            REQUIRE(victim>=0);
            float whole=0;for(int i=0;i<A.actor_count;++i)whole+=A.actors[i].health;
            unsigned most=0;bool started=false;
            for(int f=0;f<30*6;++f){frame(r);most=std::max(most,A.projectiles.activeCount());started|=g.owner<0;r.player.heal(10000);}
            float left=0;for(int i=0;i<A.actor_count;++i)left+=A.actors[i].health;
            std::printf("soul masses: at once %u, all started=%d, enemies lost %.1f\n",most,int(started),whole-left);
            REQUIRE(started && most>=1 && whole-left>1);
            cast(*b,3040);REQUIRE(g.count==5);die(*b);REQUIRE(g.owner<0);
            // The same spell of a character (Magic 13040): its masses go for whom it fights.
            const int caster=A.enemy_ai[A.actors[victim].ai_slot].actor;
            CharTransform t;REQUIRE(A.world.getTransform(A.actors[caster].ch,&t));
            const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);const Vec3 out(std::sin(yaw),0,std::cos(yaw));SurfaceHit ground;
            REQUIRE(r.gameplayCollision().ground(t.position+out*5.f+Vec3(0,1,0),2,&ground) && tryPlace(r,ground.point,out*-1.f));
            REQUIRE(A.soul_masses.cast(caster,3040,100,5,t.position,yaw));
            bool hunted=false;
            for(int f=0;f<30*5 && !hunted;++f){frame(r);r.player.heal(10000);for(unsigned i=0;i<ProjectilePool::kCapacity;++i)hunted|=A.projectiles.homingTarget(i)==kPlayerHome;}
            REQUIRE(hunted);
        }
        witch(root);
        std::puts("magic: PASS");
    }
    // The Hornet Ring's backstabs (117) and the Dark Wood Grain Ring's rolls (128), with the real clips.
    // The witch who helps in the Darkroot Garden has them as her third spell (Magic 13040).
    static void witch(const char* root) {
        auto b=boot(root,"m12_00_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment() && p.add(inventoryKey(ItemKind::Goods,500),3));becomeHuman(p);});
        auto& r=*b->r;auto& A=r.map_.actors;frames(r,1);
        int id=-1;
        for(int i=0;i<A.actor_count && id<0;++i)if(const auto* person=people::byKey(A.actors[i].progression_key))if(person->caster && person->source->spells[2]==3040)id=i;
        REQUIRE(id>=0);
        Actor& her=A.actors[id];Vec3 at;const auto& script=b->script();
        REQUIRE(shore(r,region(*b,1202010),6,1));              // she writes it for who comes near
        for(int f=0;f<30*3 && !(length(at)>0);++f) {
            frame(r);
            for(int i=0;i<ScriptedMap::kMaxSigns;++i)if(script.sign(i).entity==her.entity_id && script.sign(i).placed)at=script.sign(i).at;
        }
        std::printf("witch: helper=%d there=%d sign (%.1f,%.1f,%.1f)\n",int(her.helper),int(her.visit_enabled),at.x,at.y,at.z);
        REQUIRE(her.helper && !her.visit_enabled && length(at)>0);
        bool pressed=false;
        for(int k=0;k<16 && !pressed;++k){const Vec3 out(std::sin(float(k)*.3927f),0,std::cos(float(k)*.3927f));pressed=tryPlace(r,at+out*.9f,out*-1.f) && press(*b);}
        REQUIRE(pressed);
        for(int f=0;f<300 && !her.aliveForGameplay();++f)frame(r);
        REQUIRE(her.aliveForGameplay());
        // Beside one enemy of the map after another until she has sent them out and one of them has struck.
        auto& ai=A.enemy_ai[enemyAiForActor(&A,id)];unsigned casts=0,most=0,before=0;float since=9;bool struck=false;
        for(int i=0;i<A.actor_count && !struck;++i) {
            Actor& e=A.actors[i];CharTransform t;
            if(i==id || !e.aliveForGameplay() || !e.visit_enabled || e.interaction_only || e.event_controlled || !e.can_attack || !A.world.getTransform(e.ch,&t))continue;
            bool there=false;
            for(int k=0;k<8 && !there;++k){const Vec3 out(std::sin(float(k)*.785f),0,std::cos(float(k)*.785f));there=tryPlace(r,t.position+out*6.f,out*-1.f) && std::fabs(r.player.position().y-t.position.y)<.8f;}
            if(!there)continue;
            const Vec3 side=r.player.position();A.world.setPosition(her.ch,side);A.combat.setPosition(her.combat,side);ai.controller.reset(side);
            for(int f=0;f<30*40 && e.aliveForGameplay() && her.aliveForGameplay() && !struck;++f) {
                r.player.heal(r.player.maxHealth());her.health=her.max_health;const float health=e.health;frame(r);
                unsigned waiting=0;
                for(unsigned g=0;g<SoulMasses::kGroups;++g)if(A.soul_masses.groups()[g].owner==id)for(unsigned k=0;k<5;++k)waiting+=A.soul_masses.groups()[g].waiting>>k&1;
                casts+=waiting && !before;most=std::max(most,waiting);
                since=waiting<before?0:since+1.f/30;before=waiting;struck=since<1.2f && e.health<health;   // a mass flies 1.1 s
            }
        }
        std::printf("witch: casts=%u masses=%u struck=%d\n",casts,most,int(struck));
        REQUIRE(most==5 && struck);
    }
    static void rings(const char* root) {
        float blow[2]={};
        for(const bool ring:{false,true}) {
            auto b=boot(root,"m10_01_00_00",nullptr,[&](ProgressionState& p){REQUIRE(p.initializeKnightEquipment() && p.add(inventoryKey(ItemKind::Accessory,117),1));
                if(ring)REQUIRE(p.equip(EquipmentSlot::Ring1,117));});
            auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;
            for(int f=0;f<60;++f){frame(r);packs(r);}   // the weapon's clips, the thrust among them
            for(int n=0;n<A.enemy_ai_count && blow[ring]==0;++n) {
                auto& a=A.actors[A.enemy_ai[n].actor];
                if(!a.aliveForGameplay() || !a.visit_enabled || a.friendly)continue;
                CharTransform t;REQUIRE(A.world.getTransform(a.ch,&t));
                const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);const Vec3 out(std::sin(yaw),0,std::cos(yaw));SurfaceHit ground;
                if(!r.gameplayCollision().ground(t.position-out+Vec3(0,1,0),2,&ground) || !tryPlace(r,ground.point,out))continue;
                if(startPlayerBackstab(&A,r.player,p.weapon(),p.shield(),p.stats(),r.map_.col_query,r.gameplayCollision()))blow[ring]=A.attack.damage;
            }
        }
        std::printf("backstab: %.2f, with the ring %.2f\n",blow[0],blow[1]);
        REQUIRE(blow[0]>0 && std::fabs(blow[1]-blow[0]*1.3f)<.01f*blow[0]);
        auto b=boot(root,kDepths,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());for(uint32_t id:{128u,117u})REQUIRE(p.add(inventoryKey(ItemKind::Accessory,id),1));});
        auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;
        const auto put=[&](unsigned slot,ds::ui::ItemSpace space,uint32_t id) {
            ds::ui::UIAction action;action.type=id?ds::ui::UIActionType::EquipItem:ds::ui::UIActionType::UnequipItem;action.slot=slot;action.item={space,id};
            for(int f=0;f<90 && r.player.state()!=CharacterState::Idle;++f){frame(r);packs(r);}     // the step back ends first
            REQUIRE(r.changePlayerEquipment(action));
            for(int f=0;f<60 || (A.roll_pack && !A.weapon_packs.ready(loadout_source::kNimblePack) && f<400);++f){frame(r);packs(r);}
        };
        // The clip of a roll forward and how long it saves from every blow, then the step back.
        struct Evade { uint32_t clip,back;float safe; };
        const auto evade=[&] {
            Evade e{0,0,0};
            for(int f=0;f<90;++f){frame(r);packs(r);}
            frame(r,KEY_A,0,150);frame(r,0,KEY_A,150);
            for(int f=0;f<60;++f){if(r.player.state()==CharacterState::Rolling){e.clip=r.player.evadeClipId();e.safe+=r.player.invulnerable()?1.f/30:0;}frame(r);packs(r);}
            for(int f=0;f<90;++f){frame(r);packs(r);}
            frame(r,KEY_A);frame(r,0,KEY_A);for(int f=0;f<4 && !e.back;++f){if(r.player.state()==CharacterState::Acting)e.back=r.player.actionClipId();frame(r);}
            std::printf("roll class %u: clip %u, back %u, untouched %.2f s\n",equippedRollClass(p),unsigned(e.clip),unsigned(e.back),e.safe);
            return e;
        };
        const auto nimble=[](uint32_t clip){for(uint32_t id:loadout_source::kNimbleRolls)if(clip==id)return true;return false;};
        put(8,ds::ui::ItemSpace::Ring,128);
        REQUIRE(!A.roll_pack);const auto heavy=evade();REQUIRE(heavy.clip && !nimble(heavy.clip) && heavy.back!=697);
        for(unsigned slot=4;slot<8;++slot)put(slot,ds::ui::ItemSpace::Armor,0);
        REQUIRE(equippedWeightClass(p)==1 && A.roll_pack && A.weapon_packs.ready(loadout_source::kNimblePack));
        const auto light=evade();REQUIRE(nimble(light.clip) && light.back==697);
        put(8,ds::ui::ItemSpace::Ring,117);REQUIRE(!A.roll_pack);
        const auto plain=evade();REQUIRE(plain.clip && !nimble(plain.clip) && plain.back!=697 && plain.safe<light.safe);
        std::puts("rings: PASS");
    }
    // The Abyss under New Londo. The stairs end over a kill plane (collision 1603310, hit filter 15), which the map's event
    // 11605397 takes away while the player wears the Covenant of Artorias (ring 138, SpEffect 2200). 110 m below, 11605398
    // keeps the landing from hurting him, and 11605360 ends him when the ring comes off.
    static void abyss(const char* root) {
        constexpr const char* kLondo="m16_00_00_00";const Vec3 stairs(80,-199.5f,-3);
        const auto starts=[](Boot& b,uint32_t event) {
            const auto& m=b.script().machine();unsigned n=0;
            for(uint32_t i=0;i<m.count();++i)if(b.script().data().events[b.script().data().starts[i].row].id==event)n+=m.verdict(i)==events::Verdict::Runs;
            return n;
        };
        const auto lethal=[&](Boot& b){return b.r->map_.fall_triggers.crossing(stairs,stairs-Vec3(0,8,0)).part>=0;};
        const auto drop=[&](Boot& b) {      // seconds until he stands or is dead
            auto& r=*b.r;r.player.setStart(stairs,0,&r.gameplayCollision());float seconds=0;
            do{frame(r);seconds+=1.f/30;}while(r.player.health()>0 && !r.player.grounded() && seconds<12);
            std::printf("drop: %.1f s, y=%.1f HP=%.1f\n",seconds,r.player.position().y,r.player.health());
            return seconds;
        };
        for(const bool ring:{false,true}) {
            auto b=boot(root,kLondo,nullptr,[&](ProgressionState& p){REQUIRE(p.initializeKnightEquipment() && p.add(inventoryKey(ItemKind::Accessory,138),1));
                if(ring)REQUIRE(p.equip(EquipmentSlot::Ring1,138));});
            auto& r=*b->r;auto& p=b->persistent.progression;
            REQUIRE(starts(*b,11605397)==1 && starts(*b,11605398)==1 && starts(*b,11605360)==1);   // the last also for helpers who are not here
            for(int f=0;f<30;++f){frame(r);packs(r);}
            REQUIRE(lethal(*b)==!ring);
            // Putting it on and taking it off counts at once, and the plane never becomes a floor.
            REQUIRE(p.equip(EquipmentSlot::Ring1,ring?0:138));frames(r,.5f);REQUIRE(lethal(*b)==ring);
            REQUIRE(p.equip(EquipmentSlot::Ring1,ring?138:0));frames(r,.5f);REQUIRE(lethal(*b)==!ring);
            const float whole=r.player.health(),seconds=drop(*b),y=r.player.position().y;
            if(!ring) {
                REQUIRE(r.player.health()<=0 && y<-205 && y>-215 && seconds<2);
                // Whoever got below it all the same: nothing holds him any more.
                r.player.setStart(region(*b,1602900),0,&r.gameplayCollision());frame(r);frame(r);
                REQUIRE(r.player.throughMap());
                for(int f=0;f<30*12 && r.player.health()>0;++f)frame(r);
                REQUIRE(r.player.health()<=0);frames(r,.5f);REQUIRE(p.flag(8120));
                continue;
            }
            REQUIRE(r.player.health()==whole && r.player.grounded() && y<-305 && !p.flag(8120));
            int safe=0;while(r.player.invulnerable() && safe<150){frame(r);++safe;}
            REQUIRE(safe>30 && safe<65);
            frames(r,3);REQUIRE(r.player.health()==whole);
            REQUIRE(p.equip(EquipmentSlot::Ring1,0));
            float left=0;while(r.player.health()>0 && left<12){frame(r);left+=1.f/30;}
            std::printf("ring off in the Abyss: dead after %.1f s\n",left);
            REQUIRE(r.player.health()<=0 && left>5 && left<7);
            frames(r,.5f);REQUIRE(p.flag(8120));                    // the event's next line
        }
        std::puts("abyss: PASS");
    }
    // The Four Kings: one health for all of them. One is felled at his last point, a spawner brings
    // the next one, and only the damage that all of them took together ends the fight.
    static void kings(const char* root) {
        constexpr int32_t kCrown=1600800,kFirst=1600801;constexpr uint32_t kWon=13;
        runtime_host::allow_cinematic_frames=true;                // the script takes the winner out of the Abyss
        auto b=boot(root,"m16_00_00_00",nullptr,[](ProgressionState& p) {
            REQUIRE(p.initializeKnightEquipment() && p.add(inventoryKey(ItemKind::Accessory,138),1) && p.equip(EquipmentSlot::Ring1,138));});
        auto& r=*b->r;auto& p=b->persistent.progression;auto& A=r.map_.actors;
        REQUIRE(A.boss_count==6);                                 // the crowd's health, its four, and the dead dragon of the valley
        const auto live=[&](float seconds,auto done) {
            float t=0;
            for(;t<seconds && !done();t+=1.f/30){r.player.heal(r.player.maxHealth());frame(r);}
            return t;
        };
        const auto bonfire=[&]{const int o=b->script().data().object(1601950);return o>=0 && b->script().object(1601950)->present;};
        const auto standing=[&]{int n=0;for(int32_t e=kFirst;e<kFirst+4;++e)n+=boss(*b,e).placed() && !boss(*b,e).dead;return n;};
        SourceBoss& crown=boss(*b,kCrown);
        live(1,[]{return false;});
        REQUIRE(standing()==0 && crown.bar<0 && !p.flag(kWon));
        r.player.setStart(Vec3(80,-199.5f,-3),0,&r.gameplayCollision());
        live(12,[&]{return r.player.grounded() && r.player.position().y<-300;});
        REQUIRE(r.player.grounded() && r.player.position().y<-300);
        const float wait=live(12,[&]{return standing()>0;});
        std::printf("kings: the first after %.1f s, clip %u, floor y=%.1f\n",wait,unsigned(boss(*b,kFirst).plainClip(boss(*b,kFirst).actor.clipState().anim_id)),r.player.position().y);
        REQUIRE(standing()==1 && wait>6 && boss(*b,kFirst).ai_on);
        live(1,[]{return false;});
        REQUIRE(crown.bar>=0 && crown.controller.hp()==crown.controller.maxHp() && boss(*b,kFirst).immortal && boss(*b,kFirst).bearer==&crown);
        const float unseen=live(12,[&]{return shown(*b,boss(*b,kFirst).actor.handle());});     // clip 6200 fades him in
        std::printf("kings: seen %.1f s later, clip %u\n",unseen,unsigned(boss(*b,kFirst).plainClip(boss(*b,kFirst).actor.clipState().anim_id)));
        REQUIRE(unseen<6);
        float all=crown.controller.maxHp();
        SourceBoss& king=boss(*b,kFirst);
        const float whole=king.controller.maxHp();
        REQUIRE(!king.hurt(500,-1) && king.controller.hp()==whole-500 && crown.controller.hp()==all-500);all-=500;
        REQUIRE(!king.hurt(whole,-1) && king.controller.hp()==1 && crown.controller.hp()==all-whole);all-=whole;
        const float falls=live(12,[&]{return king.dead;});
        std::printf("kings: felled, gone after %.1f s; %.0f of %.0f left\n",falls,crown.controller.hp(),crown.controller.maxHp());
        REQUIRE(king.dead && king.plainClip(king.actor.clipState().anim_id)==2200 && crown.controller.hp()==all && p.souls()==0);
        // Every king the spawner brings fights too.
        for(int n=0;n<3 && crown.controller.hp()>0;++n) {
            const int now=standing();const float next=live(60,[&]{return standing()>now;});
            int32_t who=0;
            for(int32_t e=kFirst;e<kFirst+4;++e)if(const auto& k=boss(*b,e);k.placed() && !k.dead && k.controller.hp()==k.controller.maxHp())who=e;
            REQUIRE(who);
            SourceBoss& k=boss(*b,who);const Vec3 at=k.actor.feet();
            std::printf("kings: %d comes after %.1f s at (%.1f %.1f %.1f) hp=%.0f ai=%d\n",who,next,at.x,at.y,at.z,k.controller.hp(),k.ai_on);
            frames(r,2);
            REQUIRE(k.controller.hp()==k.controller.maxHp() && k.ai_on && k.bearer==&crown && k.immortal && at.y<-300);
            const uint32_t before=k.ai.decisions();
            live(15,[]{return false;});
            REQUIRE(k.ai.decisions()>before && shown(*b,k.actor.handle()));
            const float left=crown.controller.hp();
            k.hurt(n<2?whole*.5f:left,-1);
            std::printf("kings: %d standing, %.0f left\n",standing(),crown.controller.hp());
            REQUIRE(std::fabs(crown.controller.hp()-(n<2?left-whole*.5f:0))<.01f);
            if(n<2)live(1,[]{return false;});
        }
        const uint32_t souls=p.souls();
        const float won=live(20,[&]{return p.flag(kWon);});
        live(4,[]{return false;});
        const Vec3 at=r.player.position();
        std::printf("kings: won after %.1f s, souls=%u, standing=%d, player (%.1f %.1f %.1f), 11600920=%d\n",won,unsigned(p.souls()-souls),standing(),at.x,at.y,at.z,bonfire());
        REQUIRE(p.flag(kWon) && standing()==0 && crown.dead && p.souls()-souls==crown.row->souls && bonfire());
        // Another visit: nobody fights, the treasure is there.
        const auto kept=p.snapshot();b.reset();
        auto again=boot(root,"m16_00_00_00",nullptr,[&](ProgressionState& q){REQUIRE(q.restore(kept));});
        frames(*again->r,10);
        for(int32_t e=kCrown;e<kFirst+4;++e)REQUIRE(boss(*again,e).gone || boss(*again,e).dead);
        std::puts("kings: PASS");
    }
    // A death in the middle of the fight: the next visit to the Abyss finds the kings as before it.
    static void kingsAgain(const char* root) {
        auto b=boot(root,"m16_00_00_00",nullptr,[](ProgressionState& p) {
            REQUIRE(p.initializeKnightEquipment() && p.add(inventoryKey(ItemKind::Accessory,138),1) && p.equip(EquipmentSlot::Ring1,138));});
        auto& r=*b->r;SourceBoss& crown=boss(*b,1600800);SourceBoss& king=boss(*b,1600801);
        for(int n=0;n<2;++n) {
            r.player.setStart(Vec3(80,-199.5f,-3),0,&r.gameplayCollision());
            int f=0;for(;f<30*25 && !(king.placed() && !king.dead && crown.bar>=0);++f){r.player.heal(r.player.maxHealth());frame(r);}
            std::printf("kings %d: %.1f s, crown %.0f, king %.0f\n",n,f/30.f,crown.controller.hp(),king.controller.hp());
            REQUIRE(f<30*25 && crown.controller.hp()==crown.controller.maxHp() && king.controller.hp()==king.controller.maxHp());
            king.hurt(king.controller.maxHp(),-1);
            for(int k=0;k<30*8;++k){r.player.heal(r.player.maxHealth());frame(r);}
            REQUIRE(king.dead);
            r.player.setStart(Vec3(80,-199.5f,-3),0,&r.gameplayCollision());die(*b);frames(r,1); // back at a bonfire, away from the Abyss
            REQUIRE(crown.bar<0 && !king.ai_on && !b->persistent.progression.flag(13));
        }
        std::puts("kings again: PASS");
    }
#include "scripted_map_pinwheel.inc"
#include "scripted_map_nito.inc"
#include "scripted_map_lava.inc"
#include "scripted_map_new_londo.inc"
#include "scripted_map_undead.inc"
#include "scripted_map_levers.inc"
#include "scripted_map_painting.inc"
#include "scripted_map_kaathe.inc"
#include "scripted_map_patches.inc"
#include "scripted_map_doll.inc"
    // Whom the data mark as put away at the start of a new game, and who is there all the same.
    // Nobody hangs over the floor: the game drops a character whose place in its file is above it.
    static void heights(const char* root,const char* map) {
        auto b=boot(root,map,nullptr,[](ProgressionState&){});auto& r=*b->r;frames(r,1);
        const auto& A=r.map_.actors;int bad=0;
        for(int i=0;i<A.actor_count;++i) {
            const Actor& a=A.actors[i];SurfaceHit floor;CharTransform t;
            if(!A.world.getTransform(a.ch,&t))continue;
            const bool hit=r.gameplayCollision().ground(t.position+Vec3(0,.5f,0),40,&floor);const float gap=hit?t.position.y-floor.point.y:99;
            REQUIRE(!(map_encounter::flags(a.progression_key)&dsf::kEncounterSettles) || gap<.6f || gap>8);
            if(gap<.35f)continue;
            std::printf("HEIGHT %s %s entity=%d gap=%.2f flags=%x visit=%d held=%d ai=%d\n",map,A.world.name(a.ch),a.entity_id,gap,
                        unsigned(map_encounter::flags(a.progression_key)),a.visit_enabled,a.event_controlled,enemyAiForActor(&A,i));++bad;
        }
        std::printf("heights %s: %d of %d\n",map,bad,A.actor_count);
    }
    static void present(const char* root,const char* map) {
        auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        frames(*b->r,60);
        const auto& A=b->r->map_.actors;int marked=0;
        std::printf("PRESENT %s:",map);
        for(int i=0;i<A.actor_count;++i) {
            const Actor& a=A.actors[i];const uint32_t flags=map_encounter::flags(a.progression_key);
            if(!(flags&dsf::kEncounterHidden))continue;
            ++marked;
            if(a.visit_enabled)std::printf(" %d(%s)%s",a.entity_id,A.world.name(a.ch),a.dead?"dead":"");
        }
        std::printf(" of %d\n",marked);
    }
    // The basilisks' curse and the rats' poison: their own AI, TAE and bullets against a player who stands still.
    static void statuses(const char* root) {
        auto b=boot(root,kDepths,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;auto& e=b->persistent.player_.effects();
        using namespace ailment_source;
        const float whole=r.player.maxHealth();
        const auto nearest=[&](const char* model,unsigned nth) {
            for(int i=0;i<A.actor_count;++i)if(!std::strcmp(A.models[A.actors[i].model].name,model) && A.actors[i].aliveForGameplay() && A.actors[i].visit_enabled && !nth--)return i;
            return -1;
        };
        const auto stand=[&](int i,float away) {
            CharTransform t;REQUIRE(A.world.getTransform(A.actors[i].ch,&t));
            for(int k=0;k<8;++k) {
                const float a=float(k)*6.2831853f/8;const Vec3 out(std::sin(a),0,std::cos(a));SurfaceHit ground;
                if(!r.gameplayCollision().ground(t.position+out*away+Vec3(0,1,0),2,&ground) || std::fabs(ground.point.y-t.position.y)>.5f)continue;
                if(tryPlace(r,ground.point,out*-1.f))return true;
            }
            return false;
        };
        bool cursed=false,mist=false,cloud=false;unsigned most=0,puffs=0;
        for(unsigned n=0;n<4 && !cursed;++n) {
            const int i=nearest("c3270",n);if(i<0)break;
            if(!stand(i,2.5f))continue;
            r.player.heal(10000);
            for(int f=0;f<30*40 && !cursed;++f) {
                frame(r);
                most=std::max(most,e.buildup(kCurse));unsigned live=0;
                for(unsigned k=0;k<ProjectilePool::kCapacity;++k)if(const auto& shot=A.projectiles.shots()[k];shot.active) {
                    if(shot.spec.source_bullet==32700){mist=true;++live;}
                    cloud|=shot.lingering && shot.bullet(shot.phase())==32703;
                }
                puffs=std::max(puffs,live);
                cursed=p.flag(bonfire_source::kCurseFlag);
            }
            std::printf("basilisk %d: curse built %u of %u, mist=%d puffs=%u cloud=%d HP=%.1f cursed=%d\n",i,most,unsigned(e.ailment(kCurse).capacity),
                int(mist),puffs,int(cloud),r.player.health(),int(cursed));
        }
        REQUIRE(mist && puffs>=3 && most>=20 && cursed && r.player.state()==CharacterState::Dead);
        frames(r,9);
        std::printf("after the curse: HP %.2f of %.2f, whole %.2f\n",r.player.health(),r.player.maxHealth(),whole);
        REQUIRE(r.player.health()>0 && r.player.maxHealth()==whole*.5f && !e.petrified());
        // The stone breaks the curse, and the maximum comes back with the HP's share.
        REQUIRE(p.add(274,1) && consumeEffectGoods(p,e,r.player,274));frame(r);
        REQUIRE(!p.flag(bonfire_source::kCurseFlag) && r.player.maxHealth()==whole && r.player.health()>whole*.9f);
        bool poisoned=false;
        for(const char* model:{"c1201","c1200","c1202"})for(unsigned n=0;n<4 && !poisoned;++n) {
            const int i=nearest(model,n);if(i<0 || !stand(i,1.5f))continue;
            r.player.heal(10000);
            for(int f=0;f<30*25 && !poisoned && r.player.health()>0;++f){frame(r);poisoned=e.active(kPoison) || e.active(kToxic);}
            std::printf("rat %s %d: poison %u toxic %u of %u active=%d\n",model,i,e.buildup(kPoison),e.buildup(kToxic),unsigned(e.ailment(kPoison).capacity),int(poisoned));
        }
        REQUIRE(poisoned);
        std::puts("statuses: PASS");
    }
    // The start whose event moves this object, -1: none; the ObjAct it waits for, if any.
    static int mover(Boot& b,int32_t moved,int32_t* act) {
        const auto& d=b.script().data();const auto& vm=b.script().machine();
        for(uint32_t s=0;s<vm.count();++s) {
            bool moves=false;*act=0;
            for(uint32_t line=0;line<d.events[d.starts[s].row].count;++line) {
                events::Call c;vm.fetch(s,line,&c);
                if(c.kind()==events::kind(5,2))*act=c.i32(4);
                moves|=(c.kind()==events::kind(2003,18) || c.kind()==events::kind(2003,1)) && c.i32(0)==moved;
            }
            if(moves)return int(s);
        }
        return -1;
    }
    static void pull(Boot& b,int32_t act,const ScriptedMap::Lift& lift) {
        const auto& d=b.script().data();
        for(uint32_t i=0;i<d.acts.count;++i) {
            const auto& a=d.acts[i];
            if(a.id!=act)continue;
            if(a.requirement>0)b.persistent.progression.add(inventoryKey(ItemKind::Goods,uint32_t(a.requirement)),1);
            // The player moves onto the dummy of a lever and looks along it; at a door they stand before it.
            const bool onto=a.flags&dsf::kEventActMoves;
            before(b,int(a.object),(a.flags&dsf::kEventActKindMask)==dsf::kEventActDoor?101:a.dummy,onto?0:.6f,onto?1:-1);
            const float from=lift.height;const bool offered=press(b);
            frames(*b.r,20);
            std::printf("  lever %.16s act=%ld %s: height %.2f -> %.2f\n",d.objects[a.object].part,long(act),offered?"worked":"not offered",from,lift.height);
            return;
        }
    }
    // The button an event offers on the moving object itself, -1: none.
    static int leverOn(Boot& b,int32_t moved) {
        const auto& d=b.script().data();const auto& vm=b.script().machine();
        for(uint32_t s=0;s<vm.count();++s)for(uint32_t line=0;vm.alive(s) && line<d.events[d.starts[s].row].count;++line) {
            events::Call c;vm.fetch(s,line,&c);
            if((c.kind()==events::kind(3,5) || c.kind()==events::kind(3,18)) && c.i32(4)==0 && c.i32(8)==moved)return c.s16(16);
        }
        return -1;
    }
    // Stands on the floor, or at its own lever and pulls it, and follows it until it rests for eight seconds.
    static bool ride(Boot& b,uint32_t k,int lever,bool* floor) {
        auto& r=*b.r;auto& m=r.map_;const auto& lift=b.script().lift(k);
        const auto& body=m.coll.parts[lift.part];
        // The lowest surface of the body with room to stand: a cage also has a roof and a chain. In its middle, where
        // the scripts have their trigger, unless a pillar stands there.
        const float bottom=body.aabb_min[1]+lift.height-.5f,top=body.aabb_max[1]+lift.height+.5f;
        Vec3 spot;*floor=false;
        for(int at=0;at<5 && !*floor;++at) {
            const float x=.5f+(at==1?.25f:at==2?-.25f:0),z=.5f+(at==3?.25f:at==4?-.25f:0);
            Vec3 above(body.aabb_min[0]+(body.aabb_max[0]-body.aabb_min[0])*x,top,body.aabb_min[2]+(body.aabb_max[2]-body.aabb_min[2])*z);
            for(float roof=top+2;above.y>bottom;above.y=roof-.05f) {
                GroundHit hit;
                if(!m.col_query.groundQuery(above,.01f,above.y-bottom,0,&hit))break;
                if(int(hit.surface.part)==lift.part && roof-hit.point.y>1.8f){spot=hit.point;*floor=true;}
                roof=hit.point.y;
            }
        }
        if(!*floor){std::puts("  no floor to stand on");return false;}
        if(lever>=0) {
            const int object=int(b.script().data().lifts[k].object);
            before(b,object,lever,.9f,-1,lift.height);
            if(!press(b)){before(b,object,lever,.9f,1,lift.height);std::printf("  lever of the floor %s\n",press(b)?"pulled":"not offered");}
        } else place(r,spot);
        const float from=lift.height;float start=r.player.position().y;
        bool carried=true;
        float low=from,high=from,last=from,apart=0;unsigned off=0,still=0;bool thrown=false;
        for(int i=0;i<60*30 && still<30*8;++i) {
            frame(r);
            r.player.heal(1e6f);
            const Vec3 at=r.player.position();
            low=std::min(low,lift.height);high=std::max(high,lift.height);
            still=lift.height==last?still+1:0;last=lift.height;
            GroundHit under;
            if(low==high && lift.height==from) {   // still at rest: the player may be stepping up to its lever
                start=at.y;
                carried=m.col_query.groundQuery(at+Vec3(0,.2f,0),.1f,1.f,0,&under) && int(under.surface.part)==lift.part;
                continue;
            }
            // The spikes over Sen's lift throw whoever rides into them; up to there the floor carries the player.
            if(!thrown && r.player.reactionClipId())std::printf("  thrown off by a trap at height %.2f\n",lift.height);
            if((thrown|=r.player.reactionClipId()!=0))continue;
            const float gap=std::fabs((at.y-start)-(lift.height-from));
            if(gap>.12f && apart<=.12f && m.col_query.groundQuery(at+Vec3(0,.2f,0),.1f,1.f,0,&under))
                std::printf("  left the floor at height %.2f: player (%.2f %.2f %.2f) on %.32s\n",lift.height,at.x,at.y,at.z,
                            m.coll.parts[under.surface.part].name);
            apart=std::max(apart,gap);
            off+=!r.player.grounded();
        }
        std::printf("  height %.2f -> %.2f (%.2f..%.2f) player %.2f -> %.2f apart=%.3f airborne=%u\n",from,lift.height,low,high,start,
                    r.player.position().y,apart,off);
        if(high-low<1)return false;
        if(!carried){std::puts("  moved beside the player");return true;}   // a ladder kicked down
        REQUIRE(apart<.12f && !off);
        return true;
    }
    // What the event waits for but never sets itself belongs to the story: a boss, the drained city.
    // So does a flag that lets the event reach the object's clip only once it is set.
    static void story(Boot& b,int start,int32_t object,std::vector<uint32_t>& flags) {
        const auto& d=b.script().data();const auto& vm=b.script().machine();
        const uint32_t count=d.events[d.starts[start].row].count;
        for(uint32_t line=0;line<count;++line) {
            events::Call c,o;vm.fetch(uint32_t(start),line,&c);
            const uint32_t flag=uint32_t(c.i32(4));
            bool guards=false;
            if(c.kind()==events::kind(1003,1) && !c.u8(1))
                for(uint32_t k=line+1;k<=line+c.u8(0) && k<count && !guards;++k){vm.fetch(uint32_t(start),k,&o);guards=o.kind()==events::kind(2003,18) && o.i32(0)==object;}
            if(!guards && (c.kind()!=events::kind(3,0) || !c.u8(1) || c.u8(2)))continue;
            if(b.script().flag(flag))continue;
            bool own=false;
            for(uint32_t k=0;k<count && !own;++k){vm.fetch(uint32_t(start),k,&o);own=o.kind()==events::kind(2003,2) && uint32_t(o.i32(0))==flag && o.u8(4);}
            if(!own && std::find(flags.begin(),flags.end(),flag)==flags.end())flags.push_back(flag);
        }
    }
    // Stands on every floor the map's clips carry up or down, lets the original event run and follows both. The player
    // must stay on the floor, and the collision must stand where the drawn bone does. Floors that wait for the story get
    // a second visit with a save that has its flags; one with a lever of its own is worked by it.
    // Steps on one floor of a belt where it begins its straight way and stays on it to the end.
    static bool rideBelt(Boot& b,uint32_t k,float* highest) {
        const auto& row=b.script().data().lifts[k];const auto& lift=b.script().lift(k);
        auto& world=b.r->map_.world;
        for(float t=0;t<90 && lift.closed;t+=1.f/30)frame(*b.r);
        for(float t=0;t<90 && !lift.closed;t+=1.f/30)frame(*b.r);
        frames(*b.r,.5f);
        REQUIRE(lift.closed);
        const CollisionData& coll=*world.data();
        Vec3 lo(1e9f,1e9f,1e9f),hi(-1e9f,-1e9f,-1e9f);
        for(uint32_t t=0;t<coll.triangle_count;++t)if(int(coll.triangles[t].part)==lift.part)for(uint32_t v:coll.triangles[t].v) {
            const float* p=coll.vertices+3*v;
            lo=Vec3(std::min(lo.x,p[0]),std::min(lo.y,p[1]),std::min(lo.z,p[2]));hi=Vec3(std::max(hi.x,p[0]),std::max(hi.y,p[1]),std::max(hi.z,p[2]));
        }
        const Vec3 top((lo.x+hi.x)*.5f,hi.y,(lo.z+hi.z)*.5f);
        const float from=lift.height;
        if(!tryPlace(*b.r,top,Vec3(1,0,0))){std::printf("  no place on it at (%.2f %.2f %.2f)\n",top.x,top.y,top.z);return false;}
        const float start=b.r->player.position().y;
        float off=0,seconds=0;
        for(;lift.closed && seconds<30;seconds+=1.f/30) {
            frame(*b.r);
            if(lift.closed)off=std::max(off,std::fabs(b.r->player.position().y-start-(lift.height-from)));
        }
        const Vec3 at=b.r->player.position();*highest=std::max(*highest,at.y);
        std::printf("  rode %.1f m in %.1f s, at most %.3f m off the floor, ends at (%.1f %.2f %.1f) health=%.0f\n",lift.height-from,seconds,off,
                    at.x,at.y,at.z,b.r->player.health());
        return std::fabs(lift.height-from)>(row.high-row.low)*.9f && off<.1f;
    }
    static void lifts(const char* root,const char* map) {
        std::vector<uint32_t> flags;
        std::vector<uint8_t> done;
        unsigned rode=0,seen=0;float highest=-1e9f;
        for(int visit=0;visit<2;++visit) {
            auto b=boot(root,map,nullptr,[&](ProgressionState& p){for(uint32_t f:flags)p.setFlag(f);});
            const auto& d=b->script().data();
            done.resize(d.lifts.count);
            frames(*b->r,1);
            for(uint32_t f:flags) {
                std::printf("  with flag %lu\n",(unsigned long)f);
                if(!b->script().flag(f))const_cast<ScriptedMap&>(b->script()).setFlag(f,true);   // one of the visit only
            }
            noEnemies(*b->r);                                    // they would knock the player off
            for(uint32_t k=0;k<d.lifts.count;++k) {
                const auto& row=d.lifts[k];const auto& lift=b->script().lift(k);
                if(done[k])continue;
                const int32_t object=d.objects[row.object].entity;
                std::printf("LIFT %s %.16s bone=%.24s travel=%.1f..%.1f %s part=%d height=%.2f\n",map,row.part,row.bone,row.low,row.high,
                            row.flags&dsf::kEventLiftGate?"gate":"floor",lift.part,lift.height);
                REQUIRE(lift.part>=0);
                if(row.flags&dsf::kEventLiftGate){done[k]=1;continue;}
                if(row.flags&dsf::kEventLiftBelt) {      // one floor per side is enough: they are all alike
                    const uint32_t side=row.flags&dsf::kEventLiftTurned;
                    for(uint32_t j=0;j<k;++j)if(d.lifts[j].object==row.object && (d.lifts[j].flags&dsf::kEventLiftTurned)==side)done[k]=1;
                    if(done[k])continue;
                    ++seen;done[k]=rideBelt(*b,k,&highest) || rideBelt(*b,k,&highest);rode+=done[k];   // it stands still while nobody is near
                    continue;
                }
                bool floor=false;
                done[k]=ride(*b,k,-1,&floor);
                seen+=!visit && floor;
                int32_t act=0;const int start=mover(*b,object,&act);
                if(const int lever=leverOn(*b,object);!done[k] && lever>=0)done[k]=ride(*b,k,lever,&floor);
                if(!done[k] && start>=0) {
                    const Vec3 at=b->r->player.position();
                    std::printf("  event %lu at line %u, player (%.2f %.2f %.2f)\n",(unsigned long)d.events[d.starts[start].row].id,
                                unsigned(b->script().machine().line(uint32_t(start))),at.x,at.y,at.z);
                    if(act)pull(*b,act,lift);
                    story(*b,start,object,flags);
                } else if(!done[k])std::puts("  no event moves it");
                rode+=done[k];
            }
            if(flags.empty())break;
        }
        std::printf("lifts %s: %u of %u carried the player without a lever\n",map,rode,seen);
        // The water wheel of Blighttown: both of its sides carry, the climbing one up to the walkway (y=-176.74) at the top.
        if(!std::strcmp(map,"m14_00_00_00"))REQUIRE(rode==seen && highest>=-176.85f);
    }
    // Every place a script sends the player to is a floor of the map it names, and the way within a map works.
    // Every door, lever and chest of the map, and every button its scripts put on an object: a fresh map each time, the
    // player before it with the key it wants. Tells what each did; what is not offered is switched off by a script.
    static void handles(const char* root,const char* map) {
        const auto stands=[](Boot& b,int object,int dummy,float off,float look,float up) {
            const auto& d=b.script().data();const auto& o=d.objects[uint32_t(object)];const auto* at=d.dummy(o,dummy);
            if(!at)return false;
            Vec3 where,way;b.script().posedPoint(uint32_t(object),*at,&where,&way);way=events::flatUnit(way);
            const Vec3 spot=where+way*off+Vec3(0,up,0);const float y=floorUnder(b,spot+Vec3(0,.6f,0),3);
            return y>-1e8f && tryPlace(*b.r,Vec3(spot.x,y,spot.z),way*look);
        };
        uint32_t moved=0;
        const auto outcome=[&](Boot& b,const char* what,int object,int32_t id,int32_t needs) {
            auto& r=*b.r;const auto& d=b.script().data();const auto& w=r.map_.world;
            std::vector<bool> was(r.map_.coll.part_count);for(uint32_t i=0;i<was.size();++i)was[i]=w.partEnabled(i);
            const auto before=b.persistent.progression.snapshot();const Vec3 from=r.player.position();
            frames(r,.7f);                                   // scripts that watch where the player stands have their say first
            const bool offered=press(b);
            for(int i=0;i<30*9;++i){r.player.heal(2000);frame(r);}
            int opened=0,closed=0,flags=0;
            for(uint32_t i=0;i<was.size();++i)if(was[i]!=w.partEnabled(i))++(was[i]?opened:closed);
            const auto after=b.persistent.progression.snapshot();
            for(uint32_t i=0;i<after.flags_count;++i)flags+=std::find(before.flags,before.flags+before.flags_count,after.flags[i])==before.flags+before.flags_count;
            for(size_t i=0;i<sizeof(after.world_flags);++i)flags+=__builtin_popcount(unsigned(after.world_flags[i]^before.world_flags[i]));
            const Vec3 p=r.player.position();
            std::printf("HANDLE %s %s %.16s id=%ld needs=%ld %s: opened=%d closed=%d flags=%d moved %.1f m\n",map,what,d.objects[uint32_t(object)].part,
                        long(id),long(needs),offered?"offered":"-",opened,closed,flags,length(p-from));
            if(offered && opened+closed)++moved;
            return offered;
        };
        uint32_t acts=0,buttons=0,silent=0;
        struct Button { int object;int dummy;int32_t event; };std::vector<Button> own;
        {
            auto b=boot(root,map,nullptr,[](ProgressionState&){});
            // The points of an object lie where its model is built; its rest pose must be that one (the lever of Anor Londo's
            // bridge was drawn across the wheel from where the script sought it).
            uint32_t built=0;auto& A=b->r->map_.actors;
            for(const auto& row:b->script().data().objects) {
                const auto* o=b->script().object(row.entity);
                const CharacterData* model=o && o->ch?A.world.modelData(A.world.model(o->ch)):nullptr;
                for(uint32_t k=0;model && k<model->bone_count;++k) {
                    Mat34 rest,back;REQUIRE(boneModel(*model,nullptr,int(k),&rest));std::memcpy(back.m,model->bones[k].inv_bind,sizeof(back.m));
                    // Where the rest pose has the bone and its axes, seen from the bone as built: a size of its own does not matter.
                    const Mat34 seen=mul34(back,rest);float off=length(Vec3(seen.m[0][3],seen.m[1][3],seen.m[2][3]));
                    for(int a=0;a<3;++a) {
                        const Vec3 axis(seen.m[0][a],seen.m[1][a],seen.m[2][a]);
                        off=std::fmax(off,length(axis*(1/length(axis))-Vec3(a==0,a==1,a==2)));
                    }
                    if(off>.05f)std::printf("REST %s %.16s bone %.24s is elsewhere, off %.2f\n",map,row.part,model->bones[k].name,off);
                    REQUIRE(off<=.05f);
                    ++built;
                }
            }
            std::printf("REST %s: %u bones as built\n",map,built);
            acts=b->script().data().acts.count;
            const auto& d=b->script().data();const auto& vm=b->script().machine();
            for(uint32_t s=0;s<vm.count();++s)for(uint32_t line=0;vm.alive(s) && line<d.events[d.starts[s].row].count;++line) {
                events::Call c;vm.fetch(s,line,&c);
                if((c.kind()!=events::kind(3,5) && c.kind()!=events::kind(3,18)) || c.i32(4)!=0)continue;
                const int o=d.object(c.i32(8));
                if(o>=0 && c.s16(16)>=0 && std::none_of(own.begin(),own.end(),[&](const Button& k){return k.object==o && k.dummy==c.s16(16);}))
                    own.push_back({o,c.s16(16),d.events[d.starts[s].row].id});
            }
        }
        for(uint32_t i=0;i<acts;++i) {
            bool offered=false,open=false;
            for(int side=0;side<2 && !open;++side) {   // some doors open from one side only
                auto b=boot(root,map,nullptr,[](ProgressionState&){});const auto& d=b->script().data();const auto& a=d.acts[i];
                const bool door=(a.flags&dsf::kEventActKindMask)==dsf::kEventActDoor,onto=a.flags&dsf::kEventActMoves;
                if(side && !door)break;
                const uint32_t was=moved;
                if((a.types&15)==1 && a.requirement>0)REQUIRE(b->persistent.progression.add(inventoryKey(ItemKind::Goods,uint32_t(a.requirement)),1));
                noEnemies(*b->r);
                for(float off:std::initializer_list<float>{.6f,.9f,.3f}) {
                    if(!stands(*b,int(a.object),door?(side?100:101):a.dummy,onto && !door?0:off,onto && !door?1:-1,0))continue;
                    if(outcome(*b,"act",int(a.object),a.id,a.requirement)){offered=true;break;}
                }
                open=moved!=was;
            }
            silent+=!offered;
        }
        for(const auto& k:own) {
            for(float look:std::initializer_list<float>{-1,1}) {
                auto b=boot(root,map,nullptr,[](ProgressionState&){});noEnemies(*b->r);
                if(!stands(*b,k.object,k.dummy,look<0?.8f:.3f,look,0))continue;
                if(outcome(*b,"event",k.object,k.event,0)){++buttons;break;}
            }
        }
        std::printf("handles %s: %u ObjActs, %u not offered; %u of %zu buttons of events offered\n",map,acts,silent,buttons,own.size());
    }
    static void travels(const char* root,const char* map) {
        unsigned wrong=0;
        for(const auto& from:world_maps::kMaps) {
            events::EventData d;
            const std::string path=std::string(root)+"/maps/"+from.name+"/events.dsq";
            if(d.load(path.c_str(),from.id)!=LoadError::None)continue;
            for(const auto& t:d.travels) {
                if(t.map!=world_maps::id(map))continue;
                auto b=boot(root,map,nullptr,[](ProgressionState&){});
                const Vec3 p(t.position[0],t.position[1],t.position[2]);
                // What sendPlayer asks of the floor in this map, and the arrival from another one (runtime_player_startup).
                SurfaceHit floor;auto& r=*b->r;
                const bool sent=r.gameplayCollision().ground(p+Vec3(0,MapSeams::kAbove,0),MapSeams::kAbove+MapSeams::kBelow,&floor) &&
                    r.player.shortMove(p,t.yaw,&r.gameplayCollision(),true);
                const Vec3 at=b->r->player.position();
                std::printf("TRAVEL %s -> %s region %ld (%.2f %.2f %.2f) %s at (%.2f %.2f %.2f)\n",from.name,map,long(t.entity),p.x,p.y,p.z,
                            sent?"stands":"NO FLOOR",at.x,at.y,at.z);
                wrong+=!sent;
            }
        }
        REQUIRE(!wrong);
        // The way out to a map the data lacks: its event does not start.
        auto b=boot(root,map,nullptr,[](ProgressionState&){});const auto& script=b->script();unsigned ways=0;
        for(const auto& t:script.data().travels) {
            uint8_t args[24]{};std::memcpy(args+8,&t.entity,4);
            events::Call c;c.category=2002;c.index=4;c.size=sizeof(args);c.bytes=args;
            REQUIRE(script.knows(c));
            b->r->persistent_.absent_maps_=world_maps::bit(t.map);REQUIRE(b->r->persistent_.absent(t.map) && !script.knows(c));
            b->r->persistent_.absent_maps_=0;++ways;
        }
        std::printf("travels %s: %u ways out, each closed without its map\n",map,ways);
    }
    // The links of the way from the lower Burg to Anor Londo that no other test walks: what a boss leaves opens the next
    // door, the two bells open Sen's Fortress, and the golem's fall opens the ring to Anor Londo.
    static void way(const char* root) {
        struct NoHost final : MapHost {
            bool available(const MapRequest&) override { return true; }
            void suspend() override {}
            void unload() override {}
            bool load(const MapRequest&) override { return true; }
            bool activate(const MapRequest&) override { return true; }
        } host;
        const auto knight=[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());};
        const auto openParts=[](Boot& b){unsigned n=0;for(uint32_t i=0;i<b.r->map_.coll.part_count;++i)n+=!b.r->map_.world.partEnabled(i);return n;};
        const auto before=[](Boot& b,int32_t object,float off) {     // on the side of its action point, looking at it
            const auto& d=b.script().data();const int o=d.object(object);REQUIRE(o>=0);
            const Vec3 at(d.objects[o].position[0],d.objects[o].position[1],d.objects[o].position[2]);
            for(int k=0;k<16;++k) {
                const Vec3 out(std::sin(float(k)*.3927f),0,std::cos(float(k)*.3927f));
                const Vec3 spot=at+out*off;const float y=floorUnder(b,spot+Vec3(0,1,0),3);
                if(y<=-1e8f || !tryPlace(*b.r,Vec3(spot.x,y,spot.z),out*-1.f))continue;
                frames(*b.r,.5f);
                if(press(b))return true;
            }
            return false;
        };
        struct Prize { const char* map;uint32_t flag,goods; };
        for(const Prize& k:std::initializer_list<Prize>{{"m10_03_00_00",11010902,2014},{"m10_00_00_00",2,2007}}) {
            auto b=boot(root,k.map,nullptr,knight);noEnemies(*b->r);auto& p=b->persistent.progression;
            frames(*b->r,1);REQUIRE(!p.has(k.goods) && p.setFlag(k.flag));
            float t=0;for(;t<30 && !p.has(k.goods);t+=.5f)frames(*b->r,.5f);
            std::printf("WAY %s: flag %lu gives goods %lu after %.1f s\n",k.map,(unsigned long)k.flag,(unsigned long)k.goods,t);
            REQUIRE(p.has(k.goods));
        }
        for(const bool key:{false,true}) {
            auto b=boot(root,"m10_00_00_00",nullptr,knight);noEnemies(*b->r);auto& p=b->persistent.progression;
            if(key)REQUIRE(p.add(inventoryKey(ItemKind::Goods,2007),1));
            const unsigned was=openParts(*b);const bool offered=before(*b,1001200,1.2f);frames(*b->r,8);
            std::printf("WAY door to Blighttown key=%d offered=%d opened=%d flag=%d\n",int(key),int(offered),int(openParts(*b))-int(was),int(b->script().flag(11000110)));
            REQUIRE(offered && (openParts(*b)>was)==key && b->script().flag(11000110)==key);
        }
        for(const bool rung:{false,true}) {
            auto b=boot(root,"m15_00_00_00",nullptr,[&](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());if(rung)REQUIRE(p.setFlag(11500200));});
            frames(*b->r,1);const auto& d=b->script().data();const int gate=d.object(1501000);REQUIRE(gate>=0);
            const Vec3 at(d.objects[gate].position[0],d.objects[gate].position[1],d.objects[gate].position[2]);SurfaceHit hit;
            const bool shut=b->r->gameplayCollision().raycast(at+Vec3(0,1.2f,4),Vec3(0,0,-1),8,&hit);
            std::printf("WAY gate of the fortress bells=%d shut=%d\n",int(rung),int(shut));REQUIRE(shut==!rung);
        }
        for(const bool won:{false,true}) {
            auto b=boot(root,"m15_00_00_00",nullptr,[&](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());if(won)REQUIRE(p.setFlag(11));});
            auto& r=*b->r;noEnemies(r);MapManager maps;REQUIRE(maps.request("m15_00_00_00") && maps.process(host)==MapChange::Ready);r.maps_=&maps;
            frames(r,6);const auto* ring=b->script().data().region(1502505);REQUIRE(ring);
            const Vec3 at(ring->position[0],ring->position[1],ring->position[2]);bool offered=false;
            for(int k=0;k<16 && !offered;++k) {
                const Vec3 out(std::sin(float(k)*.3927f),0,std::cos(float(k)*.3927f));const float y=floorUnder(*b,at+out*.8f+Vec3(0,1.5f,0),4);
                offered=y>-1e8f && tryPlace(r,Vec3(at.x+out.x*.8f,y,at.z+out.z*.8f),out*-1.f) && press(*b);
            }
            frames(r,3);
            std::printf("WAY ring to Anor Londo golem=%d offered=%d leaves=%d\n",int(won),int(offered),int(maps.pending()));
            REQUIRE(offered==won && maps.pending()==won);
        }
    }
    static bool floorBelow(Boot& b,Vec3 from,SurfaceHit* hit) {
        const float bottom=from.y-60;
        while(from.y>bottom && b.r->gameplayCollision().ground(from,from.y-bottom,hit)) {
            if(hit->normal.y>=.3f)return true;
            from.y=hit->point.y-.05f;
        }
        return false;
    }
    // Every place the scripts of the map move one of its characters to. With gravity they stand on the floor there, facing
    // as the script turned them; without it they stay at the very point.
    static void moves(const char* root,const char* map) {
        auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& A=r.map_.actors;auto* script=const_cast<ScriptedMap*>(&b->script());   // the test gives orders of its own
        const auto& m=script->machine();const auto& d=script->data();
        const auto gravity=[&](int32_t entity,bool on) {
            uint8_t args[8]{};std::memcpy(args,&entity,4);args[4]=on;
            events::Call c;c.category=2004;c.index=10;c.size=sizeof(args);c.bytes=args;script->act(c);
        };
        const auto yaw=[&](const Actor& a) {
            CharTransform t;return A.world.getTransform(a.ch,&t)?2.f*std::atan2(t.rotation[1],t.rotation[3]):a.relocated?a.place_yaw:a.home_yaw;
        };
        std::set<std::string> seen;unsigned stood=0,fell=0,wrong=0;
        for(uint32_t i=0;i<m.count();++i)for(uint32_t n=0;n<d.events[d.starts[i].row].count;++n) {
            events::Call c;m.fetch(i,n,&c);
            if(c.category!=2004 || (c.index!=3 && (c.index<40 || c.index>42)) || !script->knows(c))continue;
            Actor* a=nullptr;for(int k=0;k<A.actor_count;++k)if(A.actors[k].entity_id==c.i32(0))a=&A.actors[k];
            if(!a || a->dead || !seen.insert(std::string(reinterpret_cast<const char*>(c.bytes),c.size)).second)continue;
            gravity(a->entity_id,false);script->act(c);
            const Vec3 point=feet(*b,a->entity_id);
            for(int k=0;k<4;++k)frame(r);
            const bool hangs=length(feet(*b,a->entity_id)-point)<.01f;
            gravity(a->entity_id,true);script->act(c);   // again: another character may have gone on by now
            const float turned=yaw(*a);
            for(int k=0;k<120 && (k<4 || a->event_controlled);++k)frame(r);
            const Vec3 at=feet(*b,a->entity_id);SurfaceHit floor;
            const bool found=floorBelow(*b,Vec3(at.x,point.y+.5f,at.z),&floor),stands=found && std::fabs(at.y-floor.point.y)<.06f;
            const bool facing=std::cos(yaw(*a)-turned)>.99f;
            std::printf("MOVE %s event=%lu entity=%ld type=%u to=%ld point=(%.2f %.2f %.2f) over the floor=%.2f awake=%d %s%s%s\n",map,(unsigned long)c.event,
                        long(a->entity_id),unsigned(c.u8(4)),long(c.i32(8)),point.x,point.y,point.z,found?point.y-floor.point.y:-1,!a->dormant,
                        stands?"stands":found?"IN THE AIR":"NO FLOOR",hangs?"":" DOES NOT HANG",facing?"":" TURNED AWAY");
            ++stood;fell+=found && point.y-floor.point.y>.05f;wrong+=(found && !stands) || !hangs || !facing;
        }
        std::printf("moves %s: %u places, %u over the floor, %u wrong\n",map,stood,fell,wrong);
        REQUIRE(!wrong);
    }
    // Those a spawner has yet to bring are away from the start, and again after a rest and after a death.
    static void spawners(const char* root,const char* map) {
        const std::string path=std::string(root)+"/maps/"+map+"/encounters.dse";
        if(map_encounter::load(path.c_str(),world_maps::id(map))!=LoadError::None)return;
        const uint32_t count=map_encounter::active()->spawner_count;map_encounter::unload();
        if(!count)return;
        auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& A=r.map_.actors;const auto* roster=map_encounter::active();
        unsigned wrong=0;
        const auto look=[&](const char* when) {
            for(uint32_t i=0;i<count;++i) {
                const auto& row=roster->spawners[i];unsigned stand=0,late=0;
                for(uint32_t k=0;k<row.key_count;++k)for(int n=0;n<A.actor_count;++n)
                    if(A.actors[n].progression_key==row.keys[k] && A.actors[n].visit_enabled && !A.actors[n].dead)++(k<row.initial?stand:late);
                bool bosses=false;                      // the Four Kings: their fight's script brings each (test "kings")
                for(uint32_t k=0;k<row.key_count;++k)for(int n=0;n<A.boss_count;++n)bosses|=A.bosses[n].npc && A.bosses[n].npc->key==row.keys[k];
                if(bosses)continue;
                std::printf("SPAWNER %s %ld %s: %u of %u stand, %u of the other %u\n",map,long(row.entity),when,stand,unsigned(row.initial),
                            late,unsigned(row.key_count-row.initial));
                wrong+=stand!=row.initial || late;
            }
        };
        look("at the start");
        for(int i=0;i<A.actor_count;++i)for(uint32_t k=0;k<count;++k)for(uint32_t n=roster->spawners[k].initial;n<roster->spawners[k].key_count;++n)
            if(A.actors[i].progression_key==roster->spawners[k].keys[n])reviveActor(&A,i);     // as updateSpawners brings one
        rest(*b);look("after a rest");
        die(*b);look("after a death");
        REQUIRE(!wrong);
    }
    // Every treasure of the map that its script leaves on offer, or that a chest of its own gives: a place on the ground
    // from which the button takes it.
    static void treasures(const char* root,const char* map) {
        auto b=boot(root,map,nullptr,[](ProgressionState&){});
        auto& r=*b->r;auto& p=b->persistent.progression;
        const auto& s=b->script();const auto& d=s.data();
        for(int i=0;i<30;++i)frame(r);
        unsigned taken=0,hidden=0,unreached=0;
        for(uint32_t i=0;i<d.treasures.count;++i) {
            const auto& t=d.treasures[i];
            const char* name=t.object<0?"-":d.objects[uint32_t(t.object)].part;
            const Vec3 at(t.position[0],t.position[1],t.position[2]);
            if(t.flags&dsf::kEventTreasureChest && !s.treasureLeft(i) && t.object>=0)
                for(uint32_t k=0;k<d.acts.count && !s.treasureLeft(i);++k) {
                    if(d.acts[k].object!=uint32_t(t.object))continue;
                    before(*b,t.object,d.acts[k].dummy,.5f,-1);press(*b);frames(r,4);
                }
            if(!s.treasureLeft(i)) {
                ++hidden;std::printf("  hidden %.16s entity=%ld lot=%lu\n",name,long(t.entity),(unsigned long)t.lots[0]);
                continue;
            }
            REQUIRE(p.lotDue(t.lots[0]));
            for(int k=0;k<48 && s.treasureLeft(i);++k) {
                const float turn=k%16*.3926991f,off=.4f+.4f*float(k/16);
                const Vec3 side(std::sin(turn),0,std::cos(turn));
                if(!tryPlace(r,at+side*off+Vec3(0,.3f,0),side*-1.f))continue;
                frame(r);
                const char* prompt=r.map_.script_hint;
                if(prompt && !std::strncmp(prompt+3,"Pillage",7))frame(r,KEY_B);
            }
            if(s.treasureLeft(i)) {
                ++unreached;std::printf("  left %.16s entity=%ld lot=%lu at=(%.2f %.2f %.2f) chest=%d\n",name,long(t.entity),
                                        (unsigned long)t.lots[0],at.x,at.y,at.z,int(t.flags&dsf::kEventTreasureChest)/2);
                continue;
            }
            for(uint32_t lot:t.lots)REQUIRE(!lot || !p.lotDue(lot));
            ++taken;
        }
        std::printf("TREASURES %s of=%lu taken=%u hidden=%u left=%u goods=%lu\n",map,(unsigned long)d.treasures.count,taken,hidden,unreached,
                    (unsigned long)p.snapshot().goods_count);
    }
    static uint32_t clipOf(Boot& b,const Actor& a) {
        auto& A=b.r->map_.actors;const int clip=A.anim.clip(A.world.animation(a.ch));
        return clip<0?0:A.models[a.model].data.anims[clip].id;
    }
    static bool lockable(Boot& b,const Actor& a) {
        return lockState(&b.r->map_.actors,int(&a-b.r->map_.actors.actors))==LockTargetState::Active;
    }
    // Every mimic (c2780) rests as a chest that cannot be locked on, takes the hand that opens it, and stands up after a
    // blow. Its lots fall when it dies.
    static void mimics(const char* root,const char* map) {
        unsigned count=0;
        for(int visit=0;;++visit) {
            auto b=boot(root,map,nullptr,[](ProgressionState&){});
            auto& r=*b->r;auto& A=r.map_.actors;
            frames(r,1);
            int index=-1;
            for(int i=0,n=0;i<A.actor_count;++i)if(!std::strcmp(A.models[A.actors[i].model].name,"c2780") && n++==visit/2)index=i;
            if(index<0)break;
            Actor& a=A.actors[index];
            const Vec3 at=feet(*b,a.entity_id);
            CharTransform t;REQUIRE(A.world.getTransform(a.ch,&t));
            const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);
            const Vec3 front(std::sin(yaw),0,std::cos(yaw));
            std::printf("MIMIC %s entity=%ld at (%.2f %.2f %.2f) stance=%lu clip=%lu attacks=%u\n",map,long(a.entity_id),at.x,at.y,at.z,
                        (unsigned long)a.stance,(unsigned long)clipOf(*b,a),unsigned(a.attack_count));
            REQUIRE(a.stance==5421 && clipOf(*b,a)==10000 && !lockable(*b,a));
            bool offered=false;
            for(float off=1.f;off>.5f && !offered;off-=.1f){offered=tryPlace(r,at+front*off,front*-1.f);frame(r);offered&=hint(*b);}
            where(*b,"before the mimic");
            REQUIRE(offered);
            const auto follow=[&](float seconds,bool heal=false) {
                uint32_t clip=0,stance=0;float health=0;
                for(int i=0;i<int(seconds*30);++i) {
                    if(heal)r.player.heal(r.player.maxHealth());
                    frame(r);
                    if(clipOf(*b,a)==clip && a.stance==stance && r.player.health()==health)continue;
                    clip=clipOf(*b,a);stance=a.stance;health=r.player.health();
                    std::printf("  %.2f s clip=%lu stance=%lu state=%s player hp=%.0f clip=%lu\n",i/30.f,(unsigned long)clip,(unsigned long)stance,
                                hollowAiStateName(A.enemy_ai[a.ai_slot].controller.state()),health,(unsigned long)r.player.actionClipId());
                }
            };
            if(visit%2==0) {
                frames(r,3);   // it has seen the player long before a hand reaches it
                REQUIRE(a.stance==5421 && clipOf(*b,a)==10000 && r.player.health()==r.player.maxHealth());
                frame(r,KEY_B);
                REQUIRE(r.player.actionClipId()==7521);
                follow(5);
                REQUIRE(r.player.health()<r.player.maxHealth() && a.stance==5421 && clipOf(*b,a)==10000);
                ++count;
            } else {
                a.attacked_by_player=true;
                follow(12,true);          // it would kill the idle player, and the respawn lays it to rest again
                REQUIRE(a.stance==5420 && lockable(*b,a));
                auto& p=b->persistent.progression;const unsigned before=p.enemyLootCount();
                const Vec3 rest=feet(*b,a.entity_id);
                p.defeatEnemy(a.progression_key,&rest);
                std::printf("  drops=%u\n",unsigned(p.enemyLootCount()-before));
                REQUIRE(p.enemyLootCount()>before);
            }
        }
        std::printf("mimics %s: %u PASS\n",map,count);
    }
    // --- Bosses ---
    static SourceBoss& boss(Boot& b,int32_t entity) {
        auto* boss=sourceBossOfEntity(&b.r->map_.actors,entity);REQUIRE(boss);return *boss;
    }
    // The knight with the life a player has by the time the later bosses are met: nobody here dies of one blow.
    static void seasoned(ProgressionState& p) {
        REQUIRE(p.initializeKnightEquipment());auto s=p.snapshot();
        s.stats.level+=60-s.stats.values[0];s.stats.values[0]=60;REQUIRE(p.restore(s));
    }
    // The health a part of `base` HP of the event script starts with: it grows with the body's. An old encounters.dse has no strengths.
    static float partHealth(const SourceBoss& d,float base,float grown) { return map_encounter::rates(d.npc->key)?grown:base; }
    // What an attack of `key` takes from the unguarded player; key 0: without the strength of its owner.
    static float due(GameRuntime& r,uint32_t attack,uint32_t key) {
        return sourceNpcHit(attack,Vec3(),kNpcPhysicalScale,&r.player.combatSettings(),key).damage;
    }
    static bool shown(Boot& b,CharHandle h) { return b.r->map_.actors.world.visible(h); }
    static bool gateShown(Boot& b,uint32_t entity) {
        visuals::FogGateFrame gates;b.script().fogGates(&gates);
        for(unsigned i=0;i<gates.count;++i)if(gates.instances[i].entity==entity)return gates.instances[i].enabled;
        return false;
    }
    static void rest(Boot& b) { auto& r=*b.r;respawnActors(&r.map_.actors,&b.persistent.progression);r.map_module_.get().actorsReset(r); }
    static void die(Boot& b) { auto& r=*b.r;respawnActors(&r.map_.actors,&b.persistent.progression);r.map_module_.get().playerRespawned(r); }
    static float flat(const Vec3& way) { return std::sqrt(way.x*way.x+way.z*way.z); }
    // Uses the fog wall from its anchor and walks to the end of the clip.
    static void throughWall(Boot& b,int32_t wall,int32_t anchor,int32_t face) {
        auto& r=*b.r;const int body=b.script().object(wall)->part;
        const Vec3 from=region(b,anchor),to=region(b,face);
        REQUIRE(blocks(b,body));
        // The region's box begins a little under the floor.
        for(float up=0;up<=2;up+=1)if(tryPlace(r,from+Vec3(0,up,0),to-from) && r.player.position().y>from.y-.5f)break;
        REQUIRE(press(b));
        REQUIRE(r.player.actionClipId()==7410 && !blocks(b,body));
        int walk=0;
        while(r.player.state()==CharacterState::Acting && walk++<300)frame(r);
        frames(r,.2f);where(b,"through the wall");
        // Now the wall stands between the player and the anchor.
        const Vec3 way=r.player.position()-from;SurfaceHit hit;
        REQUIRE(walk<300 && dot(way,to-from)>0 && blocks(b,body));
        REQUIRE(r.gameplayCollision().raycast(from+Vec3(0,1,0),events::flatUnit(way),flat(way),&hit) && hit.part==body);
    }
    // How many of the first item of a lot the player holds.
    static uint32_t held(Boot& b,uint32_t lot) {
        const auto* row=item_catalog::lot(lot);REQUIRE(row);
        const uint32_t key=item_catalog::slot(*row,0).key,n=b.persistent.progression.quantity(key);
        std::printf("LOT %u item=%08x held=%u\n",unsigned(lot),unsigned(key),unsigned(n));
        return n;
    }
    // A white phantom of the Depths: its sign, its way with the player, its fights and how it goes home.
    static void helpers(const char* root) {
        helper(root,6541,11005032,11005037,false);
        helper(root,6591,11005035,11005038,true);    // comes only in a later part of its story
        std::puts("helpers: PASS");
    }
    static void becomeHuman(ProgressionState& p) {
        REQUIRE(p.consumeResourceItem(500).consumed);REQUIRE(p.setFlag(11810000));REQUIRE(BonfireController().interact(1811960,p)==BonfireController::Result::Rested);
        REQUIRE(BonfireController().perform(1811960,BonfireController::Action::ReverseHollowing,p)==BonfireController::ActionResult::Reversed);
    }
    static void helper(const char* root,const int32_t kHelper,const uint32_t kCalled,const uint32_t kSent,bool wins) {
        constexpr int32_t kDragon=1000800,kWall=1001990;
        auto b=boot(root,kDepths,nullptr,[&](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());REQUIRE(p.add(inventoryKey(ItemKind::Goods,500),3));
            if(wins){REQUIRE(p.setFlag(11020607) && p.setFlag(1572) && p.setFlag(1005));}
            // The second one's player comes to the map human already.
            if(wins)becomeHuman(p);});
        auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;const auto& script=b->script();
        const auto signs=[&]{visuals::TreasureFrame f;script.treasures(r.player.position(),&f);return f.sign_count;};
        Actor& ghost=actor(*b,kHelper);const int id=int(&ghost-A.actors);
        frames(r,1);
        REQUIRE(ghost.helper && !ghost.visit_enabled && signs()==(wins?1u:0u));  // hollow: no sign
        if(!wins)becomeHuman(p);
        frames(r,.5f);
        const ScriptedMap::Sign* sign=nullptr;
        for(int i=0;i<ScriptedMap::kMaxSigns;++i)if(script.sign(i).entity==kHelper)sign=&script.sign(i);
        REQUIRE(sign && sign->placed && signs()==1 && !shown(*b,ghost.ch));
        const Vec3 at=sign->at;
        // A way without a wall or an edge between them.
        const auto straight=[&](const Vec3& from,const Vec3& to) {
            NavFilter filter;filter.allow_ladder=filter.allow_drop=filter.allow_unknown=false;
            NavLocateResult start;NavRaycastHit ray;const auto& mesh=r.map_.navmesh;
            return locateOnNavmesh(mesh,from,1.5f,2,.75f,filter,&start)!=NavLocate::None && mesh.raycast(start.point,to,filter,&ray,64) && ray.fraction>=1;
        };
        const auto near=[&](const Vec3& to,float off) {
            for(int k=0;k<16;++k) {
                const float a=float(k)*.3927f;const Vec3 out(std::sin(a),0,std::cos(a));
                if(tryPlace(r,to+out*off,out*-1.f) && std::fabs(r.player.position().y-to.y)<.8f && straight(to,r.player.position()))return true;
            }
            return false;
        };
        const auto call=[&] {
            REQUIRE(near(at,1.7f));frame(r);REQUIRE(!hint(*b));
            REQUIRE(near(at,.9f));REQUIRE(press(*b));
            REQUIRE(script.flag(kCalled) && !script.flag(kSent) && !signs());
            int waited=0;while(!ghost.aliveForGameplay() && waited++<300)frame(r);
            std::printf("HELPER came after %.1f s, HP=%.0f\n",float(waited)/30,ghost.health);
            REQUIRE(waited<150 && shown(*b,ghost.ch) && helpersPresent(&A)==1 && A.helpers.count<=1);
        };
        call();
        LockCandidate candidates[TargetLock::kMaxCandidates];
        for(uint32_t i=0,n=lockCandidates(&A,candidates,TargetLock::kMaxCandidates);i<n;++i)REQUIRE(candidates[i].id!=id);
        const int ai_index=enemyAiForActor(&A,id);REQUIRE(ai_index>=0);
        auto& ai=A.enemy_ai[ai_index];
        // It stays with the player.
        const auto gap=[&]{return length(actorFeet(&A,id)-r.player.position());};
        float off=8;while(off>3 && !near(at,off))off-=.5f;REQUIRE(off>3);frames(r,.3f);const float far=gap();frames(r,6);
        std::printf("FOLLOW from (%.2f %.2f %.2f) %.1f -> %.1f m, foe=%d state=%d\n",r.player.position().x,r.player.position().y,r.player.position().z,far,gap(),int(ai.quarrel.foe),int(ai.controller.state()));
        REQUIRE(gap()<6.f || ai.quarrel.foe!=kNoFoe);
        // Brought to the nearest enemies it fights them, and they fight it. The player only stands there.
        int fights=0,answers=0,victims=0;
        // A blow of the helper takes what its attack at 1.15 leaves after the defence (7700), not what the plain one does.
        const auto blow=[&](const Actor& e,float loss,float rate) {
            const auto& own=*people::byKey(ghost.progression_key);const auto* d=sourceNpcVariant(e.progression_key)->defense;
            for(uint32_t k=0;k<own.attack_count;++k) {
                const auto& a=own.attacks[k];
                if(std::fabs(loss-damageAfterDefense(a.physical*rate,d[physicalDefenseIndex(a.attribute)])-damageAfterDefense(a.magic*rate,d[4])-
                             damageAfterDefense(a.fire*rate,d[5])-damageAfterDefense(a.lightning*rate,d[6]))<.01f)return true;
            }
            return false;
        };
        bool strong=false,plain=false;
        for(int i=0;i<A.actor_count && (fights<2 || !answers);++i) {
            Actor& e=A.actors[i];
            if(i==id || !e.aliveForGameplay() || e.interaction_only || e.event_controlled || !e.can_attack || std::fabs(e.home.y-at.y)>25)continue;
            CharTransform t;REQUIRE(A.world.getTransform(e.ch,&t));
            if(!near(t.position,5.f))continue;
            Vec3 side=r.player.position()+(t.position-r.player.position())*.3f;
            A.world.setPosition(ghost.ch,side);A.combat.setPosition(ghost.combat,side);ai.controller.reset(side);
            const float enemy=e.health,own=ghost.health;const uint32_t mine=A.hits;bool struck=false,answered=false;
            e.health+=1000;                             // the first blow must not kill it, or its size is not seen
            for(int f=0;f<30*20 && e.aliveForGameplay() && ghost.aliveForGameplay();++f) {
                r.player.heal(r.player.maxHealth());frame(r);
                const int n=enemyAiForActor(&A,i);
                answered|=n>=0 && A.enemy_ai[n].quarrel.foe==id;
                if(!struck && e.health<enemy+1000) {
                    struck=true;const float loss=enemy+1000-e.health;
                    strong|=blow(e,loss,1.15f);plain|=blow(e,loss,1);
                    std::printf("BLOW %.3f strong=%d plain=%d\n",loss,int(strong),int(plain));
                    e.health=std::fmax(1.f,e.health-1000);
                }
            }
            std::printf("AGAINST %ld HP %.0f -> %.0f, helper %.0f -> %.0f, answered=%d souls=%u\n",long(e.progression_key),enemy,e.health,own,ghost.health,
                        int(answered),unsigned(p.souls()));
            REQUIRE(A.hits==mine);
            if(!struck)e.health=enemy;
            fights+=struck;answers+=answered;victims+=e.dead;ghost.health=ghost.max_health;
            if(!ghost.aliveForGameplay())break;
        }
        std::printf("fights=%d answers=%d victims=%d\n",fights,answers,victims);
        REQUIRE(fights>=1 && answers>=1 && ghost.aliveForGameplay());
        if(map_encounter::rates(ghost.progression_key))REQUIRE(strong && !plain);
        // The boss: half as strong again, and the helper follows through its wall.
        auto& d=boss(*b,kDragon);const float whole=d.controller.maxHp();
        const Vec3 anchor=region(*b,1002998),beyond=region(*b,1002997);
        REQUIRE(tryPlace(r,anchor+events::flatUnit(anchor-beyond)*1.5f+Vec3(0,2,0),beyond-anchor)); // on the steps before it
        A.world.setPosition(ghost.ch,r.player.position());A.combat.setPosition(ghost.combat,r.player.position());ai.controller.reset(r.player.position());
        throughWall(*b,kWall,1002998,1002997);
        for(int f=0;f<30*25 && actorFeet(&A,id).z>beyond.z+1.f;++f){r.player.heal(r.player.maxHealth());frame(r);}
        std::printf("BOSS max %.0f -> %.0f, helper z=%.1f wall=%.1f request=%d\n",whole,d.controller.maxHp(),actorFeet(&A,id).z,anchor.z,int(ai.event_request[0]));
        REQUIRE(std::fabs(d.controller.maxHp()-whole*1.5f)<1 && actorFeet(&A,id).z<=beyond.z+1.f);
        const float before=d.controller.hp();bool aimed=false;
        for(int f=0;f<30*60 && ghost.aliveForGameplay();++f){r.player.heal(r.player.maxHealth());frame(r);aimed|=d.quarrel.foe==id;}
        std::printf("DRAGON HP %.0f -> %.0f, aimed at the helper=%d, helper HP=%.0f\n",before,d.controller.hp(),int(aimed),ghost.health);
        REQUIRE((d.controller.hp()<before || wins) && aimed);  // the second one is thrown back to the wall again and again
        if(wins) {
            // The boss falls: the helper has done its part.
            killSourceBoss(&A,d);frames(r,4);
            REQUIRE(ghost.visit_enabled && p.flag(2));
            frames(r,8);
            REQUIRE(!ghost.visit_enabled && script.flag(kSent) && !signs());
            return;
        }
        // A rest sends it home and offers the sign again.
        rest(*b);frames(r,.5f);
        REQUIRE(!ghost.visit_enabled && !helpersPresent(&A) && !script.flag(kCalled) && std::fabs(d.controller.maxHp()-whole)<1);
        REQUIRE(signs()==1);
        call();
        ghost.health=0;ghost.dead=true;frames(r,6);
        REQUIRE(script.flag(kSent) && !ghost.visit_enabled && !signs());
        // Death starts the map's script anew.
        die(*b);frames(r,1);REQUIRE(!script.flag(kSent) && signs()==(p.human()?1u:0u));
    }
    static void dragon(const char* root) {
        constexpr int32_t kDragon=1000800,kTail=1000801,kWall=1001990,kMusic=1003800;constexpr uint32_t kSmoke=1001991,kDead=2;
        {
            auto b=boot(root,kDepths,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;auto& d=boss(*b,kDragon);auto& tail=boss(*b,kTail);
            // Asleep: out of sight, no bar, its wall up.
            frames(r,1);
            REQUIRE(d.thinks && !d.gone && !d.placed() && !shown(*b,d.actor.handle()) && !A.combat.enabled(d.actor.combatant()));
            REQUIRE(tail.prop && !tail.placed() && d.bar<0 && gateShown(*b,kSmoke) && !r.map_.script_music);
            REQUIRE(r.map_module_.get().firstMusic(r)==kMusic && r.openScriptMusic(kMusic) && r.map_.script_track==kMusic);
            throughWall(*b,kWall,1002998,1002997);
            REQUIRE(d.placed() && d.ai_on && d.bar==0 && !std::strcmp(d.title,"Gaping Dragon") && shown(*b,d.actor.handle()));
            REQUIRE(d.part_count==3 && b->script().flag(11000000) && r.map_.script_music==kMusic);
            LockCandidate candidates[TargetLock::kMaxCandidates];
            const uint32_t count=lockCandidates(&A,candidates,TargetLock::kMaxCandidates);
            bool lockable=false;
            for(uint32_t i=0;i<count;++i)lockable|=candidates[i].id==kSourceBossLockId+int(&d-A.bosses);
            REQUIRE(lockable && !std::strcmp(targetName(&A,kSourceBossLockId+int(&d-A.bosses)),"Gaping Dragon"));
            // Its own AI fights for three minutes.
            const int standing=pillars(*b,d.home);
            uint32_t clips[32]{};int clip_count=0;const uint32_t hits=A.hits_taken+A.blocked;
            Vec3 low=d.actor.feet(),high=low;
            for(int i=0;i<180*30;++i) {
                r.player.heal(r.player.maxHealth());
                // Somewhere else around it every eight seconds, on the arena's floor, this side of its wall and away from the drop.
                for(int turn=i/240*5;i%240==0 && turn<i/240*5+12;++turn) {
                    const Vec3 way(std::sin(float(turn)*.9f),0,std::cos(float(turn)*.9f));
                    const Vec3 at=d.actor.feet()+way*(turn%3==0?7.f:turn%3==1?11.f:17.f);
                    if(at.z<9 && at.z>-24 && at.x<-150 && tryPlace(r,at,way*-1.f) && std::fabs(r.player.position().y-d.home.y)<1)break;
                }
                frame(r);
                const uint32_t clip=d.actor.clipState().anim_id;const Vec3 at=d.actor.feet();
                low=Vec3(std::min(low.x,at.x),std::min(low.y,at.y),std::min(low.z,at.z));
                high=Vec3(std::max(high.x,at.x),std::max(high.y,at.y),std::max(high.z,at.z));
                bool seen=false;for(int k=0;k<clip_count;++k)seen|=clips[k]==clip;
                if(!seen && clip_count<32)clips[clip_count++]=clip;
            }
            std::printf("DRAGON clips");
            for(int k=0;k<clip_count;++k)std::printf(" %u",unsigned(clips[k]));
            std::printf(" hits=%u decisions=%u range=(%.1f %.1f %.1f)..(%.1f %.1f %.1f)\n",unsigned(A.hits_taken+A.blocked-hits),unsigned(d.ai.decisions()),
                        low.x,low.y,low.z,high.x,high.y,high.z);
            REQUIRE(!d.ai.error() && clip_count>=6 && A.hits_taken+A.blocked>hits && high.y-low.y<1.5f);
            std::printf("DRAGON pillars %d -> %d\n",standing,pillars(*b,d.home));
            REQUIRE(standing>0 && pillars(*b,d.home)<standing);
            // The player's own swings, through the lock-on and the weapon's volumes: beside its lowest body volume each time.
            const float whole=d.controller.hp();
            const uint32_t struck=A.hits;
            for(int swing=0;swing<30 && A.hits<struck+3;++swing) {
                const BodyPart* parts;const uint32_t n=d.actor.bodyParts(&parts);
                const BodyPart* low_part=nullptr;
                for(uint32_t i=0;i<n;++i)if(!low_part || std::min(parts[i].a.y,parts[i].b.y)<std::min(low_part->a.y,low_part->b.y))low_part=&parts[i];
                REQUIRE(low_part);
                const Vec3 at=(low_part->a+low_part->b)*.5f;
                Vec3 out=events::flatUnit(at-d.actor.feet());
                if(!tryPlace(r,Vec3(at.x,d.actor.feet().y,at.z)+out*(low_part->radius+.9f),out*-1.f)){
                    frames(r,.5f);continue;                      // that limb hangs over the drop just now
                }
                r.player.heal(r.player.maxHealth());
                frame(r,KEY_R);frame(r,0,KEY_R);
                frames(r,1);
            }
            std::printf("STRUCK hits=%u hp=%.0f of %.0f\n",unsigned(A.hits-struck),d.controller.hp(),whole);
            REQUIRE(A.hits>=struck+3 && d.controller.hp()<whole);
            // The tail is a part of 300 x 1.8 HP: hits on it hurt the body too, and at 0 it comes off.
            const float part=partHealth(d,300,540);
            const auto& data=*d.actor.data();
            int volume=-1,neck=-1;
            for(uint32_t i=0;i<data.body_volume_count;++i) {
                if((data.body_volumes[i].flags&255)==1)volume=int(i);
                if((data.body_volumes[i].flags&255)==0 && neck<0)neck=int(i);
            }
            REQUIRE(volume>=0 && neck>=0);
            const float before=d.controller.hp();
            REQUIRE(!d.hurt(part-1,volume) && d.controller.hp()==before-(part-1) && d.part(5260)->damage.health()==1);
            frame(r);REQUIRE(!b->script().flag(11005396) && !tail.placed());
            REQUIRE(!d.hurt(50,neck) && d.part(5260)->damage.health()==1);
            d.hurt(1,volume);frame(r);frame(r);
            REQUIRE(d.actor.clipState().anim_id==8000 && d.forced);
            frames(r,.2f);
            REQUIRE(tail.placed() && shown(*b,tail.actor.handle()) && tail.actor.clipState().anim_id==8100);
            REQUIRE(!(A.world.displayMask(d.actor.handle())&1) && !(d.actor.bodyPartMask()>>volume&1) && (d.actor.bodyPartMask()>>neck&1));
            REQUIRE(d.event_request[0]==20);
            Vec3 behind;REQUIRE(sourceBossPoint(&A,d,100,&behind));
            std::printf("TAIL at %.2f %.2f %.2f, dummy %.2f %.2f %.2f\n",tail.actor.feet().x,tail.actor.feet().y,tail.actor.feet().z,behind.x,behind.y,behind.z);
            REQUIRE(held(*b,52610000)==1);
            frames(r,5);
            REQUIRE(!shown(*b,tail.actor.handle()) && !d.forced && d.actor.clipState().anim_id!=8000);
            // Death loads the stage again: it is whole and out of sight, event 0 has cleared the flag of the first meeting.
            place(r,region(*b,1002998));die(*b);frame(r);
            REQUIRE(!d.placed() && !d.ai_on && d.bar<0 && d.controller.hp()==d.controller.maxHp() && !b->script().flag(11000000) && !r.map_.script_music);
            REQUIRE(d.part_count==0 && !tail.placed() && blocks(*b,b->script().object(kWall)->part));
            REQUIRE(A.world.displayMask(d.actor.handle())==d.npc->mask && d.actor.bodyPartMask()==UINT64_MAX);
            // Again, to the end: souls, the wall and its smoke, and the rewards of common event 970 five seconds later.
            throughWall(*b,kWall,1002998,1002997);
            REQUIRE(d.bar==0 && d.fighting());
            const uint32_t souls=b->persistent.progression.souls();
            REQUIRE(d.hurt(1e6f,neck) && d.controller.hp()==0);
            d.controller.replanSource();                            // a script's order does not bring it back
            REQUIRE(d.controller.state()==AsylumDemonState::Dying);
            frames(r,1);REQUIRE(!b->persistent.progression.flag(kDead) && d.actor.clipState().anim_id==2200);
            frames(r,6);
            REQUIRE(d.dead && b->persistent.progression.flag(kDead) && b->persistent.progression.souls()==souls+25000 && d.bar<0);
            REQUIRE(!b->script().object(kWall)->present && !blocks(*b,b->script().object(kWall)->part) && !gateShown(*b,kSmoke));
            REQUIRE(!shown(*b,d.actor.handle()) && !r.map_.script_music);
            frames(r,6);
            for(uint32_t id:{2500u,9020u,9030u})REQUIRE(held(*b,id)>=1);
            rest(*b);frames(r,1);
            REQUIRE(d.dead && !d.placed() && !b->script().object(kWall)->present);
        }
        {
            // Defeated in the save: no model, no wall.
            auto b=boot(root,kDepths,nullptr,[](ProgressionState& p){REQUIRE(p.setFlag(kDead));});
            frames(*b->r,1);
            REQUIRE(boss(*b,kDragon).gone && !boss(*b,kDragon).actor.active() && !boss(*b,kTail).actor.active());
            REQUIRE(!b->script().object(kWall)->present && !gateShown(*b,kSmoke) && !b->r->map_module_.get().firstMusic(*b->r));
        }
        std::puts("DRAGON PASS");
    }
    // Its first body volume of this RagdollParam group.
    // The floor `off` metres away from a creature, all round it, until one place holds the player.
    static bool shore(GameRuntime& r,const Vec3& from,float off,float up) {
        for(int k=0;k<48;++k) {
            const float yaw=float(k)*float(M_PI)/24;const Vec3 way(std::sin(yaw),0,std::cos(yaw));SurfaceHit hit;
            if(!r.gameplayCollision().ground(from+way*off+Vec3(0,up,0),up+12,&hit))continue;
            if(tryPlace(r,hit.point,way*-1.f) && std::fabs(r.player.position().y-hit.point.y)<1)return true;
        }
        return false;
    }
    // The same, but as near to its front as can be and in its sight.
    static bool ahead(GameRuntime& r,const Vec3& from,float yaw,float off,float up) {
        for(int k=0;k<48;++k) {
            const float a=yaw+float((k+1)/2*(k%2?1:-1))*float(M_PI)/24;const Vec3 way(std::sin(a),0,std::cos(a));SurfaceHit hit;
            if(!r.gameplayCollision().ground(from+way*off+Vec3(0,up,0),up+12,&hit))continue;
            const Vec3 eye=from+Vec3(0,1.2f,0),to=hit.point+Vec3(0,1.2f,0)-eye;
            SurfaceHit wall;if(r.gameplayCollision().raycast(eye,to*(1/length(to)),length(to),&wall))continue;
            if(tryPlace(r,hit.point,way*-1.f) && std::fabs(r.player.position().y-hit.point.y)<1)return true;
        }
        return false;
    }
    // The Ash Lake: the hydra loses its heads one by one, the dragon its tail. Neither is a boss of the game.
    static void lake(const char* root) {
        constexpr const char* kLake="m13_02_00_00";
        constexpr int32_t kHydra=1320700,kDragon=1320800,kTail=1320801;constexpr uint32_t kCut=11325110,kGone=11320100;
        {
            auto b=boot(root,kLake,nullptr,[](ProgressionState& p){seasoned(p);});
            auto& r=*b->r;auto& A=r.map_.actors;auto& d=boss(*b,kHydra);auto& p=b->persistent.progression;
            r.player.heal(1e6f);frames(r,.5f);
            REQUIRE(d.thinks && d.wild && !d.prop && d.part_count==7 && d.actor.data()->body_volume_count==97);
            for(int k=0;k<7;++k)REQUIRE(!actor(*b,1320701+k).visit_enabled);
            // Its own AI: it keeps to the points of its goal in the water and faces the player on the sand between the two
            // waters; a player who walks towards the far side makes it dive under the sand (clip 3010, event 11325100).
            uint32_t clips[32]{};int clip_count=0;const uint32_t taken=A.hits_taken+A.blocked;float shallow=0;bool dived=false,sided=false;
            for(int i=0;i<240*30;++i) {
                r.player.heal(r.player.maxHealth());
                if(i%1800==0) {
                    const Vec3 sand[]={{-440,-405,0},{-430,-405,-20},{-520,-405,50},{-520,-405,0}};SurfaceHit hit;
                    REQUIRE(r.gameplayCollision().ground(sand[i/1800],20,&hit));place(r,hit.point);
                }
                frame(r);
                const uint32_t clip=d.actor.clipState().anim_id;bool seen=false;
                for(int k=0;k<clip_count;++k)seen|=clips[k]==clip;
                if(!seen && clip_count<32)clips[clip_count++]=clip;
                dived|=clip==3011;sided|=clip==202 || clip==203;
                if(!d.forced)shallow=std::fmax(shallow,std::fabs(d.actor.feet().y+415.42f));
            }
            std::printf("HYDRA clips");for(int k=0;k<clip_count;++k)std::printf(" %u",unsigned(clips[k]));
            std::printf(" hits=%u off its level=%.2f decisions=%u at=(%.0f %.0f %.0f) error=%s\n",unsigned(A.hits_taken+A.blocked-taken),shallow,
                        unsigned(d.ai.decisions()),d.actor.feet().x,d.actor.feet().y,d.actor.feet().z,d.ai.error()?d.ai.error():"none");
            REQUIRE(!d.ai.error() && dived && sided && A.hits_taken+A.blocked>taken && shallow<.5f);
            REQUIRE(d.actor.feet().x<-530);
            // Head by head: a part of 270 x 2.3 HP, the neck falls as a creature of its own, its attacks end with it.
            const float head=partHealth(d,270,621);
            const unsigned groups[]={1,2,3,4,5,6,8};const uint32_t souls=p.souls();
            for(int k=0;k<7;++k) {
                for(int i=0;i<30*40 && (b->script().flag(11325120) || d.forced);++i){r.player.heal(r.player.maxHealth());frame(r);}
                const int volume=volumeOf(d,groups[k]);REQUIRE(volume>=0);
                const float before=d.controller.hp();
                REQUIRE(d.part(3530+k) && d.part(3530+k)->damage.health()==head);
                d.hurt(head,volume);r.player.heal(r.player.maxHealth());frame(r);frame(r);
                std::printf("HEAD %d hp %.0f -> %.0f flag=%d clip=%u muted=%03x head=%d\n",k,before,d.controller.hp(),int(b->script().flag(kCut+k)),
                            unsigned(d.actor.clipState().anim_id),unsigned(d.actor.mutedAttacks()),int(actor(*b,1320701+k).visit_enabled));
                frames(r,.2f);
                REQUIRE(b->script().flag(kCut+k) && actor(*b,1320701+k).visit_enabled && (d.actor.mutedAttacks()>>(k+1)&1));
                REQUIRE(!(A.world.displayMask(d.actor.handle())>>k&1));
                if(k<6)d.controller.scaleHealth(1.4f);      // this test cuts all of them: the body would not live to see it
                if(k==5)for(uint32_t f=90000000;p.snapshot().flags_count<ProgressionState::kMaxFlags;++f)REQUIRE(p.setFlag(f));
            }
            // No room to save its death: it pays nothing yet, and everything once there is.
            frames(r,1);
            REQUIRE(d.dead && !d.paid && p.souls()==souls && !p.enemyDefeated(d.npc->key));
            for(uint32_t f=90000000;f<90000000+ProgressionState::kMaxFlags;++f)REQUIRE(p.setFlag(f,false));
            frames(r,1);
            std::printf("HYDRA dead=%d souls=%u flag=%d\n",int(d.dead),unsigned(p.souls()-souls),int(p.flag(kGone)));
            REQUIRE(d.dead && p.souls()==souls+10000 && p.flag(kGone));
            REQUIRE(held(*b,35300000)>=1);
            rest(*b);frames(r,1);REQUIRE(d.dead && d.paid && p.souls()==souls+10000);
        }
        {
            auto b=boot(root,kLake,nullptr,[](ProgressionState& p){REQUIRE(p.setFlag(kGone));});
            frames(*b->r,1);
            REQUIRE(boss(*b,kHydra).gone && !boss(*b,kHydra).actor.active() && !actor(*b,1320701).visit_enabled);
        }
        {
            auto b=boot(root,kLake,nullptr,[](ProgressionState&){});
            auto& r=*b->r;auto& A=r.map_.actors;auto& d=boss(*b,kDragon);
            r.player.heal(1e6f);frames(r,.5f);
            // With the enemies' parking radius on, it stops while the player is far and goes on once they are near.
            A.ai_backread_m=55;frames(r,.1f);
            const float apart=length(r.player.position()-d.actor.feet());
            REQUIRE(apart>70 && d.parked && !boss(*b,kHydra).parked==(length(r.player.position()-boss(*b,kHydra).actor.feet())<180));
            REQUIRE(shore(r,d.actor.feet(),20,8));frames(r,.1f);
            const BodyPart* volumes=nullptr;
            REQUIRE(!d.parked && !d.walled && d.actor.bodyParts(&volumes)>0 && length(volumes[0].a-d.actor.feet())<40);
        }
        {
            auto b=boot(root,kLake,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;auto& d=boss(*b,kDragon);auto& tail=boss(*b,kTail);
            r.player.heal(1e6f);frames(r,.5f);
            std::printf("DRAGON prop=%d wild=%d placed=%d tail=%d clip=%u\n",int(d.prop),int(d.wild),int(d.placed()),int(tail.placed()),unsigned(d.actor.clipState().anim_id));
            REQUIRE(d.prop && d.wild && d.placed() && !tail.placed() && d.actor.clipState().anim_id==9000);
            unsigned groups=0;
            for(uint32_t i=0;i<d.actor.data()->body_volume_count;++i)groups|=1u<<(d.actor.data()->body_volumes[i].flags&31);
            REQUIRE(shore(r,d.actor.feet(),12,6));frames(r,6);
            std::printf("DRAGON clip=%u hp=%.0f groups=%x\n",unsigned(d.actor.clipState().anim_id),d.controller.hp(),groups);
            REQUIRE(d.actor.clipState().anim_id==0);         // it wakes as the player comes near
            {
                // It speaks: the player kneels and takes its covenant.
                auto& talk=r.map_.npc_talk;auto& p=b->persistent.progression;int who=-1;
                for(unsigned i=0;i<talk.count();++i)if(talk.machine(i).talk()==132647)who=int(i);
                REQUIRE(who>=0);
                bool near=false;
                for(float off:{12.f,10.f,8.f,6.f}) {
                    near=shore(r,d.actor.feet(),off,6);
                    for(int k=0;k<60 && near && talk.offered()!=who;++k)frame(r);
                    if(talk.offered()==who)break;
                }
                REQUIRE(talk.offered()==who);
                const auto& m=talk.machine(unsigned(who));
                talk.talkTo(who);frames(r,.2f);listen(*b,who);
                std::printf("DRAGON talk window=%d entries=%u kneels=%u\n",int(m.window()),m.entryCount(),unsigned(r.player.actionClipId()));
                REQUIRE(m.window()==events::TalkMachine::Window::List && r.player.actionClipId()==7910);
                pick(*b,0);frames(r,.2f);
                REQUIRE(m.window()==events::TalkMachine::Window::Dialog);
                act(*b,ui::UIActionType::DialogueChoice,0);frames(r,.2f);listen(*b,who);
                std::printf("DRAGON covenant=%d window=%d\n",int(p.covenant()),int(m.window()));
                REQUIRE(p.covenant()==5);
                // The oath's motion, its message, the list again: the player kneels until the talk is over.
                // The talk is silent for the 5 s of the oath's event.
                int swears=0,up=0,stood=0;
                for(int silence=0;silence<30*6;silence=m.engaged()?0:silence+1) {
                    up+=r.player.state()!=CharacterState::Acting;swears+=r.player.actionClipId()==7913;if(m.engaged())stood=up;
                    if(m.window()==events::TalkMachine::Window::Dialog)act(*b,ui::UIActionType::DialogueChoice,0);
                    else if(m.window()==events::TalkMachine::Window::List)act(*b,ui::UIActionType::ServiceBack);
                    frame(r);
                }
                frames(r,6);
                std::printf("DRAGON oath: frames of the clip=%d, up=%d, member=%d state=%d\n",swears,stood,p.flag(855),int(r.player.state()));
                REQUIRE(!m.engaged() && swears>15 && stood<3 && p.flag(855) && r.player.state()==CharacterState::Idle);
            }
            const int volume=volumeOf(d,1);REQUIRE(volume>=0);
            const float part=partHealth(d,200,460);
            REQUIRE(!d.hurt(part,volume) && d.controller.hp()==d.controller.maxHp()-part);
            frames(r,.2f);REQUIRE(d.actor.clipState().anim_id==8000);
            for(int i=0;i<30*8 && !tail.placed();++i)frame(r);
            std::printf("TAIL placed=%d clip=%u\n",int(tail.placed()),unsigned(tail.actor.clipState().anim_id));
            REQUIRE(tail.placed() && !(A.world.displayMask(d.actor.handle())&1) && held(*b,34510000)==1);
            frames(r,6);REQUIRE(!d.dead && d.placed() && d.actor.clipState().anim_id!=8000);
            // Nothing kills it: event 50 makes it immortal, and its last point of health stays.
            const uint32_t souls=b->persistent.progression.souls();
            for(int blow=0;blow<2;++blow){d.hurt(1e6f,-1);frames(r,1);}
            std::printf("DRAGON dead=%d hp=%.0f flag=%d souls=%u\n",int(d.dead),d.controller.hp(),int(b->persistent.progression.flag(11320800)),unsigned(b->persistent.progression.souls()-souls));
            REQUIRE(!d.dead && d.placed() && d.controller.hp()==1 && !b->persistent.progression.flag(11320800) && b->persistent.progression.souls()==souls);
        }
        std::puts("LAKE PASS");
    }
    static constexpr const char* kGarden="m12_00_00_00";
    // The clips a boss plays, each once, in their order.
    struct Clips {
        uint32_t ids[48]{};int count=0;
        void see(const SourceBoss& d) {
            const uint32_t clip=d.actor.clipState().anim_id;
            if(!has(clip) && count<48)ids[count++]=clip;
        }
        bool has(uint32_t clip) const { return std::find(ids,ids+count,clip)!=ids+count; }
        int from(uint32_t low,uint32_t high) const { return int(std::count_if(ids,ids+count,[&](uint32_t c){return c>=low && c<=high;})); }
        void print(const char* what) const { std::printf("%s clips",what);for(int i=0;i<count;++i)std::printf(" %u",unsigned(ids[i]));std::puts(""); }
    };
    static void whole(GameRuntime& r) { r.player.heal(r.player.maxHealth()); }
    static void stand(GameRuntime& r,float seconds) { for(int i=0;i<int(seconds*30+.5f);++i){whole(r);frame(r);} }
#include "scripted_map_ruins.inc"
#include "scripted_map_seath.inc"
#include "scripted_map_kiln.inc"
#include "scripted_map_oolacile.inc"
#include "scripted_map_scenes.inc"
#include "scripted_map_items3.inc"
#include "scripted_map_asylum.inc"
    // The player's own swings until `blows` of them have hurt it: each from beside the body volume at the sword's height.
    static uint32_t strike(Boot& b,SourceBoss& d,uint32_t blows,float floor) {
        auto& r=*b.r;auto& A=r.map_.actors;const uint32_t struck=A.hits;
        for(int swing=0;swing<60 && A.hits<struck+blows;++swing) {
            for(int k=0;k<120 && r.player.state()!=CharacterState::Idle;++k){whole(r);frame(r);}  // up again after a blow
            const BodyPart* parts;const uint32_t n=d.actor.bodyParts(&parts);const BodyPart* low=nullptr;
            const auto off=[&](const BodyPart& p){return std::fabs((p.a.y+p.b.y)*.5f-floor-1);};
            for(uint32_t i=0;i<n;++i)if(!low || off(parts[i])<off(*low))low=&parts[i];
            REQUIRE(low);
            const Vec3 at=(low->a+low->b)*.5f;const float a=float(swing)*2.4f;const Vec3 out(std::sin(a),0,std::cos(a));
            if(!tryPlace(r,Vec3(at.x,floor+.8f,at.z)+out*(low->radius+.9f),out*-1.f) || std::fabs(r.player.position().y-floor)>1){frame(r);continue;}
            whole(r);frame(r,KEY_R);frame(r,0,KEY_R);frames(r,1);
        }
        return A.hits-struck;
    }
    // The Great Grey Wolf: it comes with the player's first step to the grave, then waits behind its wall.
    static void sif(const char* root) {
        constexpr int32_t kSif=1200800,kWall=1201990,kGrave=1201200,kMusic=1203800;constexpr uint32_t kSmoke=1201991,kDead=5,kMet=11200000,kLimp=5401;
        const auto knight=[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());};
        runtime_host::allow_cinematic_frames=true;                // the scene before the fight takes the player to the grave
        ProgressionState::Snapshot met;
        {
            auto b=boot(root,kGarden,nullptr,knight);
            auto& r=*b->r;auto& A=r.map_.actors;auto& d=boss(*b,kSif);auto& p=b->persistent.progression;
            r.player.heal(1e6f);frames(r,1);
            REQUIRE(d.thinks && !d.placed() && d.bar<0 && !gateShown(*b,kSmoke) && b->script().object(kGrave)->present && !r.map_.script_music);
            // The big gate opens to a push.
            const int gate=b->script().object(1201010)->part;REQUIRE(blocks(*b,gate));
            place(r,region(*b,1202998),region(*b,1202997)-region(*b,1202998));REQUIRE(press(*b));frames(r,6);
            REQUIRE(!blocks(*b,gate) && p.flag(61200501) && r.player.state()==CharacterState::Idle);
            // The cutscene is not shown; what it leaves behind is there: the player and the wolf at their places, the wall.
            place(r,region(*b,1202999));
            for(int i=0;i<15 && !d.placed();++i)frame(r);
            const Vec3 first=d.actor.feet();frames(r,.5f);
            const Vec3 grave=r.player.position();
            std::printf("SIF placed=%d ai=%d bar=%d title=%s music=%ld at=(%.1f %.1f %.1f) player=(%.1f %.1f %.1f)\n",int(d.placed()),int(d.ai_on),int(d.bar),d.title,
                        long(r.map_.script_music),d.actor.feet().x,d.actor.feet().y,d.actor.feet().z,grave.x,grave.y,grave.z);
            REQUIRE(d.placed() && d.ai_on && d.bar==0 && d.title[0] && r.map_.script_music==kMusic && p.flag(kMet));
            REQUIRE(gateShown(*b,kSmoke) && blocks(*b,b->script().object(kWall)->part) && !b->script().object(kGrave)->present);
            REQUIRE(flat(grave-region(*b,1202801))<1 && flat(first-region(*b,1202800))<1);
            // Its own AI for three minutes.
            const Vec3 centre=region(*b,1202801);Clips clips;const uint32_t hits=A.hits_taken+A.blocked;float low=1e9f,high=-1e9f;
            const auto fight=[&](Clips& seen,float seconds) {
                for(int i=0;i<int(seconds*30);++i) {
                    whole(r);
                    for(int turn=i/240*5;i%240==0 && turn<i/240*5+16;++turn) {
                        const float a=float(turn)*.9f;const Vec3 way(std::sin(a),0,std::cos(a));
                        const Vec3 at=d.actor.feet()+way*(turn%3==0?5.f:turn%3==1?9.f:15.f);
                        if(flat(at-centre)<30 && tryPlace(r,at,way*-1.f) && std::fabs(r.player.position().y-d.actor.feet().y)<2)break;
                    }
                    frame(r);seen.see(d);
                    low=std::min(low,d.actor.feet().y);high=std::max(high,d.actor.feet().y);
                }
            };
            fight(clips,180);clips.print("SIF");
            std::printf("SIF hits=%u decisions=%u y=%.1f..%.1f error=%s\n",unsigned(A.hits_taken+A.blocked-hits),unsigned(d.ai.decisions()),low,high,d.ai.error()?d.ai.error():"none");
            REQUIRE(!d.ai.error() && clips.from(3000,3999)>=6 && !clips.from(10000,19999) && A.hits_taken+A.blocked>hits && high-low<8);
            const float before=d.controller.hp();
            const uint32_t blows=strike(*b,d,3,d.actor.feet().y);
            std::printf("SIF struck %u times: %.0f of %.0f\n",unsigned(blows),d.controller.hp(),before);
            REQUIRE(blows>=3 && d.controller.hp()<before);
            // A tenth of its health left: it limps (event 11205396, effect 5401), and only its limping attacks are left.
            REQUIRE(!d.hasEffect(kLimp) && !d.hurt(d.controller.hp()-.095f*d.controller.maxHp(),-1));
            frames(r,.2f);REQUIRE(d.hasEffect(kLimp) && b->script().flag(11205396));
            for(int i=0;i<30*12 && d.actor.clipState().anim_id<10000;++i){whole(r);frame(r);}
            for(int i=0;i<15 && d.actor.clipState().anim_id<13000;++i){Clips last;fight(last,2);}  // what it had begun before is done
            Clips lame;const uint32_t weak=A.hits_taken+A.blocked;fight(lame,120);lame.print("SIF lame");
            std::printf("SIF lame hits=%u hp=%.0f error=%s\n",unsigned(A.hits_taken+A.blocked-weak),d.controller.hp(),d.ai.error()?d.ai.error():"none");
            REQUIRE(!d.ai.error() && d.hasEffect(kLimp) && lame.from(13000,13004)>=2 && !lame.from(3000,3999) && A.hits_taken+A.blocked>weak);
            // The player loses: it is whole again, on its feet, and asleep behind its wall.
            place(r,region(*b,1202998));die(*b);frames(r,.5f);
            REQUIRE(d.placed() && !d.ai_on && d.bar<0 && !d.hasEffect(kLimp) && d.controller.hp()==d.controller.maxHp() && !r.map_.script_music);
            REQUIRE(d.actor.clipState().anim_id==0 && !b->script().flag(11205396) && p.flag(kMet) && gateShown(*b,kSmoke) && !b->script().object(kGrave)->present);
            throughWall(*b,kWall,1202998,1202997);frames(r,.5f);
            REQUIRE(d.ai_on && d.bar==0 && r.map_.script_music==kMusic);
            // A rest away from it ends the fight too.
            place(r,region(*b,1202998));rest(*b);frames(r,.5f);
            REQUIRE(!d.ai_on && d.bar<0 && gateShown(*b,kSmoke));
            met=p.snapshot();
        }
        {
            // The same after a reload; then to the end.
            auto b=boot(root,kGarden,nullptr,[&](ProgressionState& q){REQUIRE(q.restore(met));});
            auto& r=*b->r;auto& d=boss(*b,kSif);auto& p=b->persistent.progression;
            r.player.heal(1e6f);frames(r,1);
            REQUIRE(d.placed() && !d.ai_on && d.bar<0 && gateShown(*b,kSmoke) && !b->script().object(kGrave)->present);
            throughWall(*b,kWall,1202998,1202997);frames(r,.5f);
            REQUIRE(d.fighting() && d.bar==0);
            const uint32_t souls=p.souls(),lordly=held(*b,2540),bones=held(*b,9000);
            d.hurt(1e6f,-1);frames(r,1);
            REQUIRE(!p.flag(kDead) && d.actor.clipState().anim_id==2200);
            frames(r,14);
            std::printf("SIF dead=%d souls=%u wall=%d\n",int(d.dead),unsigned(p.souls()-souls),int(blocks(*b,b->script().object(kWall)->part)));
            REQUIRE(d.dead && p.flag(kDead) && p.souls()==souls+40000 && d.bar<0 && !r.map_.script_music);
            REQUIRE(!blocks(*b,b->script().object(kWall)->part) && !gateShown(*b,kSmoke) && !shown(*b,d.actor.handle()));
            REQUIRE(held(*b,2540)==lordly+1 && held(*b,9000)>bones);
            rest(*b);frames(r,1);REQUIRE(d.dead && !d.placed());
            met=p.snapshot();
        }
        {
            auto b=boot(root,kGarden,nullptr,[&](ProgressionState& q){REQUIRE(q.restore(met));});
            frames(*b->r,1);
            REQUIRE(boss(*b,kSif).gone && !boss(*b,kSif).actor.active() && !blocks(*b,b->script().object(kWall)->part) && !gateShown(*b,kSmoke));
        }
        {
            // Rescued in the past (11210021), it meets the player where it lies, without the first scene's place.
            auto b=boot(root,kGarden,nullptr,[&](ProgressionState& p){knight(p);REQUIRE(p.setFlag(11210021));});
            auto& r=*b->r;auto& d=boss(*b,kSif);
            r.player.heal(1e6f);frames(r,1);REQUIRE(!d.placed());
            place(r,region(*b,1202999));frame(r);frame(r);frame(r);
            const Vec3 at=d.actor.feet();
            std::printf("SIF knows the player: placed=%d at=(%.1f %.1f %.1f)\n",int(d.placed()),at.x,at.y,at.z);
            REQUIRE(d.placed() && d.ai_on && flat(at-d.home)<2);
        }
        std::puts("SIF PASS");
    }
    // The butterfly's bridge runs between its points, five on each side. Another place on it every few seconds.
    static void walkBridge(Boot& b,int frame) {
        if(frame%180)return;
        const auto deck=[&](int k){const Vec3 at=(region(b,1202180+k)+region(b,1202185+k))*.5f;return Vec3(at.x,9.f,at.z);};
        const int k=(frame/180*3)%5;
        place(*b.r,deck(k),deck(4-k)-deck(k)+Vec3(.1f,0,0));
    }
    // The Moonlight Butterfly: it flies beside the bridge from point to point, lands on it for a while and rises again.
    static void butterfly(const char* root) {
        constexpr int32_t kFly=1200801,kWall=1201890,kFar=1201892,kMusic=1203801;constexpr uint32_t kDead=11200900,kLanded=5401,kMends=5444;
        const auto knight=[](ProgressionState& p){seasoned(p);};
        const auto wakes=[&](Boot& b) {
            auto& r=*b.r;auto& d=boss(b,kFly);
            REQUIRE(d.thinks && d.placed() && !d.ai_on && d.bar<0 && d.actor.clipState().anim_id==7000 && gateShown(b,1201891) && !r.map_.script_music);
            throughWall(b,kWall,1202898,1202894);
            for(int i=0;i<30 && !d.ai_on;++i)frame(r);
            REQUIRE(d.ai_on && d.bar>=0 && d.title[0] && r.map_.script_music==kMusic && b.script().flag(11205383) && d.actor.clipState().anim_id==7001);
        };
        // Until it stands on the bridge.
        const auto landed=[&](Boot& b,float most) {
            auto& d=boss(b,kFly);
            for(int i=0;i<int(most*30) && !(d.hasEffect(kLanded) && d.actor.clipState().anim_id>=10000);++i){whole(*b.r);walkBridge(b,i);frame(*b.r);}
            return d.hasEffect(kLanded);
        };
        ProgressionState::Snapshot before;
        {
            auto b=boot(root,kGarden,nullptr,knight);
            auto& r=*b->r;auto& A=r.map_.actors;auto& d=boss(*b,kFly);auto& p=b->persistent.progression;
            r.player.heal(1e6f);frames(r,1);before=p.snapshot();
            const Vec3 far=d.actor.feet();
            wakes(*b);
            std::printf("BUTTERFLY title=%s waits at (%.1f %.1f %.1f)\n",d.title,far.x,far.y,far.z);
            // It comes with the clip's own motion, through whatever stands in between, and its script starts after it.
            for(int i=0;i<30*20 && d.actor.clipState().anim_id==7001;++i){whole(r);frame(r);}
            const Vec3 came=d.actor.feet();
            std::printf("BUTTERFLY came to (%.1f %.1f %.1f), clip %u\n",came.x,came.y,came.z,unsigned(d.actor.clipState().anim_id));
            Clips clips;const uint32_t hits=A.hits_taken+A.blocked;float low=1e9f,high=-1e9f,off=0;int seconds=0,landings=0;bool on=false;
            const auto apart=[&]{float best=1e9f;for(int k=0;k<10;++k)best=std::min(best,length(d.actor.feet()-region(*b,1202180+k)));return best;};
            REQUIRE(flat(came-far)>40 && d.actor.clipState().anim_id==0 && !d.actor.falling());
            for(int i=0;i<30*200;++i) {
                whole(r);walkBridge(*b,i);
                const bool moved=sourceBossEvent(d,231,10);
                frame(r);clips.see(d);
                const bool now=d.hasEffect(kLanded);
                if(now && !on){++landings;std::printf("BUTTERFLY lands at %.1f s y=%.2f\n",i/30.f,d.actor.feet().y);}
                if(!now && on)std::printf("BUTTERFLY rises at %.1f s y=%.2f\n",i/30.f,d.actor.feet().y);
                on=now;seconds+=now;
                if(moved && !now)off=std::max(off,apart());
                if(!now){low=std::min(low,d.actor.feet().y);high=std::max(high,d.actor.feet().y);}
                if(now)REQUIRE(d.actor.feet().y>8 && d.actor.feet().y<13.2f);
            }
            clips.print("BUTTERFLY");
            std::printf("BUTTERFLY hits=%u landings=%d on the bridge=%.0f s air y=%.1f..%.1f off its points=%.2f decisions=%u error=%s\n",unsigned(A.hits_taken+A.blocked-hits),
                        landings,seconds/30.f,low,high,off,unsigned(d.ai.decisions()),d.ai.error()?d.ai.error():"none");
            REQUIRE(!d.ai.error() && landings>=2 && A.hits_taken+A.blocked>hits && high<13.5f && low>8 && off<.3f);
            for(uint32_t id:{3010u,3011u,3020u,10000u,13000u,13001u})REQUIRE(clips.has(id));
            // On the bridge the player's sword reaches it, and it mends while it rests there: a thousandth every fifth of a second.
            REQUIRE(landed(*b,120));
            const float first=d.controller.hp();const uint32_t blows=strike(*b,d,2,8.1f);
            std::printf("BUTTERFLY struck %u times: %.0f of %.0f landed=%d\n",unsigned(blows),d.controller.hp(),first,int(d.hasEffect(kLanded)));
            REQUIRE(blows>=2 && d.controller.hp()<first);
            REQUIRE(!d.hurt(d.controller.hp()-.4f*d.controller.maxHp(),-1));
            for(int i=0;i<30*120 && !(d.hasEffect(kMends) && d.hasEffect(kLanded));++i){whole(r);walkBridge(*b,i);frame(r);}
            walkBridge(*b,0);const float hurt=d.controller.hp();stand(r,2);const float mended=d.controller.hp()-hurt;
            std::printf("BUTTERFLY mends %.2f in 2 s of %.0f\n",mended,d.controller.maxHp());
            REQUIRE(mended>.008f*d.controller.maxHp() && mended<.012f*d.controller.maxHp());
            for(int i=0;i<30*60 && d.hasEffect(kLanded);++i){whole(r);walkBridge(*b,i);frame(r);}
            walkBridge(*b,0);stand(r,2);const float up=d.controller.hp();stand(r,2);REQUIRE(d.fighting() && !d.hasEffect(kMends) && d.controller.hp()==up);
            // Below half its health it crosses the bridge with its bolts and shines its beam.
            REQUIRE(!d.hurt(d.controller.hp()-.3f*d.controller.maxHp(),-1)); // it has mended itself meanwhile
            Clips weak;for(int i=0;i<30*150;++i){whole(r);walkBridge(*b,i);frame(r);weak.see(d);}
            weak.print("BUTTERFLY weak");
            REQUIRE(weak.has(3012) || weak.has(3013));
            // The player loses: it waits far away and whole; so does a rest, and a new start of the game.
            REQUIRE(landed(*b,120));place(r,region(*b,1202898)+Vec3(0,1,0));die(*b);frames(r,.5f);
            REQUIRE(length(d.actor.feet()-far)<.1f && !d.ai_on && d.bar<0 && !d.hasEffect(kLanded) && d.actor.clipState().anim_id==7000);
            REQUIRE(d.controller.hp()==d.controller.maxHp() && gateShown(*b,1201891) && gateShown(*b,1201893) && !b->script().flag(11205383) && !r.map_.script_music);
            wakes(*b);frames(r,2);
            place(r,region(*b,1202898)+Vec3(0,1,0));rest(*b);frames(r,.5f);
            REQUIRE(!d.ai_on && d.bar<0 && d.actor.clipState().anim_id==7000 && length(d.actor.feet()-far)<.1f);
            before=p.snapshot();
        }
        // It dies in the air and falls out of sight, or on the bridge in the clip of that set. Both pay the same.
        for(bool down:{false,true}) {
            auto b=boot(root,kGarden,nullptr,[&](ProgressionState& q){REQUIRE(q.restore(before));});
            auto& r=*b->r;auto& d=boss(*b,kFly);auto& p=b->persistent.progression;
            r.player.heal(1e6f);frames(r,1);wakes(*b);
            const uint32_t souls=p.souls(),soul=held(*b,2530),bones=held(*b,9000);
            if(down)REQUIRE(landed(*b,120));
            else for(int i=0;i<30*16;++i){whole(r);frame(r);}
            const float top=d.actor.feet().y;
            d.hurt(1e6f,-1);frames(r,1);
            REQUIRE(!p.flag(kDead) && d.actor.clipState().anim_id==(down?12200u:2200u));
            frames(r,2.5f);const float fell=top-d.actor.feet().y;REQUIRE(shown(*b,d.actor.handle()));
            frames(r,12);
            std::printf("BUTTERFLY dead=%d souls=%u from y=%.1f fell %.1f\n",int(d.dead),unsigned(p.souls()-souls),top,fell);
            REQUIRE(d.dead && p.flag(kDead) && p.souls()==souls+10000 && d.bar<0 && !r.map_.script_music && !shown(*b,d.actor.handle()));
            REQUIRE(fell>5); // both of its deaths take it down with their own motion, beside the bridge and from it
            for(int32_t wall:{kWall,kFar})REQUIRE(!blocks(*b,b->script().object(wall)->part));
            REQUIRE(!gateShown(*b,1201891) && !gateShown(*b,1201893) && held(*b,2530)==soul+1 && held(*b,9000)>bones);
            rest(*b);frames(r,1);REQUIRE(d.dead && !d.placed());
            if(!down)continue;
            const auto after=p.snapshot();b.reset();
            b=boot(root,kGarden,nullptr,[&](ProgressionState& q){REQUIRE(q.restore(after));});
            frames(*b->r,1);
            REQUIRE(boss(*b,kFly).gone && !blocks(*b,b->script().object(kWall)->part) && !gateShown(*b,1201891));
        }
        std::puts("BUTTERFLY PASS");
    }
    // The hydra of the basin: it dies with its body or with the last of its seven heads.
    static void basin(const char* root) {
        constexpr int32_t kHydra=1200010,kNeck=1200011,kGolem=1200200;constexpr uint32_t kDead=11200801;constexpr unsigned kGroups[]={1,2,3,4,5,6,8};
        const auto knight=[](ProgressionState& p){seasoned(p);};
        // One head: the neck falls into the water and lives no longer than its clip (TAE action flag 12).
        const auto cut=[&](Boot& b,int k) {
            auto& r=*b.r;auto& d=boss(b,kHydra);Actor& neck=actor(b,kNeck+k);
            // Seen from the shore.
            if(length(r.player.position()-d.actor.feet())>50)REQUIRE(ahead(r,d.actor.feet(),d.home_yaw,40,18));
            for(int i=0;i<30*40 && d.forced;++i){whole(r);frame(r);}
            const int volume=volumeOf(d,kGroups[k]);const float head=partHealth(d,176,264);
            REQUIRE(volume>=0 && d.part(3530+k) && d.part(3530+k)->damage.health()==head);
            d.hurt(head,volume);whole(r);frame(r);frame(r);REQUIRE(neck.visit_enabled);
            // The neck comes from the card; its clip waits for it.
            for(int i=0;i<30*8 && neck.dormant;++i){whole(r);frame(r);}
            frame(r);
            REQUIRE(neck.visit_enabled && !neck.dead && clipOf(b,neck)==8100 && b.script().flag(11205300+uint32_t(k)));
            REQUIRE(!(r.map_.actors.world.displayMask(d.actor.handle())>>k&1) && (d.actor.mutedAttacks()>>(k+1)&1));
            for(int i=0;i<30*3;++i){whole(r);frame(r);}
            REQUIRE(neck.dead && !shown(b,neck.ch));
        };
        ProgressionState::Snapshot before,after;
        {
            auto b=boot(root,kGarden,nullptr,knight);
            auto& r=*b->r;auto& A=r.map_.actors;auto& d=boss(*b,kHydra);auto& p=b->persistent.progression;
            r.player.heal(1e6f);frames(r,.5f);
            REQUIRE(d.thinks && d.wild && !d.prop && d.part_count==7 && d.row->flag==kDead && !actor(*b,kGolem).visit_enabled);
            for(int k=0;k<7;++k)REQUIRE(!actor(*b,kNeck+k).visit_enabled);
            // Its own AI, at a player on the shore: bites and water. Some of its odds are over nothing (GetRandam_Int(1,0)).
            Clips clips;const uint32_t hits=A.hits_taken+A.blocked;const float level=d.actor.feet().y;float off=0;
            for(float away:{40.f,62.f,95.f}) {
                REQUIRE(ahead(r,d.actor.feet(),d.home_yaw,away,18));const Vec3 at=r.player.position();
                for(int i=0;i<30*60;++i) {
                    whole(r);frame(r);clips.see(d);off=std::max(off,std::fabs(d.actor.feet().y-level));
                    if(i%150==149)tryPlace(r,at,d.actor.feet()-at);
                }
                std::printf("BASIN from %.0f m at (%.1f %.1f %.1f): hits=%u decisions=%u error=%s\n",away,at.x,at.y,at.z,unsigned(A.hits_taken+A.blocked-hits),
                            unsigned(d.ai.decisions()),d.ai.error()?d.ai.error():"none");
            }
            clips.print("BASIN");
            REQUIRE(!d.ai.error() && clips.from(3000,3999)>=4 && A.hits_taken+A.blocked>hits && off<.5f);
            // Two heads fall; then the player loses, and it is whole again.
            const float whole_hp=d.controller.maxHp();
            cut(*b,0);cut(*b,3);
            std::printf("BASIN two heads: hp %.0f of %.0f\n",d.controller.hp(),whole_hp);
            REQUIRE(d.controller.hp()<=whole_hp-2*partHealth(d,176,264) && !d.dead);
            die(*b);frames(r,.5f);
            REQUIRE(d.controller.hp()==whole_hp && d.part_count==7 && !d.actor.mutedAttacks() && A.world.displayMask(d.actor.handle())==d.npc->mask);
            for(int k=0;k<7;++k)REQUIRE(!actor(*b,kNeck+k).visit_enabled && !d.part(3530+k)->broken());
            before=p.snapshot();
        }
        for(bool heads:{true,false}) {
            // After a reload: all its heads, or its body alone. Both pay the same.
            auto b=boot(root,kGarden,nullptr,[&](ProgressionState& q){REQUIRE(q.restore(before));});
            auto& r=*b->r;auto& d=boss(*b,kHydra);auto& p=b->persistent.progression;
            r.player.heal(1e6f);frames(r,.5f);REQUIRE(shore(r,d.actor.feet(),62,18));
            const uint32_t souls=p.souls(),scale=held(*b,35300100),ring=held(*b,35300101);
            if(heads)for(int k=0;k<7;++k) {
                REQUIRE(!d.dead && d.controller.hp()>0);
                cut(*b,k);
            }
            else d.hurt(1e6f,-1);
            for(int i=0;i<30*15 && !p.flag(kDead);++i){whole(r);frame(r);}
            frames(r,.5f);
            std::printf("BASIN dead by its %s: souls=%u flag=%d hp=%.0f\n",heads?"heads":"body",unsigned(p.souls()-souls),int(p.flag(kDead)),d.controller.hp());
            REQUIRE(d.dead && p.flag(kDead) && p.souls()==souls+5000 && held(*b,35300100)==scale+1 && held(*b,35300101)==ring+1);
            // The golden golem stands at the waterfall from the next rest on.
            REQUIRE(!actor(*b,kGolem).visit_enabled);
            rest(*b);frames(r,.5f);
            REQUIRE(d.dead && p.souls()==souls+5000 && actor(*b,kGolem).visit_enabled);
            after=p.snapshot();
        }
        {
            auto b=boot(root,kGarden,nullptr,[&](ProgressionState& q){REQUIRE(q.restore(after));});
            frames(*b->r,.5f);
            REQUIRE(boss(*b,kHydra).gone && !boss(*b,kHydra).actor.active() && actor(*b,kGolem).visit_enabled);
        }
        std::puts("BASIN PASS");
    }
    // The witch who helps against the butterfly: her sign below the bridge, her way up and through its wall, her magic.
    static void beatrice(const char* root) {
        constexpr int32_t kFly=1200801,kHer=6521;constexpr uint32_t kCalled=11205031,kSent=11205033;
        auto b=boot(root,kGarden,nullptr,[](ProgressionState& p){seasoned(p);REQUIRE(p.add(inventoryKey(ItemKind::Goods,500),3));becomeHuman(p);});
        auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;const auto& script=b->script();auto& d=boss(*b,kFly);
        Actor& her=actor(*b,kHer);const int id=int(&her-A.actors);
        r.player.heal(1e6f);frames(r,1);REQUIRE(her.helper && !her.visit_enabled && !script.sign(0).placed);
        const Vec3 at=region(*b,1202010);
        REQUIRE(shore(r,at,6,1));frames(r,.5f);
        const ScriptedMap::Sign* sign=nullptr;
        for(int i=0;i<ScriptedMap::kMaxSigns;++i)if(script.sign(i).entity==kHer)sign=&script.sign(i);
        REQUIRE(sign && sign->placed);
        const auto call=[&] {
            if(!p.human())becomeHuman(p);
            REQUIRE(shore(r,sign->at,.9f,1));REQUIRE(press(*b));REQUIRE(script.flag(kCalled));
            int waited=0;while(!her.aliveForGameplay() && waited++<300)frame(r);
            REQUIRE(waited<150 && shown(*b,her.ch) && helpersPresent(&A)==1);
        };
        call();
        const int ai_index=enemyAiForActor(&A,id);REQUIRE(ai_index>=0);auto& ai=A.enemy_ai[ai_index];
        const Vec3 below=feet(*b,kHer);std::printf("BEATRICE came to (%.1f %.1f %.1f) hp=%.0f\n",below.x,below.y,below.z,her.health);
        // The player goes up and in; she follows the whole way by herself.
        const float alone=d.controller.maxHp();
        throughWall(*b,1201890,1202898,1202894);
        for(int i=0;i<30 && !d.ai_on;++i)frame(r);REQUIRE(d.ai_on);
        REQUIRE(std::fabs(d.controller.maxHp()-alone*1.5f)<1);
        // Her own way up the tower. Close to the top the test helps no longer: the wall is behind her by herself.
        const auto trace=[&](int f){const Vec3 q=feet(*b,kHer);std::printf("BEATRICE %d s (%.1f %.1f %.1f) request=%d clip=%u foe=%d hp=%.0f\n",f/30,q.x,q.y,q.z,int(ai.event_request[0]),unsigned(clipOf(*b,her)),int(ai.quarrel.foe),her.health);};
        const auto inside=[&]{const Vec3 q=feet(*b,kHer);return q.y>7 && flat(q-region(*b,1202894))<flat(region(*b,1202898)-region(*b,1202894))-1;};
        int climbed=-1;
        for(int f=0;f<30*90 && !inside();++f){whole(r);walkBridge(*b,f);frame(r);if(climbed<0 && feet(*b,kHer).y>7)climbed=f;if(f%300==0)trace(f);}
        std::printf("BEATRICE climbed after %.1f s\n",climbed/30.f);
        REQUIRE(climbed>=0 && climbed<30*30 && inside() && ai.event_request[0]==-1);
        // She fights the butterfly with her magic, on the bridge and in the air; it goes on fighting the player (effect 5500) while it sees them.
        const float before=d.controller.hp();int aimed=0,watched=0;Clips spells;const uint32_t mine=A.hits;
        for(int f=0;f<(d.controller.hp()<before?30*120:30*480) && her.aliveForGameplay() && d.controller.hp()>before*.5f;++f) {   // her homing masses often miss it in the air
            whole(r);walkBridge(*b,f);frame(r);++watched;aimed+=d.quarrel.foe!=kPlayerHome;
            const uint32_t clip=clipOf(*b,her);if(!spells.has(clip) && spells.count<48)spells.ids[spells.count++]=clip;
            if(f%600==0)trace(f);
        }
        spells.print("BEATRICE");
        std::printf("BEATRICE butterfly %.0f -> %.0f, the player's blows %u, aimed at her %d of %d frames, she has %.0f\n",before,d.controller.hp(),unsigned(A.hits-mine),aimed,watched,her.health);
        REQUIRE(A.hits==mine && d.controller.hp()<before && aimed<watched/10 && feet(*b,kHer).y>7);
        // The player loses: she is gone, the butterfly is whole and alone. Called again she can fall, and is gone until then.
        die(*b);frames(r,.5f);
        REQUIRE(!her.visit_enabled && !script.flag(kCalled) && !script.flag(kSent) && std::fabs(d.controller.maxHp()-alone)<1);
        REQUIRE(shore(r,at,6,1));frames(r,.5f);call();
        her.health=0;her.dead=true;frames(r,6);
        REQUIRE(script.flag(kSent) && !her.visit_enabled && !sign->placed);
        die(*b);REQUIRE(shore(r,at,6,1));frames(r,17);call(); // no sign answers within 16 s of the last
        // The butterfly falls: she goes home, and never comes to this world again.
        const uint32_t souls=p.souls();
        d.hurt(1e6f,-1);for(int f=0;f<30*25 && her.visit_enabled;++f){whole(r);frame(r);}
        std::printf("BEATRICE goes home=%d souls=%u\n",int(!her.visit_enabled),unsigned(p.souls()-souls));
        REQUIRE(p.flag(11200900) && p.souls()==souls+10000 && !her.visit_enabled && script.flag(kSent));
        rest(*b);frames(r,.5f);REQUIRE(!sign->placed);
        std::puts("BEATRICE PASS");
    }
    static float yawOf(Boot& b,const Actor& a) {
        CharTransform t;REQUIRE(b.r->map_.actors.world.getTransform(a.ch,&t));return 2*std::atan2(t.rotation[1],t.rotation[3]);
    }
    // What scripts of ordinary enemies ask of the world: a hurt friend, a floor under water, a flag for the event script.
    static void questions(const char* root) {
        // Keeps the enemy fighting the player for `seconds` and names the clips it plays.
        const auto fight=[](Boot& b,int32_t entity,float away,float seconds,Clips* clips) {
            auto& r=*b.r;Actor& a=actor(b,entity);const int ai=enemyAiForActor(&r.map_.actors,int(&a-r.map_.actors.actors));REQUIRE(ai>=0);
            for(int i=0;i<int(seconds*30);++i) {
                whole(r);
                if(i%150==0)ahead(r,feet(b,entity),yawOf(b,a),away,1);
                frame(r);a.health=a.max_health;
                const uint32_t clip=clipOf(b,a);if(!clips->has(clip) && clips->count<48)clips->ids[clips->count++]=clip;
            }
            const char* error=r.map_.actors.enemy_ai[ai].source_ai.error();const Vec3 at=feet(b,entity),me=r.player.position();
            std::printf("QUESTIONS %ld at (%.1f %.1f %.1f) player (%.1f %.1f %.1f) stance=%lu decisions=%u error=%s\n",long(entity),at.x,at.y,at.z,me.x,me.y,me.z,
                        (unsigned long)a.stance,unsigned(r.map_.actors.enemy_ai[ai].source_ai.decisions()),error?error:"none");
            return error==nullptr;
        };
        {
            // The channeler of the Depths looks for a friend to heal at every decision.
            auto b=boot(root,kDepths,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            Clips clips;b->r->player.heal(1e6f);frames(*b->r,1);
            const bool fine=fight(*b,1000300,6,40,&clips);clips.print("CHANNELER");
            REQUIRE(fine && clips.from(3000,3999)>=2);
        }
        {
            // A frog-ray fights in one way on dry floor and in another in the water, and changes with the floor.
            auto b=boot(root,kGarden,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;constexpr int32_t kFrog=1200250;Actor& a=actor(*b,kFrog);
            r.player.heal(1e6f);frames(r,1);
            Clips dry,wet;REQUIRE(fight(*b,kFrog,3,40,&dry));dry.print("FROG dry");
            REQUIRE(a.stance==0 && dry.from(3000,3999)>=1 && !dry.from(10000,19999));
            // The largest piece of water of the map that has room for both.
            const CollisionData& coll=r.map_.coll;Vec3 pond;float most=0;
            for(uint32_t t=0;t<coll.triangle_count;++t)if(ailment_source::floor(coll.triangles[t].material) || coll.triangles[t].material%100==20) {
                Vec3 v[3];for(int k=0;k<3;++k){const uint32_t i=coll.triangles[t].v[k];v[k]=Vec3(coll.vertices[3*i],coll.vertices[3*i+1],coll.vertices[3*i+2]);}
                const float area=length(cross(v[1]-v[0],v[2]-v[0]));const Vec3 c=(v[0]+v[1]+v[2])*(1.f/3);
                if(area>most && tryPlace(r,c+Vec3(0,.2f,0),Vec3(0,0,1)) && std::fabs(r.player.position().y-c.y)<.3f){most=area;pond=c;}
            }
            REQUIRE(most>0);std::printf("FROG pond (%.1f %.1f %.1f)\n",pond.x,pond.y,pond.z);
            r.map_.actors.world.setPosition(a.ch,pond);r.map_.actors.combat.setPosition(a.combat,pond);
            frames(r,1);REQUIRE(a.stance==5105 && a.variant_offset==10000);
            REQUIRE(fight(*b,kFrog,2,40,&wet));wet.print("FROG wet");
            REQUIRE(wet.from(10000,19999)>=2);
        }
        {
            // The giant of the fortress tells the event script that it throws where the lever points.
            constexpr int32_t kGiant=1500100;constexpr uint32_t kThrows=11505105;
            auto b=boot(root,"m15_00_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;Actor& a=actor(*b,kGiant);const int ai=enemyAiForActor(&A,int(&a-A.actors));REQUIRE(ai>=0);
            r.player.heal(1e6f);frames(r,1);REQUIRE(shore(r,feet(*b,kGiant),8,3) && !b->script().flag(kThrows));
            bool told=false;
            for(int i=0;i<30*60 && !told;++i){whole(r);A.enemy_ai[ai].event_request[0]=1;frame(r);told=b->script().flag(kThrows);}
            const char* error=A.enemy_ai[ai].source_ai.error();
            std::printf("GIANT told=%d clip=%u error=%s\n",int(told),unsigned(clipOf(*b,a)),error?error:"none");
            REQUIRE(told && !error);
        }
        std::puts("QUESTIONS PASS");
    }
    // Two seconds at full stick over `straight` level metres: on floor of `material` (HitMtrlParam), on plain floor near it,
    // or from the one onto the other. Returns the metres of the last second, -1: no such place.
    static float walk(Boot& b,unsigned material,bool from_plain,bool to_plain,float straight) {
        auto& r=*b.r;auto& m=r.map_;const CollisionData& coll=m.coll;
        CollisionFilter solid;solid.accept=PlayerCollisionLayers::accept;solid.user=&m.player_collision_layers;
        std::vector<Vec3> marks;
        for(uint32_t t=0;t<coll.triangle_count;++t)if(coll.triangles[t].material%100==material) {
            Vec3 c;for(uint32_t v:coll.triangles[t].v)c=c+Vec3(coll.vertices[3*v],coll.vertices[3*v+1],coll.vertices[3*v+2])*(1.f/3);
            marks.push_back(c);
        }
        for(size_t n=0;n<marks.size();++n)for(int k=0;k<16;++k) {
            const float a=float(k)*float(M_PI)/8;const Vec3 way(std::sin(a),0,std::cos(a));
            Vec3 at=marks[n]+way*(from_plain?float(4*(n%4))-8:0.f),first;bool good=true;
            for(float s=0;s<=straight && good;s+=.5f) {
                CollisionHit hit;good=m.col_query.raycast(at+Vec3(0,1,0),Vec3(0,-1,0),2,solid,&hit) && hit.normal.y>.95f;
                const bool plain=!ailment_source::floor(hit.surface.material),end=s+.5f>straight;
                good=good && (s==0?plain==from_plain:end?plain==to_plain:from_plain!=to_plain || plain==to_plain) &&
                     (plain || hit.surface.material%100==material) && (s==0 || std::fabs(hit.point.y-at.y)<.15f);
                if(s==0)first=hit.point;
                at=hit.point+way*.5f;
            }
            SurfaceHit wall;
            if(!good || r.gameplayCollision().raycast(first+Vec3(0,1,0),way,straight,&wall) || !tryPlace(r,first,way))continue;
            r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
            r.player.heal(1e6f);
            Vec3 middle;for(int i=0;i<60;++i){if(i==30)middle=r.player.position();frame(r,0,0,150);}
            const Vec3 gone=r.player.position()-middle;
            REQUIRE(ds::isFinite(gone));
            const int floor=r.playerFloor();
            if(!r.player.grounded() || (floor<0 || !ailment_source::floor(unsigned(floor)))!=to_plain)continue;
            return std::sqrt(gone.x*gone.x+gone.z*gone.z);
        }
        return -1;
    }
    // Blighttown: its boss behind two walls, the bell she guards, and the places its mosquitoes come from without end.
    static void blighttown(const char* root) {
        constexpr const char* kTown="m14_00_00_00";
        constexpr int32_t kQuelaag=1400800,kSister=1400700,kWall=1401990,kFar=1401992,kMusic=1403800,kBell=1401110;constexpr uint32_t kDead=9;
        {
            auto b=boot(root,kTown,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment() && p.setFlag(11010700));});
            auto& r=*b->r;auto& A=r.map_.actors;auto& d=boss(*b,kQuelaag);auto& p=b->persistent.progression;
            r.player.heal(1e6f);frames(r,1);
            REQUIRE(d.thinks && !d.placed() && d.bar<0 && gateShown(*b,1401991) && gateShown(*b,1401993) && !r.map_.script_music);
            throughWall(*b,kWall,1402998,1402997);
            {
                const auto* arena=b->script().data().region(1402996);REQUIRE(arena);
                std::printf("QUELAAG placed=%d ai=%d bar=%d title=%s music=%ld at=(%.1f %.1f %.1f) player=(%.1f %.1f %.1f)\n",int(d.placed()),int(d.ai_on),int(d.bar),
                            d.title?d.title:"-",long(r.map_.script_music),d.actor.feet().x,d.actor.feet().y,d.actor.feet().z,r.player.position().x,r.player.position().y,r.player.position().z);
            }
            for(int i=0;i<30*4 && d.bar<0;++i)frame(r);
            if(d.bar<0){place(r,region(*b,1402996));frames(r,1);}
            REQUIRE(d.placed() && d.ai_on && d.bar==0 && d.part_count==2 && r.map_.script_music==kMusic);
            uint32_t clips[40]{};int clip_count=0;const uint32_t hits=A.hits_taken+A.blocked;uint32_t lava=0;
            Vec3 low=d.actor.feet(),high=low;const Vec3 centre=d.home;
            // Her floor goes on behind the wall of the arena: a place counts only where she sees it.
            CollisionFilter walls;walls.accept=PlayerCollisionLayers::accept;walls.user=&r.map_.player_collision_layers;
            const auto seen_by_her=[&]() {
                return !r.map_.col_query.blocked(d.actor.feet()+Vec3(0,2,0),r.player.position()+Vec3(0,1.2f,0),walls);
            };
            for(int i=0;i<180*30;++i) {
                r.player.heal(r.player.maxHealth());
                for(int turn=i/240*5;i%240==0 && turn<i/240*5+16;++turn) {
                    const Vec3 way(std::sin(float(turn)*.9f),0,std::cos(float(turn)*.9f));
                    const Vec3 at=d.actor.feet()+way*(turn%3==0?4.f:turn%3==1?8.f:13.f),off=at-centre;
                    if(off.x*off.x+off.z*off.z<14*14 && tryPlace(r,at,way*-1.f) && std::fabs(r.player.position().y-centre.y)<1.5f && seen_by_her())break;
                }
                frame(r);
                const uint32_t clip=d.actor.clipState().anim_id;const Vec3 at=d.actor.feet();bool seen=false;
                low=Vec3(std::min(low.x,at.x),std::min(low.y,at.y),std::min(low.z,at.z));
                high=Vec3(std::max(high.x,at.x),std::max(high.y,at.y),std::max(high.z,at.z));
                for(int k=0;k<clip_count;++k)seen|=clips[k]==clip;
                if(!seen && clip_count<40)clips[clip_count++]=clip;
                lava+=A.projectiles.activeCount()>0;
            }
            std::printf("QUELAAG clips");for(int k=0;k<clip_count;++k)std::printf(" %u",unsigned(clips[k]));
            std::printf(" hits=%u frames with bullets=%u decisions=%u range=(%.1f %.1f %.1f)..(%.1f %.1f %.1f) error=%s\n",unsigned(A.hits_taken+A.blocked-hits),unsigned(lava),
                        unsigned(d.ai.decisions()),low.x,low.y,low.z,high.x,high.y,high.z,d.ai.error()?d.ai.error():"none");
            REQUIRE(!d.ai.error() && clip_count>=8 && A.hits_taken+A.blocked>hits && lava>0 && high.y-low.y<5);
            // The lava she spat burns whoever comes into it, and nobody beside it, while she herself does nothing. Each pool
            // burns a man once (dmgHitRecordLifeTime 0): one that has touched nobody yet.
            const ProjectilePool::Shot* pool=nullptr;
            for(int i=0;i<240*30 && !pool;++i) {
                for(int turn=i/240*5;i%240==0 && turn<i/240*5+16;++turn) {   // far enough for her to spit
                    const Vec3 way(std::sin(float(turn)*.9f),0,std::cos(float(turn)*.9f)),at=d.actor.feet()+way*(turn%2?8.f:13.f),off=at-centre;
                    if(off.x*off.x+off.z*off.z<14*14 && tryPlace(r,at,way*-1.f) && std::fabs(r.player.position().y-centre.y)<1.5f && seen_by_her())break;
                }
                r.player.heal(r.player.maxHealth());frame(r);
                for(unsigned k=0;k<ProjectilePool::kCapacity;++k)if(const auto& shot=A.projectiles.shots()[k];shot.pool() && shot.time<2 && shot.since_hit<0)pool=&shot;
            }
            std::printf("QUELAAG pool=%d bullet=%u\n",int(pool!=nullptr),unsigned(pool?pool->bullet(pool->phase()):0));
            REQUIRE(pool && pool->bullet(pool->phase())==52803);
            const auto stand=[&](float away) {
                for(int k=0;k<16;++k) {
                    const float a=float(k)*float(M_PI)/8;
                    if(!tryPlace(r,pool->ground+Vec3(std::sin(a),0,std::cos(a))*away,Vec3(0,0,-1)) || std::fabs(r.player.position().y-pool->ground.y)>1)continue;
                    bool other=false;                    // of another pool
                    for(unsigned j=0;j<ProjectilePool::kCapacity;++j)if(const auto& shot=A.projectiles.shots()[j];shot.active && &shot!=pool)
                        other|=length(shot.position-r.player.position())<(shot.pool()?shot.radius()+1.5f:6);   // a volley lies close together
                    if(!other || away<=0)return true;
                }
                return false;
            };
            const auto burnt=[&](float away) {
                if(!stand(away))return -1.f;
                r.player.heal(1e6f);const float whole=r.player.health();frames(r,2);return whole-r.player.health();
            };
            enableSourceBoss(d,false);REQUIRE(stand(6));frames(r,3);REQUIRE(pool->pool() && pool->since_hit<0);
            const float beside=burnt(6);const uint32_t taken=A.hits_taken;const float in=burnt(0);
            std::printf("LAVA at=(%.1f %.1f %.1f) radius=%.1f burnt=%.1f beside=%.1f\n",pool->ground.x,pool->ground.y,pool->ground.z,pool->radius(),in,beside);
            REQUIRE(in>0 && beside==0);
            // It burns with its own attack row and her strength (x 1.8), as every blow and shot of a boss; so does each pool beside it.
            const float pools=float(A.hits_taken-taken);
            std::printf("LAVA %.0f pools, due %.3f each, without her strength %.3f\n",pools,due(r,52801,kQuelaag),due(r,52801,0));
            if(map_encounter::rates(kQuelaag))REQUIRE(pools>=1 && std::fabs(in-pools*due(r,52801,kQuelaag))<.01f*pools && in>pools*due(r,52801,0)*1.5f);
            enableSourceBoss(d,true);
            // Enough blows on the spider's head stop it (part 5281, 300 x 1.8 HP, clip 3011), and the part is made whole again.
            const auto& data=*d.actor.data();int head=-1;
            for(uint32_t i=0;i<data.body_volume_count;++i)if((data.body_volumes[i].flags&255)==2)head=int(i);
            REQUIRE(head>=0 && d.part(5281));
            for(int i=0;i<30*30 && d.forced;++i)frame(r);
            const float whole=d.controller.hp();
            d.hurt(d.part(5281)->damage.health(),head);frame(r);frame(r);
            REQUIRE(d.forced && d.actor.clipState().anim_id==3011 && d.controller.hp()<whole);
            for(int i=0;i<30*20 && d.forced;++i)frame(r);
            frames(r,.5f);REQUIRE(d.part(5281)->damage.health()==partHealth(d,300,540));
            const uint32_t souls=p.souls();
            d.hurt(1e6f,-1);frames(r,10);
            std::printf("QUELAAG dead=%d souls=%u wall=%d far=%d\n",int(d.dead),unsigned(p.souls()-souls),int(blocks(*b,b->script().object(kWall)->part)),int(blocks(*b,b->script().object(kFar)->part)));
            REQUIRE(d.dead && p.flag(kDead) && p.souls()==souls+20000 && d.bar<0 && !gateShown(*b,1401991) && !gateShown(*b,1401993));
            REQUIRE(!blocks(*b,b->script().object(kWall)->part) && !blocks(*b,b->script().object(kFar)->part));
            // The bell: the lever once. The first bell has rung (11010700), so the fortress opens (11500200).
            const int bell=row(*b,kBell);bool rung=false;
            for(uint32_t i=0;i<b->script().data().acts.count;++i) {
                const auto& act=b->script().data().acts[i];
                if(rung || int(act.object)!=bell)continue;
                std::printf("BELL act=%ld dummy=%ld clip=%lu reach=%.2f\n",long(act.id),long(act.dummy),(unsigned long)act.player_clip,act.distance);
                for(float off:{.4f,.8f,1.2f})for(float look:{-1.f,1.f})for(float up:{0.f,-1.f}) if(!rung) {
                    const auto* at=b->script().data().dummy(b->script().data().objects[uint32_t(bell)],int(act.dummy));REQUIRE(at);
                    const auto& o=b->script().data().objects[uint32_t(bell)];const Vec3 f=events::flatUnit(world(o,at->forward,false));
                    if(!tryPlace(r,world(o,at->position,true)+f*off+Vec3(0,up,0),f*look))continue;
                    frame(r);
                    if(hint(*b)){rung=press(*b);std::printf("BELL off=%.1f clip=%u\n",off,unsigned(r.player.actionClipId()));}
                }
            }
            REQUIRE(rung);frames(r,20);
            std::printf("BELL flags %d %d\n",int(p.flag(11400200)),int(p.flag(11500200)));
            REQUIRE(p.flag(11400200) && p.flag(11500200));
            REQUIRE(here(*b,kSister));
        }
        {
            // Her sister hides the player's death: the walls and the boss are gone after a reload.
            auto b=boot(root,kTown,nullptr,[](ProgressionState& p){REQUIRE(p.setFlag(kDead) && p.setFlag(11400200));});
            frames(*b->r,1);
            REQUIRE(boss(*b,kQuelaag).gone && !blocks(*b,b->script().object(kWall)->part) && !blocks(*b,b->script().object(kFar)->part));
        }
        {
            // A place of the mosquitoes: they come again after a while, never more than five, until a rest; none while the player
            // stands in the place's own region.
            auto b=boot(root,kTown,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;
            const auto* roster=map_encounter::active();REQUIRE(roster && roster->spawner_count==3);
            const auto& row=roster->spawners[0];REQUIRE(row.entity==1403000 && row.key_count>=2);
            const auto living=[&]{int n=0;for(uint32_t k=0;k<row.key_count;++k)for(int i=0;i<A.actor_count;++i)n+=A.actors[i].progression_key==row.keys[k] && A.actors[i].visit_enabled && !A.actors[i].dead;return n;};
            r.player.heal(1e6f);frames(r,1);
            const int first=living();
            const Vec3 nest(row.places[0][0],row.places[0][1],row.places[0][2]);
            std::printf("SPAWNER limit=%d most=%u new=%u..%u wait=%.0f..%.0f initial=%u keys=%u places=%u living=%d nest=(%.1f %.1f %.1f)\n",int(row.limit),unsigned(row.most),
                        unsigned(row.least_new),unsigned(row.most_new),row.least_wait,row.most_wait,unsigned(row.initial),unsigned(row.key_count),unsigned(row.place_count),first,nest.x,nest.y,nest.z);
            REQUIRE(first==int(row.initial));
            uint32_t souls=p.souls();int came=0;
            for(int i=0;i<60*30;++i) {
                for(uint32_t k=0;k<row.key_count;++k)for(int n=0;n<A.actor_count;++n) {
                    Actor& a=A.actors[n];
                    if(a.progression_key!=row.keys[k] || !a.visit_enabled || a.dead)continue;
                    receiveNpcBlow(&A,n,1e6f,NpcFlinch::Heavy,p,r.gameplayCollision());++came;
                }
                r.player.heal(r.player.maxHealth());frame(r);
            }
            std::printf("SPAWNER deaths=%d left=%d souls=%u\n",came,int(b->script().spawner(0).left),unsigned(p.souls()-souls));
            REQUIRE(came==first+int(row.limit) && b->script().spawner(0).left==0 && p.souls()>souls);
            rest(*b);frames(r,1);REQUIRE(living()==first && b->script().spawner(0).left==int(row.limit));
            const auto stand=[&](int32_t entity) {
                const auto* place=b->script().data().region(entity);REQUIRE(place);
                const Vec3 at(place->position[0],place->position[1],place->position[2]);
                for(float dx:{0.f,3.f,-3.f})for(float dz:{0.f,3.f,-3.f})for(float up:{1.f,4.f,8.f}) {
                    SurfaceHit floor;
                    if(r.gameplayCollision().ground(at+Vec3(dx,up,dz),up+8,&floor) && tryPlace(r,floor.point,Vec3(0,0,-1))) {
                        r.player.heal(1e6f);frames(r,.3f);
                        if(events::inside(*place,r.player.position()))return true;
                    }
                }
                return false;
            };
            REQUIRE(b->script().spawner(0).on && stand(1402200));
            REQUIRE(!b->script().spawner(0).on);
            // Nobody sees or hears the player beside the swamp's teacher (event 11400220).
            REQUIRE(A.player_unseen==0 && stand(1402400) && A.player_unseen>0);
            frames(r,3);REQUIRE(b->script().spawner(0).on);
        }
        {
            // The dart of a sniper (100 physical) hits with the thrower's strength (x 1.8).
            auto b=boot(root,kTown,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;
            frames(r,.5f);
            int i=0;while(i<A.actor_count && std::strcmp(map_encounter::byKey(A.actors[i].progression_key)->model,"c3380"))++i;
            REQUIRE(i<A.actor_count);
            const uint32_t key=A.actors[i].progression_key;
            A.combat.setEnabled(A.actors[i].combat,true);      // it sleeps far away
            REQUIRE(A.projectiles.spawn(A.combat,A.actors[i].combat,r.player.position()+Vec3(0,1,2),Vec3(0,0,-1),npcProjectileSpec(33800)));
            const float whole=r.player.health();float lost=0;
            for(int f=0;f<30 && !lost;++f){frame(r);lost=whole-r.player.health();}
            std::printf("DART lost %.3f, due %.3f, without the thrower's strength %.3f\n",lost,due(r,33800,key),due(r,33800,0));
            REQUIRE(lost>0 && std::fabs(lost-due(r,33800,key))<.01f);
            if(map_encounter::rates(key))REQUIRE(lost>due(r,33800,0)*1.5f);
        }
        {
            // The swamp (floor material 23) slows the player down and poisons; the plain ground beside it does neither.
            auto b=boot(root,kTown,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& e=b->persistent.player_.effects();
            frames(r,.5f);noEnemies(r);
            const float dry=walk(*b,23,true,true,8);
            REQUIRE((r.playerFloor()<0 || !ailment_source::floor(unsigned(r.playerFloor()))) && !e.wading());
            frames(r,3);REQUIRE(!e.buildup(ailment_source::kPoison));
            REQUIRE(walk(*b,23,true,false,6)>0 && e.wading());      // at a run from the shore into it
            const unsigned built=e.buildup(ailment_source::kPoison);
            const float wet=walk(*b,23,false,false,8);const auto* floor=r.playerFloor()<0?nullptr:ailment_source::floor(unsigned(r.playerFloor()));
            std::printf("SWAMP walk %.2f m/s, beside it %.2f; poison %u of %u on the way in\n",wet,dry,built,unsigned(e.ailment(ailment_source::kPoison).capacity));
            REQUIRE(floor && floor->effect==4021 && e.wading() && dry>2 && wet>0 && wet<dry*.6f && built>0);
            int waited=0;for(;waited<30*20 && !e.active(ailment_source::kPoison);++waited)frame(r);
            REQUIRE(e.active(ailment_source::kPoison));
            r.player.heal(1e6f);const float whole=r.player.health();frames(r,3);
            std::printf("SWAMP poisoned after %.1f s more, %.1f HP in three seconds\n",float(waited)/30,whole-r.player.health());
            REQUIRE(r.player.health()<whole);
        }
        std::puts("BLIGHTTOWN PASS");
    }
    // Volleys. The swamp's mosquitoes by their own AI: Bullet 32200 is three bullets. A rest in between leaves none in the
    // air. Then the clips of bosses with several bullets at a moment, where the pack holds them.
    static void volleys(const char* root) {
        {
            auto b=boot(root,"m14_00_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;auto& pool=A.projectiles;
            r.player.heal(1e6f);frames(r,1);
            const auto stand=[&](const Actor& a,float away) {
                for(int k=0;k<9;++k) {                                              // where it looks
                    const float turn=a.home_yaw+float(k%2?k+1:-k)*float(M_PI)/24;const Vec3 out(std::sin(turn),0,std::cos(turn));SurfaceHit ground;
                    if(!r.gameplayCollision().ground(a.home+out*away+Vec3(0,1,0),2,&ground) || std::fabs(ground.point.y-a.home.y)>.5f)continue;
                    if(tryPlace(r,ground.point,out*-1.f))return true;
                }
                return false;
            };
            unsigned volleys=0,rests=0;
            for(int i=0;i<A.actor_count && volleys<4;++i) {
                if(std::strcmp(A.models[A.actors[i].model].name,"c3220") || A.actors[i].dead || !stand(A.actors[i],2.5f))continue;
                if(!A.actors[i].visit_enabled)reviveActor(&A,i);                   // as a generator brings one
                const int ai=enemyAiForActor(&A,i);
                for(int f=0;f<30*40 && volleys<4;++f) {
                    if(f==90 && ai>=0 && A.enemy_ai[ai].output.state==HollowAiState::Idle)break; // it has not noticed
                    r.player.heal(r.player.maxHealth());frame(r);
                    unsigned out=0;                                                // those of this frame
                    for(unsigned k=0;k<ProjectilePool::kCapacity;++k)
                        if(const auto& shot=pool.shots()[k];shot.active && shot.spec.source_bullet==32200 && shot.time<.05f)++out;
                    if(!out)continue;
                    ++volleys;REQUIRE(out==3 && !pool.rejected());
                    if(volleys%2)continue;
                    rest(*b);++rests;REQUIRE(!pool.activeCount());
                    break;
                }
            }
            std::printf("VOLLEYS c3220: %u of three bullets 32200, %u rests between\n",volleys,rests);
            REQUIRE(volleys>=2 && rests>=1);
        }
        // The Moonlight Butterfly's fans, twice nine bolts, from its flight point beside the bridge to a man on it; seven heads
        // of the Hydra; both halves of the lava; the spider's stagger.
        const struct{const char *map,*model;uint32_t clip,bullet;unsigned bullets,together;} clips[]={
            {"m12_00_00_00","c3230",3010,32302,18,14},{"m13_02_00_00","c3530",3003,35309,7,7},{"m14_00_00_00","c5280",3012,52810,10,5},
            {"m14_00_00_00","c5280",3011,52807,27,10}};
        for(const auto& c:clips) {
            auto b=boot(root,c.map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;auto& pool=A.projectiles;
            SourceBoss* d=nullptr;
            for(int i=0;i<A.boss_count;++i)if(!std::strcmp(A.bosses[i].npc->model,c.model) && A.bosses[i].actor.active())d=&A.bosses[i];
            if(!d || !map_encounter::shot(c.bullet)){std::printf("VOLLEYS %s %s %u: not in this pack\n",c.map,c.model,unsigned(c.clip));continue;}
            r.player.heal(1e6f);frames(r,.5f);
            const bool flies=!std::strcmp(c.model,"c3230");Vec3 point,way;                // it has no flight of its own here: held at the point
            const auto hold=[&]{if(flies)placeSourceBoss(*d,point,std::atan2(way.x,way.z));};
            if(flies){const Vec3 deck=(region(*b,1202182)+region(*b,1202187))*.5f;point=region(*b,1202182);way=deck-point;place(r,Vec3(deck.x,9,deck.z),way*-1.f);}
            for(int round=0;round<2;++round) {
                showSourceBoss(&A,*d,true);d->actor.setAttacksEnabled(true);               // as its AI does in the fight
                const uint32_t before=pool.spawned(),struck=A.hits_taken+A.blocked;unsigned most=0;
                const float seconds=forceSourceBoss(&A,*d,c.clip,false);REQUIRE(seconds>0);
                for(int f=0;f<int(seconds*30) && pool.spawned()-before<c.bullets;++f){hold();r.player.heal(r.player.maxHealth());frame(r);most=std::max(most,pool.activeCount());}
                std::printf("VOLLEYS %s %s %u: %u bullets, %u in the air at once, %u refused, %u met the player\n",c.map,c.model,unsigned(c.clip),unsigned(pool.spawned()-before),most,
                            unsigned(pool.rejected()),unsigned(A.hits_taken+A.blocked-struck));
                REQUIRE(pool.spawned()-before==c.bullets && most>=c.together && !pool.rejected() && pool.activeCount()>0 && (!flies || A.hits_taken+A.blocked>struck));
                rest(*b);REQUIRE(!pool.activeCount());
                frame(r);
                if(flies)place(r,Vec3(point.x+way.x,9,point.z+way.z),way*-1.f);
            }
        }
        std::puts("VOLLEYS PASS");
    }
    // The lower Burg: a zone of the Burg's map with its own roster, borders and boss.
    // What each boss of a map does as data alone, in one line: a survey, not a check. The player stands before it, the
    // script starts the fight or, after five seconds, the test does; a minute of fight, then the killing blow.
    static void bosses(const char* root,const char* map) {
        int count=0;
        runtime_host::allow_cinematic_frames=true;                // some scripts take the player elsewhere
        {auto b=boot(root,map,nullptr,[](ProgressionState&){});count=b->r->map_.actors.boss_count;}
        for(int i=0;i<count;++i) {
            auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;SourceBoss& d=A.bosses[i];
            const unsigned entity=unsigned(d.npc->entity);
            if(d.prop || d.gone || !d.actor.active()){
                std::printf("SURVEY %s %u %s prop=%d gone=%d model=%d\n",map,entity,d.npc->model,int(d.prop),int(d.gone),int(d.actor.active()));continue;
            }
            const auto stand=[&](float turn) {
                for(float off:{6.f,4.f,8.f,3.f,12.f})for(int k=0;k<8;++k) {
                    const float yaw=d.home_yaw+turn+float(k)*float(M_PI)/4;const Vec3 way(std::sin(yaw),0,std::cos(yaw));
                    if(tryPlace(r,d.actor.feet()+way*off+Vec3(0,.5f,0),way*-1.f) && std::fabs(r.player.position().y-d.actor.feet().y)<2)return true;
                }
                return false;
            };
            const bool placed=stand(0);
            const auto live=[&]{r.player.heal(r.player.maxHealth());frame(r);};
            for(int k=0;k<150 && !d.ai_on;++k)live();
            const bool script=d.fighting(),hidden=!d.present;     // hidden: the script brings it in, with its intro
            if(hidden)showSourceBoss(&A,d,true);
            if(!script)enableSourceBoss(d,true);
            uint32_t clips[48]{};int clip_count=0;const uint32_t hits=A.hits_taken+A.blocked;float far=0;int falls=0;uint32_t off=0;bool was=false;
            const Vec3 from=d.actor.feet();
            for(int k=0;k<60*30 && !d.dead;++k) {
                if(k%300==299)stand(k*.013f);
                live();
                const uint32_t clip=d.actor.clipState().anim_id;
                bool seen=false;for(int n=0;n<clip_count;++n)seen|=clips[n]==clip;
                if(!seen && clip_count<48)clips[clip_count++]=clip;
                far=std::max(far,length(d.actor.feet()-from));
                if(d.actor.falling() && !was){++falls;off=clip;}
                was=d.actor.falling();REQUIRE(d.actor.fallSeconds()<9);
            }
            int attacks=0;for(int n=0;n<clip_count;++n)attacks+=clips[n]>=3000 && clips[n]<4000;
            const uint32_t struck=A.hits_taken+A.blocked-hits,souls=b->persistent.progression.souls();
            const bool fought=!d.dead,bar=d.bar>=0;
            d.invincible=false;d.hurt(1e7f,-1);
            for(int k=0;k<12*30;++k)live();
            std::printf("SURVEY %s %u %s placed=%d start=%s hidden=%d bar=%d clips=%d attacks=%d hits=%u moved=%.0f decisions=%u error=%s fought=%d dead=%d flag=%u:%d souls=%u of %u music=%u falls=%d last=%u\n",
                        map,entity,d.npc->model,int(placed),script?"script":"test",int(hidden),int(bar),clip_count,attacks,unsigned(struck),far,unsigned(d.ai.decisions()),d.ai.error()?d.ai.error():"none",
                        int(fought),int(d.dead),unsigned(d.row->flag),int(d.row->flag && b->persistent.progression.flag(d.row->flag)),
                        unsigned(b->persistent.progression.souls()-souls),unsigned(d.row->souls),unsigned(r.map_module_.get().firstMusic(r)),falls,unsigned(off));
        }
    }
    // Every boss of a map with no floor under it: one with a weight dies of the fall and its fight ends as with any other
    // death; one the script keeps alive is back at its place. None falls for ever.
    static void voids(const char* root,const char* map) {
        int count=0;
        runtime_host::allow_cinematic_frames=true;
        {auto b=boot(root,map,nullptr,[](ProgressionState&){});count=b->r->map_.actors.boss_count;}
        for(int i=0;i<count;++i) {
            auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;SourceBoss& d=A.bosses[i];
            if(d.prop || d.gone || !d.actor.active())continue;
            const auto live=[&]{r.player.heal(r.player.maxHealth());frame(r);};
            for(float off:{6.f,4.f,8.f,3.f,12.f})for(int k=0;k<8;++k) {
                const float yaw=d.home_yaw+float(k)*float(M_PI)/4;const Vec3 way(std::sin(yaw),0,std::cos(yaw));
                if(tryPlace(r,d.actor.feet()+way*off+Vec3(0,.5f,0),way*-1.f) && std::fabs(r.player.position().y-d.actor.feet().y)<2)goto placed;
            }
            placed:
            showSourceBoss(&A,d,true);enableSourceBoss(d,true);
            for(int k=0;k<20*30 && (d.controller.state()==AsylumDemonState::Standby || k<30);++k)live();
            const char* state=asylumDemonStateName(d.controller.state());
            A.ai_backread_m=0;                                       // none is parked, however far the void is
            d.actor.setPlacement(d.home+Vec3(700,0,700),0);
            float longest=0,deepest=0;bool fell=false;
            for(int k=0;k<14*30;++k) {
                live();d.actor.setAttacksEnabled(false);
                fell|=d.actor.falling();longest=std::max(longest,d.actor.fallSeconds());deepest=std::max(deepest,d.actor.fallHeight());
            }
            const bool home=length(d.actor.feet()-d.home)<200;
            std::printf("VOID %s %u %s from=%s fell=%d longest=%.1f deepest=%.0f dead=%d hp=%.0f home=%d flag=%u:%d keeps=%d\n",map,unsigned(d.npc->entity),d.npc->model,state,
                        int(fell),longest,deepest,int(d.dead),d.controller.hp(),int(home),unsigned(d.row->flag),
                        int(d.row->flag && b->persistent.progression.flag(d.row->flag)),int(d.invincible || d.immortal));
            REQUIRE(longest<14 && (!fell || d.dead || home));
        }
    }
    static void lower(const char* root) {
        constexpr const char* kLower="m10_03_00_00";
        constexpr int32_t kCapra=1010750,kWall=1011790;constexpr uint32_t kDead=11010902;
        const Vec3 stairs(-12.f,-26.f,90.f);
        const auto alive=[](Boot& b,int32_t entity){const Actor& a=actor(b,entity);return a.visit_enabled && !a.dead;};
        {
            // The border at the top of the stairs: this map holds the player to the doorway, the upper Burg beyond it.
            // Without a bonfire of its own the map starts at those stairs (a game left here and continued).
            auto b=boot(root,kLower,nullptr,[](ProgressionState&){});
            auto& r=*b->r;auto& seams=r.map_.seams;
            where(*b,"start");            REQUIRE(r.player.grounded() && length(r.player.position()-Vec3(-14.f,-22.96f,94.f))<.2f);
            // Nobody who belongs to this map stands on a floor that would send the player to the upper Burg.
            REQUIRE(!r.otherZoneFloor(r.player.position()));
            for(int i=0;i<r.map_.actors.actor_count;++i) {
                const Actor& a=r.map_.actors.actors[i];
                if(r.otherZoneFloor(a.home))std::printf("OTHER ZONE under %d\n",a.entity_id);
                REQUIRE(!r.otherZoneFloor(a.home));
            }
            std::set<uint32_t> targets;
            unsigned changes=0;
            const auto walk=[&](const Vec3& from,const Vec3& to) {
                const float way=length(to-from);uint32_t target=0;
                for(float d=0;d<=way && !target;d+=.1f) {
                    if(!tryPlace(r,from+(to-from)*(d/way)+Vec3(0,.3f,0),to-from))continue;
                    if(const auto* seam=seams.update(r.player.position(),r.gameplayCollision(),&r.map_.player_collision_layers))target=seam->map;
                    if(target){where(*b,"over the border");++changes;targets.insert(target);}
                }
                return target;
            };
            REQUIRE(seams.count()>=3);
            REQUIRE(walk(Vec3(-17.5f,-22.9f,97.5f),Vec3(-18.5f,-22.9f,105.f))==world_maps::Burg);
            std::printf("BORDERS %u of %u crossed\n",changes,unsigned(seams.count()));
        }
        {
            // The thieves wait behind their doors until the player is in the street.
            auto b=boot(root,kLower,&stairs,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;
            frames(r,1);
            for(const auto& ambush:{std::pair<int32_t,int32_t>{1010150,1011250},{1010151,1011251},{1010152,1011252},{1010153,1011253},{1010154,1011254},{1010155,1011255}}) {
                const auto* door=b->script().object(ambush.second);REQUIRE(door && door->part>=0);
                REQUIRE(alive(*b,ambush.first) && blocks(*b,door->part) && !b->script().flag(uint32_t(11010130+ambush.first-1010150)));
            }
            place(r,region(*b,1012150)+Vec3(0,2.5f,0));
            for(int i=0;i<45;++i){r.player.heal(r.player.maxHealth());frame(r);}
            for(int k=0;k<6;++k) {
                const auto* door=b->script().object(1011250+k);
                std::printf("AMBUSH %d door open=%d flag=%d clip=%lu\n",1010150+k,int(!blocks(*b,door->part)),int(b->script().flag(uint32_t(11010130+k))),
                            (unsigned long)clipOf(*b,actor(*b,1010150+k)));
                REQUIRE(b->script().flag(uint32_t(11010130+k))==(k<3));
            }
        }
        {
            auto b=boot(root,kLower,&stairs,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;auto& d=boss(*b,kCapra);
            frames(r,1);
            REQUIRE(d.thinks && d.placed() && !d.ai_on && d.bar<0 && shown(*b,d.actor.handle()) && !d.gone);
            REQUIRE(alive(*b,1010500) && alive(*b,1010501) && !alive(*b,1010510) && !alive(*b,1010511));
            const auto drawn=[&](int32_t entity){return shown(*b,actor(*b,entity).ch);};
            REQUIRE(drawn(1010500) && drawn(1010501) && !drawn(1010510) && !drawn(1010511));
            REQUIRE(r.map_module_.get().firstMusic(r)==1013803 && r.openScriptMusic(1013803));
            throughWall(*b,kWall,1012888,1012887);
            for(int i=0;i<90 && d.bar<0;++i){r.player.heal(r.player.maxHealth());if(i==5)place(r,region(*b,1012880)+Vec3(0,.5f,0));frame(r);}
            REQUIRE(d.ai_on && d.bar==0 && !std::strcmp(d.title,"Capra Demon") && r.map_.script_music==1013803);
            // The dog on the ledge 5.5 m above the yard sees who comes in and runs down the stairs to them.
            const float above=actor(*b,1010501).home.y-r.player.position().y;
            const auto dog_gap=[&]{return length(feet(*b,1010501)-r.player.position());};
            for(int i=0;i<6*30 && dog_gap()>2;++i){r.player.heal(r.player.maxHealth());frame(r);}
            std::printf("DOG from %.1f m above to %.1f m\n",above,dog_gap());
            REQUIRE(above>5 && dog_gap()<=2);
            uint32_t clips[32]{};int clip_count=0;const uint32_t hits=A.hits_taken+A.blocked;
            Vec3 low=d.actor.feet(),high=low;
            for(int i=0;i<120*30;++i) {
                r.player.heal(r.player.maxHealth());
                if(i%300==0) {
                    const Vec3 way(std::sin(i*.013f),0,std::cos(i*.013f));
                    for(float off=4;off>1;off-=.5f)if(tryPlace(r,d.actor.feet()+way*off,way*-1.f) && std::fabs(r.player.position().y-d.home.y)<1)break;
                }
                frame(r);
                const uint32_t clip=d.actor.clipState().anim_id;const Vec3 at=d.actor.feet();
                low=Vec3(std::min(low.x,at.x),std::min(low.y,at.y),std::min(low.z,at.z));
                high=Vec3(std::max(high.x,at.x),std::max(high.y,at.y),std::max(high.z,at.z));
                bool seen=false;for(int k=0;k<clip_count;++k)seen|=clips[k]==clip;
                if(!seen && clip_count<32)clips[clip_count++]=clip;
            }
            std::printf("CAPRA clips");
            for(int k=0;k<clip_count;++k)std::printf(" %u",unsigned(clips[k]));
            std::printf(" hits=%u decisions=%u range=(%.1f %.1f %.1f)..(%.1f %.1f %.1f)\n",unsigned(A.hits_taken+A.blocked-hits),unsigned(d.ai.decisions()),
                        low.x,low.y,low.z,high.x,high.y,high.z);
            REQUIRE(!d.ai.error() && clip_count>=5 && A.hits_taken+A.blocked>hits);
            // The dogs in the lane behind the yard's wall are not drawn during the fight, though the camera looks their way
            // (one outside the picture is not asked: it is not drawn anyway).
            const auto lookAtLane=[&] {
                REQUIRE(tryPlace(r,r.player.position(),actor(*b,1010153).home-r.player.position()));
                r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());r.player.heal(r.player.maxHealth());frames(r,1);
            };
            lookAtLane();
            const auto walled=[&]{int n=0;for(int i=0;i<A.actor_count;++i)n+=A.actors[i].walled;return n;};
            for(int i=0;i<A.actor_count;++i)if(A.actors[i].walled)std::printf("WALLED %d %.1f m away\n",A.actors[i].entity_id,length(A.actors[i].home-r.player.position()));
            REQUIRE(walled()>=2 && !actor(*b,1010500).walled && !actor(*b,1010501).walled);
            // A death brings it back asleep, the dogs too, and closes the wall.
            place(r,region(*b,1012888));die(*b);frames(r,.2f);
            REQUIRE(d.placed() && !d.ai_on && d.bar<0 && d.controller.hp()==d.controller.maxHp() && !r.map_.script_music && alive(*b,1010500));
            throughWall(*b,kWall,1012888,1012887);
            place(r,region(*b,1012880)+Vec3(0,.5f,0));frames(r,.3f);
            REQUIRE(d.fighting() && d.bar==0);
            const uint32_t souls=b->persistent.progression.souls();
            REQUIRE(d.hurt(1e6f,-1));
            for(int i=0;i<10*30;++i){r.player.heal(r.player.maxHealth());frame(r);}
            REQUIRE(d.dead && b->persistent.progression.flag(kDead) && b->persistent.progression.souls()>=souls+6000 && d.bar<0);
            REQUIRE(!b->script().object(kWall)->present && !shown(*b,d.actor.handle()) && !r.map_.script_music);
            // After the fight only the map's sight mask still hides the dogs of the lane; one is back when the player is with it.
            const bool mask=A.sight && A.sight->ready();
            lookAtLane();
            REQUIRE(mask==(walled()>0) && actor(*b,1010153).walled==mask);
            {
                const Vec3 dog=feet(*b,1010153);bool stood=false;
                for(int k=0;k<16 && !stood;++k){const float t=k*.3927f;const Vec3 way(std::sin(t),0,std::cos(t));
                    if(!tryPlace(r,dog+way*3.f,way*-1.f) || std::fabs(r.player.position().y-dog.y)>1)continue;
                    const Vec3 eye=r.player.position()+Vec3(0,1.5f,0),ray=dog+Vec3(0,.6f,0)-eye;SurfaceHit hit;
                    stood=!r.gameplayCollision().raycast(eye,ray*(1/length(ray)),length(ray),&hit);}
                REQUIRE(stood);
                for(int i=0;i<15;++i){r.player.heal(r.player.maxHealth());frame(r);}
                std::printf("LANE dog walled=%d, %d hidden in all\n",actor(*b,1010153).walled,walled());
                REQUIRE(!actor(*b,1010153).walled);
            }
            for(int i=0;i<4*30;++i){r.player.heal(r.player.maxHealth());frame(r);}
            for(uint32_t id:{2510u,9000u,9030u})REQUIRE(held(*b,id)>=1);
        }
        {
            // Defeated in the save: its yard belongs to two other dogs.
            auto b=boot(root,kLower,&stairs,[](ProgressionState& p){REQUIRE(p.setFlag(kDead));});
            frames(*b->r,1);
            REQUIRE(boss(*b,kCapra).gone && !boss(*b,kCapra).actor.active() && !b->script().object(kWall)->present);
            REQUIRE(!alive(*b,1010500) && !alive(*b,1010501) && alive(*b,1010510) && alive(*b,1010511));
            const auto drawn=[&](int32_t entity){return shown(*b,actor(*b,entity).ch);};
            REQUIRE(!drawn(1010500) && !drawn(1010501) && drawn(1010510) && drawn(1010511));
        }
        std::puts("LOWER PASS");
    }
    // --- People ---
    static int speaker(Boot& b,int32_t entity) {
        const auto& t=b.r->map_.npc_talk;
        for(unsigned i=0;i<t.count();++i)if(t.actor(i)>=0 && t.actor(i)<kMaxActors && b.r->map_.actors.actors[t.actor(i)].entity_id==entity)return int(i);
        std::fprintf(stderr,"%ld does not speak\n",long(entity));REQUIRE(false);
    }
    static void act(Boot& b,ui::UIActionType type,int slot=0) {
        ui::UIAction a;a.type=type;a.slot=uint8_t(slot);REQUIRE(b.r->map_module_.get().uiAction(*b.r,a));
    }
    static Vec3 facing(Boot& b,int32_t entity) {
        CharTransform t;const Actor& a=actor(b,entity);
        if(!a.ch)std::fprintf(stderr,"%ld sleeps: present=%d dead=%d home=(%.1f %.1f %.1f)\n",long(entity),a.visit_enabled,a.dead,a.home.x,a.home.y,a.home.z);
        REQUIRE(b.r->map_.actors.world.getTransform(a.ch,&t));
        const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);
        return Vec3(std::sin(yaw),0,std::cos(yaw));
    }
    // Stands before the character, on any side with a floor and nothing between them.
    static bool visit(Boot& b,int32_t entity,float off,bool must=true) {
        if(!actor(b,entity).ch){b.r->player.setStart(actor(b,entity).rest()+Vec3(0,.1f,0),0,&b.r->gameplayCollision());for(int i=0;i<300 && !actor(b,entity).ch;++i)frame(*b.r);}  // awake
        const Vec3 at=feet(b,entity),f=facing(b,entity);
        for(const float step:{.3f,1.f})for(int k=0;k<8;++k) {   // on its own floor first, on a step beside it last
            const float turn=float(k%2?(k+1)/2:-(k/2))*.785398f;
            const Vec3 d(f.x*std::cos(turn)+f.z*std::sin(turn),0,f.z*std::cos(turn)-f.x*std::sin(turn));
            if(tryPlace(*b.r,at+d*off,d*-1.f) && std::fabs(b.r->player.position().y-at.y)<step && std::hypot(b.r->player.position().x-at.x-d.x*off,b.r->player.position().z-at.z-d.z*off)<.3f)return true;
        }
        if(!must)return false;
        std::fprintf(stderr,"nowhere to stand before %ld\n",long(entity));REQUIRE(false);
    }
    // Everything the character says until the conversation ends or a window opens.
    static unsigned listen(Boot& b,int who) {
        const auto& m=b.r->map_.npc_talk.machine(unsigned(who));unsigned lines=0;
        while(m.line() && lines<64){++lines;act(b,ui::UIActionType::DialogueAdvance);frame(*b.r);}
        return lines;
    }
    // The Crestfallen Warrior as the roster computes him from CharaInitParam against the table once made for him alone.
    static void asPinned() {
        namespace pin=crestfallen_source;
        const auto near=[](float a,float b){return std::fabs(a-b)<.01f;};
        const auto* p=people::byKey(pin::kCrestfallen);REQUIRE(p);
        const auto& f=p->profile;
        for(unsigned i=0;i<8;++i)REQUIRE(f.stats->values[i]==pin::kCrestfallenStats.values[i]);
        REQUIRE(f.stats->level==pin::kCrestfallenStats.level && f.humanity==pin::kHumanity);
        // Not pin::kStamina (157): that table read CalcCorrectGraph 101. The game's formula, the player's, gives 119 for END 24.
        REQUIRE(f.stamina==119 && f.stamina==f.stats->maxStamina());
        REQUIRE(near(f.regen_add,pin::kRegenAdd) && near(f.shield_stability,pin::kShieldStability) && near(f.sword_stability,pin::kSwordStability));
        for(int i=0;i<4;++i)REQUIRE(near(f.shield_guard[i],pin::kShieldGuard[i]) && near(f.sword_guard[i],pin::kSwordGuard[i]));
        for(const auto& want:pin::kArmor) {
            const combat_source::Armor* worn=nullptr;
            for(unsigned i=0;i<f.armor_count;++i)if(f.armor[i].id==want.id)worn=&f.armor[i];
            REQUIRE(worn && near(worn->poise,want.poise) && near(worn->poise_recovery,want.poise_recovery));
            for(int i=0;i<7;++i)REQUIRE(near(worn->defense[i],want.defense[i]));
        }
        unsigned same=0;
        for(const auto& want:pin::kAttacks)for(unsigned i=0;i<f.attack_count;++i) {
            const auto& a=f.attacks[i];
            if(a.id!=want.id || !near(a.physical,want.physical))continue;
            // The table left out ReinforceParamWeapon 10 staminaAtkRate, 2, of the +10 sword.
            REQUIRE(near(a.stamina,2*want.stamina) && a.attribute==want.attribute && near(a.poise,want.poise) && a.damage_level==want.damage_level);
            ++same;break;
        }
        unsigned costs=0;
        for(const auto& want:pin::kCosts)if(const auto* m=p->byClip(want.clip)){REQUIRE(near(m->stamina,want.stamina));++costs;}
        std::printf("crestfallen as pinned: attacks %u of %zu, costs %u of %zu\n",same,sizeof(pin::kAttacks)/sizeof(pin::kAttacks[0]),
                    costs,sizeof(pin::kCosts)/sizeof(pin::kCosts[0]));
        REQUIRE(same>=8 && costs>=8);
    }
    // Entry `e` of the list that has just opened, by the buttons.
    static void pick(Boot& b,unsigned e) {
        for(unsigned at=0;at<e;++at)act(b,ui::UIActionType::ServiceMove,ui::kServiceDown);
        act(b,ui::UIActionType::ServicePick,b.r->ui.model().service.cursor); // no window is drawn here: its cursor stays
    }
    // Event 11210541 of m12_01: the knight's end is the end of his friend as well, without souls; 11210538 then leaves
    // her things there. The game has to save after that, and she must not stand up again.
    static void deathWithoutSouls(const char* root) {
        auto b=boot(root,"m12_01_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& p=b->persistent.progression;frames(r,1);
        const uint32_t souls=p.souls();
        auto& script=const_cast<ScriptedMap&>(b->script());
        const auto saves=[&]{AsylumSaveData d;d.progression=p.snapshot();std::vector<uint8_t> w(AsylumSaveCodec::kMaxEncodedBytes);return AsylumSaveCodec::encode(d,w.data(),uint32_t(w.size()))>0;};
        const uint8_t bytes[8]={0x5e,0x1a,0,0,0,0,0,0};       // Kill(6750), no souls
        events::Call c;c.category=2004;c.index=4;c.size=8;c.bytes=bytes;
        script.act(c);
        REQUIRE(p.enemyDefeated(6750) && p.souls()==souls && script.takeSaveRequest());
        c.index=37;c.size=4;script.act(c);                     // DropMandatoryTreasure(6750)
        std::printf("killed without souls: %u drops, the save %s\n",unsigned(p.enemyLootCount()),saves()?"is written":"IS REFUSED");
        REQUIRE(p.enemyLootCount() && saves());
        while(p.enemyLootCount())REQUIRE(p.collectEnemyLoot(0));
        REQUIRE(saves());
        script.act(c);REQUIRE(!p.enemyLootCount());
    }
    static void people(const char* root) {
        deathWithoutSouls(root);
        auto b=boot(root,kDepths,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& m=r.map_;auto& p=b->persistent.progression;
        constexpr int32_t kPrisoner=6130,kMerchant=6260;
        {
            Actor& a=actor(*b,kPrisoner);
            REQUIRE(a.friendly && a.interaction_only && a.untouchable && p.flag(1250));
            visit(*b,kPrisoner,2);frames(r,1);
            const int who=speaker(*b,kPrisoner);
            std::printf("prisoner: clip=%lu state=%u\n",(unsigned long)clipOf(*b,a),m.npc_talk.machine(unsigned(who)).state());
            REQUIRE(clipOf(*b,a)==7820);
            frames(r,40);                                   // calls for help, unasked
            REQUIRE(p.flag(71000010) && !p.flag(1251));
            const auto* barrel=b->script().object(1001250);REQUIRE(barrel && barrel->breakable>=0);
            m.breakables.system.hitPart(uint32_t(barrel->part),feet(*b,kPrisoner),Vec3(0,0,1),255,BreakSource::PlayerMelee);
            frames(r,6);
            std::printf("prisoner free: clip=%lu flags 1250..1255=%d%d%d%d%d%d\n",(unsigned long)clipOf(*b,a),p.flag(1250),p.flag(1251),p.flag(1252),
                        p.flag(1253),p.flag(1254),p.flag(1255));
            REQUIRE(barrel->destroyed && p.flag(1251) && !p.flag(1250) && clipOf(*b,a)!=7820 && !a.untouchable);
            visit(*b,kPrisoner,1.4f);frames(r,1);
            REQUIRE(m.npc_talk.offered()==who);
            m.npc_talk.talkTo(who);frame(r);
            const unsigned lines=listen(*b,who);
            std::printf("prisoner thanks: lines=%u\n",lines);
            REQUIRE(lines>2 && p.flag(71000000));
        }
        {
            // Blows of the player turn the prisoner against them, and he fights with his own axe and flame.
            Actor& a=actor(*b,kPrisoner);
            int swings=0;
            for(;swings<20 && a.friendly;++swings){visit(*b,kPrisoner,1.1f);frame(r,KEY_R);frame(r,0,KEY_R);frames(r,1.4f);}
            std::printf("prisoner hostile: swings=%d hp=%.0f/%.0f flag=%d\n",swings,a.health,a.max_health,p.flag(1253));
            REQUIRE(!a.friendly && p.flag(1253) && a.health>0);
            std::set<uint32_t> clips;const float before=r.player.health();float low=before;uint32_t shown=~0u;
            for(int i=0;i<30*40 && r.player.health()>0;++i) {
                frame(r);low=std::min(low,r.player.health());
                const uint32_t clip=clipOf(*b,a);
                if(clip!=shown && clip>=2000)std::printf("  %.1f s clip=%lu state=%s slot=%u hp=%.0f distance=%.1f\n",i/30.f,(unsigned long)clip,
                    hollowAiStateName(m.actors.enemy_ai[a.ai_slot].controller.state()),m.actors.enemy_ai[a.ai_slot].weapon_slot,r.player.health(),
                    length(feet(*b,kPrisoner)-r.player.position()));
                shown=clip;clips.insert(clip);
            }
            std::printf("prisoner fights: player hp %.0f -> %.0f, clips=%u\n",before,low,unsigned(clips.size()));
            REQUIRE(low<before);
        }
        b.reset();                                       // one map at a time
        {
            // The merchant sells what his shop rows hold.
            auto shop=boot(root,kDepths,nullptr,[](ProgressionState& s){REQUIRE(s.initializeKnightEquipment());s.addSouls(20000);});
            auto& s=shop->persistent.progression;auto& talk=shop->r->map_.npc_talk;
            visit(*shop,kMerchant,1.6f);frames(*shop->r,2);
            const int who=speaker(*shop,kMerchant);const auto& machine=talk.machine(unsigned(who));
            REQUIRE(talk.offered()==who);talk.talkTo(who);frame(*shop->r);
            std::printf("merchant: lines=%u window=%d entries=%u\n",listen(*shop,who),int(machine.window()),machine.entryCount());
            REQUIRE(machine.window()==events::TalkMachine::Window::List);
            act(*shop,ui::UIActionType::ServicePick,0);
            REQUIRE(machine.window()==events::TalkMachine::Window::Shop);
            std::printf("merchant shop: rows %ld..%ld\n",long(machine.shopFirst()),long(machine.shopLast()));
            REQUIRE(machine.shopFirst()==1500 && machine.shopLast()==1569);
            const uint32_t souls=s.souls();
            act(*shop,ui::UIActionType::ServicePick,0);act(*shop,ui::UIActionType::DialogueChoice,0);
            REQUIRE(s.souls()<souls);
            act(*shop,ui::UIActionType::ServiceBack);
            REQUIRE(machine.window()==events::TalkMachine::Window::List);
            act(*shop,ui::UIActionType::ServiceBack);
            listen(*shop,who);frames(*shop->r,1);
            REQUIRE(!machine.engaged());
        }
        std::puts("people: PASS");
    }
    // Every character of the map that speaks, as a new game finds it: what it says and which windows its first choices open.
    static void speakers(const char* root,const char* map) {
        auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());p.addSouls(50000);});
        auto& r=*b->r;auto& talk=r.map_.npc_talk;auto& A=r.map_.actors;
        frames(r,.5f);
        for(unsigned i=0;i<talk.count();++i) {
            if(talk.actor(i)<0){std::printf("SPEAKER %s place talk=%lu\n",map,(unsigned long)talk.machine(i).talk());continue;}
            if(talk.actor(i)>=kMaxActors){std::printf("SPEAKER %s a large creature talk=%lu\n",map,(unsigned long)talk.machine(i).talk());continue;}
            const Actor& a=A.actors[talk.actor(i)];const auto& m=talk.machine(i);
            std::printf("SPEAKER %s entity=%ld talk=%lu present=%d friendly=%d armed=%d",map,long(a.entity_id),(unsigned long)m.talk(),
                        a.visit_enabled,a.friendly,a.attack_count);
            if(!a.visit_enabled){std::puts("");continue;}
            if(!visit(*b,a.entity_id,1.6f,false)){const Vec3 at=feet(*b,a.entity_id),me=r.player.position();
                std::printf(" OUT OF REACH at (%.1f %.1f %.1f), the player lands at (%.1f %.1f %.1f)\n",at.x,at.y,at.z,me.x,me.y,me.z);continue;}
            r.player.heal(r.player.maxHealth());
            for(int k=0;k<150 && talk.offered()!=int(i);++k)frame(r);
            std::printf(" clip=%lu state=%u offered=%d",(unsigned long)clipOf(*b,a),m.state(),talk.offered()==int(i));
            if(talk.offered()!=int(i)){std::puts("");continue;}
            talk.talkTo(int(i));frame(r);
            unsigned lines=listen(*b,int(i));
            std::printf(" lines=%u window=%d entries=%u:",lines,int(m.window()),m.entryCount());
            for(unsigned e=0;e<m.entryCount() && m.window()==events::TalkMachine::Window::List;++e) {
                pick(*b,e);
                lines=listen(*b,int(i));
                std::printf(" %u=%d",e,int(m.window()));
                if(m.window()==events::TalkMachine::Window::Shop)std::printf("(%ld..%ld)",long(m.shopFirst()),long(m.shopLast()));
                if(m.window()==events::TalkMachine::Window::Dialog)act(*b,ui::UIActionType::DialogueChoice,1);
                else if(m.window()!=events::TalkMachine::Window::List && m.window()!=events::TalkMachine::Window::None)
                    act(*b,ui::UIActionType::ServiceBack);
                lines=listen(*b,int(i));
            }
            std::puts("");
            if(talk.active())talk.close(r.ui);
        }
    }
    static bool here(Boot& b,int32_t entity) {
        const auto& A=b.r->map_.actors;
        for(int i=0;i<A.actor_count;++i)if(A.actors[i].entity_id==entity)return A.actors[i].visit_enabled && !A.actors[i].dead;
        return false;
    }
    // Talks until the character's list opens, takes the entry that sells and buys one thing.
    static void buyFrom(Boot& b,int32_t entity,int32_t first,int32_t last) {
        auto& r=*b.r;auto& talk=r.map_.npc_talk;auto& p=b.persistent.progression;
        visit(b,entity,1.6f);
        const int who=speaker(b,entity);const auto& m=talk.machine(unsigned(who));
        for(int k=0;k<150 && talk.offered()!=who;++k)frame(r);
        REQUIRE(talk.offered()==who);
        for(int visits=0;visits<4 && m.window()!=events::TalkMachine::Window::List;++visits) {
            for(int k=0;k<150 && talk.offered()!=who;++k)frame(r);
            REQUIRE(talk.offered()==who);talk.talkTo(who);frame(r);
            unsigned lines=listen(b,who);
            while(m.window()==events::TalkMachine::Window::Dialog) { // yes, to whatever is asked
                std::printf("%ld: lines=%u, a question\n",long(entity),lines);
                act(b,ui::UIActionType::DialogueChoice,0);frame(r);lines=listen(b,who);
            }
            std::printf("%ld: lines=%u window=%d entries=%u state=%u\n",long(entity),lines,int(m.window()),m.entryCount(),m.state());
        }
        REQUIRE(m.window()==events::TalkMachine::Window::List);
        constexpr int32_t kBuy=15000010;                     // the text of every merchant's entry; a teacher's is the first
        unsigned wanted=0;
        for(unsigned e=0;e<m.entryCount();++e)if(m.entry(e).text==kBuy)wanted=e;
        pick(b,wanted);frames(r,.2f);
        std::printf("%ld: window=%d rows %ld..%ld\n",long(entity),int(m.window()),long(m.shopFirst()),long(m.shopLast()));
        REQUIRE(m.window()==events::TalkMachine::Window::Shop && m.shopFirst()==first && m.shopLast()==last);
        const uint32_t souls=p.souls();
        act(b,ui::UIActionType::ServicePick,0);act(b,ui::UIActionType::DialogueChoice,0);
        REQUIRE(p.souls()<souls);
        act(b,ui::UIActionType::ServiceBack);act(b,ui::UIActionType::ServiceBack);
        listen(b,who);frames(r,1);
        REQUIRE(!m.engaged());
    }
    // The map's own sounds on recording voices: heard at every place, a few at once, switched by the script, gone with
    // the map. The bank and the ambience are loaded as initializeResidentSound and initializeAudio do it.
    static void sounds(const char* root,const char* map) {
        RecordingVoices voices;RecordingRegions regions; // outlive the map
        auto b=boot(root,map,nullptr,[](ProgressionState&){});
        auto& m=b->r->map_;uint32_t sdat=0;
        const std::string dir=std::string(root)+"/maps/"+map+"/";
        REQUIRE(loadSoundBankMeta((dir+"sounds.dsb").c_str(),&m.sound_bank,&sdat)==LoadError::None);
        REQUIRE(m.sound_bank.sample_count<=SampleCache::kSamples && m.audio.init(&voices,&m.sound_bank));
        const uint32_t silent=m.silent_sound_count;
        REQUIRE(loadAmbience((dir+"ambience.dsb").c_str(),&m.ambience)==LoadError::None && m.amb.init(&regions,&m.ambience));
        constexpr uint32_t kBlock=512*1024; // runtime_map_audio.cpp; half of it when memory is short
        m.startSoundPlaces(AmbienceConfig().master,kBlock);
        REQUIRE(m.silent_sound_count==silent); // what the script switched off while the map was loading
        const auto& data=m.ambience;
        REQUIRE(m.sound_places.initialized()==(data.place_count>0) && m.sound_places.unknown()==0);
        const auto listen=[&](const Vec3& eye) {
            m.audio.setListener(eye,0);m.amb.setListener(eye,0);m.sound_places.update(eye);m.audio.update();m.amb.update();
        };
        const auto heard=[&](uint32_t place) {
            for(uint32_t k=0;k<SoundPlaces::kLoops;++k)if(m.sound_places.loopPlace(k)==int(place))return true;
            return false;
        };
        const auto centre=[&](uint32_t i){return Vec3(data.places[i].centre[0],data.places[i].centre[1],data.places[i].centre[2]);};
        // The loops of one moment leave most of the block to everything else, and most places are heard where they stand.
        uint32_t most=0,bytes=0,own=0,off=0;
        for(uint32_t i=0;i<data.place_count;++i) {
            listen(centre(i));
            const uint32_t playing=m.sound_places.playing();
            REQUIRE(playing<=SoundPlaces::kLoops && m.audio.freeVoices()>=16-SoundPlaces::kLoops);
            if(!m.sound_places.enabled(i)){++off;REQUIRE(!heard(i));continue;}
            REQUIRE(playing>0);
            own+=heard(i);most=std::max(most,playing);
            uint32_t held=0;
            for(const auto& v:voices.voice)if(v.on){held+=m.sound_bank.samples[v.sample].bytes;REQUIRE(v.loop && v.left<=1 && v.right<=1);}
            bytes=std::max(bytes,held);
        }
        std::printf("SOUNDS %s places=%u heard_at_themselves=%u switched_off=%u most_at_once=%u most_bytes=%u loops=%u regions=%u\n",map,
                    data.place_count,own,off,most,bytes,voices.loops,data.emitter_count);
        REQUIRE(own+off>=data.place_count*9/10 && bytes<=kBlock/8*3);
        // Every sound with an entity: the script's instruction (2010[3]) switches it, and a loaded game begins with the script's own.
        std::set<int32_t> entities;
        for(uint32_t i=0;i<data.place_count;++i)if(data.places[i].entity>0)entities.insert(data.places[i].entity);
        for(uint32_t i=0;data.entities && i<data.emitter_count;++i)if(data.entities[i]>0)entities.insert(data.entities[i]);
        for(const int32_t entity:entities) {
            REQUIRE(m.ambientSound(entity));
            const auto audible=[&] {
                for(uint32_t i=0;i<data.place_count;++i)
                    if(data.places[i].entity==entity){listen(centre(i));if(heard(i))return true;}
                for(uint32_t i=0;data.entities && i<data.emitter_count;++i)
                    if(data.entities[i]==entity) {
                        listen(Vec3(data.emitters[i].centre[0],data.emitters[i].centre[1],data.emitters[i].centre[2]));
                        float g[4];if(m.amb.emitterEnabled(i) && m.amb.gains(i,g))return true;
                    }
                return false;
            };
            const bool first=audible();
            // Their maps' scripts begin with them off: 11705102 and event 0 of m12_01.
            if(entity==1703500 || entity==1213810 || entity==1213811)REQUIRE(!first);
            m.switchSound(entity,false);REQUIRE(!audible());
            m.switchSound(entity,true);REQUIRE(audible());
            const int32_t music=m.script_music;
            const_cast<ScriptedMap&>(b->script()).reload();
            REQUIRE(audible()==first && m.script_music==music);
            std::printf("  sound %ld: at the start %s\n",long(entity),first?"on":"off");
        }
        // A map change: nothing plays on into the next map.
        m.closeAmbience();
        REQUIRE(!m.sound_places.initialized() && m.audio.freeVoices()==16);
        for(const auto& v:voices.voice)REQUIRE(!v.on);
        m.closeSound();
    }
    static void whoIsHere(Boot& b,const char* what) {
        const auto& A=b.r->map_.actors;std::printf("%s:",what);
        for(uint32_t i=0;i<map_encounter::loaded()->count;++i) {
            const int32_t e=map_encounter::loaded()->rows[i].entity;
            std::printf(" %ld%s",long(e),A.personAway(e)?"-":here(b,e)?"+":"?");
        }
        std::puts("");
    }
    // Saved and loaded with a person provoked: he stands there and is an enemy, also when the save is of a build that
    // did not keep the event's own flag.
    static void stillAngry(const char* root,const char* map,int32_t who,ProgressionState::Snapshot state,uint32_t own) {
        for(const bool old:{false,true}) {
            if(old) {
                ProgressionState p;REQUIRE(p.restore(state) && p.setFlag(own,false));state=p.snapshot();
                state.version=23;
            }
            AsylumSaveData data,loaded;data.progression=state;std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
            if(!old) {
                const uint32_t size=AsylumSaveCodec::encode(data,bytes.data(),uint32_t(bytes.size()));
                REQUIRE(size && AsylumSaveCodec::decode(bytes.data(),size,&loaded));
            } else loaded=data;
            auto b=boot(root,map,nullptr,[&](ProgressionState& p){REQUIRE(p.restore(loaded.progression));});
            frames(*b->r,3);
            const auto& A=b->r->map_.actors;const Actor* a=nullptr;
            for(int i=0;i<A.actor_count;++i)if(A.actors[i].entity_id==who)a=&A.actors[i];
            std::printf("%ld after a load%s: %s\n",long(who),old?" of an earlier build's save":"",!a || !here(*b,who)?"gone":a->friendly?"friendly":"hostile");
            REQUIRE(a && here(*b,who) && !a->friendly && b->persistent.progression.flag(own));
        }
    }
    // Firelink's dead lie between the graves until somebody comes near (event 11025200: 3 to 11 m, then up to 2.2 s).
    static void graveyard(const char* root) {
        auto b=boot(root,"m10_02_00_00",nullptr,[](ProgressionState& p){
            REQUIRE(p.initializeKnightEquipment());REQUIRE(p.enterMap(world_maps::Firelink));REQUIRE(p.setFlag(11810000));});
        auto& r=*b->r;auto& A=r.map_.actors;
        struct Dead { int32_t entity; float near, wait; };
        constexpr Dead kDead[]={{1020203,4,0},{1020204,4,.9f},{1020205,3,0},{1020206,3,.7f},{1020200,11,0},{1020201,11,1.5f},{1020202,7,0},
                                {1020214,7,1.1f},{1020209,11,0},{1020210,11,.8f},{1020211,11,1.5f},{1020212,11,2.2f},{1020213,3,0}};
        frames(r,1);
        for(const Dead& d:kDead)REQUIRE(here(*b,d.entity));
        const auto lies=[&](const Actor& a){return !a.dormant && clipOf(*b,a)%1000000==9001;};
        int rose=0;unsigned lain=0;
        for(const Dead& d:kDead) {
            Actor& a=actor(*b,d.entity);const Vec3 home=a.rest();
            const auto beside=[&](float off) {
                for(int k=0;k<16;++k) {
                    const Vec3 way(std::sin(k*.3926991f),0,std::cos(k*.3926991f));
                    if(tryPlace(r,home+way*off,way*-1.f))return true;
                }
                return false;
            };
            // His model is read from far off, as when somebody walks up the hill.
            for(float off=d.near+9;a.dormant && off>d.near+1;off-=2)if(beside(off))for(int k=0;k<90 && a.dormant;++k){whole(r);frame(r);}
            if(!beside(d.near*.55f)){std::printf("graveyard: no ground beside %d\n",d.entity);REQUIRE(false);}
            bool up=false,lay=false;
            for(int k=0;k<30*6 && !up;++k){whole(r);frame(r);if(a.dormant)continue;lay|=lies(a);up=!lies(a);}
            lain+=lay;
            std::printf("graveyard: %d up=%d clip=%u hp=%.0f\n",d.entity,up,clipOf(*b,a),a.health);
            REQUIRE(up);++rose;
        }
        std::printf("graveyard: %d rose, %u seen lying first\n",rose,lain);
        REQUIRE(rose==13 && lain>=4);
        // They fight like any other: one who sees somebody before him comes and strikes.
        {
            const Vec3 way=facing(*b,1020203),at=feet(*b,1020203);
            for(float off=3;off>1;off-=.5f)if(tryPlace(r,at+way*off,way*-1.f))break;
        }
        float low=r.player.health();const float before=low;
        for(int k=0;k<30*30 && low==before;++k){frame(r);low=std::min(low,r.player.health());}
        REQUIRE(low<before);
        (void)A;std::puts("graveyard: PASS");
    }
    static void firelink(const char* root) {
        constexpr const char* kMap="m10_02_00_00";
        constexpr int32_t kPetrus=6080,kCrestfallen=6270,kMerchant=6240,kKeeper=6060,kLaurentius=6131,kFrampt=6330;
        {
            auto b=boot(root,kMap,nullptr,[](ProgressionState& p){
                REQUIRE(p.initializeKnightEquipment());p.addSouls(30000);REQUIRE(p.enterMap(world_maps::Asylum));});
            auto& r=*b->r;auto& p=b->persistent.progression;
            frames(r,5);
            whoIsHere(*b,"firelink, a new game");
            REQUIRE(here(*b,kPetrus) && here(*b,kCrestfallen) && here(*b,kMerchant) && here(*b,kKeeper));
            REQUIRE(!here(*b,kLaurentius) && !here(*b,kFrampt) && r.map_.actors.personAway(kLaurentius));
            REQUIRE(p.flag(11810000) && p.flag(200)); // the arrival event has run
            buyFrom(*b,kMerchant,1200,1299);
            asPinned();
            // The knight talks, then fights back; dead, he stays dead.
            visit(*b,kCrestfallen,1.6f);
            const int who=speaker(*b,kCrestfallen);auto& talk=r.map_.npc_talk;
            for(int k=0;k<150 && talk.offered()!=who;++k)frame(r);
            REQUIRE(talk.offered()==who);talk.talkTo(who);frame(r);
            const unsigned lines=listen(*b,who);std::printf("crestfallen: lines=%u\n",lines);REQUIRE(lines>3);
            Actor& a=actor(*b,kCrestfallen);int swings=0;
            for(;swings<20 && a.friendly;++swings){visit(*b,kCrestfallen,1.1f);frame(r,KEY_R);frame(r,0,KEY_R);frames(r,1.4f);}
            std::printf("crestfallen hostile: swings=%d hp=%.0f/%.0f flag1461=%d\n",swings,a.health,a.max_health,p.flag(1461));
            REQUIRE(!a.friendly && p.flag(1461) && a.health>0);
            const float before=r.player.health();float low=before;
            for(int i=0;i<30*40 && low==before;++i){frame(r);low=std::min(low,r.player.health());}
            REQUIRE(low<before);
            stillAngry(root,kMap,kCrestfallen,p.snapshot(),11020520);
        }
        {
            // The prisoner freed in the Depths teaches here.
            auto b=boot(root,kMap,nullptr,[](ProgressionState& p){
                REQUIRE(p.initializeKnightEquipment());p.addSouls(30000);REQUIRE(p.enterMap(world_maps::Firelink));
                REQUIRE(p.setFlag(11810000) && p.setFlag(1250,false) && p.setFlag(1251) && p.setFlag(71000000));});
            frames(*b->r,1);
            whoIsHere(*b,"firelink, the prisoner free");
            REQUIRE(here(*b,kLaurentius) && b->persistent.progression.flag(1252) && !b->persistent.progression.flag(1251));
            buyFrom(*b,kLaurentius,3000,3099);
        }
        std::puts("firelink: PASS");
    }
    static void burg(const char* root) {
        constexpr const char* kMap="m10_01_00_00";
        constexpr int32_t kAndre=6190,kMerchant=6230,kLautrec=6300,kHavel=6580,kRhea=6072,kOswald=6370;
        auto b=boot(root,kMap,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());p.addSouls(30000);});
        auto& r=*b->r;
        frames(r,1);
        whoIsHere(*b,"burg, a new game");
        REQUIRE(here(*b,kAndre) && here(*b,kMerchant) && here(*b,kLautrec) && here(*b,kHavel) && !here(*b,kRhea) && !here(*b,kOswald));
        buyFrom(*b,kMerchant,1100,1199);
        buyFrom(*b,kAndre,1400,1499);
        // A place speaks too: the altar takes back who was of its covenant (853), whatever their faith.
        REQUIRE(b->persistent.progression.setFlag(853));
        const auto& altar=map_encounter::loaded()->anchors[0];const Vec3 at(altar.position[0],altar.position[1],altar.position[2]);
        int who=-1;
        for(unsigned i=0;i<r.map_.npc_talk.count();++i)if(r.map_.npc_talk.actor(i)<0)who=int(i);
        REQUIRE(who>=0 && altar.talk==101648);
        bool offered=false;
        for(int k=0;k<8 && !offered;++k) {
            const Vec3 d(std::sin(k*.785398f),0,std::cos(k*.785398f));
            if(!tryPlace(r,at+d*1.8f,d*-1.f))continue;
            frames(r,1);offered=r.map_.npc_talk.offered()==who;
        }
        REQUIRE(offered);
        r.map_.npc_talk.talkTo(who);frame(r);listen(*b,who);
        std::printf("altar: window=%d entries=%u\n",int(r.map_.npc_talk.machine(unsigned(who)).window()),r.map_.npc_talk.machine(unsigned(who)).entryCount());
        REQUIRE(r.map_.npc_talk.machine(unsigned(who)).window()==events::TalkMachine::Window::List);
        // The walls of light (event 11010090) stand until somebody walks through them for the first time.
        {
            const auto* solid=b->r->map_.world.data();int walls=0;
            for(uint32_t k=0;k<solid->part_count;++k)if(!std::strcmp(solid->parts[k].name,"o1416_0000") || !std::strcmp(solid->parts[k].name,"o1419_0000")) {
                ++walls;REQUIRE(b->r->map_.world.partEnabled(k));
            }
            std::printf("burg walls of light: %d, both stand\n",walls);REQUIRE(walls==2);
        }
        // The knight of the tower is an enemy with his own weapon and goal.
        const Actor& havel=actor(*b,kHavel);
        REQUIRE(!havel.friendly && havel.can_attack && havel.ai_slot>=0);
        // The smith is provoked: his own event remembers that it was here (11010513), over a save too.
        Actor& andre=actor(*b,kAndre);
        for(int k=0;k<20 && andre.friendly;++k){visit(*b,kAndre,1.1f);frame(r,KEY_R);frame(r,0,KEY_R);frames(r,1.4f);}
        REQUIRE(!andre.friendly && b->persistent.progression.flag(1321));
        stillAngry(root,kMap,kAndre,b->persistent.progression.snapshot(),11010513);
        {
            // The crystal lizard (event 11015130) hides until its barrel is broken; dead, it leaves its lot and is gone for good.
            constexpr int32_t kLizard=1010400,kBarrel=1011000;constexpr uint32_t kGone=11010710;
            auto c=boot(root,kMap,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& s=*c->r;auto& p=c->persistent.progression;frames(s,1);REQUIRE(!here(*c,kLizard));
            auto& props=s.map_.breakables;int barrel=-1;
            for(uint32_t i=0;i<props.table.record_count;++i)if(props.table.records[i].entity_id==kBarrel)barrel=int(i);
            REQUIRE(props.on && barrel>=0);
            props.system.destroy(uint32_t(barrel));
            frames(s,2);const auto* cask=c->script().object(kBarrel);
            std::printf("lizard: here=%d barrel=%d broken=%d object=%d destroyed=%d breakable=%d\n",here(*c,kLizard),barrel,props.system.broken(uint32_t(barrel)),cask!=nullptr,cask?cask->destroyed:-1,cask?cask->breakable:-9);
            { const auto& mm=c->script().machine(); for(uint32_t i=0;i<mm.count();++i){const uint32_t id=c->script().data().events[c->script().data().starts[i].row].id;if(id==11015130 || id==kGone)std::printf("lizard: event %lu verdict=%d line=%u flag=%d\n",(unsigned long)id,int(mm.verdict(i)),unsigned(mm.line(i)),p.flag(id));} }
            for(int i=0,n=0;i<s.map_.actors.actor_count;++i)if(const Actor& q=s.map_.actors.actors[i];q.entity_id==kLizard || q.progression_key==kLizard)
                std::printf("lizard: actor %d/%d (match %d) entity=%d key=%d enabled=%d dead=%d hp=%.0f dormant=%d ch=%d\n",i,s.map_.actors.actor_count,n++,int(q.entity_id),int(q.progression_key),q.visit_enabled,q.dead,q.health,q.dormant,bool(q.ch));
            REQUIRE(until(*c,3,[&]{return here(*c,kLizard);}));
            actor(*c,kLizard).health=0;actor(*c,kLizard).dead=true;
            REQUIRE(until(*c,8,[&]{return p.flag(kGone);}));
            std::puts("lizard: out of the barrel, killed, gone for good");
        }
        // The Titanite Demon under the smith and the Channeler of the church see the player and fight.
        for(const int32_t entity:{1010340,1010370}) {
            auto c=boot(root,kMap,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& s=*c->r;frames(s,1);visit(*c,entity,8.f);
            const Actor& foe=actor(*c,entity);const Vec3 home=[&]{CharTransform t;REQUIRE(s.map_.actors.world.getTransform(foe.ch,&t));return t.position;}();
            const float before=s.player.health();float hurt=-1,far=0;
            for(int i=0;i<30*40 && hurt<0;++i) {
                frame(s);CharTransform t;if(s.map_.actors.world.getTransform(foe.ch,&t))far=std::max(far,length(t.position-home));
                if(s.player.health()<before)hurt=i/30.f;
            }
            std::printf("burg foe %d: moved %.1f m, first blow after %.1f s\n",int(entity),far,hurt);
            REQUIRE(hurt>=0);
        }
        std::puts("burg: PASS");
    }
    // --- Darkroot ---
    static constexpr const char* kForest="m12_00_00_00";
    static constexpr int32_t kHunters[]={1200300,1200301,1200302,1200303,1200304,1200305,1200306};
    // The map lists the most models of all. Every one has a unit to sleep in; one without would be read by the loader that
    // cannot give a person the player's clips.
    // The crystal lizard (c3300) runs away and digs in when it lives long enough: its clip's flag 46 takes it away without loot.
    static unsigned goods(const ProgressionState& p) { unsigned n=0;for(unsigned i=0;i<p.stackCount();++i)n+=p.quantity(p.stackKey(i));return n; }
    // Stands on a floor, not wedged in a rock, and nothing is between it and `at`.
    // Items used from the list with nothing in the quick slots: their clips come from packs that are not in memory then.
    static void listed(const char* root,const char* map) {
        auto b=boot(root,map,nullptr,[](ProgressionState& p) {
            for(uint32_t goods:{guide_items::kPrismStone,guide_items::kBinoculars,durability::kPowder})REQUIRE(p.add(goods,3));
            for(unsigned q=0;q<ProgressionState::kQuickSlots;++q)if(p.quickItem(q))REQUIRE(p.assignQuickSlot(q,0));
        });
        auto& r=*b->r;auto& p=b->persistent.progression;
        if(!r.map_.bow_camera)r.map_.bow_camera=r.map_.cameras.create();  // the renderer's part of the loading makes it
        frames(r,2);
        const auto held=[&]{return r.map_.actors.spare_pack || r.map_.actors.stone_pack || r.map_.actors.lens_pack;};
        const auto over=[&](float most){float t=0;for(;t<most && (r.asked_goods_ || held());t+=1.f/30)frame(r);return t<most;};
        REQUIRE(!held());
        const uint32_t stones=p.quantity(guide_items::kPrismStone),powders=p.quantity(durability::kPowder);
        REQUIRE(r.useListedItem(guide_items::kPrismStone));REQUIRE(over(8));
        REQUIRE(r.map_.path_stones.count()==1 && p.quantity(guide_items::kPrismStone)==stones-1);
        REQUIRE(r.useListedItem(durability::kPowder));REQUIRE(over(8));
        REQUIRE(p.quantity(durability::kPowder)==powders-1);
        REQUIRE(r.useListedItem(guide_items::kBinoculars));
        for(int i=0;i<240 && !r.looking_;++i)frame(r);
        REQUIRE(r.looking_);frames(r,2);REQUIRE(r.looking_ && r.map_.actors.lens_pack);
        frame(r,KEY_B);REQUIRE(!r.looking_);REQUIRE(over(8));
        REQUIRE(r.player.state()==CharacterState::Idle && p.has(guide_items::kBinoculars));
        REQUIRE(!r.useListedItem(999));
        std::printf("listed items %s: stone, powder and binoculars used without a quick slot\n",map);
    }
    // The slimes of the Depths (events 11005100-7): each lets go of the ceiling when the player walks under it, and fights.
    static void slimes(const char* root) {
        constexpr int32_t kRegions[]={1002100,1002101,1002102,1002102,1002103,1002103,1002103,1002107};
        unsigned fell=0,struck=0;
        for(unsigned k=0;k<8;++k) {
            auto b=boot(root,"m10_00_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;const auto* place=b->script().data().region(kRegions[k]);REQUIRE(place);
            int n=0;while(n<A.actor_count && A.actors[n].progression_key!=1000100+k)++n;
            REQUIRE(n<A.actor_count);
            const Vec3 at(place->position[0],place->position[1],place->position[2]);bool in=false;
            for(float dx:{0.f,1.f,-1.f,2.f,-2.f})for(float dz:{0.f,1.f,-1.f,2.f,-2.f})for(float up:{1.f,3.f}) {
                SurfaceHit floor;if(in || !r.gameplayCollision().ground(at+Vec3(dx,up,dz),up+6,&floor) || !tryPlace(r,floor.point,Vec3(0,0,-1)))continue;
                r.player.heal(1e6f);frames(r,.3f);in=events::inside(*place,r.player.position());
            }
            const float hung=A.actors[n].home.y;float low=hung;bool blow=false;
            for(int i=0;i<30*15 && !blow;++i) {
                r.player.heal(1e6f);frame(r);low=std::fmin(low,actorFeet(&A,n).y);
                blow=A.npc_attacks.phase(n)==NpcAttackPhase::Attacking;
            }
            const Vec3 now=actorFeet(&A,n)-r.player.position();
            fell+=low<hung-.5f;struck+=blow;
            std::printf("SLIME %u in=%d held=%d fell %.1f m struck=%d, %.1f m off %.1f up, state %d\n",1000100+k,in,A.actors[n].held,hung-low,blow,
                        std::hypot(now.x,now.z),now.y,int(A.enemy_ai[enemyAiForActor(&A,n)].controller.state()));
        }
        std::printf("SLIMES fell=%u struck=%u of 8\n",fell,struck);
    }
    // The Pisacas of the Archives' prison wait until the alarm sounds (event 11705110, flag 61700105); then they fight.
    static void alarm(const char* root) {
        unsigned roused=0,struck=0,living=0;
        for(uint32_t key=1700110;key<1700120;++key) {
            auto b=boot(root,"m17_00_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());REQUIRE(p.setFlag(61700105));});
            auto& r=*b->r;auto& A=r.map_.actors;int n=0;while(n<A.actor_count && A.actors[n].progression_key!=key)++n;
            if(n==A.actor_count || A.actors[n].dead)continue;
            ++living;const Vec3 rest=A.actors[n].rest();
            if(!lizardPlace(r,rest,2.5f) && !inItsView(r,A.actors[n])){std::printf("PISACA %u: no place\n",key);continue;}
            bool blow=false,asked=false;
            for(int i=0;i<30*20 && !blow;++i) {
                r.player.heal(1e6f);frame(r);blow=A.npc_attacks.phase(n)==NpcAttackPhase::Attacking;
                asked|=A.enemy_ai[enemyAiForActor(&A,n)].event_request[0]==1;
            }
            roused+=asked;struck+=blow;
            std::printf("PISACA %u alarm=%d struck=%d state %d\n",key,asked,blow,int(A.enemy_ai[enemyAiForActor(&A,n)].controller.state()));
        }
        std::printf("ALARM living=%u roused=%u struck=%u\n",living,roused,struck);REQUIRE(living && struck);
    }
    // The giant cats of the Darkroot woods fight only who stands in their clearing (regions 1202730, 1202731 of their script).
    static void clearing(const char* root) {
        auto b=boot(root,"m12_00_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& A=r.map_.actors;int n=0;while(n<A.actor_count && A.actors[n].progression_key!=1200350)++n;REQUIRE(n<A.actor_count);
        const Vec3 nest=region(*b,1202732);bool stands=false;
        // They sleep on the ledge above it: the first has to notice somebody before its face, then follows down.
        frames(r,60);const Vec3 home=actorGround(&A,n);const float yaw=A.actors[n].home_yaw;const Vec3 face(std::sin(yaw),0,std::cos(yaw));
        for(float off:{2.5f,3.5f,1.8f})if(!stands)stands=tryPlace(r,home+face*off+Vec3(0,.3f,0),face*-1.f);
        const auto& ai=A.enemy_ai[enemyAiForActor(&A,n)];int seen=0;
        for(;seen<150 && ai.controller.state()!=HollowAiState::Tactic;++seen){r.player.heal(1e6f);frame(r);}
        std::printf("CLEARING placed %d, state %d after %d frames\n",stands,int(ai.controller.state()),seen);
        REQUIRE(stands);stands=false;
        for(float off:{4.f,6.f,8.f,10.f})if(!stands)stands=lizardPlace(r,nest,off);
        REQUIRE(stands);bool blow=false;int i=0;
        for(;i<30*40 && !blow;++i){r.player.heal(1e6f);frame(r);blow=A.npc_attacks.phase(n)==NpcAttackPhase::Attacking;}
        const Vec3 at=actorGround(&A,n),p=r.player.position();
        std::printf("CLEARING cat struck=%d after %.1f s, cat (%.1f %.1f %.1f) player (%.1f %.1f %.1f)\n",blow,double(i)/30,at.x,at.y,at.z,p.x,p.y,p.z);
        REQUIRE(blow);
    }
    static bool inTheOpen(GameRuntime& r,Vec3 at) {
        const Vec3 feet=r.player.position(),gap=at+Vec3(0,.5f,0)-(feet+Vec3(0,1.4f,0));SurfaceHit wall;
        for(int i=0;i<10;++i)r.player.update({},0,1.f/30,&r.gameplayCollision());
        return length(r.player.position()-feet)<.03f && !r.gameplayCollision().raycast(feet+Vec3(0,1.4f,0),normalize(gap),length(gap)-.4f,&wall);
    }
    static bool lizardPlace(GameRuntime& r,Vec3 at,float off) {  // about `off` metres (x0.5..1.4) from `at`, on the first of 8 bearings with ground
        for(float f:{1.f,.8f,1.2f,.65f,1.4f,.5f})for(int k=0;k<8;++k) {
            const Vec3 d(std::sin(k*.785398f),0,std::cos(k*.785398f));
            for(float up:{.3f,1.5f,4.f})
                if(tryPlace(r,at+d*off*f+Vec3(0,up,0),d*-1.f) && std::fabs(r.player.position().y-at.y)<3 && length(r.player.position()-(at+d*off*f))<1.5f &&
                   (off>20 || inTheOpen(r,at)))return true;  // from afar nobody needs to see it
        }
        return false;
    }
    static void lizards(const char* root,const char* map) {
        const auto living=[](Boot& b,std::vector<int>& out) {
            auto& A=b.r->map_.actors;
            for(int i=0;i<A.actor_count;++i)if(!std::strcmp(A.models[A.actors[i].model].name,"c3300") && A.actors[i].aliveForGameplay())out.push_back(i);
        };
        std::vector<int> all;int fled=0;
        {auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});living(*b,all);}
        std::printf("lizard %s: %d of them\n",map,int(all.size()));
        for(int n:all) {
            auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;Actor& a=A.actors[n];
            const Vec3 rest=a.rest();
            // Awake, with the player 6 m away; its flight is watched without a touch.
            if(!lizardPlace(r,rest,6)){std::printf("lizard %d: no place to stand\n",n);continue;}
            for(int i=0;i<300 && !a.ch;++i){whole(r);frame(r);}
            REQUIRE(a.ch);
            const uint32_t souls=p.souls();const unsigned held=goods(p);float far=0;int gone=-1;
            for(int i=0;i<90*30 && gone<0;++i) {
                whole(r);
                if(i%15==0) {  // within sight, never closer than 4 m
                    CharTransform t;const Vec3 now=A.world.getTransform(a.ch,&t)?t.position:rest;
                    const float d=length(r.player.position()-now);
                    if(d>9 || d<4)lizardPlace(r,now,6);
                }
                frame(r);
                CharTransform t;if(a.ch && A.world.getTransform(a.ch,&t))far=std::max(far,length(Vec3(t.position.x-rest.x,0,t.position.z-rest.z)));
                if(!a.visit_enabled)gone=i;
                CharTransform look;
                if(i==60 && a.ch && far<1 && A.world.getTransform(a.ch,&look)) {  // it may look the other way
                    const float yaw=2*std::atan2(look.rotation[1],look.rotation[3]);const Vec3 d(std::sin(yaw),0,std::cos(yaw));
                    for(float off:{6.f,5.f,4.2f,3.2f,2.5f})if(tryPlace(r,look.position+d*off+Vec3(0,.3f,0),d*-1.f))break;
                }
            }
            std::printf("lizard %d: ran %.1f m from its rest point, gone after %.1f s, souls +%u items +%d\n",n,far,gone<0?-1.f:gone/30.f,unsigned(p.souls()-souls),int(goods(p))-int(held));
            REQUIRE(gone>=0);
            REQUIRE(far>2);                       // it ran, it did not vanish in place
            REQUIRE(p.souls()==souls && goods(p)==held);  // no loot for a flight
            // Still gone after the player goes 100 m away and returns.
            bool away=false;
            for(float d:{100.f,80.f,60.f})if(!away)away=lizardPlace(r,rest,d);
            REQUIRE(away);frames(r,3);
            REQUIRE(lizardPlace(r,rest,6));frames(r,3);
            std::printf("lizard %d: after 100 m away and back visit=%d dead=%d\n",n,int(a.visit_enabled),int(a.dead));
            REQUIRE(!a.visit_enabled && !a.dead==true && p.souls()==souls && goods(p)==held);
            ++fled;
        }
        if(!all.empty()) {  // one killed instead: its reward comes
            auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;
            const int n=all[0];Actor& a=A.actors[n];
            REQUIRE(lizardPlace(r,a.rest(),3));
            for(int i=0;i<300 && !a.ch;++i){whole(r);frame(r);}
            REQUIRE(a.ch);frames(r,1);
            const uint32_t souls=p.souls();const unsigned held=goods(p);
            receiveNpcBlow(&A,n,1e6f,NpcFlinch::Heavy,p,r.gameplayCollision());
            frames(r,5);
            std::printf("lizard kill: dead=%d souls +%u items +%d\n",int(a.dead),unsigned(p.souls()-souls),int(goods(p))-int(held));
            REQUIRE(a.dead && (p.souls()>souls || goods(p)>held));
        }
        std::printf("lizard %s: %d fled: PASS\n",map,fled);
    }
    static void hunters(const char* root) {
        auto b=boot(root,kForest,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;const auto& A=r.map_.actors;
        frames(r,1);
        for(int32_t e:kHunters) {
            visit(*b,e,1.6f,false);frames(r,3);
            std::printf("hunter %ld: model=%s awake=%d player hp=%.0f\n",long(e),A.models[actor(*b,e).model].name,bool(actor(*b,e).ch),r.player.health());
            REQUIRE(actor(*b,e).ch);r.player.heal(r.player.maxHealth());
        }
        int persons=0;
        for(int i=0;i<A.model_count;++i)if(A.models[i].name[0]=='n') {
            if(A.models[i].residency_unit<0)std::printf("%s has no unit\n",A.models[i].name);
            REQUIRE(A.models[i].residency_unit>=0);++persons;
        }
        std::printf("hunters: %d persons, %d units: PASS\n",persons,A.residency.count);
    }
    // Enemies of `map` on the way down to a player below the ledge they stand on: a way with a drop and none without. Each that starts
    // walking must land on a floor, neither lost under the world nor killed by a fall that spares it, and come close to the player.
    static void ledges(const char* root,const char* map) {
        auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& A=r.map_.actors;frames(r,1);
        unsigned dropping=0,places=0,fell=0,came=0,died=0;bool lost=false;std::string models;
        for(int n=0;n<A.enemy_ai_count && fell<24;++n) {
            const int i=A.enemy_ai[n].actor;auto& a=A.actors[i];
            NavFilter ways=enemyWays(a);
            if(!ways.allow_drop || !a.aliveForGameplay() || a.interaction_only || a.untouchable)continue;
            ++dropping;const Vec3 home=a.rest();NavFilter flat_ways=ways;flat_ways.allow_drop=false;
            NavLocateResult from;if(locateOnNavmesh(r.map_.navmesh,home,2,4,.5f,ways,&from)==NavLocate::None)continue;
            for(int k=0;k<24;++k) {
                const float turn=k*.785398f,off=4+4*float(k/8);NavLocateResult found;auto path=std::make_unique<NavPath>();
                const Vec3 at=home+Vec3(std::sin(turn)*off,-2.5f,std::cos(turn)*off);
                if(locateOnNavmesh(r.map_.navmesh,at,2.5f,5.5f,0,ways,&found)==NavLocate::None)continue;
                const NavPoint to=found.point;
                if(home.y-to.pos.y<1.2f || home.y-to.pos.y>8)continue;
                if(r.map_.nav_query.findPath(from.point,to,ways,path.get())!=NavStatus::Success || path->partial || path->length>40)continue;
                if(r.map_.nav_query.findPath(from.point,to,flat_ways,path.get())==NavStatus::Success && !path->partial)continue;
                ++places;
                if(!tryPlace(r,to.pos,home-to.pos) || flat(r.player.position()-to.pos)>1)continue;
                for(int f=0;f<300 && !a.ch;++f){whole(r);frame(r);}
                if(!a.ch || !a.aliveForGameplay())break;
                A.world.setPosition(a.ch,home);DeferredLog log;bool falls=false,near=false;float low=home.y;
                for(int f=0;f<30*20 && !near && a.aliveForGameplay();++f) {
                    whole(r);frame(r);CharTransform t;if(!a.ch || !A.world.getTransform(a.ch,&t))break;
                    falls|=A.enemy_ai[n].fall.active;low=std::fmin(low,t.position.y);
                    near=falls && !A.enemy_ai[n].fall.active && length(t.position-r.player.position())<5;
                }
                if(!falls)continue;
                ++fell;came+=near;died+=!a.aliveForGameplay();
                if(low<home.y-20)lost=true;
                if(models.find(A.models[a.model].name)==std::string::npos)models+=std::string(" ")+A.models[a.model].name;
                if(!near)std::printf("%s entity=%ld fell from (%.1f %.1f %.1f) low=%.1f: alive=%d, not near\n",A.models[a.model].name,long(a.progression_key),home.x,home.y,home.z,low,a.aliveForGameplay());
                break;
            }
        }
        std::printf("%s ledges: %u may drop, %u places below them, %u fell, %u came near, %u died:%s\n",map,dropping,places,fell,came,died,models.c_str());
        REQUIRE(!lost);
    }
    // The three great cats of the wood (event 11205180): two sleep until the first has lost most of its health, then each of the
    // three finds its way down to the player, and all of them keep the place below the ledge as their home.
    static void cats(const char* root) {
        constexpr int32_t kCats[]={1200350,1200351,1200352},kNest=1202732;
        auto b=boot(root,kForest,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& A=r.map_.actors;frames(r,1);
        const Vec3 nest=region(*b,kNest);
        for(int32_t e:kCats){const Vec3 at=actor(*b,e).rest();std::printf("cat %ld at (%.1f %.1f %.1f), nest %.1f m away, %.1f m lower\n",long(e),at.x,at.y,at.z,flat(at-nest),at.y-nest.y);}
        // It sees the player on its ledge, and then below it, where the three fight (the middle of region 1202730).
        const Vec3 middle(199.5f,-18.4f,176.7f);
        REQUIRE(visit(*b,kCats[0],6,false));frames(r,.5f);
        // A place of the clearing, from the middle outwards, that the cat sees: it notices a player who shows up below its ledge.
        const auto below=[&](int32_t e) {
            const Vec3 rest=actor(*b,e).rest();
            for(int k=0;k<6*121;++k) {
                const int x=k%121%11-5,z=k%121/11-5;if(std::max(std::abs(x),std::abs(z))!=k/121)continue;
                const Vec3 at=middle+Vec3(float(x)*4,1.5f,float(z)*4);SurfaceHit wall;
                if(!tryPlace(r,at,rest-at) || std::fabs(r.player.position().y-middle.y)>3)continue;
                const Vec3 eye=rest+Vec3(0,1.2f,0),way=r.player.position()+Vec3(0,1.2f,0)-eye;
                if(length(way)<38 && !r.gameplayCollision().raycast(eye,way*(1/length(way)),length(way),&wall)) {
                    std::printf("cat %ld can see (%.1f %.1f %.1f)\n",long(e),r.player.position().x,r.player.position().y,r.player.position().z);return true;
                }
            }
            return false;
        };
        REQUIRE(below(kCats[0]));
        const auto reaches=[&](int32_t e,float seconds) {
            float nearest=1e9f;DeferredLog log;
            for(int f=0;f<int(seconds*30);++f) {
                whole(r);frame(r);nearest=std::fmin(nearest,length(feet(*b,e)-r.player.position()));
                if(nearest<4.5f){std::printf("cat %ld is there after %.1f s, health %.0f\n",long(e),f/30.f,actor(*b,e).health);return true;}
            }
            const Vec3 at=feet(*b,e);std::printf("cat %ld stays %.1f m away at (%.1f %.1f %.1f)\n",long(e),nearest,at.x,at.y,at.z);return false;
        };
        REQUIRE(reaches(kCats[0],40));
        for(int i=1;i<3;++i)REQUIRE(length(feet(*b,kCats[i])-actor(*b,kCats[i]).rest())<1);   // asleep
        auto& first=actor(*b,kCats[0]);first.health=first.max_health*.39f;
        for(int i=1;i<3;++i)REQUIRE(reaches(kCats[i],60)); // seen from its ledge or not: it goes to its new nest and finds the player there
        std::printf("cats: PASS\n");
    }
    // Beside `a`, `off` metres before (or behind) it and looking at it.
    static bool face(GameRuntime& r,const Actor& a,float off) {
        CharTransform t;if(!a.ch || !r.map_.actors.world.getTransform(a.ch,&t))return false;
        const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);const Vec3 out=Vec3(std::sin(yaw),0,std::cos(yaw))*off;
        for(int k=0;k<8;++k) {  // no rim: a player who stands on one falls off during the throw
            SurfaceHit floor;const Vec3 at=t.position+out+Vec3(std::sin(k*.785398f),0,std::cos(k*.785398f))*.7f;
            if(!r.gameplayCollision().ground(at+Vec3(0,.5f,0),1.f,&floor))return false;
        }
        return tryPlace(r,t.position+out,out*-1.f) && std::fabs(r.player.position().y-t.position.y)<.4f;
    }
    // Runs the pair to its end: how often it hurt, or 0 when it never let go.
    static unsigned throwEnds(Boot& b,Actor& a) {
        auto& A=b.r->map_.actors;const uint32_t hits=A.hits;
        for(int i=0;i<300 && A.critical.active();++i){whole(*b.r);frame(*b.r);}
        return A.critical.active() || a.critical_reserved || A.combat.reserved(a.combat) || A.combat.reserved(A.player_combat)?0:A.hits-hits;
    }
    // Every model of the map that ThrowParam names: a backstab, then a parry of its own attack and the riposte.
    static void criticals(const char* root,const char* map) {
        constexpr uint32_t kSword=202000,kShield=1401000;
        auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& A=r.map_.actors;const auto& stats=b->persistent.progression.stats();DeferredLog log;
        const auto& col=r.gameplayCollision();const auto& query=r.map_.col_query;
        const auto stab=[&]{return startPlayerBackstab(&A,r.player,kSword,kShield,stats,query,col);};
        const auto riposte=[&]{return startPlayerRiposte(&A,r.player,kSword,kShield,stats,query,col);};
        frames(r,1);unsigned models=0,missing=0;
        for(int m=0;m<A.model_count;++m) {
            const char* name=A.models[m].name;if(m==A.player_model || (name[0]!='c' && name[0]!='n') || !std::strncmp(name,"c0000",5))continue;
            const uint32_t id=name[0]=='c'?uint32_t(std::strtoul(name+1,nullptr,10)):0;
            const bool back=backstabSource(id),front=riposteSource(id);if(!back && !front)continue;
            unsigned stabbed=0,riposted=0,parried=0,tried=0;const char* why="nobody free";
            for(int i=0;i<A.actor_count && tried<8 && (stabbed==0 || (front && riposted==0));++i) {
                auto& a=A.actors[i];if(a.model!=m || !a.aliveForGameplay() || a.interaction_only)continue;
                ++tried;why="no place";if(!tryPlace(r,a.rest()+Vec3(0,.3f,0),Vec3(0,0,1)))continue;
                for(int k=0;k<300 && !a.ch;++k){whole(r);frame(r);}
                frame(r);why=!a.ch?"asleep":!a.aliveForGameplay()?"dead":!A.combat.enabled(a.combat)?"untouchable":"busy";
                if(!a.ch || !a.aliveForGameplay() || !A.combat.enabled(a.combat) || A.critical.active())continue;
                why="no room behind";
                const auto h=A.world.animation(a.ch);const auto& c=A.models[m].data;AnimPlayParams once;once.loop=AnimLoop::Once;
                // Turned until there is room beside it: a step or a wall in the way of the pair refuses the throw.
                for(int turn=0;turn<8 && back && !stabbed;++turn) {
                    A.world.setYaw(a.ch,turn*.785398f);if(!face(r,a,-1))continue;
                    REQUIRE(!riposte());REQUIRE(A.anim.play(h,animationIndex(c,0),once));const float before=a.health;
                    if(stab()){stabbed=throwEnds(*b,a);REQUIRE(stabbed==1 && a.health<before);}
                }
                if(!front || riposted || a.dead)continue;
                a.health=a.max_health;a.react=0;
                int swing=-1;float window=0;
                for(int k=0;k<a.attack_count && swing<0;++k) {
                    const int clip=animationIndex(c,a.attack_clips[k]);const dsf::TaeEvent* e=clip<0?nullptr:characterClipEvents(c,uint32_t(clip));
                    for(uint32_t n=0;e && n<c.anims[clip].event_count;++n) {
                        int32_t flag=0;if(e[n].type || e[n].param_size<4)continue;
                        std::memcpy(&flag,e[n].params,4);if(flag==5){swing=clip;window=.5f*(e[n].start+e[n].end);break;}  // a single frame
                    }
                }
                why="no parry window";if(swing<0)continue;
                why="no room before";if(!face(r,a,1)) {
                    int turn=0;
                    for(;turn<8;++turn){A.world.setYaw(a.ch,turn*.785398f);if(face(r,a,1))break;}
                    if(turn==8)continue;
                }
                why="refused";
                REQUIRE(!stab() && !riposte());REQUIRE(A.anim.play(h,swing,once));
                REQUIRE(startPlayerParry(&A,r.player,kSword,kShield,stats));
                const float before=a.health;
                for(float t=.05f;t<.6f && !a.parried_clip;t+=.05f){REQUIRE(A.anim.seek(h,window));A.player_time=t;updatePlayerParry(&A,r.player,col);
                    applyHits(&A,&r.player,b->persistent.progression,col,0,&log);log.flush();}
                if(!a.parried_clip){r.player.cancelAction(r.player.actionClipId());continue;}
                ++parried;REQUIRE(a.parried_clip%10000==2100 && a.health==before);
                REQUIRE(!stab());REQUIRE(A.anim.seek(h,1.9f) && !riposte() && A.anim.seek(h,.3f)); // the clip's SpEffect 30 ends at 1.83 s
                if(riposte()){riposted=throwEnds(*b,a);REQUIRE(riposted==1 && a.health<before);}
            }
            ++models;const bool ok=(!back || stabbed) && (!front || riposted);
            // Where the place has no room for the pair, or its attack no moment to parry, nothing is said about the model.
            missing+=!ok && !std::strcmp(why,"refused");
            std::printf("critical %s %s: backstab %s parry %s riposte %s tried %u%s%s\n",map,name,back?stabbed?"yes":"NO":"-",
                        front?parried?"yes":"NO":"-",front?riposted?"yes":"NO":"-",tried,ok?"":"  <-- ",ok?"":why);
        }
        std::printf("criticals %s: %u models, %u unproven: %s\n",map,models,missing,missing?"FAIL":"PASS");
        REQUIRE(!missing);
    }
    // The cards of the map's flip books (effects.dfx) that `entity` switches, and how many of them burn now.
    struct Cards { unsigned placed=0,lit=0; Vec3 at; };
    static Cards cards(Boot& b,const char* root,const char* map,int32_t entity) {
        visuals::EffectsData d;Cards n;
        REQUIRE(visuals::loadEffects((std::string(root)+"/maps/"+map+"/effects.dfx").c_str(),&d)==LoadError::None);
        for(uint32_t i=0;i<d.placed_count;++i) {
            const auto& row=d.placed[i];Vec3 at(row.position[0],row.position[1],row.position[2]);
            if(row.entity!=uint32_t(entity))continue;
            ++n.placed;
            if(b.script().effectShown(row,d.books[row.book].source,&at)){++n.lit;n.at=at;}
        }
        visuals::freeEffects(&d);
        return n;
    }
    // Strikes the character, whose health is almost gone, until it falls.
    static void fell(Boot& b,int32_t entity) {
        auto& r=*b.r;Actor& a=actor(b,entity);
        for(int k=0;k<40 && !a.dead;++k) {
            r.player.heal(r.player.maxHealth());
            if(!visit(b,entity,1.6f,false))visit(b,entity,2.4f,false);
            a.health=std::min(a.health,20.f);
            frame(r,KEY_R);frame(r,0,KEY_R);frames(r,1.2f);
        }
        REQUIRE(a.dead);frames(r,4);
    }
    // Stands at the place, on any side with a floor, where the script offers its action button.
    static bool offered(Boot& b,const Vec3& at) {
        for(int k=0;k<16;++k) {
            const Vec3 side(std::sin(k*.3926991f),0,std::cos(k*.3926991f));
            if(!tryPlace(*b.r,at+side*.4f+Vec3(0,.3f,0),side*-1.f))continue;
            frame(*b.r);if(hint(b))return true;
        }
        return false;
    }
    // The two sealed doors of the forest glow at a point of theirs until the player opens them; one asks for the crest. An
    // opened one stays dark in the next life. The light on a lift burns while it rides, and rides with it.
    static void lights(const char* root) { seals(root);liftLight(root);std::puts("lights: PASS"); }
    static void seals(const char* root) {
        auto b=boot(root,kForest,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());REQUIRE(p.add(2002,1));});
        frames(*b->r,1);
        const auto glow=[&](int32_t door){return cards(*b,root,kForest,door);};
        for(int k=0;k<2;++k) {
            const int32_t door=1201000+10*k;const auto& row=b->script().data().objects[b->script().data().object(door)];
            const Cards on=glow(door);
            std::printf("seal %d: cards=%u lit=%u at (%.2f %.2f %.2f), its door at (%.2f %.2f %.2f)\n",k,on.placed,on.lit,on.at.x,on.at.y,on.at.z,
                        row.position[0],row.position[1],row.position[2]);
            const Vec3 off=on.at-Vec3(row.position[0],row.position[1],row.position[2]);
            REQUIRE(on.placed==1 && on.lit==1 && off.y>.3f && off.y<4 && std::hypot(off.x,off.z)<3);
            REQUIRE(offered(*b,region(*b,1202500+k)));
            frame(*b->r,KEY_B);frames(*b->r,1);
            REQUIRE(b->r->player.actionClipId()==7114);
            frames(*b->r,6);
            REQUIRE(!glow(door).lit && b->script().object(door)->clip==1);
        }
        die(*b);frames(*b->r,1);
        for(int k=0;k<2;++k)REQUIRE(!glow(1201000+10*k).lit && b->script().object(1201000+10*k)->clip==1);
    }
    static void liftLight(const char* root) {
        constexpr int32_t kLift=1211010;
        auto b=boot(root,"m12_01_00_00",nullptr,[](ProgressionState&){});
        noEnemies(*b->r);
        visuals::PlacedEffect row{};row.entity=kLift;row.dummy=191;Vec3 at;
        const auto lit=[&]{return b->script().effectShown(row,120029,&at);};
        frames(*b->r,1);REQUIRE(!lit());
        place(*b->r,region(*b,1212110)+Vec3(0,.3f,0),Vec3(0,0,1));
        int burnt=0,k=0;float low=1e9f,high=-1e9f;
        for(;k<30*20 && (!burnt || lit());++k) {
            frame(*b->r);
            if(lit()){++burnt;low=std::min(low,at.y);high=std::max(high,at.y);}
        }
        std::printf("light of a lift: burnt %.1f s, from %.2f to %.2f m\n",burnt/30.f,low,high);
        REQUIRE(burnt>=100 && !lit() && high-low>20 && !b->script().effectShown(row,120020,&at));
    }
    // The golden golem's model holds two captives; the script of each map shows its own one.
    static void golems(const char* root) { golem(root,kForest,1200200,11200801,0);golem(root,"m17_00_00_00",1700500,1541,1); }
    static void golem(const char* root,const char* map,int32_t entity,uint32_t flag,unsigned captive) {
        auto b=boot(root,map,nullptr,[&](ProgressionState& p){REQUIRE(p.setFlag(flag));});
        auto& A=b->r->map_.actors;
        frames(*b->r,1);
        REQUIRE(here(*b,entity));if(!actor(*b,entity).ch)visit(*b,entity,3,false);
        const Actor& a=actor(*b,entity);REQUIRE(a.ch);
        const auto& body=A.models[a.model].data;unsigned groups[2]{},unnumbered=0;
        for(uint32_t i=0;i<body.material_count;++i) {
            const auto& m=body.materials[i];
            if(m.reserved==1 || m.reserved==2)++groups[m.reserved-1];
            unnumbered+=m.name[0]=='#' && !m.reserved;
        }
        std::printf("golem of %s: mask=%08lx captives of %u and %u materials, always drawn: %u\n",map,(unsigned long)A.world.displayMask(a.ch),
                    groups[0],groups[1],unnumbered);
        REQUIRE(A.world.displayMask(a.ch)==(1u<<31|1u<<captive) && groups[0] && groups[1] && !unnumbered);
    }
    // The hydra is dead: the golem holds a princess. Freed, she lies on the ground, takes thanks and leaves one of four
    // signs; there she sells, and the dress of the lake is hers no more.
    static void dusk(const char* root) {
        constexpr int32_t kGolem=1200200,kPrincess=6050,kCalled=6051,kSigns=1203100,kPlaces=1202000,kDress=1201600;
        auto b=boot(root,kForest,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());p.addSouls(60000);REQUIRE(p.setFlag(11200801));});
        auto& r=*b->r;auto& p=b->persistent.progression;auto& talk=r.map_.npc_talk;
        const auto signs=[&]{unsigned n=0;for(int i=0;i<4;++i)n+=cards(*b,root,kForest,kSigns+i).lit;return n;};
        frames(r,1);
        REQUIRE(here(*b,kGolem) && !here(*b,kPrincess) && p.flag(1120) && !signs());
        for(int i=0;i<4;++i)REQUIRE(cards(*b,root,kForest,kSigns+i).placed==1);
        fell(*b,kGolem);
        const Vec3 at=feet(*b,kPrincess);SurfaceHit floor;
        REQUIRE(floorBelow(*b,at+Vec3(0,.5f,0),&floor));
        std::printf("princess: %.2f over the floor, clip=%u\n",at.y-floor.point.y,unsigned(clipOf(*b,actor(*b,kPrincess))));
        REQUIRE(here(*b,kPrincess) && p.flag(1121) && !p.flag(1120));
        visit(*b,kPrincess,1.4f);frames(r,1);
        int who=speaker(*b,kPrincess);
        REQUIRE(talk.offered()==who);talk.talkTo(who);frame(r);
        unsigned lines=listen(*b,who);const auto& asks=talk.machine(unsigned(who));
        REQUIRE(asks.window()==events::TalkMachine::Window::Dialog);
        act(*b,ui::UIActionType::DialogueChoice,0);frame(r);lines+=listen(*b,who);frames(r,14);
        std::printf("princess: lines=%u, gone=%d, signs=%u\n",lines,!here(*b,kPrincess),signs());
        REQUIRE(lines>3 && !here(*b,kPrincess) && p.flag(1122) && signs()==1);
        int which=0;while(!b->script().flag(uint32_t(11200210+which)))REQUIRE(++which<4);
        REQUIRE(cards(*b,root,kForest,kSigns+which).lit==1 && b->script().treasureLeft(treasureAt(*b,kDress))==false);
        REQUIRE(offered(*b,region(*b,kPlaces+which)));
        frame(r,KEY_B);frames(r,1);
        REQUIRE(!signs());                                  // used: it goes at once, she comes five seconds later
        frames(r,14);
        who=speaker(*b,kCalled);
        REQUIRE(here(*b,kCalled) && p.flag(1123) && !signs());
        buyFrom(*b,kCalled,2200,2299);
        REQUIRE(b->script().object(kDress)->present && b->script().treasureLeft(treasureAt(*b,kDress)));
        std::printf("dusk: sign %d: PASS\n",which);
    }
    // Stands where the character offers to talk; some sit above the floor. Returns the speaker's number.
    static int approach(Boot& b,int32_t entity) {
        auto& r=*b.r;const auto& talk=r.map_.npc_talk;const int who=speaker(b,entity);
        visit(b,entity,1.6f,false);
        const Vec3 at=feet(b,entity),f=facing(b,entity);
        for(float off=.6f;off<3.6f;off+=.4f)for(int k=0;k<16;++k)for(float up=1.5f;up>-6.f;up-=1.f) {
            const float turn=float(k%2?(k+1)/2:-(k/2))*.3926991f;
            const Vec3 d(f.x*std::cos(turn)+f.z*std::sin(turn),0,f.z*std::cos(turn)-f.x*std::sin(turn));
            if(!tryPlace(r,at+d*off+Vec3(0,up,0),d*-1.f))continue;
            for(int n=0;n<4;++n)frame(r);
            if(talk.offered()==who)return who;
        }
        std::fprintf(stderr,"%ld offers no talk\n",long(entity));REQUIRE(false);
    }
    // Talks and says yes to every question until a list opens or nothing more is said (an oath is five seconds of
    // silence); `each` looks at every frame.
    template<class Each> static void agree(Boot& b,int who,Each each) {
        auto& r=*b.r;const auto& m=r.map_.npc_talk.machine(unsigned(who));
        r.map_.npc_talk.talkTo(who);frame(r);
        for(int silence=0;silence<30*6;silence=m.engaged()?0:silence+1) {
            each();
            if(m.line())act(b,ui::UIActionType::DialogueAdvance);
            else if(m.window()==events::TalkMachine::Window::Dialog)act(b,ui::UIActionType::DialogueChoice,0);
            else if(m.window()==events::TalkMachine::Window::List)return;
            frame(r);
        }
    }
    // Strikes the character until it is a friend no more.
    static void provoke(Boot& b,int32_t entity) {
        auto& r=*b.r;Actor& a=actor(b,entity);int swings=0;
        for(;swings<20 && a.friendly;++swings){visit(b,entity,1.1f);frame(r,KEY_R);frame(r,0,KEY_R);frames(r,1.4f);}
        std::printf("%ld hostile: swings=%d hp=%.0f/%.0f\n",long(entity),swings,a.health,a.max_health);
        REQUIRE(!a.friendly && a.health>0);
    }
    // The cat's covenant: the player takes the oath, has the message and the ring, and the forest is on their side. A blow
    // against one of its hunters ends that; the pardoner of the Parish sells forgiveness, and the cat listens again.
    static void covenant(const char* root) {
        constexpr int32_t kCat=6380,kShiva=6310,kGuard=6420,kPardoner=6370,kForgive=15000165;
        constexpr uint32_t kOath=848,kMember=857,kSwears=7905;
        const uint32_t ring=inventoryKey(ItemKind::Accessory,103);
        ProgressionState::Snapshot kept;
        {
            auto b=boot(root,kForest,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto& p=b->persistent.progression;
            frames(r,1);
            REQUIRE(!here(*b,kShiva) && !here(*b,kGuard) && !p.covenant() && !p.quantity(ring));
            for(int32_t e:kHunters)REQUIRE(!actor(*b,e).friendly);
            const int who=approach(*b,kCat);const auto& m=r.map_.npc_talk.machine(unsigned(who));
            int swears=0;bool faced=false,told=false;
            agree(*b,who,[&]{
                if(p.flag(kOath) && r.player.actionClipId()==kSwears){++swears;faced|=events::flatDot(events::flatUnit(feet(*b,kCat)-r.player.position()),Vec3(-std::sin(r.player.yaw()),0,-std::cos(r.player.yaw())))>.9f;}
                told|=swears && !p.flag(kOath) && m.window()==events::TalkMachine::Window::Dialog;
            });
            std::printf("oath: covenant=%u frames of the clip=%d faced=%d told=%d ring=%u\n",p.covenant(),swears,faced,told,p.quantity(ring));
            REQUIRE(p.covenant()==7 && p.flag(kMember) && !p.flag(kOath) && swears>=30*4 && faced && told && p.quantity(ring)==1);
            frames(r,1);
            REQUIRE(here(*b,kShiva) && here(*b,kGuard) && actor(*b,kShiva).friendly && actor(*b,kGuard).friendly);
            for(int32_t e:kHunters)REQUIRE(actor(*b,e).friendly);
            provoke(*b,kHunters[0]);frames(r,1);
            std::printf("betrayal: covenant=%u flags 742=%d 746=%d 857=%d 1712=%d\n",p.covenant(),p.flag(742),p.flag(746),p.flag(kMember),p.flag(1712));
            REQUIRE(!p.covenant() && p.flag(742) && p.flag(746) && !p.flag(kMember) && p.flag(1712));
            for(int32_t e:kHunters)REQUIRE(!actor(*b,e).friendly);
            kept=p.snapshot();
        }
        {
            auto b=boot(root,"m10_01_00_00",nullptr,[&](ProgressionState& p){
                REQUIRE(p.restore(kept) && p.enterMap(world_maps::id("m10_01_00_00")) && p.setFlag(11010700));p.addSouls(200000);});
            auto& r=*b->r;auto& p=b->persistent.progression;
            frames(r,1);
            REQUIRE(here(*b,kPardoner) && p.flag(742));
            const int who=approach(*b,kPardoner);const auto& m=r.map_.npc_talk.machine(unsigned(who));
            for(int visits=0;visits<4 && m.window()!=events::TalkMachine::Window::List;++visits) {
                for(int k=0;k<150 && r.map_.npc_talk.offered()!=who;++k)frame(r);
                agree(*b,who,[]{});
            }
            REQUIRE(m.window()==events::TalkMachine::Window::List);
            unsigned entry=0;while(entry<m.entryCount() && m.entry(entry).text!=kForgive)++entry;
            REQUIRE(entry<m.entryCount());
            const uint32_t souls=p.souls();int swears=0;
            pick(*b,entry);frame(r);
            for(int i=0;i<30*20 && m.window()!=events::TalkMachine::Window::List;++i) {
                swears+=r.player.actionClipId()==kSwears;
                if(m.line())act(*b,ui::UIActionType::DialogueAdvance);
                else if(m.window()==events::TalkMachine::Window::Dialog)act(*b,ui::UIActionType::DialogueChoice,0);
                frame(r);
            }
            std::printf("absolution: souls %lu -> %lu, frames of the clip=%d, flags 742=%d 744=%d 746=%d 1710=%d 1712=%d\n",(unsigned long)souls,
                        (unsigned long)p.souls(),swears,p.flag(742),p.flag(744),p.flag(746),p.flag(1710),p.flag(1712));
            REQUIRE(souls-p.souls()==500*p.stats().level && swears>=30*4);
            REQUIRE(!p.flag(742) && !p.flag(744) && !p.flag(746) && p.flag(1710) && !p.flag(1712));
            kept=p.snapshot();
        }
        {
            auto b=boot(root,kForest,nullptr,[&](ProgressionState& p){REQUIRE(p.restore(kept) && p.enterMap(world_maps::id(kForest)));});
            auto& r=*b->r;auto& p=b->persistent.progression;
            frames(r,1);
            const int who=approach(*b,kCat);
            agree(*b,who,[]{});
            std::printf("the cat again: covenant=%u ring=%u\n",p.covenant(),p.quantity(ring));
            REQUIRE(here(*b,kCat) && p.covenant()==7 && p.quantity(ring)==1);
        }
        std::puts("covenant: PASS");
    }
    // The altar of the Parish: the player kneels before it as long as its menu is open, and swears there too.
    static void altar(const char* root) {
        constexpr uint32_t kKneel=7895,kKneeling=7896,kRise=7897,kSwears=7898;
        auto b=boot(root,"m10_01_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment() && p.setFlag(853));});
        auto& r=*b->r;auto& p=b->persistent.progression;auto& talk=r.map_.npc_talk;
        frames(r,1);
        int who=-1;
        for(unsigned i=0;i<talk.count();++i)if(talk.actor(i)<0)who=int(i);
        REQUIRE(who>=0);const auto& m=talk.machine(unsigned(who));
        const auto& place=map_encounter::loaded()->anchors[0];const Vec3 at(place.position[0],place.position[1],place.position[2]);
        for(int k=0;k<16 && talk.offered()!=who;++k) {
            const Vec3 d(std::sin(k*.3926991f),0,std::cos(k*.3926991f));
            if(tryPlace(r,at+d*1.8f,d*-1.f))for(int n=0;n<4;++n)frame(r);
        }
        // Its clips come into memory as the player nears a speaker, 15 m away: a walk of 3 s and more.
        auto& packs=r.map_.actors.weapon_packs;int came=0;
        while(came<60 && !packs.ready(99)){frame(r);++came;}
        std::printf("altar: its clips came in %d frames\n",came);
        REQUIRE(packs.ready(99) && talk.offered()==who);
        talk.talkTo(who);frame(r);
        std::set<uint32_t> seen;
        const auto wait=[&](float seconds){for(int i=0;i<int(seconds*30);++i){frame(r);if(r.player.state()==CharacterState::Acting)seen.insert(r.player.actionClipId());}};
        wait(8);
        std::printf("altar: window=%d clip=%u\n",int(m.window()),unsigned(r.player.actionClipId()));
        REQUIRE(m.window()==events::TalkMachine::Window::List && seen.count(kKneel) && r.player.state()==CharacterState::Acting &&
                r.player.actionClipId()==kKneeling);
        pick(*b,1);
        for(int i=0;i<30*20 && p.covenant()!=3;++i){if(m.window()==events::TalkMachine::Window::Dialog)act(*b,ui::UIActionType::DialogueChoice,0);frame(r);}
        seen.clear();wait(7);
        std::printf("altar: covenant=%u flag 844=%d swore=%d clip=%u\n",p.covenant(),p.flag(844),int(seen.count(kSwears)),unsigned(r.player.actionClipId()));
        REQUIRE(p.covenant()==3 && !p.flag(844) && seen.count(kSwears) && r.player.actionClipId()==kKneeling);
        for(int i=0;i<30*10 && m.engaged();++i){if(m.window()==events::TalkMachine::Window::Dialog)act(*b,ui::UIActionType::DialogueChoice,0);else if(m.window()==events::TalkMachine::Window::List)act(*b,ui::UIActionType::ServiceBack);frame(r);}
        seen.clear();wait(5);
        std::printf("altar: rose=%d state=%d\n",int(seen.count(kRise)),int(r.player.state()));
        REQUIRE(seen.count(kRise) && r.player.state()==CharacterState::Idle);
        // And go again with the distance.
        const Vec3 off=at+Vec3(0,0,60);
        r.player.setStart(off,0,&r.gameplayCollision());frames(r,1);
        REQUIRE(!packs.loaded(99));
        std::puts("altar: PASS");
    }
    // The lift between Firelink and New Londo: both maps run its event, each has the platform, and the border lies at the
    // top.
    static void londoLift(const char* root) {
        constexpr uint32_t kLondo=1600,kDown=11600201;constexpr int32_t kLift=1601200,kLever=11020202;
        const Vec3 deck(-55,0,-50);
        const auto platform=[&](Boot& b){return floorUnder(b,Vec3(deck.x+.9f,-73,deck.z+.9f),70);};
        const auto border=[&](Boot& b) {
            auto& r=*b.r;const auto* s=r.map_.seams.update(r.player.position(),r.gameplayCollision(),&r.map_.player_collision_layers);
            return s?int(s->map):0;
        };
        {   // Firelink, the lift is up: its platform is New Londo's floor.
            auto b=boot(root,"m10_02_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());REQUIRE(p.enterMap(world_maps::Firelink));});
            auto& r=*b->r;const auto& lift=b->script().lift(0);
            frames(r,1);
            const float y=platform(*b);
            std::printf("lift: Firelink, up: part=%d height=%.2f platform=%.2f\n",lift.part,lift.height,y);
            REQUIRE(lift.part>=0 && std::fabs(lift.height-62.5f)<.05f && y>-74.6f && y<-73.8f);
            int map=0;float at=0;
            for(float x=-50;x>=-55 && !map;x-=.1f) {   // from the room's floor onto it
                const float floor=floorUnder(*b,Vec3(x,-73,deck.z+.9f),3);
                if(floor<-1e8f || !tryPlace(r,Vec3(x,floor,deck.z+.9f),Vec3(-1,0,0)))continue;
                map=border(*b);at=x;
            }
            std::printf("lift: Firelink hands the player to %d at x=%.2f\n",map,at);
            REQUIRE(map==int(kLondo));
        }
        {   // Firelink, the lift is down: a shaft, and a lever that calls it.
            auto b=boot(root,"m10_02_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());REQUIRE(p.enterMap(world_maps::Firelink));REQUIRE(p.setFlag(kDown));});
            auto& r=*b->r;const auto& lift=b->script().lift(0);
            frames(r,1);
            REQUIRE(std::fabs(lift.height)<.05f && platform(*b)<-136 && b->script().flag(kDown));
            pull(*b,kLever,lift);
            std::printf("lift: Firelink, called: height=%.2f platform=%.2f down=%d\n",lift.height,platform(*b),b->script().flag(kDown));
            REQUIRE(std::fabs(lift.height-62.5f)<.05f && platform(*b)>-74.6f && !b->script().flag(kDown));
        }
        {   // New Londo: whoever arrives on it goes down, and up again.
            auto b=boot(root,"m16_00_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());REQUIRE(p.enterMap(kLondo));});
            auto& r=*b->r;const auto& d=b->script().data();
            uint32_t k=0;while(k<d.lifts.count && d.objects[d.lifts[k].object].entity!=kLift)++k;
            REQUIRE(k<d.lifts.count);
            const auto& lift=b->script().lift(k);
            frames(r,.2f);noEnemies(r);
            const float top=platform(*b);
            std::printf("lift: New Londo: height=%.2f platform=%.2f\n",lift.height,top);
            REQUIRE(top>-74.6f && tryPlace(r,Vec3(deck.x+.3f,top,deck.z+.3f),Vec3(0,0,1)));
            const auto rides=[&](float want,const char* what) {
                float y=0;
                for(int f=0;f<30*40;++f){r.player.heal(2000);frame(r);if(std::fabs(lift.height-want)<.05f && f>60)break;}
                frames(r,2);y=r.player.position().y;
                std::printf("lift: %s: height=%.2f player y=%.2f grounded=%d down=%d\n",what,lift.height,y,r.player.grounded(),b->script().flag(kDown));
                REQUIRE(std::fabs(lift.height-want)<.05f && r.player.health()>0 && r.player.grounded());
                return y;
            };
            const float low=rides(0,"down");
            REQUIRE(low<-136 && low>-137.5f && b->script().flag(kDown));
            // Off it and on again: the event starts over.
            bool off=false;
            for(int n=0;n<16 && !off;++n) {
                const Vec3 p(deck.x+5.f*std::sin(n*.3926991f),0,deck.z+5.f*std::cos(n*.3926991f));const float y=floorUnder(*b,Vec3(p.x,-135.5f,p.z),3);
                off=y>-1e8f && tryPlace(r,Vec3(p.x,y,p.z),Vec3(0,0,1));
            }
            REQUIRE(off);frames(r,4);
            const float deck_y=floorUnder(*b,Vec3(deck.x+.3f,-135.5f,deck.z+.3f),3);
            REQUIRE(deck_y>-1e8f && tryPlace(r,Vec3(deck.x+.3f,deck_y,deck.z+.3f),Vec3(0,0,1)));
            const float high=rides(62.5f,"up");
            REQUIRE(high>-74.6f && high<-73.8f && !b->script().flag(kDown));
            int map=0;float at=0;
            for(float x=-55;x<=-49 && !map;x+=.1f) {
                const float floor=floorUnder(*b,Vec3(x,-73,deck.z+.9f),3);
                if(floor<-1e8f || !tryPlace(r,Vec3(x,floor,deck.z+.9f),Vec3(1,0,0)))continue;
                map=border(*b);at=x;
            }
            std::printf("lift: New Londo hands the player to %d at x=%.2f\n",map,at);
            REQUIRE(map==int(world_maps::Firelink));
        }
        std::puts("lift Firelink - New Londo: PASS");
    }
    // The way of the Lordvessel: both bells raise the serpent out of Firelink's basin, the vessel makes him offer the way to
    // the Altar, there it is set down, and he takes the player back.
    static void serpent(const char* root) {
        constexpr int32_t kFrampt=6330,kAtAltar=6331,kPool=1021480,kDrained=1021481;constexpr uint32_t kVessel=2510,kPlaced=11800100;
        struct Way final : MapHost {
            char to[16]="";
            bool available(const MapRequest&) override { return true; }
            void suspend() override {}
            void unload() override {}
            bool load(const MapRequest& m) override { std::snprintf(to,sizeof(to),"%s",m.id);return true; }
            bool activate(const MapRequest&) override { return true; }
        } host;
        const auto solid=[](Boot& b,int32_t entity){const int o=b.script().data().object(entity);return o>=0 && b.script().object(entity)->present;};
        // He fills his place: where the player can stand and be spoken to.
        const auto reach=[](Boot& b,int32_t entity) {
            auto& r=*b.r;auto& talk=r.map_.npc_talk;const int who=speaker(b,entity);
            if(!actor(b,entity).ch){r.player.setStart(actor(b,entity).rest()+Vec3(0,.1f,0),0,&r.gameplayCollision());for(int i=0;i<300 && !actor(b,entity).ch;++i)frame(r);}
            const Vec3 at=feet(b,entity);
            for(float off=1.5f;off<7;off+=.5f)for(int k=0;k<16;++k) {
                const Vec3 out(std::sin(float(k)*.3927f),0,std::cos(float(k)*.3927f)),spot=at+out*off;const float y=floorUnder(b,spot+Vec3(0,3,0),6);
                if(y<-1e8f || !tryPlace(r,Vec3(spot.x,y,spot.z),out*-1.f))continue;
                for(int i=0;i<20 && talk.offered()!=who;++i)frame(r);
                if(talk.offered()!=who)continue;
                std::printf("serpent %ld at (%.1f %.1f %.1f) hears from (%.1f %.1f %.1f)\n",long(entity),at.x,at.y,at.z,r.player.position().x,r.player.position().y,r.player.position().z);
                return who;
            }
            std::fprintf(stderr,"nowhere to speak to %ld\n",long(entity));REQUIRE(false);
        };
        // Speaks until the character sends the player away.
        const auto talkAway=[&](Boot& b,int32_t entity,const char* from) {
            auto& r=*b.r;MapManager maps;REQUIRE(maps.request(from) && maps.process(host)==MapChange::Ready);r.maps_=&maps;
            auto& talk=r.map_.npc_talk;const int who=reach(b,entity);unsigned lines=0,talks=0;
            for(int f=0;f<30*60 && !maps.pending();++f) {
                if(talk.offered()==who && !r.ui.dialogueActive()){talk.talkTo(who);++talks;}
                frame(r);lines+=listen(b,who);
                using Window=events::TalkMachine::Window;
                if(talk.active() && talk.machine(unsigned(who)).window()==Window::Dialog)act(b,ui::UIActionType::DialogueChoice,0);  // yes
            }
            std::printf("serpent %ld: flags",long(entity));for(uint32_t f:{821u,823u,831u,1672u,71600005u,71600006u,71600007u,71600010u,71600011u,71600012u,71600013u})std::printf(" %lu=%d",(unsigned long)f,b.script().flag(f));std::puts("");
            std::printf("serpent %ld: talks=%u lines=%u leaves=%d\n",long(entity),talks,lines,maps.pending());
            REQUIRE(maps.pending() && maps.process(host)==MapChange::Ready);r.maps_=nullptr;
        };
        ProgressionState::Snapshot kept;
        // The people of a hand-written map come with it: the bells ring on other maps.
        for(int bells=0;bells<3;++bells) {
            auto b=boot(root,"m10_02_00_00",nullptr,[&](ProgressionState& p){
                REQUIRE(p.initializeKnightEquipment() && p.enterMap(world_maps::Firelink));
                if(bells)REQUIRE(p.setFlag(11010700));if(bells>1)REQUIRE(p.setFlag(11400200));});
            auto& r=*b->r;auto& p=b->persistent.progression;frames(r,1);
            std::printf("serpent: %d bells: here=%d 1640=%d 1641=%d 1642=%d basin=%d drained=%d\n",bells,here(*b,kFrampt),b->script().flag(1640),b->script().flag(1641),
                        b->script().flag(1642),solid(*b,kPool),solid(*b,kDrained));
            REQUIRE(here(*b,kFrampt)==(bells>0) && b->script().flag(uint32_t(1640+bells)));
            REQUIRE(solid(*b,kPool)==(bells<2) && solid(*b,kDrained)==(bells>1));
            if(bells<2)continue;
            // He speaks and asks for nothing that leads away.
            const int who=reach(*b,kFrampt);auto& talk=r.map_.npc_talk;talk.talkTo(who);frame(r);
            const unsigned lines=listen(*b,who);std::printf("serpent: lines=%u\n",lines);REQUIRE(lines>3 && !b->script().flag(820));
            REQUIRE(p.add(inventoryKey(ItemKind::Goods,kVessel),1));frames(r,1);
            std::printf("serpent: with the vessel: 710=%d 1643=%d\n",b->script().flag(710),b->script().flag(1643));
            REQUIRE(b->script().flag(710) && b->script().flag(1643));
            talkAway(*b,kFrampt,"m10_02_00_00");
            std::printf("serpent: sent to %s, 820=%d 822=%d 830=%d\n",host.to,b->script().flag(820),b->script().flag(822),b->script().flag(830));
            REQUIRE(!std::strcmp(host.to,"m18_00_00_00") && !b->script().flag(820) && b->script().flag(822) && b->script().flag(830));
            kept=p.snapshot();
        }
        {
            auto b=boot(root,"m18_00_00_00",nullptr,[&](ProgressionState& p){REQUIRE(p.restore(kept) && p.enterMap(1800));});
            auto& r=*b->r;auto& p=b->persistent.progression;frames(r,1);
            std::printf("altar: here=%d vessel=%d placed=%d\n",here(*b,kAtAltar),p.has(kVessel),b->script().flag(kPlaced));
            REQUIRE(here(*b,kAtAltar) && p.has(kVessel) && !b->script().flag(kPlaced));
            const auto& d=b->script().data();const int o=d.object(1801960);REQUIRE(o>=0);
            const Vec3 at(d.objects[o].position[0],d.objects[o].position[1],d.objects[o].position[2]);bool offered=false;
            for(int k=0;k<48 && !offered;++k) {
                const Vec3 out(std::sin(float(k)*.3927f),0,std::cos(float(k)*.3927f));const float off=1.2f+.4f*float(k/16);
                const float y=floorUnder(*b,at+out*off+Vec3(0,1.5f,0),4);
                offered=y>-1e8f && tryPlace(r,Vec3(at.x+out.x*off,y,at.z+out.z*off),out*-1.f) && press(*b);
            }
            frames(r,4);
            std::printf("altar: offered=%d placed=%d vessel=%d stands=%d bonfire=%d\n",offered,b->script().flag(kPlaced),p.has(kVessel),solid(*b,1801110),p.flag(11800992));
            REQUIRE(offered && b->script().flag(kPlaced) && !p.has(kVessel) && solid(*b,1801110));
            talkAway(*b,kAtAltar,"m18_00_00_00");
            std::printf("altar: sent to %s, 824=%d 830=%d\n",host.to,b->script().flag(824),b->script().flag(830));
            REQUIRE(!std::strcmp(host.to,"m10_02_00_00") && !b->script().flag(824) && !b->script().flag(830));
            kept=p.snapshot();
        }
        {   // Kaathe's way: the Kings are dead, the vessel is held, and he takes the player to the Altar himself.
            constexpr int32_t kKaathe=6340,kKaatheThere=6341;
            auto b=boot(root,"m16_00_00_00",nullptr,[&](ProgressionState& p){
                REQUIRE(p.initializeKnightEquipment() && p.setFlag(13) && p.add(inventoryKey(ItemKind::Goods,kVessel),1));});
            auto& r=*b->r;auto& p=b->persistent.progression;noEnemies(r,kKaathe);
            for(int i=0;i<30*20 && !b->script().flag(1672);++i)frame(r);
            std::printf("kaathe: here=%d 710=%d 1672=%d\n",here(*b,kKaathe),b->script().flag(710),b->script().flag(1672));
            REQUIRE(here(*b,kKaathe) && b->script().flag(1672));
            talkAway(*b,kKaathe,"m16_00_00_00");
            std::printf("kaathe: sent to %s, 821=%d 823=%d 831=%d\n",host.to,b->script().flag(821),b->script().flag(823),b->script().flag(831));
            REQUIRE(!std::strcmp(host.to,"m18_00_00_00") && !b->script().flag(821) && b->script().flag(823) && b->script().flag(831));
            const auto left=p.snapshot();
            b.reset();   // the runtime leaves one map before it loads the next: they share the encounter tables
            auto there=boot(root,"m18_00_00_00",nullptr,[&](ProgressionState& q){REQUIRE(q.restore(left) && q.enterMap(1800));});
            frames(*there->r,1);
            std::printf("kaathe at the altar: %d, the other one: %d\n",here(*there,kKaatheThere),here(*there,kAtAltar));
            REQUIRE(here(*there,kKaatheThere) && !here(*there,kAtAltar));
        }
        for(const char* map:{"m13_01_00_00","m14_01_00_00","m17_00_00_00"})for(const bool placed:{false,true}) {   // the golden fogs
            auto b=boot(root,map,nullptr,[&](ProgressionState& p){if(placed)REQUIRE(p.restore(kept));else REQUIRE(p.initializeKnightEquipment());REQUIRE(p.enterMap(world_maps::id(map)));});
            frames(*b->r,1);
            const int32_t fog=!std::strcmp(map,"m13_01_00_00")?1311710:!std::strcmp(map,"m14_01_00_00")?1411710:1701710;
            std::printf("golden fog %s: vessel placed=%d, there=%d\n",map,placed,solid(*b,fog));
            REQUIRE(solid(*b,fog)==!placed);
        }
        {   // Back in Firelink, on foot from the Altar or carried: he is in his basin again, and keeps his word.
            auto b=boot(root,"m10_02_00_00",nullptr,[&](ProgressionState& p){REQUIRE(p.restore(kept) && p.setFlag(830) && p.enterMap(world_maps::Firelink));});
            frames(*b->r,2);
            std::printf("serpent: back: here=%d 830=%d 1643=%d 1644=%d\n",here(*b,kFrampt),b->script().flag(830),b->script().flag(1643),b->script().flag(1644));
            REQUIRE(here(*b,kFrampt) && !b->script().flag(830));
        }
        std::puts("serpent: PASS");
    }
    static uint32_t treasureAt(Boot& b,int32_t object) {
        const auto& d=b.script().data();const int o=row(b,object);
        for(uint32_t i=0;i<d.treasures.count;++i)if(d.treasures[i].object==o)return i;
        REQUIRE(false);
    }
    // Every kind of enemy of a map (one per model and set of thoughts) starts an attack of its own at a player who stands in
    // front of it. A table that is too small, a clip that is not there or a script that refuses shows here.
    // Who has a walking route walks it while nobody is there: from its place it reaches the second point of the route.
    static void walks(const char* root,const char* map) {
        std::vector<int> who;
        {auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});const auto& A=b->r->map_.actors;
         for(int i=0;i<A.actor_count;++i)if(A.actors[i].ai_slot>=0 && A.enemy_ai[A.actors[i].ai_slot].route && A.actors[i].visit_enabled)who.push_back(i);}
        int walked=0;
        for(int n:who) {
            auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});auto& r=*b->r;auto& A=r.map_.actors;Actor& a=A.actors[n];const Vec3 rest=a.rest();
            auto& ai=A.enemy_ai[a.ai_slot];int changes=0,last=ai.route_at;float far=0,seen=0;
            const bool placed=lizardPlace(r,rest,14) || lizardPlace(r,rest,9);
            for(int i=0;placed && i<30*40 && changes<2;++i) {
                whole(r);frame(r);CharTransform t;
                if(ai.route_at!=last){++changes;last=ai.route_at;}
                if(ai.output.target_visible)seen+=1.f/30;
                if(a.ch && A.world.getTransform(a.ch,&t))far=std::fmax(far,length(t.position-rest));
            }
            std::printf("WALK %s %s entity=%ld order %d points %d: placed %d, waits %d, points reached %d, went %.1f m, saw the player %.1f s, state %d\n",map,partName(A,a),
                        long(a.progression_key),int(ai.route->order),int(ai.route->count),int(placed),int(a.awaiting)+2*int(a.dormant),changes,far,seen,int(ai.controller.state()));
            walked+=changes>0;
        }
        std::printf("WALKS %s: %zu with a route, %d walked\n",map,who.size(),walked);REQUIRE(walked>0);
    }
    static bool inItsView(GameRuntime& r,const Actor& a) {   // the nearest floor from 3 to 30 m that lies in its sight
        const auto& c=r.gameplayCollision();const Vec3 at=a.rest(),eye=at+Vec3(0,1.2f+a.sunk,0);SurfaceHit h;
        for(float off=3;off<=30;off+=1.5f)for(float turn:{0.f,.26f,-.26f,.52f,-.52f,.8f,-.8f}) {
            const Vec3 d(std::sin(a.home_yaw+turn),0,std::cos(a.home_yaw+turn)),over=at+d*off;
            for(float y=at.y+6;y>at.y-10 && c.raycast(Vec3(over.x,y,over.z),Vec3(0,-1,0),y-(at.y-10),&h);y=h.point.y-.05f) {
                const Vec3 floor=h.point,chest=floor+Vec3(0,1.2f,0),gap=chest-eye;
                if(h.normal.y<.7f || std::fabs(gap.y)>.7f*off || c.raycast(eye,normalize(gap),length(gap),&h)){h.point=floor;continue;}
                if(tryPlace(r,floor,d*-1.f) && length(r.player.position()-floor)<.5f)return true;
                h.point=floor;
            }
        }
        return false;
    }
    static void fights(const char* root,const char* map,int part,int parts) {
        struct Kind { int model;uint32_t think;std::vector<int> actors;std::string name; };std::vector<Kind> kinds;
        {
            auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            const auto& A=b->r->map_.actors;
            for(int i=0;i<A.actor_count;++i) {
                const Actor& a=A.actors[i];const auto* npc=map_encounter::byKey(a.progression_key);
                if(!npc || !a.can_attack || a.friendly || a.ai_slot<0 || a.dead || !a.visit_enabled || a.interaction_only)continue;
                auto k=std::find_if(kinds.begin(),kinds.end(),[&](const Kind& q){return q.model==a.model && q.think==npc->profile.think;});
                if(k==kinds.end())k=kinds.insert(kinds.end(),Kind{int(a.model),npc->profile.think,{},A.models[a.model].name});
                k->actors.push_back(i);
            }
        }
        int struck=0;
        for(size_t k=size_t(part);k<kinds.size();k+=size_t(parts)) {
            const Kind& kind=kinds[k];bool attacked=false;const size_t many=kind.actors.size();std::string why;
            for(size_t pick=0;pick<std::min<size_t>(many,3) && !attacked;++pick) {
                const int n=kind.actors[pick*(many>3?many/3:1)];char line[200];
                for(float off:{2.5f,5.f,1.6f,0.f}) {   // 0: farther off, where it looks
                    if(attacked)break;
                    auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
                    auto& r=*b->r;auto& A=r.map_.actors;Actor& a=A.actors[n];const Vec3 rest=a.rest();const unsigned long key=a.progression_key;
                    bool placed=off>0 && lizardPlace(r,rest,off);
                    if(off==0)placed=inItsView(r,a);
                    // Over a hollow, on a slope or behind a pillar: any ground within reach will do.
                    for(int k=0;off>0 && !placed && k<48;++k) {
                        const float turn=k%16*.392699f,reach=off*(1+k/16*.35f);const Vec3 d(std::sin(turn),0,std::cos(turn));
                        for(float up:{.3f,2.f,5.f,9.f})if((placed=tryPlace(r,rest+d*reach+Vec3(0,up,0),d*-1.f) && std::fabs(r.player.position().y-rest.y)<6))break;
                    }
                    if(!placed){std::snprintf(line,sizeof(line)," [%lu %.1f m: no place]",key,off);why+=line;continue;}
                    int seconds=15;
                    for(int i=0;i<30*seconds && !attacked;++i) {
                        whole(r);frame(r);
                        if(i==60 && off>0 && a.ch) {  // it may look the other way: now the player stands before its face
                            CharTransform t;if(A.world.getTransform(a.ch,&t)) {
                                const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);const Vec3 d(std::sin(yaw),0,std::cos(yaw));
                                const Vec3 stood=r.player.position();
                                if(!tryPlace(r,t.position+d*off+Vec3(0,.3f,0),d*-1.f) || std::fabs(r.player.position().y-t.position.y)>2)
                                    tryPlace(r,stood,normalize(stood-t.position)*-1.f);  // no ground there: back to where it was
                            }
                        }
                        attacked=A.npc_attacks.phase(n)==NpcAttackPhase::Attacking;   // the player's wounds can be from another
                    }
                    if(!attacked) {
                        CharTransform t;const Vec3 now=a.ch && A.world.getTransform(a.ch,&t)?t.position:rest;const Vec3 gap=r.player.position()-now;
                        const auto* ai=a.ai_slot>=0?&A.enemy_ai[a.ai_slot]:nullptr;
                        std::snprintf(line,sizeof(line)," [%lu %.1f m: %s%sstate %d clip %u may %d, player %.1f m off %.1f up, there %d]",key,off,a.awaiting?"waits for the map, ":"",ai && !ai->los_cached?"no sight, ":"",ai?int(ai->output.state):-1,
                                      ai?unsigned(ai->output.attack_clip):0,ai?int(ai->output.may_attack):-1,std::sqrt(gap.x*gap.x+gap.z*gap.z),gap.y,int(a.visit_enabled));
                        why+=line;
                    }
                }
            }
            struck+=attacked;
            if(!attacked)std::printf("FIGHT %s %s think %lu of %zu:%s\n",map,kind.name.c_str(),(unsigned long)kind.think,many,why.c_str());
        }
        std::printf("FIGHTS %s part %d of %d: kinds=%d struck=%d\n",map,part+1,parts,int(kinds.size()),struck);
    }
    // The ground round one enemy at its rest: surfaces from above on 12 bearings, and whether it sees a player there.
    static void stand(const char* root,const char* map,unsigned long key) {
        auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& A=r.map_.actors;
        for(int n=0;n<A.actor_count;++n) {
            const Actor& a=A.actors[n];if(a.progression_key!=key)continue;
            const Vec3 at=a.rest();SurfaceHit h;const auto& c=r.gameplayCollision();
            const auto floors=[&](Vec3 p){float y=p.y+6;for(int k=0;k<6 && c.raycast(Vec3(p.x,y,p.z),Vec3(0,-1,0),y-(p.y-6),&h);++k){std::printf(" %+.1f",h.point.y-p.y);y=h.point.y-.05f;}};
            std::printf("STAND %lu at %.2f %.2f %.2f yaw %.2f, floors here:",key,at.x,at.y,at.z,a.home_yaw);floors(at);std::printf("\n");
            for(float off:{2.f,4.f,7.f})for(int k=0;k<12;++k) {
                const float turn=k*.523599f;const Vec3 d(std::sin(turn),0,std::cos(turn)),to=at+d*off;
                const Vec3 eye=at+Vec3(0,1.4f,0),chest=to+Vec3(0,1.f,0);
                std::printf("  %.0f m %3d deg, level sight %s, floors:",off,k*30,c.raycast(eye,normalize(chest-eye),length(chest-eye),&h)?"blocked":"clear");floors(to);std::printf("\n");
            }
        }
    }
    static void list(const char* root,const char* map) {
        auto b=boot(root,map,nullptr,[](ProgressionState&){});
        const auto& m=b->script().machine();
        // Every enemy runs its own script; goal 11000 ("does nothing": hydra heads, seated knights) has none in most maps,
        // one who only talks needs none.
        const auto& A=b->r->map_.actors;
        REQUIRE(A.original_ai.records()>0);
        int idle=0;
        for(int i=0;i<A.actor_count;++i)
            if(const auto* npc=map_encounter::byKey(A.actors[i].progression_key))
                idle+=enemyAiForActor(&A,i)<0 && (npc->profile.goal==11000 || (A.actors[i].friendly &&
                    (A.actors[i].attack_count ? A.actors[i].interaction_only && A.actors[i].can_attack : true)));   // else withdrawn: its clips bind nothing
        int placed=0;
        for(uint32_t i=0;i<map_encounter::active()->count;++i)placed+=map_encounter::placed(map_encounter::active()->rows[i].flags) &&
            !(map_encounter::active()->rows[i].flags&dsf::kEncounterBoss);
        std::printf("ENEMIES %s placed=%d ai=%d idle=%d\n",map,placed,A.enemy_ai_count,idle);
        for(int i=0;i<A.actor_count;++i)
            if(map_encounter::byKey(A.actors[i].progression_key) && enemyAiForActor(&A,i)<0)
                std::printf("  no AI: %lu%s\n",(unsigned long)A.actors[i].progression_key,A.actors[i].attack_count && !A.actors[i].can_attack?", withdrawn":"");
        REQUIRE(A.enemy_ai_count+idle==placed);
        REQUIRE(A.npc_attacks.count()==A.actor_count);  // with too small a table nobody of the map attacks
        for(int i=0;i<60;++i)frame(*b->r);
        unsigned refused=0,partial=0;
        for(uint32_t i=0;i<m.count();++i){refused+=m.verdict(i)>=events::Verdict::NoInstruction;partial+=m.verdict(i)==events::Verdict::Partial;}
        for(uint32_t i=0;i<m.count();++i)if(m.verdict(i)>=events::Verdict::Partial) {
            events::Call c;m.fetch(i,m.blocker(i),&c);const auto& st=b->script().data().starts[i];
            std::printf("  %s %lu slot %ld line %u: %u[%02u] %ld %ld %ld\n",m.verdict(i)==events::Verdict::Partial?"PART":m.verdict(i)==events::Verdict::NoInstruction?"NOINS":"NOENT",
                        (unsigned long)b->script().data().events[st.row].id,long(st.slot),unsigned(m.blocker(i)),unsigned(c.category),unsigned(c.index),
                        long(c.size>=4?c.i32(0):0),long(c.size>=8?c.i32(4):0),long(c.size>=12?c.i32(8):0));
        }
        std::printf("LIST %s starts=%u running=%u refused=%u partial=%u\n",map,unsigned(m.count()),unsigned(m.running()),refused,partial);
    }
};
} // namespace ds::runtime
int main(int argc,char** argv) {
    if(argc>=3 && ds::gameplay::item_catalog::load((std::string(argv[1])+"/items").c_str())!=ds::LoadError::None){std::fprintf(stderr,"no item catalogue\n");return 2;}
    if(argc<3){std::fprintf(stderr,"usage: %s <DarkSouls3DS dir> depths | props <map>... | lifts <map>... | travels <map>... | list <map>...\n",argv[0]);return 2;}
    using H=ds::runtime::RuntimeInputHarness;
    if(!std::strcmp(argv[2],"list"))for(int i=3;i<argc;++i)H::list(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"fights") && argc==6)H::fights(argv[1],argv[3],std::atoi(argv[4]),std::atoi(argv[5]));
    else if(!std::strcmp(argv[2],"props"))for(int i=3;i<argc;++i)H::props(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"lifts"))for(int i=3;i<argc;++i)H::lifts(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"travels"))for(int i=3;i<argc;++i){H::travels(argv[1],argv[i]);H::spawners(argv[1],argv[i]);H::moves(argv[1],argv[i]);}
    else if(!std::strcmp(argv[2],"handles"))for(int i=3;i<argc;++i)H::handles(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"moves"))for(int i=3;i<argc;++i)H::moves(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"sounds"))for(int i=3;i<argc;++i)H::sounds(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"walks"))for(int i=3;i<argc;++i)H::walks(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"mimics"))for(int i=3;i<argc;++i)H::mimics(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"treasures"))for(int i=3;i<argc;++i)H::treasures(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"way"))H::way(argv[1]);
    else if(!std::strcmp(argv[2],"dragon"))H::dragon(argv[1]);
    else if(!std::strcmp(argv[2],"lower"))H::lower(argv[1]);
    else if(!std::strcmp(argv[2],"lake"))H::lake(argv[1]);
    else if(!std::strcmp(argv[2],"sif"))H::sif(argv[1]);
    else if(!std::strcmp(argv[2],"butterfly"))H::butterfly(argv[1]);
    else if(!std::strcmp(argv[2],"basin"))H::basin(argv[1]);
    else if(!std::strcmp(argv[2],"beatrice"))H::beatrice(argv[1]);
    else if(!std::strcmp(argv[2],"questions"))H::questions(argv[1]);
    else if(!std::strcmp(argv[2],"blighttown"))H::blighttown(argv[1]);
    else if(!std::strcmp(argv[2],"people")){
        H::people(argv[1]);H::hunters(argv[1]);H::dusk(argv[1]);H::covenant(argv[1]);H::altar(argv[1]);H::golems(argv[1]);H::lights(argv[1]);
    }
    else if(!std::strcmp(argv[2],"firelink"))H::firelink(argv[1]);
    else if(!std::strcmp(argv[2],"londo-lift"))H::londoLift(argv[1]);
    else if(!std::strcmp(argv[2],"serpent"))H::serpent(argv[1]);
    else if(!std::strcmp(argv[2],"graveyard"))H::graveyard(argv[1]);
    else if(!std::strcmp(argv[2],"burg"))H::burg(argv[1]);
    else if(!std::strcmp(argv[2],"hunters"))H::hunters(argv[1]);
    else if(!std::strcmp(argv[2],"cats"))H::cats(argv[1]);
    else if(!std::strcmp(argv[2],"ledges"))for(int i=3;i<argc;++i)H::ledges(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"stand") && argc>=5)for(int i=4;i<argc;++i)H::stand(argv[1],argv[3],std::strtoul(argv[i],nullptr,10));
    else if(!std::strcmp(argv[2],"alarm"))H::alarm(argv[1]);
    else if(!std::strcmp(argv[2],"clearing"))H::clearing(argv[1]);
    else if(!std::strcmp(argv[2],"slimes"))H::slimes(argv[1]);
    else if(!std::strcmp(argv[2],"listed"))for(int i=3;i<argc;++i)H::listed(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"lizards"))for(int i=3;i<argc;++i)H::lizards(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"criticals"))for(int i=3;i<argc;++i)H::criticals(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"dusk"))H::dusk(argv[1]);
    else if(!std::strcmp(argv[2],"golem"))H::golems(argv[1]);
    else if(!std::strcmp(argv[2],"lights"))H::lights(argv[1]);
    else if(!std::strcmp(argv[2],"covenant"))H::covenant(argv[1]);
    else if(!std::strcmp(argv[2],"altar"))H::altar(argv[1]);
    else if(!std::strcmp(argv[2],"speakers"))for(int i=3;i<argc;++i)H::speakers(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"voids"))for(int i=3;i<argc;++i)H::voids(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"bosses"))for(int i=3;i<argc;++i)H::bosses(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"offmesh"))H::offMesh(argv[1]);
    else if(!std::strcmp(argv[2],"bossprops"))H::bossProps(argv[1]);
    else if(!std::strcmp(argv[2],"roll"))H::rollThroughBarrel(argv[1]);
    else if(!std::strcmp(argv[2],"statuses"))H::statuses(argv[1]);
    else if(!std::strcmp(argv[2],"hearing"))H::hearing(argv[1]);
    else if(!std::strcmp(argv[2],"volleys"))H::volleys(argv[1]);
    else if(!std::strcmp(argv[2],"magic"))H::magic(argv[1]);
    else if(!std::strcmp(argv[2],"rings"))H::rings(argv[1]);
    else if(!std::strcmp(argv[2],"abyss"))H::abyss(argv[1]);
    else if(!std::strcmp(argv[2],"kings")){H::kings(argv[1]);H::kingsAgain(argv[1]);}
    else if(!std::strcmp(argv[2],"pinwheel"))H::pinwheel(argv[1]);
    else if(!std::strcmp(argv[2],"levers"))H::levers(argv[1]);
    else if(!std::strcmp(argv[2],"painting"))H::painting(argv[1]);
    else if(!std::strcmp(argv[2],"kaathe"))H::kaathe(argv[1]);
    else if(!std::strcmp(argv[2],"patches"))H::patches(argv[1]);
    else if(!std::strcmp(argv[2],"doll"))H::doll(argv[1]);
    else if(!std::strcmp(argv[2],"nito"))H::nito(argv[1]);
    else if(!std::strcmp(argv[2],"lava"))H::lava(argv[1]);
    else if(!std::strcmp(argv[2],"seath"))H::seath(argv[1]);
    else if(!std::strcmp(argv[2],"firesage"))H::firesage(argv[1]);
    else if(!std::strcmp(argv[2],"ceaseless"))H::ceaseless(argv[1]);
    else if(!std::strcmp(argv[2],"ceaseleap"))H::ceaseless(argv[1],true);
    else if(!std::strcmp(argv[2],"centipede"))H::centipede(argv[1]);
    else if(!std::strcmp(argv[2],"chaos"))H::chaos(argv[1]);
    else if(!std::strcmp(argv[2],"vessel"))H::vessel(argv[1]);
    else if(!std::strcmp(argv[2],"shortcut"))H::shortcut(argv[1]);
    else if(!std::strcmp(argv[2],"walk"))H::walk(argv[1],argv[3],argc-4,argv+4);
    else if(!std::strcmp(argv[2],"foot"))H::onFoot(argv[1],argv[3],argc-4,argv+4);
    else if(!std::strcmp(argv[2],"floors"))H::floors(argv[1],argv[3],argv+4);
    else if(!std::strcmp(argv[2],"prison"))H::prison(argv[1]);
    else if(!std::strcmp(argv[2],"stairs"))H::stairs(argv[1]);
    else if(!std::strcmp(argv[2],"kiln"))H::kiln(argv[1]);
    else if(!std::strcmp(argv[2],"oolacile"))H::oolacile(argv[1]);
    else if(!std::strcmp(argv[2],"guardian"))H::guardian(argv[1]);
    else if(!std::strcmp(argv[2],"artorias"))H::artorias(argv[1]);
    else if(!std::strcmp(argv[2],"manus"))H::manus(argv[1]);
    else if(!std::strcmp(argv[2],"phantoms"))H::phantoms(argv[1]);
    else if(!std::strcmp(argv[2],"kalameet"))H::kalameet(argv[1]);
    else if(!std::strcmp(argv[2],"alvina"))H::alvina(argv[1]);
    else if(!std::strcmp(argv[2],"portal"))H::portal(argv[1]);
    else if(!std::strcmp(argv[2],"gough"))H::gough(argv[1]);
    else if(!std::strcmp(argv[2],"stray"))H::stray(argv[1]);
    else if(!std::strcmp(argv[2],"nest"))H::nest(argv[1]);
    else if(!std::strcmp(argv[2],"items3"))H::items3(argv[1]);
    else if(!std::strcmp(argv[2],"journeys"))H::journeys(argv[1]);
    else if(!std::strcmp(argv[2],"scenes") && argc>3)H::scenes(argv[1],argv[3],argc>4?uint32_t(std::atoi(argv[4])):0);
    else if(!std::strcmp(argv[2],"skeletons"))H::skeletons(argv[1]);
    else if(!std::strcmp(argv[2],"ghosts"))H::ghosts(argv[1]);
    else if(!std::strcmp(argv[2],"newlondo"))H::newLondo(argv[1]);
    else if(!std::strcmp(argv[2],"heights"))for(int i=3;i<argc;++i)H::heights(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"present"))for(int i=3;i<argc;++i)H::present(argv[1],argv[i]);
    else if(!std::strcmp(argv[2],"helpers"))H::helpers(argv[1]);
    else {H::doors(argv[1]);H::objects(argv[1]);H::enemies(argv[1]);H::props(argv[1],"m10_00_00_00");H::rollThroughBarrel(argv[1]);H::statuses(argv[1]);H::hearing(argv[1]);H::offMesh(argv[1]);H::bossProps(argv[1]);H::volleys(argv[1]);}
    return 0;
}
