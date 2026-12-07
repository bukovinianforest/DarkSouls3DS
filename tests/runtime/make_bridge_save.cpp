// Offline diagnostic copy only. Never linked into ARM or shipped as an active save.
#include "gameplay/boss/hellkite_encounter.h"
#include "gameplay/progression/burg_source_tables.h"
#include "engine/collision/collision_world.h"
#include "engine/collision/collision_query.h"
#include <cstdio>
using namespace ds;using namespace ds::gameplay;
int main(int argc,char**argv) {
    if(argc!=4)return 2;AsylumSaveData save;ProgressionState p;
    if(!AsylumSaveCodec::loadFile(argv[1],&save)||!p.restore(save.progression))return 3;
    if(!p.flag(11010901)||p.flag(11010791)||p.flag(11010900)) {
        puts("Fixture requires existing source Taurus victory and no Hellkite entry/death");return 4;
    }
    const hellkite_source::Region* entry=nullptr;
    for(const auto& r:hellkite_source::kRegions)if(r.id==1012305)entry=&r;
    if(!entry)return 5;
    // Prior source event10790 is an explicit initial condition. No AI/actor
    // state is injected and the runtime must enter10791 with ordinary movement.
    if(!p.enterMap(1001)||!p.setFlag(11010790))return 6;
    CollisionData data;if(loadCollision(argv[3],&data)!=LoadError::None)return 7;
    CollisionWorld world;CollisionQuery query;
    struct Cleanup {CollisionQuery& q;CollisionWorld& w;CollisionData& d;
        ~Cleanup(){q.shutdown();w.shutdown();freeCollision(&d);}} cleanup{query,world,data};
    if(!world.init(&data)||!query.init(&world))return 8;
    Vec3 feet=entry->point+Vec3(std::sin(entry->yaw),0,std::cos(entry->yaw))*(entry->depth*.5f+1.5f);
    feet.y=entry->point.y+entry->height-.1f;GroundHit hit;
    if(!query.groundQuery(feet,1,3,0,&hit)||hit.normal.y<.6f) {
        printf("No supported fixture at source1012305 approach (%.7f %.7f %.7f)\n",feet.x,feet.y,feet.z);return 9;
    }
    feet.y=hit.height;save.progression=p.snapshot();save.checkpoint_valid=true;
    save.checkpoint_entity=burg_source::kCheckpoint;save.checkpoint_position=feet;save.checkpoint_yaw=entry->yaw;
    if(!AsylumSaveCodec::saveFile(argv[2],save))return 10;
    printf("OFFLINE isolated bridge fixture: original Taurus11010901 retained; source10790 initial=true;10791/death=false. Position derived1.5m beyond1012305 long axis, supported original collision=%s normal=%.7f pos=(%.7f %.7f %.7f) yaw=%.7f. Existing character/equipment/inventory/quests retained. Codec10/12. No runtime mutation.\n",
        data.parts[hit.surface.part].name,hit.normal.y,feet.x,feet.y,feet.z,save.checkpoint_yaw);
}
