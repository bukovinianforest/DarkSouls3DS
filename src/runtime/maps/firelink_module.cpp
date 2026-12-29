#include "firelink_module.h"
#include "runtime/game_runtime.h"
#include "gameplay/progression/neutral_npc_state.h"
#include "gameplay/progression/world_object_policy.h"
namespace ds::runtime {
using namespace ds::app;
void FirelinkModule::beforeActorsLoad(GameRuntime& rt) {
    // Event 50 opens the door between New Londo and its lift on every entry (EnableFlag 11020120 and 61020120): its key,
    // goods 2015, is in no treasure, shop or drop of the game.
    auto& p=persistentSession(rt).progression;
    if(!p.setFlag(11020120) || !p.setFlag(61020120))logf("Firelink: no room for the flags of the lift door");
    loadScript(rt);
}
void FirelinkModule::worldObjectsRestored(GameRuntime& rt) {
    auto& map=session(rt);
    for(uint32_t i=0;i<map.actors.doors.count();++i) {
        const auto* o=WorldObjectPolicy::object(world_maps::Firelink,map.actors.world.name(map.actors.doors.handle(int(i))));
        if(o && o->entity==1021690) {
            const bool restored=map.actors.doors.open(int(i),true);
            logf("recovery chest1021690 source11020899 initial end pose restored=%u; ordinary loot lifecycle disabled",unsigned(restored));
        }
    }
}
void FirelinkModule::actorsLoaded(GameRuntime& rt) {
    placeScript(rt);
    session(rt).merchant_ready=false;
    if(!peopled())initializeNpcs(rt);
    restoreLift(rt, false);
}
bool FirelinkModule::enterMap(GameRuntime&, ProgressionState& next) {
    // EMEVD 11020001 explicitly enables 11810000 upon entering Firelink.
    return next.setFlag(11810000) && next.setFlag(11020001);
}
bool FirelinkModule::uiAction(GameRuntime& rt, const ds::ui::UIAction& action) {
    if(peopled())return attach(rt) && talkAction(rt,action);
    return merchantAction(rt,action) || dialogueAction(rt,action);
}
void FirelinkModule::initializeNpcs(GameRuntime& rt) {
    auto& map=session(rt);
    auto& persistent=persistentSession(rt);
    initializeMerchant(rt);
    for(const auto& source:firelink_source::kNpcs) {
        bool found=false;
        for(int i=0;i<map.actors.actor_count;++i) {
            Actor& actor=map.actors.actors[i];if(uint32_t(actor.entity_id)!=source.entity)continue;
            if(source.entity==neutral_source::kEntity) {
                const bool present=NeutralNpcState::present(persistent.progression);
                const bool hostile=NeutralNpcState::hostile(persistent.progression);
                const bool ready=enemyAiForActor(&map.actors,i)>=0 && actor.can_attack;
                actor.interaction_only=!hostile;actor.engaged=hostile;
                actor.visit_enabled=present;actor.dead=NeutralNpcState::dead(persistent.progression);
                map.actors.combat.setEnabled(actor.combat,present && ready);
                map.actors.world.setVisible(actor.ch,present);
                if(!present || hostile) {
                    logf("neutral NPC restore entity=%lu present=%u hostile=%u dead=%u source1461/1462=%u/%u event11020520/11020540=%u/%u AI_ready=%u",
                         (unsigned long)source.entity,unsigned(present),unsigned(hostile),unsigned(actor.dead),
                         unsigned(persistent.progression.flag(1461)),unsigned(persistent.progression.flag(1462)),
                         unsigned(persistent.progression.flag(11020520)),unsigned(persistent.progression.flag(11020540)),unsigned(ready));
                    if(hostile && present)playHollowLocomotion(&map.actors,actor,0);
                    continue;
                }
                actor.engaged=false;actor.clip=animationIndex(map.actors.models[actor.model].data,source.idle);
                if(actor.clip>=0){AnimPlayParams p;p.loop=AnimLoop::Loop;map.actors.anim.play(map.actors.world.animation(actor.ch),actor.clip,p);found=ready;}
                map.actors.world.setName(actor.ch,source.name);
                logf("neutral NPC source6270 ready=%u HP=%.3f threshold=%.9f original_goal6270; neutral player contacts enabled",unsigned(ready),actor.health,neutral_source::kHostileRatio);
                continue;
            }
            actor.interaction_only=true;actor.engaged=true;actor.can_attack=false;
            map.actors.combat.setEnabled(actor.combat,false);
            actor.clip=animationIndex(map.actors.models[actor.model].data,source.idle);
            if(actor.clip>=0) {
                AnimPlayParams params;params.loop=AnimLoop::Loop;
                map.actors.anim.play(map.actors.world.animation(actor.ch),actor.clip,params);found=true;
            }
            map.actors.world.setName(actor.ch,source.name);
        }
        logf("Firelink NPC entity=%lu talk=t%lu idle=%lu source placement %s; initial interactions only",
             (unsigned long)source.entity,(unsigned long)source.talk,(unsigned long)source.idle,found?"ready":"MISSING");
    }
    char path[256];snprintf(path,sizeof(path),"%s/firelink.odlg",map.map_dir);
    logf("Firelink ODLG: %s",map.oscar_dialogue_bank.loadFile(path)?"loaded":"MISSING");
}
bool FirelinkModule::publishDialogue(GameRuntime& rt) {
    auto& map=session(rt);
    auto& ui=dualScreen(rt);
    auto& events=map.firelink_events;
    if(!events.talking()){persistentSession(rt).finite_audio.stop();ui.clearDialogue();return true;}
    const auto* line=map.oscar_dialogue_bank.line(events.bankState(),events.line());
    if(!line){events.cancel();persistentSession(rt).finite_audio.stop();ui.clearDialogue();return false;}
    ds::ui::DialogueSnapshot d{};d.active=d.cancelable=true;
    std::snprintf(d.speaker,sizeof(d.speaker),"%s",firelink_source::kNpcs[events.npc()].name);
    std::snprintf(d.text,sizeof(d.text),"%s",line->text);ui.setDialogue(d);
    logf("Firelink dialogue entity=%lu talk=t%lu ESD=%u line=%u TalkParam=%lu FMG=%lu voice=%lu",
         (unsigned long)firelink_source::kNpcs[events.npc()].entity,(unsigned long)firelink_source::kNpcs[events.npc()].talk,
         unsigned(events.state()),unsigned(events.line()),(unsigned long)line->talk_param,
         (unsigned long)line->message_id,(unsigned long)line->voice_id);
    const bool voice_ready=persistentSession(rt).finite_audio.play(line->voice_id);
    logf("Firelink voice id=%lu requested=%u enabled=%u",(unsigned long)line->voice_id,
         unsigned(voice_ready),unsigned(persistentSession(rt).finite_audio.initialized()));
    return true;
}
bool FirelinkModule::dialogueAction(GameRuntime& rt,const ds::ui::UIAction& action) {
    auto& map=session(rt);
    auto& persistent=persistentSession(rt);
    auto& e=map.firelink_events;if(!e.talking())return false;
    if(action.type!=ds::ui::UIActionType::DialogueAdvance && action.type!=ds::ui::UIActionType::DialogueCancel)return false;
    const unsigned state=e.state(),npc=e.npc();
    if(action.type==ds::ui::UIActionType::DialogueCancel)e.cancel();
    else e.advance(persistent.progression,map.oscar_dialogue_bank.lineCount(e.bankState()));
    publishDialogue(rt);
    logf("Firelink ESD t%lu state=%u -> %u flags 71100026/27/28=%u/%u/%u 71020080=%u 71020020=%u",
         (unsigned long)firelink_source::kNpcs[npc].talk,state,unsigned(e.state()),
         persistent.progression.flag(71100026),persistent.progression.flag(71100027),persistent.progression.flag(71100028),
         persistent.progression.flag(71020080),persistent.progression.flag(71020020));
    saveProgression(rt,false);return true;
}
void FirelinkModule::interaction(GameRuntime& rt,RuntimeFrame& f) {
    session(rt).firelink_npc_hint=session(rt).firelink_treasure_hint=-1;
    if(!peopled()){talk(rt,f);return;}
    if(gamePaused(rt) || !attach(rt))return;
    updateTalk(rt,f);
    updateScript(rt,f,busy(rt) || session(rt).actors.door_hint>=0 || session(rt).actors.ladder_hint>=0);
    if(!session(rt).npc_talk.active() && session(rt).npc_talk.offered()<0)collectTreasure(rt,f);
}
void FirelinkModule::talk(GameRuntime& rt,RuntimeFrame& f) {
    auto& map=session(rt);
    auto& persistent=persistentSession(rt);
    auto& player=playerCharacter(rt);
    auto& ui=dualScreen(rt);
    const bool ui_ready=uiReady(rt);
    if(merchantInteraction(rt,f))return;
    auto& e=map.firelink_events;
    if(e.talking()) {
        const auto& p=firelink_source::kNpcs[e.npc()].interaction;
        if(player.health()<=0 || (e.npc()==0 && !NeutralNpcState::canTalk(persistent.progression)) || length(player.position()-Vec3(p.x,p.y,p.z))>5.0f) {e.cancel();publishDialogue(rt);}
        return;
    }
    if(player.state()==CharacterState::Acting || player.state()==CharacterState::Dead || player.state()==CharacterState::Climbing)return;
    for(unsigned i=0;i<3;++i) {
        const auto& n=firelink_source::kNpcs[i];bool available=false;
        if(n.entity==neutral_source::kEntity && !NeutralNpcState::canTalk(persistent.progression))continue;
        for(int k=0;k<map.actors.actor_count;++k) {
            const auto& a=map.actors.actors[k];if(uint32_t(a.entity_id)==n.entity && a.aliveForGameplay() && a.clip>=0)available=true;
        }
        if(!available || !map.oscar_dialogue_bank.valid())continue;
        // Use the source talk owner (Anastacia's c1000 proxy is outside her barred
        // cell). Keep the same collision/range checks used by other interactions.
        const auto& anchor=n.interaction;
        if(canInteractAt(player,collision(rt),Vec3(anchor.x,anchor.y,anchor.z))) {map.firelink_npc_hint=int(i);break;}
    }
    collectTreasure(rt,f);
    if(!(f.down&KEY_A) || map.actors.door_hint>=0 || map.actors.ladder_hint>=0)return;
    if(map.firelink_npc_hint>=0 && ui_ready) {
        if(e.interact(map.firelink_npc_hint,persistent.progression))publishDialogue(rt);
        else ui.postMessage("Further quest dialogue is not available in this build",3.0f);
        f.down&=~KEY_A;
        f.held=0;f.cp.dx=f.cp.dy=0;combatInput(rt).clear();
    }
}
void FirelinkModule::collectTreasure(GameRuntime& rt,RuntimeFrame& f) {
    auto& map=session(rt);
    auto& persistent=persistentSession(rt);
    auto& player=playerCharacter(rt);
    if(player.state()==CharacterState::Acting || player.state()==CharacterState::Dead || player.state()==CharacterState::Climbing)return;
    float nearest=1e9f;
    for(unsigned i=0;i<sizeof(firelink_source::kTreasures)/sizeof(firelink_source::kTreasures[0]);++i) {
        const auto& t=firelink_source::kTreasures[i];const Vec3 point(t.point.x,t.point.y,t.point.z);
        const float d=length(point-player.position());
        if(d<nearest && !persistent.progression.flag(t.flag) && canInteractAt(player,collision(rt),point)) {
            nearest=d;map.firelink_treasure_hint=int(i);
        }
    }
    if(!(f.down&KEY_A) || map.actors.door_hint>=0 || map.actors.ladder_hint>=0)return;
    if(map.firelink_treasure_hint>=0) {
        const auto& t=firelink_source::kTreasures[map.firelink_treasure_hint];
        const auto result=FirelinkEvents::collect(map.firelink_treasure_hint,persistent.progression);
        if(result==ProgressionState::LotResult::Awarded && uiReady(rt)) {
            const ds::ui::ItemSpace spaces[]={ds::ui::ItemSpace::Weapon,ds::ui::ItemSpace::Armor,ds::ui::ItemSpace::Ring,ds::ui::ItemSpace::Goods};
            dualScreen(rt).postItemNotice({spaces[t.category],t.item},t.count,3.0f);
        }
        logf("Firelink treasure part=%s lot=%lu flag=%lu item=%lu count=%lu result=%u",t.part,(unsigned long)t.lot,
             (unsigned long)t.flag,(unsigned long)t.item,(unsigned long)t.count,unsigned(result));
        f.down&=~KEY_A;saveProgression(rt,false);
    }
}
void FirelinkModule::initializeMerchant(GameRuntime& rt) {
    auto& map=session(rt);
    auto& persistent=persistentSession(rt);
    bool actor_found=false;
    for(int i=0;i<map.actors.actor_count;++i) {
        auto& a=map.actors.actors[i];if(a.entity_id!=6240)continue;
        a.interaction_only=true;a.engaged=true;a.can_attack=false;
        map.actors.combat.setEnabled(a.combat,false);
        map.actors.world.setVisible(a.ch,!persistent.progression.flag(1412));
        a.clip=animationIndex(map.actors.models[a.model].data,0);
        if(a.clip>=0) {
            AnimPlayParams params;params.loop=AnimLoop::Loop;
            actor_found=map.actors.anim.play(map.actors.world.animation(a.ch),a.clip,params);
        }
        map.actors.world.setName(a.ch,"Undead Female Merchant");
    }
    map.merchant.close();map.merchant.bind(female_merchant_profile::kProfile);map.merchant_dialogue.clear();
    map.merchant_ready=actor_found && map.merchant_dialogue.select(map.merchant.profile(),map.map_dir,1000);
    logf("Firelink merchant entity=6240 talk=t102624 source shop=1200..1299 ready=%u",unsigned(map.merchant_ready));
}
} // namespace ds::runtime
