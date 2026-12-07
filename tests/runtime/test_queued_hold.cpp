#include "gameplay/testing/queued_button_tap.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "gameplay/testing/seam_residency_input.h"
using ds::gameplay::QueuedButtonTap;
int main(){
    QueuedButtonTap q;auto e=q.tickHeld(false,true,false);assert(e.down&&e.held&&!e.up);
    e=q.tickHeld(false,true,false);assert(!e.down&&e.held&&!e.up);
    e=q.tickHeld(true,true,false);assert(!e.down&&!e.held&&e.up);
    e=q.tickHeld(false,true,false);assert(e.down&&e.held&&!e.up);
    e=q.tickHeld(false,true,false);assert(!e.down&&!e.held&&e.up);
    e=q.tickHeld(false,true,false);assert(e.down&&e.held&&!e.up);
    e=q.tickHeld(false,false,false);assert(!e.down&&!e.held&&e.up);
    e=q.tickHeld(false,false,false);assert(!e.down&&!e.held&&!e.up);
    e=q.tickHeld(true,true,true);assert(!e.down&&!e.held&&!e.up); // physical input owns its poll; request retained
    e=q.tickHeld(false,true,false);assert(e.down&&e.held&&!e.up);
    e=q.tickHeld(false,true,false);assert(e.up&&!e.down&&!e.held);
    e=q.tickHeld(false,true,false);assert(e.down&&e.held);
    e=q.tickHeld(false,false,false,true);assert(e.up&&!e.held);
    e=q.tickHeld(false,false,false,true);assert(!e.down&&!e.up&&!e.held);
    for(unsigned polls:{20u,30u,60u})for(unsigned repeat=0;repeat<100;++repeat){
        QueuedButtonTap t;bool last=false;unsigned downs=0,ups=0;
        for(unsigned p=0;p<polls*2;++p){const auto x=t.tickHeld(p==polls/3,p<polls,false);
            assert(!(x.up&&(x.down||x.held)));assert(!x.down||!last);assert(!x.up||last);
            if(x.down)++downs;if(x.up)++ups;last=x.held;}
        assert(!last&&downs==3&&ups==3&&t.rejected()==0);
    }
    for(float dt:{1.f/20,1.f/30,1.f/60}){
        using namespace ds;using namespace ds::gameplay;SeamResidencyInput d;
        const auto center=(vec3(burg_source::kSeamA)+vec3(burg_source::kSeamB))*.5f,normal=vec3(burg_source::kIntoBurg);
        Vec3 p=center+normal*2.6f;uint32_t map=world_maps::Burg;
        for(unsigned n=0;n<15000 && !d.complete() && !d.failed();++n){
            const float before=dot(p-center,normal);const auto input=d.tick(dt,map,p,true);p+=input.direction*(2.2f*dt);
            const float after=dot(p-center,normal);
            if(map==world_maps::Burg && before>=0 && after<0)map=world_maps::Firelink;
            else if(map==world_maps::Firelink && before<=0 && after>0)map=world_maps::Burg;
        }
        assert(d.complete() && !d.failed() && d.crossings()==6 && map==world_maps::Burg);
    }
    ds::gameplay::SeamResidencyInput bad;assert(bad.tick(.02f,0,{},true).exit && bad.failed());
    std::puts("queued hold/tap and synthetic source-seam direction/crossing unit at20/30/60 PASS; no native collision claim");
}
