// HOST engine playback of real source clips; separate from native HID acceptance.
#include "engine/anim/animation.h"
#include "engine/anim/character.h"
#include "gameplay/character/actor_animation.h"
#include "gameplay/core/fixed_step.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
using namespace ds;using namespace ds::gameplay;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);std::abort();}}while(0)
int main(int argc,char**argv){
    CHECK(argc==2);
    for(const char* model:{"c2500","c2540","c2550"}) {
        CharacterData data;const std::string path=std::string(argv[1])+"/maps/m10_01_00_00/chars/"+model+"/"+model+".dsa";
        CHECK(loadCharacter(path.c_str(),&data)==LoadError::None);
        int run=-1,idle=-1,bone=-1;
        for(uint32_t i=0;i<data.anim_count;++i){if(data.anims[i].id==500)run=int(i);if(!data.anims[i].id)idle=int(i);}
        for(uint32_t i=0;i<data.bone_count;++i)if(!std::strcmp(data.bones[i].name,"L Calf"))bone=int(i);
        CHECK(run>=0 && idle>=0 && bone>=0);
        for(unsigned schedule=0;schedule<5;++schedule){
            AnimationSystem animation;CHECK(animation.init());const int registered=animation.registerModel(&data);CHECK(registered>=0);
            CHECK(animation.trackBone(registered,bone));const auto handle=animation.create(registered);CHECK(animation.valid(handle));
            animation.setLodInput(handle,true,1000);CHECK(playActorLocomotion(animation,handle,run,idle,.18f));
            FixedStep clock;Mat34 previous{};bool sampled=false;unsigned changes=0,wraps=0;float previous_time=0;
            for(unsigned frame=0;frame<300;++frame){
                const double mixed[]={1./120,1./60,1./30,1./20,.1,.2};
                const double dt=schedule==0?1./60:schedule==1?1./30:schedule==2?1./20:schedule==3?mixed[frame%6]:(frame%41==0?.8:1./60);
                CHECK(playActorLocomotion(animation,handle,run,idle,.18f));
                for(int n=clock.advance(dt);n>0;--n)animation.update(FixedStep::kStep);
                animation.evaluate();Mat34 pose;CHECK(animation.boneModelTransform(handle,bone,&pose));
                float delta=0;for(unsigned r=0;r<3;++r)for(unsigned c=0;c<4;++c)delta=std::fmax(delta,std::fabs(pose.m[r][c]-previous.m[r][c]));
                if(sampled && delta>.0001f)++changes;previous=pose;sampled=true;
                if(animation.time(handle)<previous_time)++wraps;previous_time=animation.time(handle);
                CHECK(animation.clip(handle)==run && animation.state(handle)==AnimState::Playing);
            }
            CHECK(changes>10 && wraps>1);
            CHECK(!playActorLocomotion(animation,handle,-1,idle,.18f));CHECK(animation.clip(handle)==idle);
            CHECK(!playActorLocomotion(animation,handle,-1,-1,.18f));CHECK(animation.state(handle)==AnimState::Stopped);
            CHECK(playActorLocomotion(animation,handle,run,idle,.18f));
            std::printf("RC31 animation model=%s schedule=%u actual_clip=500 changes=%u loops=%u idle_fallback=PASS stop=PASS\n",model,schedule,changes,wraps);
            animation.shutdown();CHECK(!animation.memory().total());
        }
        freeCharacter(&data);
    }
}
