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
};
}
int main(int argc,char** argv) {
    if(argc!=3){std::fprintf(stderr,"usage: %s <DarkSouls3DS dir> remastered|falls|walls\n",argv[0]);return 2;}
    if(ds::gameplay::item_catalog::load((std::string(argv[1])+"/items").c_str())!=ds::LoadError::None){std::fprintf(stderr,"no item catalogue\n");return 2;}
    using H=ds::runtime::RuntimeInputHarness;
    if(!std::strcmp(argv[2],"remastered"))H::remastered(argv[1]);
    else if(!std::strcmp(argv[2],"falls"))H::falls(argv[1]);
    else if(!std::strcmp(argv[2],"walls"))H::walls(argv[1]);
    else return 2;
}
