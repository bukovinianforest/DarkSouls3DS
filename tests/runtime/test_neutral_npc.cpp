#include "gameplay/progression/neutral_npc_state.h"
#include "gameplay/progression/firelink_events.h"
#include "gameplay/combat/equipment_combat.h"
#include "engine/combat/combat_world.h"
#include "../engine/person_file.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>
using namespace ds;using namespace ds::gameplay;

int main(int argc,char**argv) {
    assert(argc==3);CharacterData player_file,data; // the character's file, the player's
    assert(loadCharacter(argv[2],&player_file)==LoadError::None);
    assert(loadPersonFile(argv[1],player_file,&data)==LoadError::None);
    std::printf("strict clip list of the old hand-made file: %d\n",int(sourceHumanoidResourceReady(data,6270))); // the converter writes only the clips of its attack list since 282b2e3
    const auto* profile=sourceNpcVariant(6270);assert(profile && profile->hp==793 && profile->no_respawn);
    const auto* oscar=sourceNpcAttack(2300000,6024);const auto* crest=sourceNpcAttack(2300000,6270);
    assert(oscar && crest && oscar!=crest && oscar->physical!=crest->physical);
    assert(crest->magic==0 && sourceHumanoidAttackCost(233000,6270)==20);
    ProgressionState p;p.newGame(7);assert(p.enterMap(1002));assert(NeutralNpcState::canTalk(p));
    const auto revision=p.revision();
    CombatWorld world;assert(world.init(4));const int player=world.add({.32f,1.65f,0},{}),npc=world.add({.35f,1.7f,1},{0,0,1});
    assert(player>=0 && npc>=0);HitEvent contacts[4];
    // Ordinary collision and real blade misses do not produce damage events.
    int swing=world.beginSwing(player);assert(swing>=0);
    assert(world.sweep(swing,{4,1,0},{4,1,2},{4,1,0},{4,1,2},.1f)==0 && world.takeHits(contacts,4)==0);
    assert(p.revision()==revision && !NeutralNpcState::hostile(p));world.endSwing(swing);
    swing=world.beginSwing(player);assert(swing>=0);
    assert(world.sweep(swing,{0,1,0},{0,1,2},{0,1,0},{0,1,2},.1f)==1 && world.takeHits(contacts,4)==1);
    assert(contacts[0].attacker==player && contacts[0].target==npc);
    assert(NeutralNpcState::playerHit(714,793,p)==NeutralNpcState::Hit::Neutral);
    assert(!NeutralNpcState::hostile(p) && NeutralNpcState::canTalk(p));
    assert(NeutralNpcState::playerHit(713,793,p)==NeutralNpcState::Hit::Hostile);
    assert(p.flag(1461) && p.flag(11020520) && !p.flag(1462) && !p.enemyDefeated(6270));
    FirelinkEvents dialogue;assert(!NeutralNpcState::canTalk(p) && !dialogue.interact(0,p));
    const auto rng=p.snapshot().loot_rng;assert(NeutralNpcState::playerHit(0,793,p)==NeutralNpcState::Hit::Dead);
    assert(p.flag(1462) && p.flag(11020540) && !p.flag(1461) && p.enemyDefeated(6270));
    assert(p.souls()==1000 && p.snapshot().loot_rng==rng && p.enemyLootCount()==0);
    assert(p.defeatEnemy(6270)==0 && p.souls()==1000);
    p.resetEnemyDefeats();assert(p.enemyDefeated(6270) && !NeutralNpcState::present(p));
    AsylumSaveData save;save.progression=p.snapshot();std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
    const auto size=AsylumSaveCodec::encode(save,bytes.data(),bytes.size());assert(size && bytes[4]==AsylumSaveCodec::kVersion);
    AsylumSaveData decoded;assert(AsylumSaveCodec::decode(bytes.data(),size,&decoded));ProgressionState reload;
    assert(reload.restore(decoded.progression) && reload.flag(1462) && reload.flag(11020540) && reload.souls()==1000);
    ProgressionState full;full.newGame();assert(full.enterMap(1002));
    while(full.setFlag(900000000u+full.snapshot().flags_count)){}
    // The quarrel's flags have bits of their own in the save: a full list of other flags does not stop it.
    assert(NeutralNpcState::playerHit(713,793,full)==NeutralNpcState::Hit::Hostile && full.flag(1461) && full.souls()==0);
    assert(NeutralNpcState::playerHit(0,793,full)==NeutralNpcState::Hit::Dead && full.flag(1462) && full.souls()==1000);
    assert(NeutralNpcState::playerHit(std::numeric_limits<float>::quiet_NaN(),793,full)==NeutralNpcState::Hit::Rejected);
    world.shutdown();freeCharacter(&data);freeCharacter(&player_file);
    std::puts("Neutral NPC source6270: real contact/miss separation, source90% threshold, actor-qualified PC attacks, permanent death/1000souls once, rest/reload, flag capacity atomicity, envelope12/snapshot14 PASS");
}
