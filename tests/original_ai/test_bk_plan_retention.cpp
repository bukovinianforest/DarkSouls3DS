// Bounded HOST integration witness. Real Lua/FSM/attack/animation/TAE/collision/NVM;
// the single-actor caller and controlled target trajectory are modeled here, not HID.
#include "gameplay/ai/original_hollow.h"
#include "gameplay/ai/original_ai_world.h"
#include "gameplay/combat/npc_attack.h"
#include "gameplay/combat/npc_source.h"
#include "gameplay/character/action_windows.h"
#include "gameplay/core/world_collision.h"
#include "gameplay/core/player_collision_layers.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "engine/nav/agent_motion.h"
#include "engine/nav/nav_query.h"
#include "engine/combat/character_volumes.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <string>
#include <algorithm>
using namespace ds; using namespace ds::gameplay;
static unsigned checks=0;
#define CHECK(x) do { ++checks; if(!(x)) { fprintf(stderr,"FAIL line=%d: %s\n",__LINE__,#x); exit(1); } } while(0)
static constexpr float dt=1.f/30, pi=3.14159265358979323846f;
static float xz(Vec3 v){return std::sqrt(v.x*v.x+v.z*v.z);}
struct World {
    CollisionData data{}; CollisionBvh bvh{}; CollisionWorld world; CollisionQuery query;
    EngineWorldCollision collision; PlayerCollisionLayers layers; NavMesh nav; NavQuery paths;
    explicit World(const std::string& root) {
        const auto dir=root+"/maps/m10_01_00_00/";
        CHECK(loadCollision((dir+"collision.dsc").c_str(),&data)==LoadError::None);
        CHECK(loadCollisionBvh((dir+"collision.bvh").c_str(),data,&bvh)==LoadError::None);
        CollisionQueryConfig cfg;cfg.bvh=&bvh;
        CHECK(world.init(&data));CHECK(query.init(&world,cfg));CHECK(collision.bind(&query));
        CHECK(layers.bindSourceFilters(&data));CHECK(collision.setTriangleFilter(PlayerCollisionLayers::accept,&layers));
        CHECK(nav.init(&data));CHECK(paths.init(&nav,8192));
    }
    ~World(){paths.shutdown();nav.shutdown();query.shutdown();world.shutdown();freeCollisionBvh(&bvh);freeCollision(&data);}
    bool support(Vec3 p,Vec3& out,int* part=nullptr) {
        SurfaceHit hit; if(!collision.groundSupport(p+Vec3(0,.5f,0),1,.32f,&hit)||hit.normal.y<.65f||std::fabs(hit.point.y-p.y)>.5f)return false;
        out={p.x,hit.point.y,p.z};if(part)*part=hit.part;
        Vec3 resolved=out;collision.resolveCapsule(&resolved,.32f,1.7f);
        return xz(resolved-out)<.03f;
    }
    bool los(Vec3 a,Vec3 b,int* part=nullptr) {
        const Vec3 from=a+Vec3(0,1.2f,0),d=b+Vec3(0,1.2f,0)-from;const float len=length(d);SurfaceHit hit;
        const bool blocked=len>.05f && collision.raycast(from,d*(1/len),len,&hit);
        if(part)*part=blocked?hit.part:-1;return !blocked;
    }
};
// Pass-through observer: callbacks remain the real OriginalHollow implementations.
struct Trace {
    OriginalHollow* source=nullptr;HollowAiSettings hooks{};unsigned tick=0,completes=0,resets=0,full=0,boundaries=0;
    unsigned completes_at_decision=0,consecutive=0,max_consecutive=0;bool full_boundary=false;
    static bool next(void* p,const HollowAiInput& in,HollowMeleePlan& out) {
        auto& t=*static_cast<Trace*>(p);const auto before=t.source->decisions();
        const auto count=t.source->queuedGoals().count,cursor=t.source->queuedCursor();
        const int result=t.source->lastGoalResult();
        const bool ok=t.hooks.source_plan(t.hooks.source_context,in,out);
        if(t.source->decisions()!=before) {
            t.full_boundary=before && count && cursor==count && t.completes>t.completes_at_decision;
            if(t.full_boundary){++t.boundaries;++t.consecutive;t.max_consecutive=std::max(t.max_consecutive,t.consecutive);}else t.consecutive=0;
            printf("decision tick=%u sequence=%u old_pending=%u/%u last_result=%d callbacks=%u full_boundary=%u new_pending=%u/%u tactic=%u goal=%u\n",
                t.tick,t.source->decisions(),cursor,count,result,t.completes,unsigned(t.full_boundary),t.source->queuedCursor(),t.source->queuedGoals().count,unsigned(out.tactic),out.source_goal);
            for(unsigned i=0;i<t.source->queuedGoals().count;++i) {
                const auto& g=t.source->queuedGoals().goals[i];
                printf("plan sequence=%u index=%u goal=%u life=%.6f count=%u p0=%.6f p1=%.6f p2=%.6f\n",t.source->decisions(),i,g.id,g.life,g.count,g.params[0],g.params[1],g.params[2]);
            }
            t.completes_at_decision=t.completes;
        }
        return ok;
    }
    static bool interrupt(void* p,const HollowAiInput& in,uint32_t mask,HollowMeleePlan& out,bool& handled) {
        auto& t=*static_cast<Trace*>(p);return t.hooks.source_interrupt(t.hooks.source_context,in,mask,out,handled);
    }
    static void complete(void* p,int r) {auto& t=*static_cast<Trace*>(p);++t.completes;
        printf("complete tick=%u sequence=%u pending=%u/%u result=%d\n",t.tick,t.source->decisions(),t.source->queuedCursor(),t.source->queuedGoals().count,r);
        t.hooks.source_complete(t.hooks.source_context,r);
    }
    static void reset(void* p,bool all) {auto& t=*static_cast<Trace*>(p);if(all)++t.full;else ++t.resets;
        printf("reset tick=%u full=%u sequence=%u\n",t.tick,unsigned(all),t.source->decisions());t.hooks.source_reset(t.hooks.source_context,all);
    }
};
struct Encounter {
    World& w;OriginalAi vm;OriginalHollow source;HollowAiSettings cfg;Trace trace;
    HollowAiController ai;NpcAttackGroup group;CharacterData data{};AnimationSystem anim;AnimHandle handle{};
    CombatWorld combat;TaeAttackDriver driver;int attacker=-1,model=-1;OriginalAiWorld spatial;
    HollowAiInput in{};HollowAiOutput out{};bool cached=false;unsigned measured=0,frame=0,starts=0,finished=0;
    unsigned outside=0,run=0,longest=0,hidden_boundaries=0,nav_requests=0,nav_failures=0;bool saw_home=false;float previous=0;
    explicit Encounter(World& world,const std::string& root):w(world) {
        CHECK(vm.load((root+"/ai/original.dai").c_str()));CHECK(vm.loadData((root+"/ai/original.aip").c_str(),"m10_01_00_00"));
        const auto* b=vm.data()->bindingByPart("c2792_0000");CHECK(b && b->npc==279000 && b->entity==1010350);
        const auto* t=vm.data()->think(b->think);CHECK(t && t->goal==279000);
        const auto& n=optional_encounter::kNpcs[0];CHECK(n.profile.eye==t->sense[0] && n.profile.fov==t->sense[1]);
        // Same settings construction as actor_helpers.cpp; port reaction/forget/vertical defaults are retained.
        cfg.seed=n.key;cfg.detection_range=n.profile.eye;cfg.field_of_view_degrees=n.profile.fov;cfg.require_source_plan=true;
        CHECK(source.attach(vm,b->entity,b->goal,b->think,cfg.attack_range,false,b->map,b->part));source.configure(cfg);
        CHECK(cfg.retained_target_range==6 && cfg.retained_home_range==75);
        CHECK(loadCharacter((root+"/maps/m10_01_00_00/chars/c2792/c2792.dsa").c_str(),&data)==LoadError::None);
        NpcAttackSettings attacks;attacks.attack_count=n.count;
        for(unsigned i=0;i<n.count;++i){cfg.melee_clips[n.clips[i]-3000]=n.clips[i];const int c=clip(n.clips[i]);CHECK(c>=0);attacks.attack_seconds[i]=data.anims[c].duration;}
        CHECK(group.init(1,attacks));CHECK(anim.init());model=anim.registerModel(&data);CHECK(model>=0);CHECK(trackVolumeBones(anim,model,data));handle=anim.create(model);CHECK(anim.valid(handle));anim.setForcedLod(handle,0);
        CHECK(combat.init());attacker=combat.add({b->radius,b->height,1},{});CHECK(attacker>=0);
        in.dt=dt;in.feet=in.home={b->position[0],b->position[1],b->position[2]};in.yaw=b->yaw;
        in.player_radius=.32f;in.damage_events_valid=true;in.player_alive=true;
        trace.source=&source;trace.hooks=cfg;cfg.source_context=&trace;cfg.source_plan=Trace::next;cfg.source_interrupt=Trace::interrupt;cfg.source_complete=Trace::complete;cfg.source_reset=Trace::reset;
        CHECK(ai.init(cfg));ai.reset(in.home);spatial.nav=&w.nav;in.source_world=&spatial;in.source_query=OriginalAiWorld::query;
        printf("binding npc=%u think=%u goal=%u feet=%.6f,%.6f,%.6f yaw=%.6f eye=%.1f fov=%.1f source_forget=%.1f port_forget=%.1f vertical=%.1f\n",b->npc,b->think,b->goal,in.feet.x,in.feet.y,in.feet.z,in.yaw,t->sense[0],t->sense[1],t->sense[5],cfg.lose_target_seconds,cfg.vertical_range);
    }
    ~Encounter(){driver.endAll(combat);const TaeAttackDriver::Window* windows;CHECK(driver.activeWindows(&windows)==0);CHECK(driver.stats().windows_opened==driver.stats().windows_closed);group.reset();CHECK(group.attackers()==0);anim.destroy(handle);anim.unregisterModel(model);CHECK(anim.memory().instances==0 && anim.memory().models==0);anim.shutdown();combat.shutdown();vm.shutdown();freeCharacter(&data);}
    int clip(uint32_t id)const{for(unsigned i=0;i<data.anim_count;++i)if(data.anims[i].id==id)return int(i);return -1;}
    bool fov() const {const auto d=in.player-in.feet;return std::fabs(std::remainder(std::atan2(d.x,d.z)-in.yaw,2*pi))<=cfg.field_of_view_degrees*pi/360;}
    bool target(bool rear) {
        // Supported trajectory samples, not a claimed collision-continuous player walk.
        // Choose a nearby flank outside the cone; yaw/AI/animation are never overwritten.
        static constexpr float back[]={1.15f,-1.15f,1.3f,-1.3f,1.45f,-1.45f,pi}, front[]={0,.3f,-.3f,.7f,-.7f};
        for(float radius:{1.5f,1.8f,2.1f,1.2f})for(unsigned i=0;i<(rear?7u:5u);++i) {
            const float offset=rear?back[i]:front[i];
            const auto p=in.feet+Vec3(std::sin(in.yaw+offset)*radius,0,std::cos(in.yaw+offset)*radius);Vec3 floor;
            if(w.support(p,floor) && w.los(in.feet,floor)){in.player=floor;return true;}
        }return false;
    }
    void step(FILE* csv=nullptr) {
        trace.tick=frame;trace.full_boundary=false;const auto before=ai.state();const auto phase=group.phase(0);
        const auto d=in.player-in.feet;const bool candidate=in.player_alive && xz(d)<=cfg.detection_range && std::fabs(d.y)<=cfg.vertical_range;
        if(!candidate)cached=false;
        else if(frame%5==0){cached=w.los(in.feet,in.player);measured=frame;}
        in.line_of_sight=cached;in.attack_active=phase==NpcAttackPhase::Attacking;in.recovering=phase==NpcAttackPhase::Cooldown;
        const int c=anim.clip(handle);in.animation=c>=0?data.anims[c].id:0;
        in.source_combo=c>=0 && sourceActionFlag(data,unsigned(c),anim.time(handle),23);
        in.source_move_cancel=c>=0 && sourceActionFlag(data,unsigned(c),anim.time(handle),24);
        in.attack_finished=in.attack_active && group.attack(0)>=0 && group.phaseTime(0)+dt>=group.settings().attack_seconds[group.attack(0)];
        NavFilter filter;filter.allow_drop=filter.allow_ladder=filter.allow_unknown=false;
        if(frame%5==0)for(int i=0;i<2;++i){NavLocateResult p;in.nav_valid[i]=spatial.nav && locateOnNavmesh(w.nav,i?in.player:in.feet,1,1.5f,.1f,filter,&p)!=NavLocate::None;in.nav_flags[i]=in.nav_valid[i]?w.nav.flags(p.point.poly):0;}
        spatial.feet=in.feet;spatial.player=in.player;spatial.yaw=in.yaw;
        source.advance(dt);out=ai.update(in);in.navigation_failed=false;CHECK(source.error()==nullptr);CHECK(!out.unsupported_action);
        const bool visible_cone=fov();if(!visible_cone){++outside;++run;longest=std::max(longest,run);}else run=0;
        if(trace.full_boundary && !visible_cone && cached && in.player_alive)++hidden_boundaries;
        saw_home|=out.state==HollowAiState::ReturnHome;
        if(csv)fprintf(csv,"%u,%.6f,%u,%u,%u,%u,%u,%s,%s,%u,%u,%u,%u,%d,%u,%u,%.6f,%u,%u,%u,%u,%u,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",frame,frame*dt,unsigned(in.player_alive),unsigned(visible_cone),unsigned(cached),measured,frame-measured,hollowAiStateName(before),hollowAiStateName(out.state),unsigned(out.target_visible),source.decisions(),source.queuedCursor(),source.queuedGoals().count,source.lastGoalResult(),unsigned(phase),in.animation,anim.time(handle),unsigned(in.attack_finished),unsigned(in.source_combo),trace.completes,trace.resets,unsigned(trace.full_boundary),in.feet.x,in.feet.y,in.feet.z,in.yaw,in.player.x,in.player.y,in.player.z,xz(d),d.y);
        if(out.cancel_attack || in.staggered || in.dead){group.interrupt(0);driver.endAll(combat);anim.stop(handle);}
        // Existing actor caller's facing and attack admission; a single actor occupies one slot.
        if(out.face_target && !in.attack_active && !in.staggered){const auto gap=ai.lastKnownPlayer()-in.feet;const float want=std::atan2(gap.x,gap.z);in.yaw=out.source_attack_facing?npcAttackPreTurn(in.yaw,want,out.attack_turn_remaining,out.attack_turn_tolerance,pi,dt):in.yaw+std::clamp(std::remainder(want-in.yaw,2*pi),-pi*dt,pi*dt);}
        NpcState st;st.feet=in.feet;st.yaw=in.yaw;st.alive=!in.dead && in.player_alive;st.busy=in.staggered || (!out.may_attack && group.phase(0)!=NpcAttackPhase::Attacking);st.source_recovery=true;
        st.source_attack_facing=out.source_attack_facing;st.attack_turn_remaining=out.attack_turn_remaining;st.attack_turn_tolerance=out.attack_turn_tolerance;st.combo_continue=out.combo_continue;st.source_combo_window=out.source_combo_window;
        for(unsigned k=0;k<8;++k)if(optional_encounter::kNpcs[0].clips[k]==out.attack_clip)st.requested_attack=int(k);
        if(out.preferred_range>0)group.setAttackRange(0,out.preferred_range,out.preferred_range+1,1);
        if(!w.los(in.feet,in.player)){st.busy=true;if(group.phase(0)==NpcAttackPhase::Attacking){group.interrupt(0);driver.endAll(combat);anim.stop(handle);}}
        NpcCommand cmd;group.update(&st,in.player,in.player_alive,dt,&cmd);in.yaw=cmd.yaw;
        if(cmd.start>=0){CHECK(out.may_attack);++starts;driver.endAll(combat);AnimPlayParams p;p.loop=AnimLoop::Once;p.fade=.15f;CHECK(anim.play(handle,clip(optional_encounter::kNpcs[0].clips[cmd.start]),p));previous=0;}
        if(out.move && !in.attack_active && !in.staggered) {
            ++nav_requests;
            NavPoint start,goal;NavPath path;
            if(w.nav.projectPoint(in.feet,1,1.5f,filter,&start) && w.nav.projectPoint(out.destination,1,1.5f,filter,&goal) &&
               w.paths.findPath(start,goal,filter,&path,8192)==NavStatus::Success) {
                const NavAgentBody body{in.player,.32f,1.7f,10000};NavAgentSettings settings;NavMoveOutput moved;
                if(stepAlongPath(w.nav,w.query,path,1,in.feet,out.run?2.9f:.9f,dt,filter,&body,1,settings,&moved)) {
                    in.feet=moved.feet;if(!out.face_target)in.yaw=moved.yaw;
                    in.navigation_failed=moved.result==NavMoveResult::Blocked || moved.result==NavMoveResult::OffMesh;
                }else in.navigation_failed=true;
            }else in.navigation_failed=true;
        }
        if(in.navigation_failed)++nav_failures;
        const float old_time=anim.time(handle);anim.update(dt);anim.evaluate();AnimEvent events[128];unsigned n=anim.takeEvents(events,128);for(unsigned i=0;i<n;++i)if(events[i].kind==AnimEventKind::ClipFinished){++finished;printf("animation_finished tick=%u clip=%u time=%.6f\n",frame,events[i].clip_id,anim.time(handle));}
        CHECK(anim.stats().dropped==0);
        const int active=anim.clip(handle);const float now=anim.time(handle);
        if(active>=0 && group.phase(0)==NpcAttackPhase::Attacking){
            Vec3 local;if(rootMotionDelta(data,unsigned(active),cmd.start>=0?0:old_time,now,&local)){
                local.y=0;const float co=std::cos(in.yaw),si=std::sin(in.yaw);const Vec3 delta(co*local.x+si*local.z,0,-si*local.x+co*local.z);
                NavLocateResult a,b;NavRaycastHit ray;
                if(locateOnNavmesh(w.nav,in.feet,1.5f,2,.75f,filter,&a)!=NavLocate::None && a.distance<=.75f && std::fabs(a.point.pos.y-in.feet.y)<=.65f && w.nav.raycast(a.point,in.feet+delta,filter,&ray,32) && ray.fraction>=1){
                    const UprightBody body{in.player,.32f,1.7f};const auto moved=moveLargeBody(w.query,CollisionFilter(),optionalAttackMotionBody(1010350),in.feet,delta,&body,1,true);
                    if(moved.on_ground && locateOnNavmesh(w.nav,moved.feet,1.5f,2,.75f,filter,&b)!=NavLocate::None && b.distance<=.75f && std::fabs(b.point.pos.y-moved.feet.y)<=.65f)in.feet=moved.feet;
                }
            }
            Mat34 matrix{};const float co=std::cos(in.yaw),si=std::sin(in.yaw);matrix.m[0][0]=co;matrix.m[0][2]=si;matrix.m[1][1]=1;matrix.m[2][0]=-si;matrix.m[2][2]=co;matrix.m[0][3]=in.feet.x;matrix.m[1][3]=in.feet.y;matrix.m[2][3]=in.feet.z;
            PoseSource pose{&anim,handle,nullptr};driver.update(combat,attacker,data,active,previous,now,pose,matrix);previous=now;
        }else driver.endAll(combat);
        // No CharacterController, HP simulation or damage-immune victim: this harness
        // supplies a living perception target. TAE owners still open/close real swings.
        ++frame;
    }
};

