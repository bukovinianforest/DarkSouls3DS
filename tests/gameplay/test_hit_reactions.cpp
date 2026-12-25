// The player's answers to blows: the clip by damage level and side, the slide, the turn of a thrown character, the gates of
// the bound clip, a broken guard, the ways to die and a blow that bounces off a guard.
#include "gameplay/character/animation_state.h"
#include "gameplay/character/character_controller.h"
#include <cmath>
#include <cstdio>
#include <initializer_list>

using namespace ds;
using namespace ds::gameplay;
static int checks=0,failures=0;
#define CHECK(x) do { ++checks; if(!(x)) { ++failures; fprintf(stderr,"%s:%d %s\n",__FILE__,__LINE__,#x); } } while(0)
static bool close(float a,float b,float e=1e-3f) { return std::fabs(a-b)<=e; }

namespace {
struct Floor final : WorldCollision {
    bool valid() const override { return true; }
    bool raycast(const Vec3& from,const Vec3& d,float reach,SurfaceHit* out) const override {
        if(d.y>=0 || from.y<0 || from.y>reach*-d.y)return false;
        if(out){*out=SurfaceHit();out->point=Vec3(from.x,0,from.z);out->normal=Vec3(0,1,0);out->distance=from.y/-d.y;}
        return true;
    }
    int resolveCapsule(Vec3*,float,float) const override { return 0; }
} g_floor;
constexpr float kDt=1/60.f;

CombatSettings sourceSettings() {
    CombatSettings s;s.native_stamina=true;s.native_regen=45;s.stamina_floor=-30;s.stagger_time=.8333f;s.guard_break_time=1.9f;
    s.physical_guard_fraction=1;s.block_stamina_per_damage=0;s.guard_raise_time=0;
    return s;
}
CharacterController player(float yaw=0) {
    CharacterController p;p.setCombatSettings(sourceSettings());p.setStart(Vec3(),yaw,&g_floor);
    for(int i=0;i<5;++i)p.update({},0,kDt,&g_floor);
    return p;
}
HitInfo blow(int level,Vec3 from,float push=0) {
    HitInfo h;h.damage=10;h.from=from;h.stamina_damage=20;h.source_damage_level=int8_t(level);h.push=push;h.unblockable=true;return h;
}
CharacterController::ActionClip clip(uint32_t id,float duration,float travel) {
    CharacterController::ActionClip c;c.clip_id=id;c.duration=duration;c.source_windows=true;c.count=2;c.distance[1]=travel;return c;
}
const Vec3 kFront(0,0,-1),kBehind(0,0,1),kLeft(-1,0,0),kRight(1,0,0); // around a player at the origin that faces -z
}

static void sides() {
    // The blow travels away from the attacker, so the side is the one the attacker stands on.
    CHECK(blowSide(0,-kFront)==BlowSide::Front && blowSide(0,-kBehind)==BlowSide::Behind);
    CHECK(blowSide(0,-kLeft)==BlowSide::Left && blowSide(0,-kRight)==BlowSide::Right);
    CHECK(blowSide(1.5707963f,-kLeft)==BlowSide::Front);                 // turned to the left, the same attacker is ahead
    CHECK(blowSide(0,Vec3())==BlowSide::Front);
    CHECK(blowSide(0,Vec3(.6f,0,.8f))==BlowSide::Front && blowSide(0,Vec3(.8f,0,.6f))==BlowSide::Left);
}

static void levels() {
    struct Row { int level; Vec3 from; uint32_t clip; };
    for(const Row& r:{Row{1,kFront,2002},{1,kLeft,2000},{1,kRight,2001},{1,kBehind,2003},{2,kFront,2006},{3,kBehind,2013},
                      {4,kFront,2016},{4,kLeft,2016},{10,kBehind,2017},{5,kRight,2052},{6,kLeft,2040},{7,kFront,2026},
                      {7,kBehind,2027},{9,kFront,2045},{11,kBehind,2088}}) {
        auto p=player();
        CHECK(p.hit(blow(r.level,r.from))==HitResult::Staggered && p.reactionClipId()==r.clip && !p.reactionBound());
    }
    auto p=player();
    CHECK(p.hit(blow(8,kFront))==HitResult::Staggered && p.reactionClipId()>=2020 && p.reactionClipId()<=2022);
    // Level 0 hurts and does not interrupt.
    auto q=player();
    CHECK(q.hit(blow(0,kFront))==HitResult::Damaged && q.health()<q.maxHealth() && q.state()==CharacterState::Idle);
    // A hit without a source level keeps the plain reaction.
    auto old=player();HitInfo plain;plain.damage=5;plain.from=kFront;
    CHECK(old.hit(plain)==HitResult::Staggered && !old.reactionClipId());
}

static void thrown() {
    // From the left: turned to the attacker, then thrown away from them along the clip.
    auto p=player();
    CHECK(p.hit(blow(4,kLeft,1.8f))==HitResult::Staggered && close(p.reactionYaw(),1.5707963f));
    auto c=clip(2016,4,-5);c.window_count=1;c.windows[0]={0,3.5f,CharacterController::ActionClip::Invulnerable};
    CHECK(!p.bindReaction(clip(2000,1,0)) && p.bindReaction(c) && !p.bindReaction(c) && p.reactionBound());
    CHECK(p.hit(blow(1,kFront))==HitResult::Ignored);                    // lying down
    for(int i=0;i<12;++i)p.update({},0,kDt,&g_floor);
    CHECK(close(p.yaw(),1.5707963f));
    for(int i=0;i<108;++i)p.update({},0,kDt,&g_floor);
    CHECK(close(p.position().x,2.5f,.02f) && close(p.position().z,0,.02f)); // half of it after 2 of 4 s; BlowM has no slide
    AnimationState a;AnimationClips clips;a.setClips(clips);a.update(p,kDt);
    CHECK(a.request().id==2016 && close(a.request().time,.5f) && a.request().normalized);
    for(int i=0;i<95;++i)p.update({},0,kDt,&g_floor);
    CHECK(p.state()==CharacterState::Staggered && !p.invulnerable());
    for(int i=0;i<30;++i)p.update({},0,kDt,&g_floor);
    CHECK(p.state()==CharacterState::Idle && close(p.position().x,5,.02f) && !p.reactionClipId());
}

