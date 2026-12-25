// The spells a player can own up to Anor Londo, cast with their own clips against the Depths' enemies (HOST fixture):
//   spell_runtime_tests <DarkSouls3DS dir> [casts|surge|mist|rapport|bodies]
// Placements and statistics are fixtures; nothing here is console or original-game evidence.
#include "scripted_map_harness.inc"
#include "gameplay/character/player_magic.h"
namespace ds::runtime {
class RuntimeInputHarness {
#include "scripted_map_harness.inc"
    static constexpr const char* kDepths="m10_00_00_00";
    static constexpr uint32_t kCatalyst=1300000,kFlame=1330000,kTalisman=1361000,kShield=1452000;
    static uint32_t toolOf(const magic_source::Spell& s) {
        return s.school==magic_source::kSorcery?kCatalyst:s.school==magic_source::kPyromancy?kFlame:kTalisman;
    }
    // A caster who may cast everything, with `spell` attuned and its tool in the left hand.
    static std::unique_ptr<Boot> casting(const char* root,uint32_t spell) {
        return boot(root,kDepths,nullptr,[spell](ProgressionState& p) {
            REQUIRE(p.initializeKnightEquipment());
            auto s=p.snapshot();const uint8_t want[3]={50,50,50};const unsigned slot[3]={1,6,7};
            for(int k=0;k<3;++k){s.stats.level=uint16_t(s.stats.level+want[k]-s.stats.values[slot[k]]);s.stats.values[slot[k]]=want[k];}
            REQUIRE(p.restore(s));
            const uint32_t tool=toolOf(*magic_source::spell(spell));
            REQUIRE(p.add(inventoryKey(ItemKind::Weapon,tool),1) && p.equip(EquipmentSlot::LeftHand1,tool));
            REQUIRE(p.add(spell,1) && p.attuneSpells(&spell,1));
        });
    }
    static void hold(GameRuntime& r,uint32_t down,uint32_t held,uint32_t up=0) {
        runtime_hid_host::down=down;runtime_hid_host::held=held;runtime_hid_host::up=up;runtime_hid_host::circle={0,0};
        runtime_hid_host::advance(1.f/30);++r.frame;GameRuntime::Frame f;
        REQUIRE(r.pollInput(f));REQUIRE(r.updatePlayer(f));r.prepareView(f);r.updateCombat(f);packs(r);
        releaseResidencyGpu(&r.map_.actors,&r.renderer);
    }
    static void ready(Boot& b,uint32_t spell) {
        auto& r=*b.r;
        for(int f=0;f<300 && !(r.spell_use.ready(spell,0) && r.player.state()==CharacterState::Idle);++f)frame(r);
        REQUIRE(r.spell_use.ready(spell,0));
        frames(r,1);
    }
    // The first enemy a skull draws that stands where the player can be put `ahead` metres in front of it.
    static int before(Boot& b,float ahead,bool lure) {
        auto& r=*b.r;auto& A=r.map_.actors;
        for(int n=0;n<A.enemy_ai_count;++n) {
            const int id=A.enemy_ai[n].actor;auto& a=A.actors[id];const auto* row=sourceNpcVariant(a.progression_key);
            if(!row || !a.aliveForGameplay() || !a.visit_enabled || a.event_controlled || a.friendly || a.held || (lure && !lured(row->npc)))continue;
            CharTransform t;REQUIRE(A.world.getTransform(a.ch,&t));
            if(length(a.home-t.position)>1)continue;
            const float yaw=2*std::atan2(t.rotation[1],t.rotation[3]);const Vec3 out(std::sin(yaw),0,std::cos(yaw));SurfaceHit ground;
            if(!r.gameplayCollision().ground(t.position+out*ahead+Vec3(0,1,0),2,&ground) || std::fabs(ground.point.y-t.position.y)>.5f)continue;
            CollisionHit roof;CollisionFilter all;
            if(r.map_.col_query.raycast(ground.point+Vec3(0,.3f,0),Vec3(0,1,0),1.7f,all,&roof))continue; // beside a table or a low vault
            if(tryPlace(r,ground.point,out*-1.f))return id;
        }
        return -1;
    }
public:
    // Every spell added for the way to Anor Londo: the wind-up, the cast, its shots and what it costs.
    static void casts(const char* root) {
        const uint32_t spells[]={3300,3510,3520,3530,3540,4030,4040,4060,4200,4210,4220,4300,4360,4500,4510,4520,5100,5110,5400,5700,5810};
        for(const uint32_t id:spells) {
            const auto& s=*magic_source::spell(id);
            auto b=casting(root,id);auto& r=*b->r;auto& p=b->persistent.progression;auto& A=r.map_.actors;noEnemies(r);
            ready(*b,id);
            const unsigned uses=p.selectedSpellUses();
            hold(r,KEY_L,KEY_L);REQUIRE(r.spell_use.active() && r.spell_use.winding());
            float wind=0,whole=0;unsigned most=0;bool lies=false;
            for(int f=0;f<30*12 && (r.spell_use.active() || r.player.state()!=CharacterState::Idle);++f) {
                hold(r,0,0,f?0:KEY_L);whole+=1/30.f;wind+=r.spell_use.winding()?1/30.f:0;most=std::max(most,A.projectiles.activeCount());
                for(unsigned k=0;k<ProjectilePool::kCapacity;++k)lies|=A.projectiles.shots()[k].pool();
            }
            const unsigned spent=uses-p.selectedSpellUses();const auto* flow=magic_source::flow(id);
            std::printf("SPELL %lu wind %.2f whole %.2f shots %u uses %u of %u lava %d effect %lu\n",(unsigned long)id,wind,whole,most,spent,uses,int(lies),
                        (unsigned long)(b->persistent.player_.effects().activeEffect()?b->persistent.player_.effects().activeEffect()->effect:0));
            REQUIRE(!r.spell_use.active() && r.player.state()==CharacterState::Idle && wind>.2f);
            if(flow && flow->interval>0)REQUIRE(spent>=8 && most>=4);
            else REQUIRE(spent==1);
            REQUIRE(lies==(flow && flow->after_from));
            if(flow)REQUIRE(most>=1);
            for(int f=0;f<30*11;++f)frame(r);
            REQUIRE(A.projectiles.activeCount()==0 && A.projectiles.rejected()==0);
            r.map_.shutdown();
        }
        std::puts("CASTS PASS");
    }
    // Fire Surge burns for as long as the button is held, a use for each flame, and stops when none is left.
    static void surge(const char* root) {
        for(const float seconds:{1.f,30.f}) {
            auto b=casting(root,4050);auto& r=*b->r;auto& p=b->persistent.progression;noEnemies(r);ready(*b,4050);
            const unsigned uses=p.selectedSpellUses();
            hold(r,KEY_L,KEY_L);float time=0;
            for(;time<seconds && r.spell_use.active();time+=1/30.f)hold(r,0,KEY_L);
            for(int f=0;f<40;++f)hold(r,0,0,f?0:KEY_L);
            std::printf("SURGE held %.1f s: uses %u -> %u\n",time,uses,unsigned(p.selectedSpellUses()));
            REQUIRE(!r.spell_use.active() && r.player.state()==CharacterState::Idle);
            if(seconds>10)REQUIRE(!p.selectedSpellUses() && time<20);
            else REQUIRE(uses-p.selectedSpellUses()>=3 && uses-p.selectedSpellUses()<=10);
            r.map_.shutdown();
        }
    }
    // A mist poisons whoever stands in it, and the pillars of a storm hurt.
    static void mist(const char* root) {
        for(const uint32_t id:{4200u,4040u}) {
            auto b=casting(root,id);auto& r=*b->r;auto& A=r.map_.actors;ready(*b,id);
            const int foe=before(*b,3,false);REQUIRE(foe>=0);
            const auto kind=ailment_source::kPoison;const float health=A.actors[foe].health;
            const auto full=A.actors[foe].ailments.ailment(kind).tolerance;
            hold(r,KEY_L,KEY_L);
            bool built=false,poisoned=false;
            for(int f=0;f<30*8;++f) {
                r.player.heal(1e6f);hold(r,0,0);
                for(int i=0;i<A.actor_count;++i){const auto& a=A.actors[i].ailments.ailment(kind);built|=a.capacity && a.tolerance<a.capacity;poisoned|=a.effect!=0;}
            }
            float lost=0;for(int i=0;i<A.actor_count;++i)lost+=A.actors[i].max_health>0?std::fmax(0.f,A.actors[i].max_health-A.actors[i].health):0;
            std::printf("MIST %lu: tolerance %u built=%d poisoned=%d, first had %.0f, all lost %.0f\n",(unsigned long)id,unsigned(full),int(built),int(poisoned),health,lost);
            REQUIRE(id==4200?built || poisoned:lost>1);
            r.map_.shutdown();
        }
    }
    // Undead Rapport: the one it touches turns against its own for half a minute and then back.
    static void rapport(const char* root) {
        auto b=casting(root,4360);auto& r=*b->r;auto& A=r.map_.actors;ready(*b,4360);
        const int foe=before(*b,1.1f,true);REQUIRE(foe>=0);
        CharTransform stood;REQUIRE(A.world.getTransform(A.actors[foe].ch,&stood));
        const Vec3 start=r.player.position();
        // It would strike first: it is kept away until the wind-up is over.
        hold(r,KEY_L,KEY_L);REQUIRE(r.spell_use.active());
        for(int f=0;f<30*5 && A.actors[foe].charm<=0;++f) {
            if(r.spell_use.winding())A.world.setPosition(A.actors[foe].ch,stood.position+(stood.position-start)*5.f);
            else if(f && !A.projectiles.activeCount())A.world.setPosition(A.actors[foe].ch,stood.position);
            r.player.heal(1e6f);hold(r,0,0);
        }
        REQUIRE(A.actors[foe].charm>0 && A.actors[foe].ally() && !A.actors[foe].helper && helpersPresent(&A)==0);
        const float whole=r.player.maxHealth();
        const auto& quarrel=A.enemy_ai[A.actors[foe].ai_slot].quarrel;
        bool fought=false;float hurt=0;
        // Another of the map beside it: its former friends and it go for each other.
        int other=-1;CharTransform t;REQUIRE(A.world.getTransform(A.actors[foe].ch,&t));
        for(int n=0;n<A.enemy_ai_count && other<0;++n){const int id=A.enemy_ai[n].actor;auto& a=A.actors[id];
            if(id!=foe && a.aliveForGameplay() && a.visit_enabled && !a.held && !a.event_controlled && !a.friendly && sourceNpcVariant(a.progression_key))other=id;}
        REQUIRE(other>=0);
        A.world.setPosition(A.actors[other].ch,t.position+Vec3(std::sin(2*std::atan2(t.rotation[1],t.rotation[3])),0,std::cos(2*std::atan2(t.rotation[1],t.rotation[3])))*2.f);
        for(int f=0;f<30*31 && A.actors[foe].charm>0;++f) {
            const float before_hit=r.player.health();frame(r);
            if(r.player.health()<before_hit)hurt+=before_hit-r.player.health();
            r.player.heal(whole);fought|=quarrel.foe>=0 && quarrel.foe<A.actor_count;
        }
        std::printf("RAPPORT entity=%lu fought=%d other health %.0f of %.0f dead=%d itself %.0f\n",(unsigned long)A.actors[foe].progression_key,int(fought),
                    A.actors[other].health,A.actors[other].max_health,int(A.actors[other].dead),A.actors[foe].health);
        REQUIRE(fought && A.actors[foe].charm<=0 && !A.actors[foe].ally());
        frames(r,1);REQUIRE(A.actors[foe].dead || quarrel.foe==kPlayerHome);
    }
    // Iron Flesh's feet and rolls, Magic Shield's guard, the answer of Karmic Justice and the silence of a vow.
    static void bodies(const char* root) {
        {
            auto b=casting(root,4300);auto& r=*b->r;noEnemies(r);ready(*b,4300);
            const float usual=[&]{float v=0;for(int f=0;f<30;++f){const Vec3 at=r.player.position();frame(r,0,0,150);const Vec3 d=r.player.position()-at;v=std::max(v,std::sqrt(d.x*d.x+d.z*d.z)*30);}for(int f=0;f<20;++f)frame(r);return v;}();
            hold(r,KEY_L,KEY_L);for(int f=0;f<30*6 && r.spell_use.active();++f)hold(r,0,0);
            frames(r,.5f);
            REQUIRE(b->persistent.player_.effects().movement()==PlayerEffects::Movement::Iron && r.playerRollClass()==4);
            float slow=0;
            for(int f=0;f<30;++f){const Vec3 at=r.player.position();frame(r,0,0,-150);const Vec3 d=r.player.position()-at;slow=std::max(slow,std::sqrt(d.x*d.x+d.z*d.z)*30);}
            std::printf("IRON fastest %.2f, before %.2f, state %d clip %d grounded %d\n",slow,usual,int(r.player.state()),r.player.actionClipId(),int(r.player.grounded()));
            REQUIRE(slow>.5f && slow<usual*.7f && near(r.player.combatSettings().channel_taken[0],.6f));
            frame(r,KEY_A,0,150);frame(r,0,KEY_A,150);
            REQUIRE(b->persistent.player_.effects().movement()==PlayerEffects::Movement::Iron);
            for(int f=0;f<30*31;++f)frame(r);
            REQUIRE(b->persistent.player_.effects().movement()==PlayerEffects::Movement::Free && r.playerRollClass()!=4);
            r.map_.shutdown();
        }
        {
            auto b=casting(root,3300);auto& r=*b->r;auto& p=b->persistent.progression;noEnemies(r);ready(*b,3300);
            // The catalyst in the right hand, the shield in the left: that is where the spell lies.
            REQUIRE(p.equip(EquipmentSlot::LeftHand1,kShield) && p.equip(EquipmentSlot::RightHand1,kCatalyst));
            r.refreshPlayerStats();r.streamWeaponPacks();
            for(int f=0;f<300 && !r.spell_use.ready(3300,1);++f)frame(r);
            const auto plain=r.player.combatSettings();REQUIRE(plain.physical_guard_fraction>0);
            frames(r,1);hold(r,KEY_R,KEY_R);REQUIRE(r.spell_use.active());for(int f=0;f<30*6 && r.spell_use.active();++f)hold(r,0,0);
            const auto warded=r.player.combatSettings();
            std::printf("WARD magic %.2f -> %.2f, stamina per damage %.2f -> %.2f\n",plain.source_guard[1],warded.source_guard[1],plain.block_stamina_per_damage,warded.block_stamina_per_damage);
            REQUIRE(warded.source_guard[1]>plain.source_guard[1] && warded.block_stamina_per_damage<plain.block_stamina_per_damage);
            for(int f=0;f<30*16;++f)frame(r);
            REQUIRE(near(r.player.combatSettings().source_guard[1],plain.source_guard[1]));
            r.map_.shutdown();
        }
        {
            auto b=casting(root,5810);auto& r=*b->r;auto& p=b->persistent.progression;noEnemies(r);ready(*b,5810);
            hold(r,KEY_L,KEY_L);for(int f=0;f<30*8 && r.spell_use.active();++f)hold(r,0,0);
            REQUIRE(r.map_.actors.player_silence==10);
            const uint32_t arrow=3000;REQUIRE(p.add(arrow,1) && p.attuneSpells(&arrow,1) && p.add(inventoryKey(ItemKind::Weapon,kCatalyst),1) && p.equip(EquipmentSlot::LeftHand1,kCatalyst));
            r.refreshPlayerStats();for(int f=0;f<300 && !r.spell_use.ready(arrow,0);++f)frame(r);
            const unsigned uses=p.selectedSpellUses();
            REQUIRE(r.beginSpellCast(0) && r.spell_use.failed());for(int f=0;f<30*6 && r.spell_use.active();++f)frame(r);
            REQUIRE(p.selectedSpellUses()==uses);
            r.map_.shutdown();
        }
        {
            auto b=casting(root,5700);auto& r=*b->r;auto& A=r.map_.actors;ready(*b,5700);
            hold(r,KEY_L,KEY_L);for(int f=0;f<30*8 && r.spell_use.active();++f)hold(r,0,0);
            REQUIRE(b->persistent.player_.effects().has(effect_source::kStateRetort));
            const int foe=before(*b,1.5f,false);REQUIRE(foe>=0);const float health=A.actors[foe].health;
            emitRetort(&A,r.player,1.5f);frames(r,.5f);
            std::printf("RETORT %.0f -> %.0f\n",health,A.actors[foe].health);
            REQUIRE(A.actors[foe].health<health-100 || A.actors[foe].dead);
        }
        std::puts("BODIES PASS");
    }
    static bool near(float a,float b) { return std::fabs(a-b)<1e-3f; }
};
} // namespace ds::runtime
int main(int argc,char** argv) {
    using H=ds::runtime::RuntimeInputHarness;
    if(argc<2){std::fprintf(stderr,"usage: %s <DarkSouls3DS dir> [casts|surge|mist|rapport|bodies]\n",argv[0]);return 2;}
    REQUIRE(ds::gameplay::item_catalog::load((std::string(argv[1])+"/items").c_str())==ds::LoadError::None);
    const auto wants=[&](const char* what){return argc<3 || !std::strcmp(argv[2],what);};
    if(wants("casts"))H::casts(argv[1]);
    if(wants("surge"))H::surge(argv[1]);
    if(wants("mist"))H::mist(argv[1]);
    if(wants("rapport"))H::rapport(argv[1]);
    if(wants("bodies"))H::bodies(argv[1]);
    std::puts("SPELLS PASS");
    return 0;
}
