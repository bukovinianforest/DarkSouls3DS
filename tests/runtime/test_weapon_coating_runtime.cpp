// Source assets and production runtime owners. Placement, HP and contact inputs
// below are explicit HOST fixtures; they do not prove native play or hardware.
#include "runtime/game_runtime.h"
#include "gameplay/combat/weapon_coating.h"
#include "gameplay/combat/contact_policy.h"
#include <cassert>
#include <memory>
#include <cstdio>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
public:
    static void runCase(const char* assets,uint32_t goods,uint32_t weapon) {
        ds::app::GameApp app;PersistentSession persistent;
        auto owner=std::make_unique<GameRuntime>(app,persistent);auto& r=*owner;auto& m=r.map_;
        auto& p=persistent.progression;auto& cfg=app.config();auto& effects=persistent.player_.effects();
        assert(std::strlen(assets)<sizeof(cfg.data_root));std::strcpy(cfg.data_root,assets);std::strcpy(cfg.map,"m10_01_00_00");
        cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;cfg.game=cfg.original_ai=true;
        p.newGame(19);assert(p.initializeKnightEquipment());assert(p.enterMap(world_maps::Burg));
        if(weapon!=p.weapon()){assert(p.add(inventoryKey(ItemKind::Weapon,weapon),1));assert(p.equip(EquipmentSlot::RightHand1,weapon));}
        assert(p.add(goods,2));assert(p.assignQuickSlot(1,goods));assert(p.selectQuickSlot(1));
        m.lifecycle_.begin();std::strcpy(m.map_id_,cfg.map);assert(r.loadScene());r.initializeActors();assert(r.initializePlayer());
        for(unsigned i=0;i<60;++i)r.player.update({},0,1.f/60,&r.gameplayCollision());
        for(unsigned i=0;i<30;++i){RuntimeFrame f{};f.dt=1.f/60;f.frame_ms=1000.f/60;assert(r.updatePlayer(f));} // the people's script sets its saved flags
        assert(r.player.grounded());auto& data=const_cast<CharacterData&>(playerView(&m.actors));
        const int anim=animationIndex(data,7530);assert(anim>=0);
        const auto count=data.anim_count;data.anim_count=unsigned(anim);
        assert(!r.beginConsumable(goods) && p.quantity(goods)==2);data.anim_count=count;
        assert(r.beginConsumable(p.quickItem(p.activeQuickSlot())) && r.player.actionClipId()==7530);
        const auto revision=p.revision();unsigned steps=0;
        for(;steps<600 && r.effect_item_use.active();++steps) {
            RuntimeFrame f{};f.dt=1.f/60;f.frame_ms=1000.f/60;r.frame=steps;assert(r.updatePlayer(f));
            if(steps<41)assert(p.quantity(goods)==2 && !effects.coating().goods);
            if(steps>=41)assert(p.quantity(goods)==1 && effects.coatingFor(weapon,0));
        }
        assert(steps<600 && p.revision()==revision+1 && p.quantity(goods)==1);
        assert(!r.beginConsumable(310) && !r.beginConsumable(311));
        std::printf("PASS actual source7530 goods=%u weapon=%u frames=%u one debit remaining=%.9f, no DSP\n",goods,weapon,steps,effects.coating().remaining);
        // Interruption before source commit keeps the second item.
        effects.clearCoating();assert(r.beginConsumable(goods));
        for(unsigned i=0;i<20;++i){RuntimeFrame f{};f.dt=1.f/60;assert(r.updatePlayer(f));}
        assert(r.player.damage(1));r.effect_item_use.update(1.f/60,r.player);
        assert(!r.effect_item_use.active() && !r.effect_item_use.takeCommit().goods && p.quantity(goods)==1);
        assert(effects.coat(goods,weapon,0));
        auto& a=m.actors;int target=-1;Vec3 contact_start;
        for(int i=0;i<a.actor_count;++i) {
            const auto* source=sourceNpcVariant(a.actors[i].progression_key);
            if(!source || source->guard<=0 || sourceHumanoid(a.actors[i].progression_key) ||
               !a.actors[i].aliveForGameplay() || enemyAiForActor(&a,i)<0)continue;
            CharTransform t;assert(a.world.getTransform(a.actors[i].ch,&t));
            const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);
            const Vec3 forward(std::sin(yaw),0,std::cos(yaw)),side(forward.z,0,-forward.x);
            for(float distance:{2.f,1.4f,1.f,.6f})for(float offset:{0.f,-.4f,.4f}) {
                if(target>=0)continue;
                SurfaceHit support;const auto proposed=t.position+forward*distance+side*offset;
                if(!r.gameplayCollision().ground(proposed+Vec3(0,1,0),3,&support)||support.normal.y<.65f)continue;
                CharacterController probe;probe.setStart(support.point,yaw,&r.gameplayCollision());
                for(unsigned step=0;step<120;++step)probe.update({},yaw,1.f/60,&r.gameplayCollision());
                if(!probe.grounded() || length(probe.position()-support.point)>.5f ||
                   meleeContact(r.gameplayCollision(),probe.position()+Vec3(0,kHumanoidContactAnchor,0),t.position+Vec3(0,.8f,0))!=MeleeContactResult::Clear)continue;
                contact_start=probe.position();target=i;
            }
            if(target>=0)break;
        }
        assert(target>=0);auto& npc=a.actors[target];const auto* source=sourceNpcVariant(npc.progression_key);
        const auto* cuts=coating_source::guard(source->npc);assert(cuts);
        auto& ai=a.enemy_ai[enemyAiForActor(&a,target)];CharTransform t;assert(a.world.getTransform(npc.ch,&t));
        const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);const Vec3 feet=actorFeet(&a,target);
        r.player.setStart(contact_start,yaw+float(M_PI),&r.gameplayCollision());
        for(unsigned i=0;i<120;++i)r.player.update({},r.player.yaw(),1.f/60,&r.gameplayCollision());
        assert(r.player.grounded());
        assert(meleeContact(r.gameplayCollision(),r.player.position()+Vec3(0,kHumanoidContactAnchor,0),feet+Vec3(0,.8f,0))==MeleeContactResult::Clear);
        a.combat.setEnabled(a.player_combat,true);a.combat.setEnabled(npc.combat,true);a.combat.setPosition(npc.combat,feet);
        const critical_source::Motion* critical=nullptr;
        for(const auto& motion:critical_source::kMotions)if(motion.weapon==weapon)critical=&motion;
        assert(critical);
        for(unsigned mode=0;mode<4;++mode) {
            // Ordinary, guarded, critical and kick contacts use one source actor.
            npc.health=npc.max_health=500;npc.react=0;ai.guard.reset(source,0,1);
            ai.guard.update(mode==1 || mode==2,false,1.f/60);
            a.attack={};a.critical={};auto& attack=a.attack;attack.weapon=weapon;attack.stats=p.stats();
            attack.clip=mode==2?233400:mode==3?233100:233000;
            attack.attribute=4;attack.source_physical=mode==2?200:mode==3?0:100;attack.stamina_damage=20;
            attack.kick=mode==3;attack.critical=mode==2;
            // Production rejects a queued melee hit after its controller action
            // ended. Keep this fixture's contact inside a real source action.
            r.player.cancelAction(r.player.actionClipId());
            CharacterController::ActionClip contact_clip;assert(actionClip(data,attack.clip,&contact_clip));
            assert(r.player.startAction(contact_clip,r.player.position(),r.player.yaw()));
            attack.swing=a.combat.beginSwing(a.player_combat);assert(attack.swing>=0);
            if(mode==2){a.critical.actor=target;a.critical.swing=attack.swing;a.critical.motion=critical;}
            const Vec3 point=feet+Vec3(0,.8f,0);
            assert(a.combat.sweepTarget(attack.swing,npc.combat,point,point,point,point,.2f)==1);
            const auto elemental=sourceElementalDamage(attack.element,coating_source::item(goods),npc.progression_key);
            const float cut[3]={float(cuts->magic),float(cuts->fire),float(cuts->lightning)};
            const float physical=sourcePlayerDamage(attack.source_physical,4,npc.progression_key,0);
            const float expected=mode==3?0:mode==1?physical*(1-source->guard/100)+elemental.guarded(cut):physical+elemental.total();
            applyHits(&a,&r.player,p,r.gameplayCollision(),steps+mode,&r.combat_log,&effects);
            std::printf("contact diagnostic goods=%u entity=%u mode=%u expected=%.9f actual=%.9f identity=%u/%u coat=%u\n",
                goods,npc.progression_key,mode,expected,500-npc.health,p.weapon(),p.activeHand(false),effects.coating().goods);
            assert(std::fabs(500-npc.health-expected)<.001f);
            assert(ai.guard.impactSerial()==unsigned(mode==1));
            const float hp=npc.health;applyHits(&a,&r.player,p,r.gameplayCollision(),steps+mode,&r.combat_log,&effects);
            assert(npc.health==hp && a.combat.sweepTarget(attack.swing,npc.combat,point,point,point,point,.2f)==0);
            a.combat.endSwing(attack.swing);
            std::printf("PASS runtime coating contact goods=%u weapon=%u entity=%u mode=%u defended=%.9f fire=%.9f lightning=%.9f guard_receipts=%u\n",
                goods,weapon,npc.progression_key,mode,expected,elemental.channel[1],elemental.channel[2],ai.guard.impactSerial());
        }
        a.attack={};a.critical={};
        const auto snapshot=effects.snapshot();assert(effects.restore(snapshot) && !effects.coating().goods);
        assert(p.quantity(goods)==1 && p.quickItem(1)==goods);r.shutdown();
    }
    static int run(const char* assets) {
        for(uint32_t weapon:{202000u,201000u})for(uint32_t goods:{310u,311u})runCase(assets,goods,weapon);
        return 0;
    }
};
}
int main(int argc,char** argv){assert(argc==2);setvbuf(stdout,nullptr,_IOLBF,0);return ds::runtime::RuntimeInputHarness::run(argv[1]);}
