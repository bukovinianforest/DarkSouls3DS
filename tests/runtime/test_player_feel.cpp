// What the player's own buttons and movement do, on a converted map: the control layouts, falls and landings, the blend
// between clips and the weapon that meets a wall.
#include "scripted_map_harness.inc"
#include "gameplay/character/fall_landing.h"
namespace ds::runtime {
class RuntimeInputHarness {
public:
#include "scripted_map_harness.inc"
    // The Remastered layout on a New 3DS, pressed as the player presses it.
    static void remastered(const char* root) {
        const auto start=[&](bool new_model) {
            auto b=boot(root,"m10_01_00_00",nullptr,[](ProgressionState& p){
                REQUIRE(p.initializeKnightEquipment());REQUIRE(p.add(201,5) && p.assignQuickSlot(0,201));
                REQUIRE(p.add(inventoryKey(ItemKind::Weapon,400000),1) && p.equip(EquipmentSlot::RightHand2,400000));
            });
            b->r->is_new3ds=new_model;noEnemies(*b->r);frames(*b->r,2);REQUIRE(b->r->player.damage(20));frames(*b->r,2);return b;
        };
        const auto tap=[](GameRuntime& r,uint32_t keys){frame(r,keys);frame(r,0,keys);};
        {
            auto b=start(true);auto& r=*b->r;auto& p=b->persistent.progression;
            const uint32_t first=p.weapon();
            tap(r,KEY_DRIGHT);REQUIRE(p.weapon()==400000);frames(r,1);
            tap(r,KEY_DRIGHT);REQUIRE(p.weapon()==first);frames(r,1);
            const unsigned quick=p.activeQuickSlot();
            tap(r,KEY_Y);std::printf("item: state=%d command=%d clip=%u\n",int(r.player.state()),int(r.combat_input.command()),unsigned(r.player.actionClipId()));REQUIRE(r.player.state()==CharacterState::Acting && p.activeQuickSlot()==quick);frames(r,4);
            REQUIRE(p.quantity(201)==4);
            tap(r,KEY_ZR);REQUIRE(r.player.state()==CharacterState::Acting && r.map_.actors.attack.heavy);frames(r,4);
            const bool one=b->persistent.player_.hands().mode()==HumanoidWeaponMode::OneHand;REQUIRE(one);
            frame(r,KEY_ZR|KEY_R);frame(r,0,KEY_ZR|KEY_R);frames(r,3);
            REQUIRE(b->persistent.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand);
            // X with nobody in view turns the camera behind the character; it changes no item.
            tap(r,KEY_X);REQUIRE(p.activeQuickSlot()==quick);
        }
        {   // An Old 3DS keeps its layout, and so does a New 3DS whose player chose it.
            auto b=start(false);auto& r=*b->r;auto& p=b->persistent.progression;const uint32_t first=p.weapon();
            tap(r,KEY_DRIGHT);REQUIRE(p.weapon()==first);
            tap(r,KEY_Y);REQUIRE(r.map_.actors.attack.heavy);
        }
        std::puts("remastered: PASS");
    }
    // Down a height: the clips of the air, then the landing of that height, which lets go as its flags say.
    static void falls(const char* root) {
        auto b=boot(root,"m10_02_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;noEnemies(r);frames(r,.5f);
        const auto drop=[&](float height) {
            const Vec3 start=r.player.position();const uint32_t serial=r.player.actionSerial();
            r.player.carry(Vec3(0,height,0));std::set<uint32_t> seen;int i=0;
            for(;i<90 && r.player.actionSerial()==serial && !(i>3 && r.player.grounded());++i){frame(r);seen.insert(r.player_animation.request().id);}
            const uint32_t clip=r.player.actionSerial()!=serial?r.player.actionClipId():0;
            std::printf("fall of %.1f m: %d frames, landing %u, HP %.1f\n",double(height),i,unsigned(clip),double(r.player.health()));
            REQUIRE(i<90 && std::fabs(r.player.position().y-start.y)<.05f);
            REQUIRE(seen.count(kFallStart)==(height>.5f));
            float held=0;for(;r.player.state()==CharacterState::Acting;held+=1.f/30){frame(r,0,0,150);REQUIRE(held<4);}
            r.player.heal(r.player.maxHealth());frames(r,.5f);
            return std::make_pair(clip,held);
        };
        REQUIRE(drop(.4f).first==0);REQUIRE(drop(1.5f).first==0);
        const auto light=drop(3),hard=drop(7);
        REQUIRE(light.first==kLandLight && hard.first==kLandHard);
        REQUIRE(light.second>.2f && light.second<.45f && hard.second>.8f && hard.second<1.15f);
        std::puts("falls: PASS");
    }
    // Swings at a place; whether the weapon bounced, which wears it.
    static bool swing(GameRuntime& r,Vec3 feet,Vec3 facing,uint32_t keys) {
        auto& p=r.persistent_.progression;place(r,feet,facing);frames(r,2);
        r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
        const auto uses=[&]{const auto w=p.wear(ItemKind::Weapon,p.weapon());return int(w.points)*1000-int(w.uses);};
        const int before=uses();
        frame(r,keys);frame(r,0,keys);REQUIRE(r.player.state()==CharacterState::Acting);
        const uint32_t clip=r.player.actionClipId();bool bounced=false;
        for(int i=0;i<90 && r.player.state()!=CharacterState::Idle;++i){bounced|=r.player.state()==CharacterState::Staggered;frame(r);}
        std::printf("swing clip=%lu bounced=%d worn=%d\n",(unsigned long)clip,int(bounced),before-uses());
        REQUIRE(bounced==(uses()!=before));
        return bounced;
    }
    // The root of the weapon that meets a wall makes it bounce; with room for the swing nothing does.
    static void walls(const char* root) {
        const auto knight=[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());};
        {
            auto b=boot(root,"m10_01_00_00",nullptr,knight);auto& r=*b->r;r.is_new3ds=true;noEnemies(r);frames(r,2);
            const Vec3 home=r.player.position();Vec3 spot,way;bool wall=false;
            for(int i=0;i<32 && !wall;++i) {
                const float a=i*.19634954f;const Vec3 d(std::sin(a),0,-std::cos(a)),side(-d.z,0,d.x);SurfaceHit hit,edge;
                if(!r.gameplayCollision().raycast(home+Vec3(0,1.1f,0),d,6,&hit) || std::fabs(hit.normal.y)>.1f ||
                   std::fabs(dot(hit.normal,d))<.95f)continue;
                bool wide=true;                         // no pillar or corner
                for(float off:{-.6f,.6f})wide=wide && r.gameplayCollision().raycast(home+side*off+Vec3(0,1.1f,0),d,6,&edge) &&
                    std::fabs(edge.distance-hit.distance)<.25f;
                if(!wide)continue;
                spot=home+d*(hit.distance-.4f);way=d;wall=tryPlace(r,spot,d) && std::fabs(r.player.position().y-home.y)<.3f;
            }
            REQUIRE(wall);
            REQUIRE(swing(r,spot,way,KEY_R));REQUIRE(swing(r,spot,way,KEY_ZR));
            REQUIRE(!swing(r,spot,-way,KEY_R));         // its back to the wall
        }
        {
            auto b=boot(root,"m10_02_00_00",nullptr,knight);auto& r=*b->r;r.is_new3ds=true;noEnemies(r);frames(r,2);
            const Vec3 home=r.player.position();
            REQUIRE(!swing(r,home,Vec3(0,0,-1),KEY_R));REQUIRE(!swing(r,home,Vec3(0,0,-1),KEY_ZR));
        }
        std::puts("walls: PASS");
    }
    // Every melee weapon of the game held in both hands: the guard raises it by the clips of its stance, holds it, takes a
    // blow and breaks by them, and nothing of it is left when one hand takes the weapon again.
    static void guard(const char* root) {
        auto b=boot(root,"m10_02_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        auto& r=*b->r;auto& p=b->persistent.progression;r.is_new3ds=true;noEnemies(r);frames(r,.5f);
        const auto both=[&]{return b->persistent.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand;};
        const auto layer=[&]{const auto l=r.player_animation.layer();return l.weight>0?l.id:0u;};
        const auto rest=[&]{for(int i=0;i<150 && (r.player.state()!=CharacterState::Idle || r.player.guarding() || b->persistent.player_.hands().running());++i)frame(r);
            REQUIRE(r.player.state()==CharacterState::Idle);r.player.heal(r.player.maxHealth());frames(r,1.5f);};
        const auto turn=[&]{frame(r,KEY_ZR|KEY_R);frame(r,0,KEY_ZR|KEY_R);frame(r);rest();};
        // The layer of each part of a guard held for a second and a half; 0: none.
        struct Seen {uint32_t raise=0,hold=0,blow=0,broken=0;};
        const auto hold=[&](bool breaks) {
            Seen seen;frame(r,KEY_L);
            for(int i=0;i<45;++i){if(!seen.raise)seen.raise=layer();frame(r,0,0,0,KEY_L);}
            seen.hold=layer();
            HitInfo blow;blow.damage=20;blow.blocked_damage=1;blow.stamina_damage=1;blow.guard_action=1;blow.source_damage_level=1;
            blow.from=r.player.position()-Vec3(std::sin(r.player.yaw()),0,std::cos(r.player.yaw()));
            REQUIRE(r.player.hit(blow)==HitResult::Blocked);seen.blow=r.player.guardHitClipId();
            for(int i=0;i<4;++i)frame(r,0,0,0,KEY_L);
            REQUIRE(r.player_animation.request().id==seen.blow);
            for(int i=0;i<40;++i)frame(r,0,0,0,KEY_L);
            if(breaks) {
                blow.stamina_damage=10000;REQUIRE(r.player.hit(blow)==HitResult::GuardBroken);
                frame(r);frame(r);seen.broken=r.player_animation.request().id;
            }
            frame(r,0,KEY_L);rest();return seen;
        };
        const auto* shield=supportedEquipment(p.shield());REQUIRE(shield);
        const Seen one=hold(true);
        std::printf("shield %lu: raise %lu hold %lu blow %lu broken %lu\n",(unsigned long)p.shield(),(unsigned long)one.raise,(unsigned long)one.hold,(unsigned long)one.blow,(unsigned long)one.broken);
        REQUIRE(one.hold==1u+shield->guard_motion*2u && one.blow==140u+shield->guard_motion*5u && one.broken==160u+shield->guard_motion*2u);
        turn();REQUIRE(both());
        unsigned held=0,skipped=0;int longest=0;std::set<unsigned> stances;
        for(const auto& w:combat_source::kEquipment) {
            if(!twoHandGuard(&w))continue;
            const uint8_t stance=equipmentHandRule(w.id)->two_hand_stance;
            if(w.motion>=47){REQUIRE(!twoHandGuardStance(&w));continue;}          // a shield keeps its own guard
            REQUIRE(twoHandGuardStance(&w)==stance);
            ds::ui::UIAction equip;equip.type=ds::ui::UIActionType::EquipItem;equip.slot=0;equip.item={ds::ui::ItemSpace::Weapon,w.id};
            if(p.weapon()!=w.id && (!p.add(inventoryKey(ItemKind::Weapon,w.id),1) || !r.changePlayerEquipment(equip))){++skipped;std::printf("skipped %lu\n",(unsigned long)w.id);continue;}
            REQUIRE(both());frame(r);
            // The class pack streams in first; until the guard's own is there, the shield's clips stand in for it.
            int wait=0;for(;wait<150 && r.map_.actors.guard_family!=stance*10000u;++wait)frame(r);
            longest=std::max(longest,wait);REQUIRE(wait<150);frames(r,.2f);
            const bool first=stances.insert(stance).second;const Seen s=hold(first);const uint32_t family=stance*10000u;
            if(first || s.hold!=family+1)std::printf("weapon %lu stance %u: raise %lu hold %lu blow %lu broken %lu\n",(unsigned long)w.id,unsigned(stance),
                        (unsigned long)s.raise,(unsigned long)s.hold,(unsigned long)s.blow,(unsigned long)s.broken);
            REQUIRE(s.raise==family+100 && s.hold==family+1 && s.blow==family+140 && (!first || s.broken==family+160));
            ++held;
        }
        std::printf("weapons guarded with both hands: %u, skipped %u, stances %u, the clips came in %d frames at most\n",held,skipped,unsigned(stances.size()),longest);
        REQUIRE(held>100 && !skipped && stances.size()==3);
        turn();REQUIRE(!both() && !r.map_.actors.guard_pack);
        const Seen again=hold(true);REQUIRE(again.hold==one.hold && again.blow==one.blow && again.broken==one.broken);
        std::puts("guard: PASS");
    }
};
}
int main(int argc,char** argv) {
    if(argc!=3){std::fprintf(stderr,"usage: %s <DarkSouls3DS dir> remastered|falls|walls|guard\n",argv[0]);return 2;}
    if(ds::gameplay::item_catalog::load((std::string(argv[1])+"/items").c_str())!=ds::LoadError::None){std::fprintf(stderr,"no item catalogue\n");return 2;}
    using H=ds::runtime::RuntimeInputHarness;
    if(!std::strcmp(argv[2],"remastered"))H::remastered(argv[1]);
    else if(!std::strcmp(argv[2],"falls"))H::falls(argv[1]);
    else if(!std::strcmp(argv[2],"walls"))H::walls(argv[1]);
    else if(!std::strcmp(argv[2],"guard"))H::guard(argv[1]);
    else return 2;
}
