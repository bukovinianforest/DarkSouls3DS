#include "gameplay/testing/burg_combat_test.h"
#include "gameplay/testing/button_tap.h"
#include "gameplay/progression/burg_encounters.h"
#include "gameplay/progression/burg_source_tables.h"
#include "gameplay/character/player_items.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/core/world_collision.h"
#include "gameplay/core/fixed_step.h"
#include "engine/collision/collision_world.h"
#include "engine/collision/collision_query.h"
#include <cstring>
#include <cstdio>
#include <cmath>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"treasure70 %d: %s\n",__LINE__,#x);}}while(0)
int main(int argc,char**argv) {
    if(argc!=2)return 2;
    {
        ButtonTap tap;auto edge=tap.tick(true);
        CHECK(edge.down && edge.held && !edge.up);
        edge=tap.tick(false);CHECK(!edge.down && !edge.held && edge.up);
        edge=tap.tick(false);CHECK(!edge.down && !edge.held && !edge.up);
        edge=tap.tick(true);CHECK(edge.down && edge.held && !edge.up);
        edge=tap.tick(true);CHECK(!edge.down && !edge.held && edge.up);
        edge=tap.tick(true,true);CHECK(!edge.down && !edge.held && !edge.up);
        edge=tap.tick(false);CHECK(!edge.down && !edge.held && !edge.up);
    }
    const auto& item=burg_encounter::kTreasures[1];CHECK(item.lot==1010070 && item.entity==-1);
    CHECK(item.flag==51010070 && item.item==401 && item.count==1 && item.category==3);
    {
        // Corpse o0502_0010: ItemLot 1010260 = 4 Alluring Skulls (goods 294), flag 51010260.
        int skull=-1;for(unsigned i=0;i<sizeof(burg_encounter::kTreasures)/sizeof(burg_encounter::kTreasures[0]);++i)
            if(!std::strcmp(burg_encounter::kTreasures[i].part,"o0502_0010"))skull=int(i);
        CHECK(skull>=0);
        if(skull>=0) {
            const auto& t=burg_encounter::kTreasures[skull];
            CHECK(t.lot==1010260 && t.flag==51010260 && t.item==294 && t.count==4 && t.entity==-1);
            ProgressionState state;state.newGame(7);CHECK(state.initializeKnightEquipment());CHECK(state.enterMap(1001));
            CHECK(collectBurgTreasure(unsigned(skull),state)==ProgressionState::LotResult::Awarded);
            CHECK(state.quantity(294)==4 && state.flag(51010260));
            CHECK(collectBurgTreasure(unsigned(skull),state)==ProgressionState::LotResult::AlreadyAwarded && state.quantity(294)==4);
            CHECK(state.selectConsumable(294));
        }
    }
    {
        // Parish corpses (MSB m10_01): lot = 50000000 + flag offset, one 100 % row each.
        struct Want { const char* part; uint32_t lot,item; uint8_t category; };
        const Want want[]={{"o0500_0000",1010000,2017,3},{"o0502_0012",1010280,401,3},{"o0502_0013",1010300,1451000,0},
                           {"o0500_0011",1010140,2001,3},{"o0500_0005",1010520,1100000,0},{"o0500_0033",1010500,403,3},
                           {"o0504_0000",1010050,396,3}};
        ProgressionState state;state.newGame(7);CHECK(state.initializeKnightEquipment());CHECK(state.enterMap(1001));
        for(const auto& w:want) {
            int index=-1;for(unsigned i=0;i<sizeof(burg_encounter::kTreasures)/sizeof(burg_encounter::kTreasures[0]);++i)
                if(!std::strcmp(burg_encounter::kTreasures[i].part,w.part))index=int(i);
            CHECK(index>=0);if(index<0)continue;
            const auto& t=burg_encounter::kTreasures[index];
            CHECK(t.lot==w.lot && t.flag==50000000u+w.lot && t.item==w.item && t.count==1 && t.category==w.category && t.entity==-1);
            CHECK(collectBurgTreasure(unsigned(index),state)==ProgressionState::LotResult::Awarded && state.flag(t.flag));
            CHECK(collectBurgTreasure(unsigned(index),state)==ProgressionState::LotResult::AlreadyAwarded);
        }
        // Humanity (lot 1010040) waits for jar 1011502 in EMEVD 11010400 and is not a plain pickup.
        for(const auto& t:burg_encounter::kTreasures)CHECK(t.lot!=1010040);
        CHECK(state.quantity(2017)==1 && state.quantity(2001)==1 && state.quantity(396)==1 &&
              state.quantity(ItemKind::Weapon,1100000)==1 && state.quantity(ItemKind::Weapon,1451000)==1);
        // Nameless Soldier soul: SpEffect 3273 credits 1000 souls through the Large Soul path.
        const uint32_t souls=state.souls();
        CHECK(state.canConsumeResourceItem(403));
        const auto use=state.consumeResourceItem(403);
        CHECK(use.consumed && use.souls==1000 && state.souls()==souls+1000 && !state.has(403));
    }
    CollisionData data;char path[1024];std::snprintf(path,sizeof(path),"%s/collision.dsc",argv[1]);
    CHECK(loadCollision(path,&data)==LoadError::None);if(!data.data)return 1;
    CollisionWorld world;CHECK(world.init(&data));
    // The walls of light stand until the player walks through them (EMEVD 11010090); this route begins behind that.
    for(uint32_t i=0;i<data.part_count;++i)
        for(const char* wall:{"o1416_0000","o1419_0000"})if(!std::strcmp(data.parts[i].name,wall))world.setPartEnabled(i,false);
    CollisionQuery query;CHECK(query.init(&world));
    EngineWorldCollision collision;CHECK(collision.bind(&query));
    for(int schedule=0;schedule<4;++schedule) {
        ProgressionState state;state.newGame(7);CHECK(state.initializeKnightEquipment());CHECK(state.enterMap(1001));
        CharacterController player;player.setStart({-47.77f,-21.79f,35.62f},0,&collision);
        Vec3 last=player.position();float still=0;unsigned broken=0;
        BurgCombatTest driver;FixedStep clock;unsigned grants=0,attempts=0;bool done=false;float elapsed=0;
        for(unsigned frame=0;frame<12000;++frame) {
            const float dt=schedule==0?1.f/60:schedule==1?1.f/30:schedule==2?1.f/20:(frame%3?1.f/30:1.f/20);
            BurgCombatTest::View v;v.map=1001;v.feet=player.position();v.alive=player.health()>0;v.grounded=player.grounded();
            v.treasure70=state.flag(item.flag);v.treasure70_count=state.quantity(401);
            const auto in=driver.tick(dt,v,10);elapsed+=dt;
            if(in.a) {
                ++attempts;
                if(canInteractAt(player,collision,{item.x,item.y,item.z})) {
                    const auto result=collectBurgTreasure(1,state);
                    if(result==ProgressionState::LotResult::Awarded)++grants;
                }
            }
            if(in.exit){done=driver.phase()==BurgCombatTest::Phase::Done;break;}
            PlayerInput input;input.move_x=in.direction.x;input.move_z=-in.direction.z;
            for(int steps=clock.advance(dt);steps>0;--steps)player.update(input,0,FixedStep::kStep,&collision);
            // Breakable props stand solid (2cd841f): where one stops the walker, break it as a roll or a blow would.
            still=length(player.position()-last)<.002f && length(in.direction)>.1f?still+dt:0;last=player.position();
            if(still>1) {
                still=0;
                for(uint32_t p=0;p<data.part_count;++p) {
                    const auto& c=data.parts[p];
                    const bool near=c.aabb_min[0]<last.x+.8f && c.aabb_max[0]>last.x-.8f && c.aabb_min[2]<last.z+.8f && c.aabb_max[2]>last.z-.8f &&
                                    c.aabb_min[1]<last.y+1.7f && c.aabb_max[1]>last.y-.3f;
                    if(near && (c.flags&dsf::kCollPartBreakable) && !world.partRemoved(p) && world.removePart(p))++broken;
                }
            }
            CHECK(player.position().y>-28 && player.health()>0);
        }
        CHECK(done && grants==1 && attempts>=5 && state.quantity(401)==1 && state.flag(item.flag));
        CHECK(player.grounded() && std::fabs(player.position().y+25.75f)<.8f);
        CHECK(collectBurgTreasure(1,state)==ProgressionState::LotResult::AlreadyAwarded);
        CHECK(BonfireController().interact(burg_source::kBonfire,state)==BonfireController::Result::Rested);
        CHECK(collectBurgTreasure(1,state)==ProgressionState::LotResult::AlreadyAwarded);
        CHECK(state.enterMap(1002));CHECK(collectBurgTreasure(1,state)==ProgressionState::LotResult::UnknownLot);
        CHECK(state.enterMap(1001));CHECK(collectBurgTreasure(1,state)==ProgressionState::LotResult::AlreadyAwarded);
        AsylumSaveData save;save.progression=state.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
        const auto n=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(n>0);
        AsylumSaveData loaded;CHECK(AsylumSaveCodec::decode(bytes,n,&loaded));ProgressionState reloaded;CHECK(reloaded.restore(loaded.progression));
        CHECK(reloaded.quantity(401)==1 && reloaded.flag(item.flag));
        CHECK(collectBurgTreasure(1,reloaded)==ProgressionState::LotResult::AlreadyAwarded);
        std::printf("treasure70 schedule=%d elapsed=%.3f A=%u grants=%u broken=%u feet=(%.4f %.4f %.4f)\n",schedule,elapsed,attempts,grants,broken,player.position().x,player.position().y,player.position().z);
    }
    ProgressionState full;full.newGame(1);full.enterMap(1001);
    {
        BurgCombatTest driver;BurgCombatTest::View v;v.map=1001;v.alive=v.grounded=true;
        v.souls=321;v.estus_count=10;driver.tick(.1f,v,14);
        v.souls=501;
        CHECK(driver.tick(.1f,v,14).item);
        CHECK(!driver.tick(.1f,v,14).item); // never spam an in-flight item action
        v.estus_count=4;CHECK(!driver.tick(.1f,v,14).item);
        CHECK(length(driver.tick(.1f,v,14).direction)>0);
    }
    for(unsigned mode:{12u,13u}) {
        BurgCombatTest driver;BurgCombatTest::View v;v.alive=v.grounded=v.locked=true;v.map=1001;
        v.count=1;v.enemies[0].feet={3,0,0};unsigned rolls=0,guards=0;
        for(unsigned frame=0;frame<360;++frame) {
            v.firebomb_age=frame>45?float(frame-45)/30:-1;
            const auto in=driver.tick(1.f/30,v,mode);rolls+=in.roll;guards+=in.guard;
        }
        CHECK(rolls==(mode==13?1u:0u));CHECK((guards>0)==(mode==12));
        v.alive=false;CHECK(driver.tick(.1f,v,mode).exit);
    }
    for(unsigned i=0;i<ProgressionState::kMaxGoods;++i)CHECK(full.add(90000+i,1));
    CHECK(collectBurgTreasure(1,full)==ProgressionState::LotResult::Capacity);
    CHECK(full.quantity(401)==0 && !full.flag(item.flag));
    {
        // Driver sequencing fixture only. Real collision paths and runtime
        // deaths/rewards are checked separately; the driver only emits inputs.
        BurgCombatTest driver;BurgCombatTest::View v;v.alive=v.grounded=v.treasure70=true;
        v.treasure70_count=1;v.map=1001;v.checkpoint=1022960;v.souls=321;
        for(int i=0;i<25;++i)driver.tick(.1f,v,11);
        for(unsigned i=8;i<13;++i){v.feet=BurgInputTest::kRoute[i];CHECK(!driver.tick(.1f,v,11).exit);}
        v.feet={-17,-13.36f,64};driver.tick(.1f,v,11);
        v.alive=false;CHECK(!driver.tick(.1f,v,11).exit);
        v.alive=true;v.map=1002;v.souls=0;v.recovery_map=1001;v.recovery_souls=321;v.recovery={-17,-13.36f,64};
        driver.tick(.1f,v,11);driver.tick(.1f,v,11);
        for(const auto& corner:BurgCombatTest::kFirelinkReturn){v.feet=corner;CHECK(!driver.tick(.1f,v,11).exit);}
        v.map=1001;
        for(unsigned i=0;i<13;++i){v.feet=BurgInputTest::kRoute[i];CHECK(!driver.tick(.1f,v,11).exit);}
        v.feet=v.recovery;CHECK(driver.tick(.1f,v,11).a);
        v.recovery_souls=0;v.souls=321;driver.tick(.1f,v,11);
        for(unsigned i=13;i<19;++i){v.feet=BurgInputTest::kRoute[i];CHECK(!driver.tick(.1f,v,11).exit);}
        bool rest=false;for(int i=0;i<15;++i)rest|=driver.tick(.1f,v,11).a;CHECK(rest);
        v.checkpoint=1012962;driver.tick(.1f,v,11);CHECK(driver.phase()==BurgCombatTest::Phase::Done);
        bool finished=false;for(int i=0;i<90;++i)finished|=driver.tick(.1f,v,11).exit;CHECK(finished);
        CHECK(v.treasure70 && v.treasure70_count==1 && v.souls==321);
    }
    query.shutdown();world.shutdown();freeCollision(&data);
    std::printf("Burg treasure1010070: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