// Isolated gate checks deliberately hold caller observations fixed. They are not
// geometry/HID witnesses and do not replace the joined plan/animation scenario.
static void predicates(World& world,const std::string& root) {
    Encounter e(world,root);
    for(unsigned mode=0;mode<6;++mode) {
        HollowAiController ai;CHECK(ai.init(e.cfg));ai.reset(e.in.home);
        HollowAiInput in=e.in;in.source_world=&e.spatial;in.dt=dt;in.line_of_sight=true;
        in.player=in.feet-Vec3(std::sin(in.yaw),0,std::cos(in.yaw))*1.5f;
        for(unsigned i=0;i<120;++i)CHECK(!ai.update(in).target_visible);
        in.player=in.feet+Vec3(std::sin(in.yaw),0,std::cos(in.yaw))*1.5f;
        for(unsigned i=0;i<8;++i){e.source.advance(dt);CHECK(ai.update(in).target_visible);}
        // Initial acquisition is complete, but no attack owner is active here.
        in.player=in.feet-Vec3(std::sin(in.yaw),0,std::cos(in.yaw))*(mode==1?6.1f:1.5f);
        if(mode==2)in.home=in.feet+Vec3(75.1f,0,0);
        if(mode==3)in.player.y+=4.1f;
        if(mode==4)in.player_alive=false;
        if(mode==5)in.line_of_sight=false;
        bool returned=false;
        for(unsigned i=0;i<180;++i){e.source.advance(dt);auto o=ai.update(in);CHECK(o.target_visible==(mode==0));returned|=o.state==HollowAiState::ReturnHome;}
        CHECK(returned==(mode!=0));CHECK(e.source.error()==nullptr);
        printf("predicate mode=%u retained=%u return_home=%u\n",mode,unsigned(mode==0),unsigned(returned));
    }
    // A genuine ordinary Burg binding must not opt in to BK's retention.
    const auto& n=burg_encounter::kNpcs[0];OriginalHollow ordinary;
    CHECK(n.key!=1010350);CHECK(ordinary.attach(e.vm,uint32_t(n.entity),n.profile.goal,n.profile.think,2,false,"m10_01_00_00",n.part));
    HollowAiSettings settings;ordinary.configure(settings);
    CHECK(settings.retained_target_range==0 && settings.retained_home_range==0);
    HollowAiController ai;CHECK(ai.init(settings));ai.reset(e.in.home);
    auto in=e.in;in.line_of_sight=true;in.player=in.feet+Vec3(std::sin(in.yaw),0,std::cos(in.yaw));
    for(unsigned i=0;i<8;++i)CHECK(ai.update(in).target_visible);
    in.player=in.feet-Vec3(std::sin(in.yaw),0,std::cos(in.yaw));bool returned=false;
    for(unsigned i=0;i<180;++i){ordinary.advance(dt);auto o=ai.update(in);CHECK(!o.target_visible);returned|=o.state==HollowAiState::ReturnHome;}
    CHECK(returned);CHECK(ordinary.error()==nullptr);printf("opt_out part=%s key=%u PASS\n",n.part,n.key);
}
static void ownerEdges(World& world,const std::string& root) {
    Encounter e(world,root);while(!e.starts && e.frame<90){CHECK(e.target(false));e.step();}CHECK(e.starts);
    const unsigned reset=e.trace.resets,complete=e.trace.completes;
    e.in.staggered=true;e.in.combat_events=HollowDamaged;
    for(unsigned i=0;i<3;++i){e.step();e.in.combat_events=0;CHECK(e.ai.state()==HollowAiState::Stagger);CHECK(e.group.attackers()==0);const TaeAttackDriver::Window* win;CHECK(!e.driver.activeWindows(&win));}
    CHECK(e.trace.resets==reset+1);CHECK(e.trace.completes==complete);
    e.in.staggered=false;const auto decisions=e.source.decisions();
    for(unsigned i=0;i<30;++i){CHECK(e.target(false) || e.target(true));e.step();}
    CHECK(e.source.decisions()>decisions);CHECK(e.source.interruptCalls()>0);CHECK(e.source.error()==nullptr);
    printf("stagger recovery decisions=%u interrupts=%u handled=%u reset_delta=%u\n",e.source.decisions(),e.source.interruptCalls(),e.source.interruptResponses(),e.trace.resets-reset);
    // One-shot movement failure is a source result, not a fatal VM or aggro reset.
    bool failed=false;
    for(unsigned i=0;i<240 && !failed;++i){CHECK(e.target(true));
        if(e.out.move){e.in.navigation_failed=true;failed=true;}e.step();}
    CHECK(failed);CHECK(e.source.error()==nullptr);CHECK(e.out.target_visible);
    const unsigned oldresets=e.trace.resets;e.spatial.nav=nullptr;
    for(unsigned i=0;i<90;++i){CHECK(e.target(true));e.step();CHECK(e.out.target_visible);}
    CHECK(e.source.error()==nullptr);CHECK(e.trace.resets==oldresets);
    // Real spatial callback with missing NVM reports unavailable. Lua's reviewed
    // adapter treats it conservatively, without inventing a replacement attack.
    OriginalAiCall call;call.method="IsOnNearMeshByPos";call.count=3;
    for(auto& v:call.args)v.type=OriginalAiValue::Type::Number;call.args[0].number=-1;call.args[1].number=1;call.args[2].number=1;
    CHECK(!OriginalAiWorld::query(&e.spatial,call));
    e.in.dead=true;e.step();CHECK(e.ai.state()==HollowAiState::Dead);CHECK(e.group.attackers()==0);
    const auto deadresets=e.trace.resets;e.step();CHECK(e.trace.resets==deadresets);
    e.group.reset();e.driver.endAll(e.combat);e.ai.reset(e.in.home);CHECK(e.source.queuedGoals().count==0);CHECK(e.source.lastGoalResult()==0);
    CHECK(e.ai.state()==HollowAiState::Idle);printf("owner death/reset/absent-NVM cleanup PASS nav_requests=%u nav_failures=%u\n",e.nav_requests,e.nav_failures);
}
static void wallCache(World& world,const std::string& root) {
    Encounter e(world,root);for(unsigned i=0;i<12;++i){CHECK(e.target(false));e.step();}CHECK(e.out.target_visible);
    // Let the last fresh clear ray have age zero before presenting an occluded target.
    while((e.frame-1)%5){CHECK(e.target(false));e.step();}
    Vec3 hidden;int wall=-1;bool found=false;
    for(float x=-6;x<=6 && !found;x+=.25f)for(float z=-6;z<=6 && !found;z+=.25f){Vec3 p=e.in.feet+Vec3(x,0,z),floor;
        if(xz(p-e.in.feet)<1 || xz(p-e.in.feet)>6)continue;
        if(world.support(p,floor) && !world.los(e.in.feet,floor,&wall)){hidden=floor;found=true;}}
    CHECK(found);printf("wall target=%.6f,%.6f,%.6f source_part=%s tick=%u\n",hidden.x,hidden.y,hidden.z,world.data.parts[wall].name,e.frame);
    const unsigned measured=e.measured;unsigned stale=0;Vec3 known;bool blocked_sample=false;
    for(unsigned i=0;i<10;++i){e.in.player=hidden;e.step();
        if(e.measured==measured){++stale;CHECK(e.cached);}else{CHECK(!e.cached);CHECK(!e.out.target_visible);if(blocked_sample)CHECK(length(e.ai.lastKnownPlayer()-known)<.00001f);known=e.ai.lastKnownPlayer();blocked_sample=true;CHECK(e.group.attackers()==0);}}
    CHECK(stale<=4);CHECK(!e.cached);const auto before=e.source.decisions(),started=e.starts;
    for(unsigned i=0;i<180;++i){CHECK(e.target(false) || e.target(true));e.step();}
    CHECK(e.out.target_visible);CHECK(!e.source.error());CHECK(e.source.decisions()>=before);CHECK(e.starts>started);
    printf("wall cache stale_ticks=%u reacquired=%u decisions=%u PASS\n",stale,unsigned(e.out.target_visible),e.source.decisions());
}

