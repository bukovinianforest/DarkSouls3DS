// Offline diagnostic placement of an isolated save copy, never ARM-linked.
// Keeps every existing quest/inventory flag; source6001 remains entirely runtime-owned.
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/world_maps.h"
#include "engine/assets/scene_file.h"
#include "engine/collision/collision_world.h"
#include "engine/collision/collision_query.h"
#include <cstdio>
#include <cmath>
using namespace ds;using namespace ds::gameplay;
int main(int argc,char**argv) {
    if(argc!=4)return 2;AsylumSaveData d;ProgressionState p;
    if(!AsylumSaveCodec::loadFile(argv[1],&d)||!p.restore(d.progression))return 3;
    for(unsigned f=1000;f<=1029;++f)if(p.flag(f)) {printf("Existing Solaire state%u; fixture refuses to reset progress\n",f);return 4;}
    if(p.flag(909)||p.flag(11010591)||p.flag(50000000)||p.flag(11510594))return 5;
    if(!p.enterMap(1001))return 6;
    CollisionData data;if(loadCollision(argv[3],&data)!=LoadError::None)return 7;
    CollisionWorld world;CollisionQuery query;
    struct Cleanup {CollisionQuery& q;CollisionWorld& w;CollisionData& d;
        ~Cleanup(){q.shutdown();w.shutdown();freeCollision(&d);}} cleanup{query,world,data};
    if(!world.init(&data)||!query.init(&world))return 8;
    const float yaw=.174532925199f;
    Vec3 feet=Vec3(-34.5089988708f,4.09100008f,124.17199707f)-Vec3(std::sin(yaw),0,std::cos(yaw))*1.5f;
    GroundHit hit;
    if(!query.groundQuery(feet,.8f,2,0,&hit)||hit.normal.y<.6f) {
        for(int i=0;i<8;++i) {
            const float a=float(i)*.785398163f;
            const Vec3 point=Vec3(-34.5089988708f,4.09100008f,124.17199707f)+Vec3(std::sin(a),0,std::cos(a))*1.5f;
            const bool support=query.groundQuery(point,2,4,0,&hit);
            printf("source platform approach probe angle=%.4f xz=%.7f %.7f supported=%u y=%.7f normal=%.5f\n",a,point.x,point.z,unsigned(support),hit.height,hit.normal.y);
        }
        return 9;
    }
    feet.y=hit.height;
    d.progression=p.snapshot();d.checkpoint_valid=true;d.checkpoint_entity=burg_source::kCheckpoint;
    // The source c0000 and CharacterController face -Z at yaw0. The original
    // diagnostic origin is in front of6001: face back toward that source NPC.
    d.checkpoint_position=feet;d.checkpoint_yaw=yaw-3.14159265359f;
    if(!AsylumSaveCodec::saveFile(argv[2],d))return 10;
    printf("OFFLINE diagnostic initial save COPY: map1001, 1.5m from source6001 on its platform, facing NPC using CharacterController -Z convention, source HKX support part=%s y=%.7f normal=%.7f; player=(%.7f %.7f %.7f) yaw=%.7f; initial flags1000..1029/909/gift/relocation absent, inventory and permanent defeats preserved. No runtime mutation. Codec10/12.\n",
        data.parts[hit.surface.part].name,hit.height,hit.normal.y,feet.x,feet.y,feet.z,d.checkpoint_yaw);
}
