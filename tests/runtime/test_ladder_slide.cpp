#include "gameplay/character/character_controller.h"
#include "gameplay/core/fixed_step.h"
#include "engine/anim/character.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace ds;using namespace ds::gameplay;

struct Floors:WorldCollision {
    bool missing_bottom=false;
    bool valid()const override{return true;}
    bool raycast(const Vec3& o,const Vec3& d,float distance,SurfaceHit* hit)const override {
        if(d.y>=0)return false;
        const float y=o.z>.15f?10.f:0.f;
        if(missing_bottom && y==0)return false;
        const float t=(y-o.y)/d.y;
        if(t<0 || t>distance)return false;
        hit->point=o+d*t;hit->normal={0,1,0};hit->distance=t;return true;
    }
    int resolveCapsule(Vec3* p,float,float)const override {
        const float floor=p->z>.15f?10.f:0.f;
        if(p->y<floor){p->y=floor;return 1;}return 0;
    }
};
bool sample(const CharacterData& data,uint32_t id,CharacterController::LadderClip& out) {
    unsigned index=0;while(index<data.anim_count && data.anims[index].id!=id)++index;
    if(index==data.anim_count)return false;
    out.clip_id=id;out.duration=data.anims[index].duration;out.count=32;
    for(int k=0;k<out.count;++k) {
        Vec3 p;float yaw=0;
        if(!rootMotionDelta(data,index,0,out.duration*float(k)/31,&p,&yaw))return false;
        out.forward[k]=p.z;out.up[k]=p.y;out.turn[k]=yaw;
    }
    return true;
}
int main(int argc,char**argv) {
    assert(argc==2);CharacterData data;assert(loadCharacter(argv[1],&data)==LoadError::None);
    CharacterController::LadderClip normal[CharacterController::kLadderMoves],slides[4];
    const uint32_t ids[]={7010,7011,7012,7013,7014,7020,7021,7022,7023,7024},sid[]={7000,7001,7005,7002};
    for(unsigned i=0;i<10;++i)assert(sample(data,ids[i],normal[i]));
    for(unsigned i=0;i<4;++i)assert(sample(data,sid[i],slides[i]));
    assert(std::fabs(slides[1].up[31]+.5f)<1e-5f && std::fabs(slides[1].duration-.1f)<1e-6f);
    {CharacterController missing;assert(!missing.setLadderSlideClips(nullptr));
     auto saved=slides[1].duration;slides[1].duration=0;assert(!missing.setLadderSlideClips(slides));slides[1].duration=saved;
     assert(missing.setLadderClips(normal));}
    for(unsigned schedule=0;schedule<6;++schedule) {
        Floors world;CharacterController p;p.setStart({0,0,-.5f},3.14159265f,&world);assert(p.grounded());
        assert(p.setLadderClips(normal) && p.setLadderSlideClips(slides));
        CharacterController::LadderSpec ladder;ladder.foot={0,0,0};ladder.facing={0,0,1};ladder.top=10;
        float descent[2]{};
        for(unsigned pass=0;pass<2;++pass) {
            assert(p.startClimb(ladder,false,&world));PlayerInput input;input.move_z=1;
            for(unsigned i=0;i<3000 && p.state()==CharacterState::Climbing;++i){p.update(input,0,1.f/60,&world);assert(p.takeLandedHeight()==0);}
            assert(p.grounded() && p.position().y==10 && p.state()==CharacterState::Idle);
            assert(p.startClimb(ladder,true,&world));input.move_z=-1;FixedStep clock;bool requested=false,seen=false,exit=false;
            for(unsigned f=0;f<3000 && p.state()==CharacterState::Climbing;++f) {
                const double dt=schedule==0?1./60:schedule==1?1./30:schedule==2?1./20:
                    f%17==16?(schedule==4?.1:schedule==5?.2:1./20):f%2?1./60:1./30;
                const int steps=clock.advance(dt);
                for(int k=0;k<steps && p.state()==CharacterState::Climbing;++k) {
                    input.ladder_slide=pass && !requested && p.climbClipId()!=7020;
                    requested|=input.ladder_slide;
                    p.update(input,0,FixedStep::kStep,&world);descent[pass]+=FixedStep::kStep;
                    assert(p.takeLandedHeight()==0);
                    seen|=p.climbClipId()==7001 || p.climbClipId()==7005;exit|=p.climbClipId()==7002;
                    if(!(p.position().y>=0 && p.health()==100))std::fprintf(stderr,"ladder boundary pass=%u f=%u clip=%u y=%.9f HP=%.9f\n",pass,f,p.climbClipId(),p.position().y,p.health());
                    assert(p.position().y>=0 && p.health()==100);
                }
            }
            assert(p.grounded() && p.position().y==0 && p.state()==CharacterState::Idle && !p.ladderSliding());
            p.update({},0,1.f/60,&world);assert(p.takeLandedHeight()==0);
            assert(!pass || (requested && seen && exit));
        }
        assert(descent[1]<descent[0]*.6f);
        std::printf("Ladder schedule%u normal=%.6f slide=%.6f source root/exit retained\n",schedule,descent[0],descent[1]);
        assert(p.startClimb(ladder,false,&world));p.kill();assert(!p.climbClipId() && !p.ladderSliding());
        p.setStart({0,0,-.5f},3.14159265f,&world);assert(p.startClimb(ladder,false,&world));
        assert(!p.startClimb(ladder,true,&world));
        assert(p.cancelClimb() && !p.climbClipId() && !p.ladderSliding() && !p.cancelClimb() && p.health()==100);
    }
    { // Component fault injection: no supporting floor at the exit. The
      // source slide must yield on a rung, leaving ordinary reversal usable.
        Floors world;CharacterController p;p.setStart({0,0,-.5f},3.14159265f,&world);
        assert(p.setLadderClips(normal) && p.setLadderSlideClips(slides));
        CharacterController::LadderSpec ladder;ladder.foot={0,0,0};ladder.facing={0,0,1};ladder.top=10;
        assert(p.startClimb(ladder,false,&world));PlayerInput input;input.move_z=1;
        for(unsigned i=0;i<3000 && p.state()==CharacterState::Climbing;++i)p.update(input,0,1.f/60,&world);
        assert(p.grounded() && p.position().y==10 && p.startClimb(ladder,true,&world));
        world.missing_bottom=true;input.move_z=-1;bool requested=false,seen=false;
        for(unsigned i=0;i<1000;++i) {
            input.ladder_slide=!requested && p.climbClipId()!=7020;requested|=input.ladder_slide;
            p.update(input,0,1.f/60,&world);seen|=p.climbClipId()==7001 || p.climbClipId()==7005;
            assert(p.state()==CharacterState::Climbing && p.climbClipId()!=7002 && p.position().y>=0 && p.health()==100);
            if(seen && !p.ladderSliding())break;
        }
        assert(requested && seen && !p.ladderSliding());input.ladder_slide=false;input.move_z=1;
        for(unsigned i=0;i<3000 && p.state()==CharacterState::Climbing;++i)p.update(input,0,1.f/60,&world);
        assert(p.grounded() && p.position().y==10 && p.state()==CharacterState::Idle && p.health()==100);
    }
    freeCharacter(&data);
    std::puts("Source ladder slides: actual four motions, six schedules, repeated usage, grounded exits, no HP loss, missing resources and death owner cleanup PASS");
}