int main(int argc,char** argv){CHECK(argc==3);setbuf(stdout,nullptr);const std::string root=argv[1];World world(root);Encounter e(world,root);
    FILE* csv=fopen(argv[2],"w");CHECK(csv);fprintf(csv,"tick,time,alive,fov,los,los_tick,los_age,before,state,visible,decision,cursor,count,result,phase,clip,clip_time,attack_finished,tae23,complete,resets,boundary,npc_x,npc_y,npc_z,yaw,player_x,player_y,player_z,distance_xz,vertical\n");
    Vec3 support;CHECK(world.support(e.in.feet,support));
    for(unsigned k=0;k<120;++k){CHECK(e.target(true));e.step(csv);CHECK(!e.out.target_visible);CHECK(e.source.decisions()==0);}
    while(e.starts==0 && e.frame<300){CHECK(e.target(false));e.step(csv);}CHECK(e.starts>0);
    const auto resets=e.trace.resets;
    for(unsigned k=0;k<900;++k){CHECK(e.target(true));e.step(csv);CHECK(e.out.target_visible);CHECK(e.trace.resets==resets);CHECK(!e.saw_home);}
    CHECK(e.longest*dt>e.cfg.lose_target_seconds);CHECK(e.hidden_boundaries>=2);CHECK(e.trace.max_consecutive>=2);CHECK(e.finished>=1);CHECK(e.trace.completes>=2);
    CHECK(e.driver.stats().windows_opened>0);CHECK(e.driver.stats().unknown_judges==0);CHECK(e.driver.stats().no_channel==0);
    printf("SUMMARY decisions=%u boundaries=%u hidden_boundaries=%u starts=%u clip_finished=%u outside_longest=%.3f resets=%u windows=%u/%u checks=%u\n",e.source.decisions(),e.trace.boundaries,e.hidden_boundaries,e.starts,e.finished,e.longest*dt,e.trace.resets,e.driver.stats().windows_opened,e.driver.stats().windows_closed,checks);
    fclose(csv);predicates(world,root);ownerEdges(world,root);wallCache(world,root);printf("ALL focused checks=%u PASS\n",checks);return 0;
}
