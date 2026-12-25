#include "gameplay/progression/firelink_events.h"
#include <initializer_list>
#include "gameplay/progression/oscar_dialogue.h"
#include "runtime/map_paths.h"
#include "gameplay/testing/firelink_input_test.h"
#include <cstdio>
#include <cstring>
#include <cmath>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
int main(int argc,char** argv) {
    CHECK(FirelinkInputTest::isolated("sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/assets/abc",
                                   "sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/m6-case"));
    CHECK(!FirelinkInputTest::isolated("sdmc:/3ds/DarkSouls3DS", "sdmc:/3ds/DarkSouls3DS/saves"));
    FirelinkInputTest driver;FirelinkInputTest::View input_view;
    input_view.map=1002;input_view.alive=input_view.grounded=true;input_view.feet={-47.41f,-59.82f,-53.3f};
    for(int i=0;i<75;++i)driver.tick(1.0f/30,input_view);
    CHECK(driver.phase()==FirelinkInputTest::Phase::Bonfire);
    CHECK(length(driver.tick(1.0f/30,input_view).direction)>0);
    for(int i=0;i<900;++i)driver.tick(1.0f/30,input_view);
    CHECK(driver.phase()==FirelinkInputTest::Phase::Failed);
    CHECK(driver.tick(1.0f/30,input_view).exit);
    FirelinkInputTest exit_driver;auto exit_view=input_view;
    exit_view.map=1801;exit_view.feet={3.5f,211.65f,92.5f};exit_view.exit_ready=true;
    for(int i=0;i<75;++i)CHECK(!exit_driver.tick(1.0f/30,exit_view).exit);
    const auto exit_input=exit_driver.tick(1.0f/30,exit_view);
    CHECK(exit_input.direction.z>0 && !exit_input.a && !exit_input.b);
    exit_view.exit_ready=false;CHECK(exit_driver.tick(1.0f/30,exit_view).exit);
    ProgressionState p;p.newGame(7);CHECK(p.initializeKnightEquipment());CHECK(!p.enterMap(9999));
    CHECK(p.addSouls(123)==123);CHECK(p.loseSouls({1,2,3}));CHECK(p.enterMap(world_maps::Firelink));
    CHECK(!p.recoveryOnCurrentMap());CHECK(p.recoverSouls()==0);CHECK(p.hasRecovery());
    CHECK(p.enterMap(world_maps::Asylum));CHECK(p.recoverSouls()==123);CHECK(p.enterMap(world_maps::Firelink));
    CHECK(p.loseSouls({-47,-59,-53}));CHECK(p.recoveryOnCurrentMap());CHECK(p.recoverSouls()==123);
    FirelinkEvents e;CHECK(e.interact(0,p));CHECK(e.state()==27);CHECK(!e.interact(1,p));
    CHECK(!e.advance(p,0));CHECK(!p.flag(71100026));e.cancel();CHECK(!p.flag(71100026));
    CHECK(e.interact(0,p));CHECK(e.advance(p,2));CHECK(!p.flag(71100026));CHECK(e.advance(p,2));
    CHECK(p.flag(71100026));CHECK(p.flag(11026105));CHECK(!e.talking());
    CHECK(e.interact(0,p));CHECK(e.state()==31);CHECK(e.advance(p,1));CHECK(p.flag(71100027));
    CHECK(e.interact(0,p));CHECK(e.state()==33);CHECK(e.advance(p,1));CHECK(p.flag(71100028));
    CHECK(!e.interact(0,p));CHECK(e.interact(1,p));CHECK(e.state()==27);CHECK(e.bankState()==283);
    CHECK(e.advance(p,1));CHECK(p.flag(71020080));CHECK(e.interact(1,p));CHECK(e.state()==37);e.cancel();
    CHECK(e.interact(2,p));CHECK(e.state()==185);CHECK(p.flag(71020020));e.cancel();
    const uint32_t before=p.quantity(500);CHECK(FirelinkEvents::collect(0,p)==ProgressionState::LotResult::Awarded);
    CHECK(p.quantity(500)==before+3);CHECK(FirelinkEvents::collect(0,p)==ProgressionState::LotResult::AlreadyAwarded);
    CHECK(p.quantity(500)==before+3);CHECK(FirelinkEvents::collect(99,p)==ProgressionState::LotResult::UnknownLot);
    // Same authoritative Estus controller: Firelink's source initial level has ten charges.
    CHECK(p.awardLot(1082)==ProgressionState::LotResult::Awarded);CHECK(p.consume(201,2));
    CHECK(BonfireController().interact(1021960,p)==BonfireController::Result::Rested);
    CHECK(p.flag(11020992));CHECK(p.quantity(201)==10);CHECK(p.estusCapacity()==10);CHECK(p.bonfireLevel(1021960)==2);
    CHECK(BonfireController::spawnFor(1021960)==1022960);
    CHECK(p.setFlag(11810000));CHECK(BonfireController::actionsAvailable(1021960,p));
    // Firelink starts at source level two. Reverse consumes one Humanity; further
    // kindling requires the Rite and must not charge the player on rejection.
    using Action=BonfireController::Action;using Result=BonfireController::ActionResult;
    CHECK(BonfireController::checkAction(1021960,Action::ReverseHollowing,p)==Result::NoHumanity);
    auto ritual=p.snapshot();ritual.humanity=2;CHECK(p.restore(ritual));
    CHECK(BonfireController().perform(1021960,Action::ReverseHollowing,p)==Result::Reversed);
    CHECK(p.human() && p.humanity()==1);
    CHECK(BonfireController().perform(1021960,Action::ReverseHollowing,p)==Result::AlreadyHuman);
    CHECK(BonfireController().perform(1021960,Action::Kindle,p)==Result::NeedsRite);
    CHECK(p.humanity()==1 && p.bonfireLevel(1021960)==2 && p.quantity(201)==10);
    AsylumSaveData save;save.progression=p.snapshot();save.checkpoint_valid=true;save.checkpoint_entity=1022960;
    const auto& point=firelink_source::kCheckpoint;save.checkpoint_position={point.x,point.y,point.z};save.checkpoint_yaw=point.yaw;
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];auto size=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(size>0);
    AsylumSaveData decoded;CHECK(AsylumSaveCodec::decode(bytes,size,&decoded));ProgressionState loaded;CHECK(loaded.restore(decoded.progression));
    // A neighbouring-map checkpoint remains valid until the player rests there.
    auto prior_map=save;prior_map.checkpoint_entity=1812960;
    uint8_t scratch[AsylumSaveCodec::kMaxEncodedBytes];
    CHECK(AsylumSaveCodec::encode(prior_map,scratch,sizeof(scratch))>0);
    prior_map.checkpoint_entity=9999;CHECK(!AsylumSaveCodec::encode(prior_map,scratch,sizeof(scratch)));
    CHECK(loaded.currentMap()==world_maps::Firelink);CHECK(loaded.flag(71100026));CHECK(loaded.quantity(201)==10);
    CHECK(loaded.human() && loaded.humanity()==1 && loaded.bonfireLevel(1021960)==2);
    CHECK(FirelinkEvents::collect(0,loaded)==ProgressionState::LotResult::AlreadyAwarded);
    CHECK(!AsylumSaveCodec::decode(bytes,size-1,&decoded));bytes[size-1]^=1;CHECK(!AsylumSaveCodec::decode(bytes,size,&decoded));
    auto bad=loaded.snapshot();bad.current_map=9999;CHECK(!loaded.restore(bad));
    ProgressionState legacy;auto old=p.snapshot();old.version=8;old.kindling[2]=255;
    old.rested_bonfire=0;CHECK(legacy.restore(old));CHECK(legacy.currentMap()==world_maps::Asylum);CHECK(legacy.snapshot().kindling[2]==0);
    if(argc>1) {
        char path[1024];std::snprintf(path,sizeof(path),"%s/firelink.odlg",argv[1]);
        OscarDialogueBank bank;CHECK(bank.loadFile(path));
        for(auto key:{27,31,33,283,293,697})CHECK(bank.lineCount(uint16_t(key))>0);
        std::snprintf(path,sizeof(path),"%s/scene.dsm",argv[1]);SceneData scene;CHECK(loadScene(path,&scene)==LoadError::None);
        Vec3 v;float yaw=0;CHECK(ds::runtime::findMapSpawn(scene,1022960,&v,&yaw));
        CHECK(length(v-Vec3(point.x,point.y,point.z))<0.001f);CHECK(std::fabs(yaw-ds::runtime::playerHeading(point.yaw))<0.001f);freeScene(&scene);
    }
    if(argc>2) {AsylumSaveData old;CHECK(AsylumSaveCodec::loadFile(argv[2],&old));CHECK(old.progression.current_map==world_maps::Asylum);}
    std::printf("Firelink: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