static void slides() {
    SlideMotion m=slideMotion(Slide::M,1.2f);
    CHECK(close(m.at(0),0) && close(m.at(10),1.2f) && m.at(.1f)>m.at(.05f) && close(m.at(m.hold+m.fade),1.2f));
    CHECK(slideMotion(Slide::BlowM,2).at(1)==0 && slideMotion(Slide::None,2).at(1)==0 && slideMotion(Slide::S,0).at(1)==0);
    CHECK(slideMotion(Slide::GuardS,1).at(1)<.7f);
    auto p=player();p.hit(blow(2,kFront,1.2f));
    for(int i=0;i<45;++i)p.update({},0,kDt,&g_floor);
    CHECK(close(p.position().z,1.2f,.02f) && close(p.position().x,0));   // slid back, also without a bound clip
    CHECK(close(pushFacing(0,Vec3(0,0,-1)),1) && close(pushFacing(0,Vec3(1,0,-1)),.5f) && pushFacing(0,Vec3(0,0,1))==0);
}

static void guard() {
    PlayerInput up;up.guard=true;
    auto p=player();for(int i=0;i<5;++i)p.update(up,0,kDt,&g_floor);
    auto h=blow(1,kFront,1);h.unblockable=false;h.stamina_damage=1000;h.blocked_damage=0;
    auto s=sourceSettings();s.block_stamina_per_damage=1;s.source_guard_motion=2;
    p.setCombatSettings(s);
    CHECK(p.guardUp() && p.hit(h)==HitResult::GuardBroken && p.reactionClipId()==164 && p.health()==p.maxHealth());
    // A great blow through a guard without the stamina to hold it throws the one who guards.
    auto q=player();for(int i=0;i<5;++i)q.update(up,0,kDt,&g_floor);
    q.setCombatSettings(s);h.source_damage_level=7;
    CHECK(q.hit(h)==HitResult::GuardBroken && q.reactionClipId()==2026 && q.health()<q.maxHealth());
    CHECK(sourceGuardBreakRemovesGuard(7,47,100,true) && !sourceGuardBreakRemovesGuard(7,47,100,true,true)); // 115, 95 in two hands
}

static void deaths() {
    struct Row { int level; Vec3 from; unsigned physical; bool fire; uint32_t clip; };
    for(const Row& r:{Row{1,kFront,0,false,6000},{1,kBehind,1,false,6011},{2,kLeft,2,false,6030},{3,kBehind,3,false,6021},{1,kFront,1,true,6040},
                      {1,kBehind,0,true,6041},{7,kFront,1,false,6052},{4,kBehind,0,false,6053},{6,kFront,0,false,6055},{9,kFront,0,false,6060}}) {
        auto p=player();auto h=blow(r.level,r.from);h.damage=1e4f;h.physical=uint8_t(r.physical);h.fire=r.fire;
        CHECK(p.hit(h)==HitResult::Killed && p.reactionClipId()==r.clip && deathPack(r.clip)>=kDeathPack);
    }
    CHECK(!deathPack(6065) && deathPack(6000)==140 && deathPack(6083)==154);
    // The clip starts when it arrives; the fade to black waits for its end. Without it the plain death plays.
    AnimationClips clips;clips.death=6065;
    auto p=player();const float plain=p.combatSettings().death_time;p.kill();AnimationState a;a.setClips(clips);
    for(int i=0;i<30;++i){p.update({},0,kDt,&g_floor);a.update(p,kDt);}
    CHECK(p.reactionClipId()==6000 && a.request().id==clips.stagger && a.request().time<=.4f);
    CHECK(p.bindReaction(clip(6000,4,0)) && close(p.combatSettings().death_time,4.5f,.02f));
    a.update(p,kDt);CHECK(a.request().id==6000 && a.request().time==0);
    for(int i=0;i<600;++i)p.update({},0,kDt,&g_floor);
    a.update(p,kDt);CHECK(p.state()==CharacterState::Dead && a.request().id==6000 && a.request().time==1);
    p.setStart(Vec3(),0,&g_floor);CHECK(p.state()!=CharacterState::Dead && close(p.combatSettings().death_time,plain,1e-6f)); // the next death is its own
    auto q=player();q.kill();CHECK(q.chooseDeath(kPetrifiedClip) && q.reactionClipId()==kPetrifiedClip);
    q.refuseReaction();a.update(q,kDt);CHECK(a.request().id==6065);
}

static void rebound() {
    auto p=player();
    CHECK(!p.rebound(233200,20));                                        // only out of an attack
    CharacterController::ActionClip attack;attack.clip_id=233000;attack.duration=1;
    CHECK(p.startAction(attack,p.position(),0));
    const float before=p.stamina();
    CHECK(p.rebound(233200,20) && p.state()==CharacterState::Staggered && p.reactionClipId()==233200 && close(p.stamina(),before-20));
    CHECK(p.bindReaction(clip(233200,1.3f,-.08f)));
}

int main() {
    sides();levels();thrown();slides();guard();deaths();rebound();
    printf("hit reactions: %d checks, %d failures\n",checks,failures);
    return failures?1:0;
}
