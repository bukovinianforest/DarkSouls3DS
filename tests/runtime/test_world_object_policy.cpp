#include "gameplay/progression/world_object_policy.h"
#include "engine/nav/ladders.h"
#include "engine/assets/scene_file.h"
#include "gameplay/progression/world_object_action.h"
#include "gameplay/progression/source_object_transform.h"
#include "engine/anim/character.h"
#include "gameplay/testing/world_interaction_input.h"
#include <cstdio>
#include <vector>
#include <limits>
using namespace ds;
using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}} while(0)
int main(int argc,char** argv) {
    using R=WorldObjectPolicy::Result;
    ProgressionState p;p.newGame(7);CHECK(p.enterMap(1001));
    const auto* door=WorldObjectPolicy::object(1001,"o1305_01");CHECK(door && door->entity==1011315);
    CHECK(!WorldObjectPolicy::object(1801,"o1305_01"));CHECK(!WorldObjectPolicy::object(1001,nullptr));
    if(!door)return 1;
    const auto before=p.snapshot();ProgressionState proposed;
    CHECK(WorldObjectPolicy::prepare(*door,p,&proposed)==R::Locked);
    CHECK(p.snapshot().flags_count==before.flags_count && !WorldObjectPolicy::opened(*door,p));
    CHECK(p.add(2019,1));CHECK(WorldObjectPolicy::prepare(*door,p,&proposed)==R::Ready);
    CHECK(!WorldObjectPolicy::opened(*door,p)); // no commit before actual animation admission
    CHECK(proposed.flag(11010191) && proposed.flag(61010504) && proposed.quantity(2019)==1);
    p=proposed;CHECK(WorldObjectPolicy::prepare(*door,p,&proposed)==R::AlreadyOpen);
    AsylumSaveData save;save.progression=p.snapshot();std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
    const auto size=AsylumSaveCodec::encode(save,bytes.data(),bytes.size());CHECK(size>0);
    AsylumSaveData decoded;CHECK(AsylumSaveCodec::decode(bytes.data(),size,&decoded));
    ProgressionState restored;CHECK(restored.restore(decoded.progression));
    CHECK(WorldObjectPolicy::opened(*door,restored) && restored.quantity(2019)==1);
    ProgressionState alternate;alternate.newGame();CHECK(alternate.enterMap(1001));
    CHECK(alternate.add(2100,1));CHECK(WorldObjectPolicy::prepare(*door,alternate,&proposed)==R::Ready);
    CHECK(proposed.quantity(2100)==1 && !proposed.has(2019));
    const auto* special=WorldObjectPolicy::object(1001,"o1314_0000");CHECK(special);
    if(special) { // a one-way door: only the side matters, and once open it is open for good
        CHECK(WorldObjectPolicy::eligible(*special,alternate)==R::OtherSide);
        ProgressionState opened;CHECK(WorldObjectPolicy::prepare(*special,alternate,&opened,true)==R::Ready);
        CHECK(opened.flag(11010160) && WorldObjectPolicy::eligible(*special,opened)==R::AlreadyOpen);
    }
    const auto* event=WorldObjectPolicy::object(1001,"o1318_01");CHECK(event);
    if(event)CHECK(WorldObjectPolicy::eligible(*event,alternate)==R::EventOwned);
    CHECK(alternate.enterMap(1002));CHECK(WorldObjectPolicy::eligible(*door,alternate)==R::Unsupported);
    const auto* chest=WorldObjectPolicy::object(1002,"o0110_0001");CHECK(chest);
    if(chest)CHECK(WorldObjectPolicy::eligible(*chest,alternate)==R::EventOwned);
    ProgressionState full;full.newGame();CHECK(full.enterMap(1001));CHECK(full.add(2019,1));
    for(uint32_t i=0;full.setFlag(900000000u+i);++i) {CHECK(i<10000);if(i>=10000)break;}
    CHECK(WorldObjectPolicy::prepare(*door,full,&proposed)==R::Capacity);
    CHECK(!WorldObjectPolicy::opened(*door,full) && full.quantity(2019)==1);
    ProgressionState ladders;ladders.newGame();CHECK(ladders.enterMap(1001));
    Vec3 foot(-3.205724f,-10.017428f,63.17f);
    const auto* source=WorldObjectPolicy::ladder(1001,foot);CHECK(source && source->entity==1011149);
    CHECK(!WorldObjectPolicy::ladderRegistered(1001,foot,ladders));
    CHECK(ladders.setFlag(11010100));CHECK(WorldObjectPolicy::ladderRegistered(1001,foot,ladders));
    CHECK(!WorldObjectPolicy::ladderRegistered(1002,foot,ladders));
    CHECK(!WorldObjectPolicy::ladder(1001,{std::numeric_limits<float>::quiet_NaN(),0,0}));
    for(float frame:{1.f/60,1.f/30,1.f/20,.1f,.2f}) {
        WorldObjectAction action;action.load(false);CHECK(action.begin());CHECK(!action.begin());
        float t=0;unsigned starts=0;while(t<.7f){const bool start=action.tick(frame,.5f,true,false);t+=frame;
            if(start){++starts;CHECK(t+1e-5f>=.5f && t<.5f+frame+1e-4f);}}
        CHECK(starts==1 && !action.complete());
        for(int i=0;i<100;++i)CHECK(!action.tick(frame,.5f,true,false));
        CHECK(!action.complete());CHECK(!action.tick(frame,.5f,true,true));CHECK(action.complete());
        action.load(false);CHECK(action.begin());CHECK(!action.tick(frame,.5f,false,false));CHECK(action.phase()==WorldObjectAction::Phase::Failed);
        action.load(true);CHECK(action.complete() && !action.begin());action.load(false);CHECK(!action.active());
        CHECK(action.begin());CHECK(!action.tick(std::numeric_limits<float>::quiet_NaN(),.5f,true,false));
    }
    // Observation-only driver never claims a closed door traversed or an
    // unregistered ladder climbed. Bounded failure is observable.
    {WorldInteractionInput input;WorldInteractionInput::View v;v.hp=100;v.grounded=true;
        for(int i=0;i<4000;++i)input.tick(1.f/60,v,91);
        CHECK(input.failed() && !input.complete());}
    {WorldInteractionInput input;WorldInteractionInput::View v;v.hp=100;v.grounded=true;
        v.feet={0,0,-.55f};v.facing={0,0,1};v.top=6;v.ladder_hint=true;unsigned presses=0;
        for(int i=0;i<120;++i)presses+=input.tick(1.f/60,v,89).a;
        CHECK(presses==1 && input.phase()==2); // valid source prompt wins over unreachable steering centering
    }
    if(argc==2) {
        // Exercise the actual private asset, not just the generated ObjAct rows.
        // The former yaw-only export silently left these four chests static.
        char chest_path[1024];std::snprintf(chest_path,sizeof(chest_path),"%s/maps/m10_02_00_00/objs/o0110/o0110.dsa",argv[1]);
        CharacterData data;CHECK(loadCharacter(chest_path,&data)==LoadError::None);
        CHECK(data.instance_count==5);
        for(const auto& r:world_source::kChestRotations) {
            unsigned found=0;
            for(uint32_t i=0;i<data.instance_count;++i)
                if(uint32_t(data.instances[i].entity_id)==r.entity && !std::strcmp(data.instances[i].name,r.part))++found;
            CHECK(found==1);
            float q[4]={0,0,0,1};CHECK(sourceObjectRotation(r.map,r.entity,r.part,q));
            float norm=0;for(float v:q)norm+=v*v;CHECK(std::fabs(norm-1.f)<1e-6f);
            const float before[4]={q[0],q[1],q[2],q[3]};
            CHECK(!sourceObjectRotation(1001,r.entity,r.part,q));
            CHECK(!sourceObjectRotation(r.map,r.entity+1,r.part,q));
            CHECK(!sourceObjectRotation(r.map,r.entity,"different-part",q));
            CHECK(!sourceObjectRotation(r.map,r.entity,nullptr,q));
            CHECK(!sourceObjectRotation(r.map,r.entity,r.part,nullptr));
            CHECK(!std::memcmp(before,q,sizeof(q)));
        }
        freeCharacter(&data);
        // Real source-converted NVM strips must have unique original MSB registrations.
        for(const auto* map:{"m18_01_00_00","m10_01_00_00","m10_02_00_00"}) {
            char path[1024];std::snprintf(path,sizeof(path),"%s/maps/%s/collision.dsc",argv[1],map);
            CollisionData data;CHECK(loadCollision(path,&data)==LoadError::None);
            if(!data.data)continue;
            NavMesh nav;CHECK(nav.init(&data));LadderSet set;set.build(nav);
            uint32_t id=!std::strcmp(map,"m18_01_00_00")?1801:!std::strcmp(map,"m10_01_00_00")?1001:1002;
            for(uint32_t i=0;i<set.count();++i) {
                const auto* binding=WorldObjectPolicy::ladder(id,set.ladder(i).foot);
                if(!binding)std::fprintf(stderr,"Unbound source ladder %s/%u %.6f %.6f %.6f\n",map,i,set.ladder(i).foot.x,set.ladder(i).foot.y,set.ladder(i).foot.z);
                CHECK(binding);
            }
            nav.shutdown();freeCollision(&data);
        }
    }
    std::printf("World object policy: %u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
