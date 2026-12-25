// CPU integration: the player's weapon class packs through the actual map load, HID attack admission,
// frame-boundary commit and Solaire's borrowed keys, on a real converted Burg bundle whose c0000*.dsa
// are slim and whose chars/c0000 holds wp_a20/23/28.dsa. HOST only; not a console or Azahar witness.
#include "runtime/game_runtime.h"
#include "gameplay/progression/solaire_state.h"
#include "gameplay/combat/context_source_tables.h"
#include "gameplay/combat/player_melee.h"
#include "gameplay/combat/critical_actions.h"
#include "engine/core/crc32.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <vector>
using namespace ds;using namespace ds::gameplay;
namespace runtime_host { extern int character_gpu_live; extern int character_gpu_uploads; extern std::vector<uint8_t> last_character_vdat;
                         extern int character_vertices_live; extern const uint8_t* last_adopted_vertices;
                         extern const char* fail_character_upload; extern int character_upload_refusals; extern bool no_character_vertices; }
namespace ds::runtime {
static int checks=0,failures=0;
// Cases that could not run on this bundle (no wp_a48.dsa): never a pass. Counted in the summary and,
// when a case was asked for by name, a non-zero exit.
static int skipped=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);}}while(0)
class RuntimeInputHarness {
public:
    static constexpr uint32_t kBroadsword=202000,kScimitar=400000; // a23 (Knight start), a28
    static constexpr uint32_t kDagger=100000;                        // a20, mesh in wp_a20 (pack bit 0)
    static constexpr uint32_t kBanditsKnife=103000;                  // a20 moveset, mesh baked into c0000
    static constexpr uint32_t kHalberd=1100000;                      // a38, mesh in wp_a38
    struct Session {
        ds::app::GameApp app;PersistentSession persistent;std::unique_ptr<GameRuntime> runtime;unsigned tick=0;
        GameRuntime& r(){return *runtime;}
        Actors& a(){return runtime->map_.actors;}
    };
    // A Knight save round-tripped through the production codec, so the load starts from saved data.
    // solaire=false: flag 1005 (Solaire gone), so no pin holds a23 resident.
    static void open(Session& s,const char* assets,uint32_t weapon,bool solaire=true,uint32_t left=0) {
        ProgressionState p;p.newGame(7);assert(p.initializeKnightEquipment());assert(p.enterMap(world_maps::Burg));
        if(!solaire)assert(p.setFlag(1005));
        assert(p.add(inventoryKey(ItemKind::Weapon,kScimitar),1));
        if(weapon!=p.weapon()){assert(p.add(inventoryKey(ItemKind::Weapon,weapon),1));assert(p.equip(EquipmentSlot::RightHand1,weapon));}
        if(left){if(left!=kScimitar)assert(p.add(inventoryKey(ItemKind::Weapon,left),1));assert(p.equip(EquipmentSlot::LeftHand1,left));}
        AsylumSaveData saved,decoded;saved.progression=p.snapshot();
        std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
        const size_t n=AsylumSaveCodec::encode(saved,bytes.data(),bytes.size());assert(n);
        assert(AsylumSaveCodec::decode(bytes.data(),n,&decoded));
        s.runtime=std::make_unique<GameRuntime>(s.app,s.persistent);auto& cfg=s.app.config();
        assert(std::strlen(assets)<sizeof(cfg.data_root));std::strcpy(cfg.data_root,assets);std::strcpy(cfg.map,"m10_01_00_00");
        cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;cfg.game=cfg.original_ai=true;cfg.combat_log=true;
        assert(s.persistent.progression.restore(decoded.progression));assert(s.persistent.progression.weapon()==weapon);
        assert(!left || s.persistent.progression.shield()==left);
        auto& m=s.r().map_;m.lifecycle_.begin();std::strcpy(m.map_id_,cfg.map);
        assert(s.r().loadScene());s.r().initializeActors();assert(s.r().initializePlayer());
        // A heading with clear, level floor (read-only search, as the Drake Sword test).
        auto& r=s.r();const auto& col=r.gameplayCollision();const Vec3 start=r.player.position();float yaw=0;bool clear=false;
        for(unsigned angle=0;angle<24 && !clear;++angle) {
            yaw=float(angle)*6.28318530718f/24;const Vec3 dir=forwardFromAngles(yaw,0);SurfaceHit hit;
            if(col.raycast(start+Vec3(0,.5f,0),dir,4,&hit) || col.raycast(start+Vec3(0,1.2f,0),dir,4,&hit))continue;
            clear=true;
            for(float d=.5f;d<=4 && clear;d+=.5f)
                clear=col.ground(start+dir*d+Vec3(0,1,0),2,&hit) && hit.normal.y>=.9f && std::fabs(hit.point.y-start.y)<.25f;
        }
        assert(clear);r.player.setStart(start,yaw,&col);
        for(unsigned i=0;i<30;++i)r.player.update({},0,frame_dt,&col);
        assert(r.player.grounded());r.follow.reset(r.player.position(),yaw,&r.cameraCollision());
    }
    // One production frame without the GPU: gameplay, the pack stream after it, the boundary commit.
    // The frame time of step(): every case runs at 30 FPS (owner rule).
    static constexpr float frame_dt=1.f/30;
    static void step(Session& s,uint32_t down=0,uint32_t held=0,uint32_t up=0) {
        auto& r=s.r();RuntimeFrame f{};f.dt=frame_dt;f.frame_ms=1000.f*frame_dt;f.simulation_steps=1;f.down=down;f.held=held;f.up=up;r.frame=s.tick++;
        assert(r.updatePlayer(f));r.prepareView(f);r.updateCombat(f);r.streamWeaponPacks();r.commitWeaponPacks();
        // Never a view index past the view, nor one of a clip the view lacks.
        const CharacterData& c=playerView(&s.a());
        CHECK(s.a().player_anim<int(c.anim_count));
    }
    static void press(Session& s,uint32_t keys){step(s,keys,keys,0);step(s,0,0,keys);}
    static void settle(Session& s) {
        for(unsigned i=0;i<400 && s.r().player.state()!=CharacterState::Idle;++i)step(s);
        CHECK(s.r().player.state()==CharacterState::Idle);
    }
    static bool viewHas(Session& s,uint32_t clip){return animationIndex(playerView(&s.a()),clip)>=0;}
    static bool equip(Session& s,uint32_t weapon,unsigned slot=0) {
        ds::ui::UIAction action;action.type=ds::ui::UIActionType::EquipItem;action.slot=slot;
        action.item={ds::ui::ItemSpace::Weapon,weapon};
        return s.r().changePlayerEquipment(action);
    }
    static bool equipLeft(Session& s,uint32_t item){return equip(s,item,2);}
    static void waitReady(Session& s,uint8_t group){for(unsigned i=0;i<600 && !s.a().weapon_packs.ready(group);++i)step(s);}
    // L held for `frames` steps (the port's guard button), pressed on the first.
    static void holdL(Session& s,unsigned frames){step(s,KEY_L,KEY_L);for(unsigned i=1;i<frames;++i)step(s,0,KEY_L);step(s,0,0,KEY_L);}
    static void pressParryButton(Session& s){step(s,KEY_L|KEY_Y,KEY_L|KEY_Y);step(s,0,0,KEY_L|KEY_Y);}

    // ---- Task 9: left-hand weapon attacks (KB gameplay_semantics 65/66) ----
    // A Dagger in the left hand (enableParry, no enableGuard): L is the original's guard button, which
    // attacks with a left weapon that cannot guard. Clip 5000 + the right Broadsword's
    // wepmotionOneHandId 0 = a20_5000, with the Dagger's own row; refused while a20 loads.
    static void leftDaggerAttacks(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kDagger),1));
        CHECK(equipLeft(s,kDagger));CHECK(s.persistent.progression.shield()==kDagger);
        CHECK(!a.weapon_packs.ready(20));
        press(s,KEY_L);                                                  // a20 not in the view yet
        CHECK(s.r().player.state()!=CharacterState::Acting);
        CHECK(a.player_admission && !std::strcmp(a.player_admission,"weapon-pack-loading"));
        waitReady(s,20);CHECK(a.weapon_packs.ready(20) && a.weapon_packs.ready(23));
        settle(s);
        const float sp=s.r().player.stamina();
        press(s,KEY_L);
        const auto expected=equippedKnightAttack(kDagger,205000,s.persistent.progression.stats());
        CHECK(expected.supported);
        CHECK(s.r().player.actionClipId()==205000);CHECK(!a.player_admission);
        CHECK(a.attack.left_hand && a.attack.clip==205000 && a.attack.weapon==kDagger && a.attack.swing>=0);
        CHECK(a.attack.blade>=0 && a.attack.blade==playerWeaponBlade(playerView(&a),kDagger));
        CHECK(a.attack.damage==expected.damage && a.attack.source_physical==expected.source_physical);
        CHECK(s.r().player.stamina()<sp);
        CHECK(!s.r().player.guarding());
        // The blade is placed on L_Weapon: its bind segment lands at the left hand, as far from
        // L_Weapon as it was from R_Weapon.
        const CharacterData& c=playerView(&a);
        CHECK(a.left_hand_bone>=0 && a.right_hand_bone>=0 && a.player_left_skin);
        if(a.left_hand_bone>=0 && a.right_hand_bone>=0 && a.attack.blade>=0) {
            const auto& v=c.hit_volumes[a.attack.blade];CHECK(v.bone==uint16_t(a.right_hand_bone));
            Mat34 bind_l{},bind_r{};CHECK(bindWorld(c.bones[a.left_hand_bone],&bind_l) && bindWorld(c.bones[a.right_hand_bone],&bind_r));
            auto apply=[](const Mat34& m,const float* p){return Vec3(m.m[0][0]*p[0]+m.m[0][1]*p[1]+m.m[0][2]*p[2]+m.m[0][3],
                m.m[1][0]*p[0]+m.m[1][1]*p[1]+m.m[1][2]*p[2]+m.m[1][3],m.m[2][0]*p[0]+m.m[2][1]*p[1]+m.m[2][2]*p[2]+m.m[2][3]);};
            const Vec3 r0(bind_r.m[0][3],bind_r.m[1][3],bind_r.m[2][3]),l0(bind_l.m[0][3],bind_l.m[1][3],bind_l.m[2][3]);
            const Vec3 la=apply(a.left_hand_frame,v.a),lb=apply(a.left_hand_frame,v.b);
            const Vec3 ra(v.a[0],v.a[1],v.a[2]),rb(v.b[0],v.b[1],v.b[2]);
            CHECK(std::fabs(length(la-l0)-length(ra-r0))<1e-4f && std::fabs(length(lb-l0)-length(rb-r0))<1e-4f);
            CHECK(std::fabs(length(la-lb)-length(ra-rb))<1e-4f);
            CHECK(length(la-l0)<length(la-r0));
        }
        // The sweep samples the TAE307 type-2 interval with the blade in the left hand (the right
        // path samples TAE1, which a 5000 clip lacks), and its capsule sits at L_Weapon.
        if(a.attack.blade>=0 && a.left_hand_bone>=0 && a.combat.swingActive(a.attack.swing)) {
            const int anim=animationIndex(c,205000);CHECK(anim>=0);
            const Vec3 feet=s.r().player.position();const float yaw=s.r().player.yaw();
            const PlayerMeleeFrame from{a.attack.window0,feet,yaw},to{a.attack.window0+.05f,feet,yaw};
            const auto right=sweepPlayerMeleeFrame(a.combat,a.attack.swing,c,anim,a.attack.blade,from,to,a.scratch_model,a.player_skin);
            CHECK(right.poses==0);                                        // no TAE1 in a20_5000
            const auto left=sweepPlayerMeleeFrame(a.combat,a.attack.swing,c,anim,a.attack.blade,from,to,a.scratch_model,a.player_skin,
                                                  nullptr,0,&a.left_hand_frame,a.left_hand_bone);
            CHECK(left.poses>0);
            auto world=[&](int bone){const auto& m=a.scratch_model[bone].m;const float cy=std::cos(yaw+3.14159265f),sy=std::sin(yaw+3.14159265f);
                return feet+Vec3(cy*m[0][3]+sy*m[2][3],m[1][3],-sy*m[0][3]+cy*m[2][3]);};
            const Vec3 lw=world(a.left_hand_bone),rw=world(a.right_hand_bone);
            CHECK(length(left.last_a-lw)<length(left.last_a-rw));
            CHECK(length(left.last_a-lw)<.5f);
            std::printf("left blade t=%.4f grip=(%.3f %.3f %.3f) L_Weapon=(%.3f %.3f %.3f) R_Weapon=(%.3f %.3f %.3f)\n",left.last_time,
                left.last_a.x,left.last_a.y,left.last_a.z,lw.x,lw.y,lw.z,rw.x,rw.y,rw.z);
        }
        // Drawn in the left hand: one a20 draw with the Dagger bit, on the left-hand skin.
        PlayerPackDraw draws[WeaponPackResidency::kMaxPacks+1];
        const uint32_t n=playerWeaponPackDraws(&a,kBroadsword,kDagger,draws,WeaponPackResidency::kMaxPacks+1);
        CHECK(n==1 && draws[0].group==20 && draws[0].left_hand && draws[0].mask==(kCharacterMaskEnabled|1ull));
        settle(s);
        std::printf("PASS leftDaggerAttacks clip=205000 damage=%.3f stamina=%.1f AtkParam_Pc=%lu\n",
                    expected.damage,expected.stamina,(unsigned long)expected.attack);
        s.r().shutdown();
    }
    // The Knight Shield: L guards and never starts a left attack; L+Y parries as before.
    static void leftShieldStillGuards(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        CHECK(s.persistent.progression.shield()==1452000);
        step(s,KEY_L,KEY_L);bool guarded=false;
        for(unsigned i=0;i<20;++i){step(s,0,KEY_L);guarded|=s.r().player.guarding();}
        step(s,0,0,KEY_L);
        CHECK(guarded && !a.attack.left_hand && a.attack.swing<0);
        settle(s);
        pressParryButton(s);
        CHECK(a.attack.parry && s.r().player.actionClipId()==context_source::parryShield(1452000)->clip);
        settle(s);
        std::printf("PASS leftShieldStillGuards parry clip=%lu\n",(unsigned long)context_source::parryShield(1452000)->clip);
        s.r().shutdown();
    }
    // Fix round 1: L then Y two steps later parries with the Dagger: no left attack, no swing, only
    // the parry row's stamina (L+Y is the port's L2; LeftHandChord::kWindow).
    static void leftParryWithLThenY(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kDagger),1));
        CHECK(equipLeft(s,kDagger));waitReady(s,20);settle(s);
        a.attack=PlayerAttack();
        const float sp=s.r().player.stamina();
        step(s,KEY_L,KEY_L);step(s,0,KEY_L);
        CHECK(s.r().player.state()!=CharacterState::Acting);                 // the attack waits for Y
        step(s,KEY_Y,KEY_L|KEY_Y);
        const auto* row=context_source::parryShield(kDagger);CHECK(row && row->clip==205100);
        CHECK(a.attack.parry && !a.attack.left_hand && s.r().player.actionClipId()==205100);
        for(unsigned i=0;i<10;++i)step(s,0,KEY_L|KEY_Y);
        CHECK(!a.attack.left_hand && s.r().player.actionClipId()!=205000);
        CHECK(row && sp-s.r().player.stamina()<=row->stamina+1e-3f);          // no attack stamina on top
        step(s,0,0,KEY_L|KEY_Y);settle(s);
        CHECK(!a.attack.left_hand);
        std::printf("PASS leftParryWithLThenY clip=205100 SP %.1f -> %.1f\n",sp,s.r().player.stamina());
        s.r().shutdown();
    }
    // Fix round 1: L held alone gives one left attack once the chord window ends.
    static void leftAttackAfterChordWindow(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kDagger),1));
        CHECK(equipLeft(s,kDagger));waitReady(s,20);settle(s);
        step(s,KEY_L,KEY_L);unsigned frames=1,swings=0;int last=-1;
        for(;frames<30;++frames) {
            step(s,0,KEY_L);
            if(a.attack.left_hand && a.attack.swing>=0 && a.attack.swing!=last){++swings;last=a.attack.swing;}
            if(swings && frames>12)break;
        }
        CHECK(swings==1 && s.r().player.actionClipId()==205000);
        step(s,0,0,KEY_L);settle(s);
        std::printf("PASS leftAttackAfterChordWindow one a20_5000 while L held\n");
        s.r().shutdown();
    }
    // Fix round 1: a shield guards on the first L frames (no chord wait).
    static void leftShieldGuardImmediate(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);
        step(s,KEY_L,KEY_L);bool guarded=s.r().player.guarding();
        for(unsigned i=0;i<2 && !guarded;++i){step(s,0,KEY_L);guarded=s.r().player.guarding();}
        CHECK(guarded);
        step(s,0,0,KEY_L);settle(s);
        std::printf("PASS leftShieldGuardImmediate\n");
        s.r().shutdown();
    }
    // An improved weapon of a special pack (Zweihander +5, wp_a95) and a greatshield (wp_a47): both packs are
    // resident at load, the attack opens with the weapon's own clip and the shield guards with its own clips.
    static void specialPackAndGreatshield(const char* assets) {
        constexpr uint32_t kZweihander=351005,kGreatshield=1500000;
        Session s;open(s,assets,kZweihander,false,kGreatshield);auto& a=s.a();
        const auto* e=baseEquipment(kZweihander);
        CHECK(e && e->pack_group==95 && a.weapon_packs.ready(95) && a.weapon_packs.ready(47));
        CHECK(!playerWeaponRefusal(&a,kZweihander) && !(a.weapon_class_missing[47>>3]>>(47&7)&1u));
        CHECK(viewHas(s,145) && viewHas(s,146) && viewHas(s,147));
        press(s,KEY_R);
        uint32_t opener=0;for(const auto& m:combat_source::playerMotions(e))if(m.logical_clip==3000 && !m.hit)opener=m.clip;
        CHECK(opener && s.r().player.actionClipId()==opener);
        settle(s);
        step(s,KEY_L,KEY_L);for(unsigned i=0;i<2 && !s.r().player.guarding();++i)step(s,0,KEY_L);
        CHECK(s.r().player.guarding() && a.player_guard_anim>=0);
        for(unsigned i=0;i<40;++i)step(s,0,KEY_L);
        CHECK(a.player_guard_layer==3);                       // the greatshield's guard loop, not clip 1
        step(s,0,0,KEY_L);settle(s);
        std::printf("PASS specialPackAndGreatshield opener=%lu\n",(unsigned long)opener);
        s.r().shutdown();
    }
    // Fix round 1: a saved left weapon is restored to the left slot and its pack is wanted as the
    // left group, resident before the first gameplay frame.
    static void savedLeftWeaponReadyOnFirstFrame(const char* assets) {
        Session s;open(s,assets,kBroadsword,false,kScimitar);auto& a=s.a();
        CHECK(s.persistent.progression.shield()==kScimitar && s.persistent.progression.weapon()==kBroadsword);
        CHECK(a.weapon_packs.ready(28) && a.weapon_packs.ready(23));
        CHECK(viewHas(s,285000) && !playerWeaponRefusal(&a,kScimitar));
        press(s,KEY_L);
        CHECK(a.attack.left_hand && s.r().player.actionClipId()==285000 && !a.player_admission);
        settle(s);
        std::printf("PASS savedLeftWeaponReadyOnFirstFrame a23+a28 resident at load\n");
        s.r().shutdown();
    }
    // Two-handing the right weapon: the left hand never attacks (ESD 1:55 needs
    // GetWeaponSwitchState()==1), neither on L nor on the parry button.
    static void twoHandIgnoresLeftAttack(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kDagger),1));
        CHECK(equipLeft(s,kDagger));waitReady(s,20);settle(s);
        press(s,KEY_R|KEY_Y);settle(s);
        CHECK(s.persistent.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand);
        press(s,KEY_L);
        CHECK(!a.attack.left_hand && s.r().player.actionClipId()!=205000);
        settle(s);pressParryButton(s);
        CHECK(!a.attack.parry && !a.attack.left_hand && s.r().player.actionClipId()!=205100);
        settle(s);
        std::printf("PASS twoHandIgnoresLeftAttack\n");
        s.r().shutdown();
    }
    // Both hands on the weapon and L held: a dagger and a whip block with their own rows (KB gameplay_semantics 66), a
    // crossbow does not: L is its second trigger (ESD chr/c0000 1:0, conditions 31.6/31.7). A flame in the left slot rests.
    static void twoHandGuardFollowsTheWeapon(const char* assets) {
        constexpr uint32_t kWhip=1600000,kCrossbow=1250000,kBolt=2100000;
        for(const uint32_t weapon:{kDagger,kWhip,kCrossbow}) {
            Session s;open(s,assets,weapon,false);auto& a=s.a();auto& r=s.r();
            CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kBolt),5));
            waitReady(s,weaponPackGroup(weapon));settle(s);
            press(s,KEY_R|KEY_Y);settle(s);
            CHECK(s.persistent.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand);
            bool guarded=false,layer=false;step(s,KEY_L,KEY_L);
            CHECK(r.bow_use.active()==(weapon==kCrossbow));
            for(unsigned i=0;i<30;++i){step(s,0,KEY_L);guarded|=r.player.guarding();layer|=a.player_guard_anim>=0;}
            const bool blocks=weapon!=kCrossbow;const float cut=r.player.combatSettings().physical_guard_fraction;
            CHECK(guarded==blocks && layer==blocks && cut==(weapon==kDagger?.45f:weapon==kWhip?.3f:0.f));
            const float hp=r.player.health(),sp=r.player.stamina();
            HitInfo blow;blow.damage=10;blow.from=r.player.position()+forwardFromAngles(r.player.yaw(),0)*2;
            const HitResult result=r.player.hit(blow);CHECK((result==HitResult::Blocked)==blocks);
            std::printf("  weapon=%u guarded=%d cut=%.2f a blow of 10: HP %.2f -> %.2f, SP %.1f -> %.1f\n",unsigned(weapon),int(guarded),cut,hp,r.player.health(),sp,r.player.stamina());
            if(!blocks) {
                settle(s);step(s,KEY_L,KEY_L);step(s,KEY_R,KEY_L|KEY_R);
                CHECK(r.bow_use.active());
            }
            step(s,0,0,KEY_L|KEY_R);settle(s);r.shutdown();
        }
        constexpr uint32_t kFlame=1330000,kFireball=4000;
        Session s;open(s,assets,kBroadsword,false);auto& r=s.r();auto& p=s.persistent.progression;
        CHECK(p.add(inventoryKey(ItemKind::Weapon,kFlame),1) && p.add(kFireball,1) && p.attuneSpells(&kFireball,1) && equipLeft(s,kFlame));
        waitReady(s,weaponPackGroup(kFlame));for(unsigned i=0;i<120;++i)step(s);
        settle(s);
        for(const bool both:{false,true}) {
            if(both){press(s,KEY_R|KEY_Y);settle(s);CHECK(s.persistent.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand);}
            const unsigned uses=p.selectedSpellUses();
            step(s,KEY_L,KEY_L);const bool cast=r.spell_use.active();bool guarded=false;
            for(unsigned i=0;i<90;++i){step(s,0,KEY_L);guarded|=r.player.guarding();} // the wind-up, then the cast
            step(s,0,0,KEY_L);settle(s);
            CHECK(cast==!both && guarded==both && p.selectedSpellUses()==uses-(both?0u:1u));
            std::printf("  Broadsword, flame in the left slot, both=%d: cast=%d guarded=%d uses %u -> %u\n",int(both),int(cast),int(guarded),uses,unsigned(p.selectedSpellUses()));
        }
        r.shutdown();
        std::printf("PASS twoHandGuardFollowsTheWeapon\n");
    }
    // One hand, L held, nothing attuned: only a left item with enableGuard raises a guard (PadManipulator, RVA 0x397260, KB
    // gameplay_semantics 66). A catalyst, a talisman and a flame have it 0 (EquipParamWeapon).
    static void leftCatalystNeverGuards(const char* assets) {
        for(const uint32_t left:{1452000u,1300000u,1330000u,1360000u}) {
            Session s;open(s,assets,kBroadsword,false);auto& r=s.r();const bool shield=left==1452000;
            if(!shield)CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,left),1) && equipLeft(s,left));
            settle(s);step(s,KEY_L,KEY_L);for(unsigned i=0;i<25;++i)step(s,0,KEY_L);
            CHECK(r.player.guarding()==shield);
            const float sp=r.player.stamina();
            HitInfo blow;blow.damage=10;blow.stamina_damage=20;blow.from=r.player.position()+forwardFromAngles(r.player.yaw(),0)*2;
            const HitResult result=r.player.hit(blow);
            CHECK(result==(shield?HitResult::Blocked:HitResult::Staggered) && (r.player.stamina()<sp)==shield);
            step(s,0,0,KEY_L);settle(s);r.shutdown();
        }
        std::printf("PASS leftCatalystNeverGuards\n");
    }
    // Behind a raised shield a crossbow fires, as the sword strikes (ESD chr/c0000 1:75 23.3 and 1:76 21.3 -> 69).
    static void crossbowFiresBehindShield(const char* assets) {
        constexpr uint32_t kCrossbow=1250000,kBolt=2100000;
        Session s;open(s,assets,kCrossbow,false);auto& r=s.r();auto& p=s.persistent.progression;
        CHECK(p.add(inventoryKey(ItemKind::Weapon,kBolt),9));waitReady(s,weaponPackGroup(kCrossbow));settle(s);
        step(s,KEY_L,KEY_L);for(unsigned i=0;i<20;++i)step(s,0,KEY_L);
        CHECK(r.player.guarding());
        step(s,KEY_R,KEY_L|KEY_R);CHECK(r.bow_use.active() && r.bow_use.hand()==BowUse::Hand::Right);
        for(unsigned i=0;i<200 && r.bow_use.active();++i)step(s,0,KEY_L);
        CHECK(p.quantity(ItemKind::Weapon,kBolt)==8);
        for(unsigned i=0;i<30 && !r.player.guarding();++i)step(s,0,KEY_L);
        CHECK(r.player.guarding());                          // the shield is up again
        step(s,0,0,KEY_L);settle(s);
        std::printf("PASS crossbowFiresBehindShield bolts=%u\n",unsigned(p.quantity(ItemKind::Weapon,kBolt)));
        r.shutdown();
    }
    // The dashboard's equipment snapshot knows the stance (its control line: tests/ui/test_ui_skin.cpp, launcherControls).
    static void stanceReachesTheScreen(const char* assets) {
        Session s;open(s,assets,1250000,false);auto& r=s.r();waitReady(s,weaponPackGroup(1250000));settle(s);
        CHECK(r.ui.initialize());r.ui_ready=r.ui_active=true;
        for(const bool both:{false,true,false}) {
            if((s.persistent.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand)!=both){press(s,KEY_R|KEY_Y);settle(s);}
            RuntimeFrame f{};f.dt=frame_dt;f.eye=r.player.position()+Vec3(0,1.5f,3);f.view_fov=1;
            r.updateUi(f);
            const auto& e=r.ui.model().equipment;CHECK(e.two_hands==both && e.crossbow_right && !e.crossbow_left);
        }
        r.ui.shutdown();r.ui_ready=r.ui_active=false;r.shutdown();
        std::printf("PASS stanceReachesTheScreen\n");
    }
    // Caestus and claws have no two-handed stance (EquipParamWeapon bothHandEquipable 0): R+Y leaves them in one hand, and a
    // change to them ends the stance of the sword before. The Caestus attacks in every case.
    static void clawsStayInOneHand(const char* assets) {
        for(const auto& e:combat_source::kEquipment)CHECK(!supportedMelee(&e) || twoHandStance(&e)==equipmentHandRule(e.id)->two_hand);
        for(const uint32_t claw:{901000u,902000u,903000u}) {
            Session s;open(s,assets,kBroadsword,false);auto& r=s.r();const auto& hands=s.persistent.player_.hands();
            CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,claw),1));
            press(s,KEY_R|KEY_Y);settle(s);CHECK(hands.mode()==HumanoidWeaponMode::RightTwoHand);
            CHECK(equip(s,claw));CHECK(hands.mode()==HumanoidWeaponMode::OneHand);
            waitReady(s,weaponPackGroup(claw));settle(s);
            for(const bool asked:{false,true}) {
                if(asked){press(s,KEY_R|KEY_Y);settle(s);}
                CHECK(hands.mode()==HumanoidWeaponMode::OneHand);
                if(claw!=901000)continue;
                press(s,KEY_R);
                CHECK(!s.a().player_admission && r.player.state()==CharacterState::Acting && r.player.actionClipId()==equippedMotionClip(claw,3000));
                settle(s);
            }
            r.shutdown();
        }
        std::printf("PASS clawsStayInOneHand\n");
    }
    // A falling attack on somebody: his body does not push the player aside while TAE0 flag 50 of the falling clip is on,
    // with every weapon class and in both hands. The player falls beside his axis and keeps to the line of the fall.
    static void fallingAttackKeepsItsLine(const char* assets) {
        struct Case{uint32_t weapon;bool two;};
        for(const Case& w:{Case{kBroadsword,false},Case{kBroadsword,true},Case{kDagger,false},Case{kHalberd,false},Case{kHalberd,true}}) {
            Session s;open(s,assets,w.weapon,false);auto& a=s.a();auto& r=s.r();const auto& col=r.gameplayCollision();
            waitReady(s,weaponPackGroup(w.weapon));settle(s);
            if(w.two){press(s,KEY_R|KEY_Y);settle(s);CHECK(s.persistent.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand);}
            int victim=-1;Vec3 feet,start;const Vec3 beside(.3f,0,0);
            for(int i=0;i<a.actor_count && victim<0;++i) {
                const Actor& actor=a.actors[i];if(!actor.aliveForGameplay() || actor.combat<0)continue;
                CharTransform at;SurfaceHit hit;if(!a.world.getTransform(actor.ch,&at))continue;
                feet=at.position;start=feet+beside+Vec3(0,3.5f,0);
                if(col.raycast(start,Vec3(0,1,0),2,&hit) || !col.ground(start,4,&hit) || std::fabs(hit.point.y-feet.y)>.1f)continue;
                bool open_air=true;
                for(unsigned d=0;d<8;++d)open_air&=!col.raycast(feet+Vec3(0,1.2f,0),forwardFromAngles(float(d)*.785398f,0),1.5f,&hit);
                if(open_air)victim=i;
            }
            CHECK(victim>=0);if(victim<0)return;
            const float hp=a.actors[victim].health;
            r.player.setStart(start,0,&col);CHECK(!r.player.grounded());step(s);
            press(s,KEY_R);CHECK(r.player.fallingAction() && r.player.actionClipId()==equippedMotionClip(w.weapon,w.two?4800:3800));
            float aside=0;unsigned near=0;
            for(unsigned i=0;i<90 && r.player.fallingAction() && !r.player.grounded();++i) {
                const Vec3 gap=r.player.position()-start;
                CharTransform at;a.world.getTransform(a.actors[victim].ch,&at);
                const Vec3 to=r.player.position()-at.position;
                near+=to.y<1.7f && std::sqrt(to.x*to.x+to.z*to.z)<.7f;
                aside=std::fmax(aside,std::sqrt(gap.x*gap.x+gap.z*gap.z));step(s);
            }
            std::printf("  weapon=%u both=%d clip=%u victim=%d pushed aside %.3f m, frames inside the body %u, HP %.1f -> %.1f\n",unsigned(w.weapon),int(w.two),
                unsigned(equippedMotionClip(w.weapon,w.two?4800:3800)),victim,aside,near,hp,a.actors[victim].health);
            CHECK(near && aside<.1f);
            settle(s);r.shutdown();
        }
        std::printf("PASS fallingAttackKeepsItsLine\n");
    }
    // Y changes the arrows while L aims the bow; with a crossbow L+Y is the left hand's parry and Y alone changes the bolts.
    static void arrowsChangeWhileAiming(const char* assets) {
        constexpr uint32_t kBow=1201000,kCrossbow=1250000;
        for(const uint32_t weapon:{kBow,kCrossbow}) {
            Session s;open(s,assets,weapon,false);auto& p=s.persistent.progression;
            for(uint32_t id:{2000000u,2001000u,2100000u,2101000u})CHECK(p.add(inventoryKey(ItemKind::Weapon,id),5));
            waitReady(s,weaponPackGroup(weapon));settle(s);
            const uint32_t first=p.ammo();
            step(s,KEY_L,KEY_L);for(unsigned i=0;i<10;++i)step(s,0,KEY_L);
            step(s,KEY_Y,KEY_L|KEY_Y);step(s,0,0,KEY_Y);const uint32_t aimed=p.ammo();
            CHECK((aimed!=first)==(weapon==kBow));
            step(s,0,0,KEY_L);settle(s);press(s,KEY_Y);
            CHECK(p.ammo()!=aimed);
            std::printf("  weapon=%u ammo %u, L+Y %u, Y %u\n",unsigned(weapon),unsigned(first),unsigned(aimed),unsigned(p.ammo()));
            settle(s);s.r().shutdown();
        }
        std::printf("PASS arrowsChangeWhileAiming\n");
    }
    // The model of a bending weapon that found no memory: the whip says so, and it is loaded once there is room, without a
    // change of hands. Between two attempts the wait doubles, as for the class packs, and an attempt without room does not
    // read the file again.
    static void whipModelRetriedAndShown(const char* assets) {
        constexpr uint32_t kWhip=1600000;using W=WeaponPackResidency;
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();auto& r=s.r();
        CHECK(r.ui.initialize());r.ui_ready=true;
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kWhip),1));
        runtime_host::fail_character_upload="c0000";runtime_host::no_character_vertices=true;
        const int read=runtime_host::character_upload_refusals;
        CHECK(equip(s,kWhip));waitReady(s,43);settle(s);
        CHECK(a.weapon_packs.ready(43) && !playerWeaponRefusal(&a,kWhip) && !playerWeaponRig(&a,kWhip,false));
        press(s,KEY_R);
        CHECK(r.player.state()!=CharacterState::Acting && a.player_admission && !std::strcmp(a.player_admission,"weapon-pack-memory"));
        CHECK(!std::strcmp(r.ui.model().message,"Not enough memory"));
        for(unsigned i=0;i<W::kOomRetryWait*20;++i)step(s);
        CHECK(!playerWeaponRig(&a,kWhip,false) && a.weapon_rigs[0].wait==W::kOomRetryMaxWait);
        const int reads=runtime_host::character_upload_refusals-read;CHECK(reads==1);
        runtime_host::fail_character_upload=nullptr;runtime_host::no_character_vertices=false;
        unsigned waited=0;for(;waited<=W::kOomRetryMaxWait && !playerWeaponRig(&a,kWhip,false);++waited)step(s);
        CHECK(playerWeaponRig(&a,kWhip,false) && !a.weapon_rigs[0].wait);
        settle(s);press(s,KEY_R);
        CHECK(!a.player_admission && a.attack.weapon==kWhip && r.player.state()==CharacterState::Acting);
        std::printf("PASS whipModelRetriedAndShown reads_without_room=%d ready_after=%u frames\n",reads,waited);
        settle(s);r.ui.shutdown();r.ui_ready=false;r.shutdown();
    }
    // Bandit's Knife (baked mesh, a20 clips) in the left hand: L+Y parries with its own row
    // (kParryShields 103000: a20_5100), L attacks with a20_5000.
    static void leftParryWithBanditsKnife(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kBanditsKnife),1));
        CHECK(equipLeft(s,kBanditsKnife));waitReady(s,20);settle(s);
        const auto* row=context_source::parryShield(kBanditsKnife);CHECK(row && row->clip==205100);
        pressParryButton(s);
        CHECK(a.attack.parry && a.attack.weapon==kBanditsKnife && s.r().player.actionClipId()==205100);
        settle(s);
        press(s,KEY_L);
        CHECK(a.attack.left_hand && s.r().player.actionClipId()==205000 && a.attack.weapon==kBanditsKnife);
        CHECK(a.attack.blade==playerWeaponBlade(playerView(&a),kBanditsKnife));
        settle(s);
        std::printf("PASS leftParryWithBanditsKnife parry=205100 attack=205000\n");
        s.r().shutdown();
    }
    // The left item's class pack is requested as the left group: a Scimitar (a28) next to the
    // Broadsword (a23) keeps both packs in the view. A left sword guards with L and attacks with the
    // parry button (enableParry 0).
    static void leftWeaponPackWantedAsLeftGroup(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        CHECK(equipLeft(s,kScimitar));waitReady(s,28);for(unsigned i=0;i<5;++i)step(s);
        CHECK(a.weapon_packs.ready(28) && a.weapon_packs.ready(23) && viewHas(s,285000) && viewHas(s,233000));
        settle(s);press(s,KEY_L);
        CHECK(a.attack.left_hand && s.r().player.actionClipId()==285000);
        settle(s);
        // Swap hands: Scimitar right, Broadsword left.
        CHECK(equip(s,kScimitar,0)==false);                               // one Scimitar, already in the left hand
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kScimitar),1));
        CHECK(equip(s,kScimitar,0));                                       // frees the only Broadsword
        CHECK(equipLeft(s,kBroadsword));waitReady(s,23);waitReady(s,28);settle(s);
        CHECK(s.persistent.progression.weapon()==kScimitar && s.persistent.progression.shield()==kBroadsword);
        bool guarded=false;step(s,KEY_L,KEY_L);
        for(unsigned i=0;i<20;++i){step(s,0,KEY_L);guarded|=s.r().player.guarding();}
        step(s,0,0,KEY_L);CHECK(guarded && a.attack.swing<0);  // guarded, no new swing
        settle(s);pressParryButton(s);
        CHECK(a.attack.left_hand && !a.attack.parry && s.r().player.actionClipId()==235000);
        settle(s);
        std::printf("PASS leftWeaponPackWantedAsLeftGroup a23+a28 resident; left sword: guard on L, a23_5000 on L+Y\n");
        s.r().shutdown();
    }

    // Review Focus 1: a saved a23 weapon is resident before the first gameplay frame.
    static void savedClassWeaponReadyOnFirstFrame(const char* assets) {
        Session s;open(s,assets,kBroadsword);auto& a=s.a();
        CHECK(a.weapon_packs_active);
        CHECK(a.weapon_packs.ready(23) && !a.weapon_packs.failed(23));
        CHECK(viewHas(s,233000) && viewHas(s,533300));                    // light and the a53 heavy, both a23 pack
        CHECK(animationIndex(a.models[a.player_model].data,233000)<0);    // slim c0000: through the view only
        CHECK(!playerWeaponRefusal(&a,kBroadsword));
        // R on the very first frame is admitted, not refused for a load.
        press(s,KEY_R);
        CHECK(s.r().player.actionClipId()==233000);CHECK(!a.player_admission);
        std::printf("PASS savedClassWeaponReadyOnFirstFrame view_clips=%lu packs=%lu key_bytes=%lu view_bytes=%lu\n",
            (unsigned long)playerView(&a).anim_count,(unsigned long)a.weapon_packs.memory().packs,
            (unsigned long)a.weapon_packs.memory().key_bytes,(unsigned long)a.weapon_packs.memory().view_bytes);
        s.r().shutdown();
    }

    // The Broadsword fights exactly as before: same source clip, TAE window and damage row.
    static void broadswordAttackUnchanged(const char* assets) {
        Session s;open(s,assets,kBroadsword);auto& a=s.a();
        const CharacterData* pack=a.weapon_packs.pack(23);CHECK(pack);if(!pack)return;
        const int in_pack=animationIndex(*pack,233000),in_view=animationIndex(playerView(&a),233000);
        CHECK(in_pack>=0 && in_view>=0);if(in_pack<0 || in_view<0)return;
        float p0=0,p1=0,v0=0,v1=0;
        CHECK(attackWindow(*pack,in_pack,&p0,&p1) && attackWindow(playerView(&a),in_view,&v0,&v1));
        CHECK(p0==v0 && p1==v1);
        CHECK(pack->anims[in_pack].duration==playerView(&a).anims[in_view].duration);
        const auto expected=equippedKnightAttack(kBroadsword,233000,s.persistent.progression.stats());
        CHECK(expected.supported);
        press(s,KEY_R);
        CHECK(s.r().player.actionClipId()==233000);
        CHECK(a.attack.clip==233000 && a.attack.swing>=0 && a.attack.blade>=0);
        CHECK(a.attack.window0==p0 && a.attack.window1==p1);
        CHECK(a.attack.damage==expected.damage && a.attack.source_physical==expected.source_physical);
        CHECK(a.attack.blade==playerWeaponBlade(playerView(&a),kBroadsword));
        std::printf("PASS broadswordAttackUnchanged clip=233000 window=%.6f-%.6f damage=%.6f stamina=%.1f AtkParam_Pc=%lu\n",
            p0,p1,a.attack.damage,expected.stamina,(unsigned long)expected.attack);
        s.r().shutdown();
    }

    // ---- Task 10b: multi-hit motion rows (kPlayerMotions keyed weapon, clip, hit) ----
    // A two-behaviour clip sweeps each hit's TAE1 events (by BehaviorJudgeID) on its own swing: each
    // hit strikes a target once, and hit 1 strikes a target hit 0 already struck. Since task 11 the
    // real source rows: the Halberd 1100000 two-handed heavy a38_4300 (TAE1 judges 300 then 301,
    // kPlayerMotions hit 0 and hit 1), admitted through the production input (two-hand, then Y), a
    // wide target in a local CombatWorld, 30 FPS steps. The applyHits half (each contact takes its own
    // row) is player_critical_tests parish-knight-two-hit-30.
    static void multiHitSwingAppliesEachHitOnce(const char* assets) {
        Session s;open(s,assets,kHalberd,false);auto& a=s.a();
        waitReady(s,38);settle(s);CHECK(a.weapon_packs.ready(38));
        press(s,KEY_R|KEY_Y);settle(s);
        CHECK(s.persistent.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand);
        const auto* row0=playerMotionRow(kHalberd,384300,0);const auto* row1=playerMotionRow(kHalberd,384300,1);
        CHECK(row0 && row1 && row0->judge==300 && row1->judge==301 && row0->attack!=row1->attack);
        if(!row0 || !row1)return;
        const CharacterData& view=playerView(&a);
        const int r2=animationIndex(view,384300);CHECK(r2>=0 && a.player_skin && a.scratch_model);
        if(r2<0 || !a.player_skin)return;
        float s0=0,e0=0,mid=0,e1=0;bool other=false;
        CHECK(judgeAttackWindow(view,r2,300,&s0,&e0,&other) && other);
        CHECK(judgeAttackWindow(view,r2,301,&mid,&e1,&other) && other && mid>=e0);
        // The production admission: Y while two-handing plays a38_4300 with both hits bound.
        press(s,KEY_Y);
        CHECK(s.r().player.actionClipId()==384300);
        CHECK(a.attack.hits.judge==300 && a.attack.hits.second_judge==301 && a.attack.hits.second_start==mid && a.attack.hits.hit==0);
        CHECK(a.attack.window0==s0 && a.attack.window1==e1 && a.attack.second.supported && a.attack.second.attack==row1->attack);
        const int production_swing0=a.attack.swing;bool production_second=false;
        for(unsigned i=0;i<150 && s.r().player.actionClipId()==384300;++i) {
            step(s);
            if(a.attack.hits.hit==1 && !production_second) {
                production_second=true;CHECK(a.attack.hits.first_swing==production_swing0 && a.attack.swing!=production_swing0);
            }
        }
        CHECK(production_second);settle(s);
        CombatWorld world;CHECK(world.init(8,16));
        const Vec3 feet=s.r().player.position();const float yaw=s.r().player.yaw();
        const int blade=playerWeaponBlade(view,kHalberd);CHECK(blade>=0);if(blade<0)return;
        // The target stands where the blade is when hit 0 ends and hit 1 starts (1.2 s): both sweep it.
        const int attacker=world.add({.35f,1.7f,0},feet);int dry=world.beginSwing(attacker);
        const auto edge=sweepPlayerMeleeFrame(world,dry,view,r2,blade,{mid-1.f/30,feet,yaw},{mid,feet,yaw},a.scratch_model,a.player_skin,
                                              nullptr,0,nullptr,-1,300);
        CHECK(edge.poses>0);world.endSwing(dry);
        const Vec3 centre=(edge.last_a+edge.last_b)*.5f;
        const int target=world.add({.3f,1.8f,1},centre-Vec3(0,.9f,0));
        // The production order (updatePlayerAttack): hit 0 on its swing until hit 1 starts, then a
        // fresh swing of channel 0 for hit 1.
        PlayerHitSequence hits;hits.judge=300;hits.second_judge=301;hits.second_start=mid;
        int swing=world.beginSwing(attacker);const int swing0=swing;
        unsigned hits_by[2]{},poses_by[2]{},frames=0;
        for(float t=0;t<e1+.1f;t+=1.f/30,++frames) {
            const PlayerMeleeFrame from{t,feet,yaw},to{t+1.f/30,feet,yaw};
            if(hits.secondDue(to.time)) {
                const auto r=sweepPlayerMeleeFrame(world,swing,view,r2,blade,from,to,a.scratch_model,a.player_skin,nullptr,0,nullptr,-1,hits.judge);
                hits_by[0]+=r.hits;poses_by[0]+=r.poses;
                hits.first_swing=swing;hits.hit=1;hits.judge=hits.second_judge;swing=world.beginSwing(attacker);
            }
            const auto r=sweepPlayerMeleeFrame(world,swing,view,r2,blade,from,to,a.scratch_model,a.player_skin,
                                               nullptr,0,nullptr,-1,hits.judge);
            hits_by[hits.hit]+=r.hits;poses_by[hits.hit]+=r.poses;
        }
        HitEvent out[16];const uint32_t n=world.takeHits(out,16);
        CHECK(hits.hit==1 && hits.first_swing==swing0 && swing!=swing0 && !world.swingActive(swing0) && world.swingActive(swing));
        CHECK(poses_by[0]>0 && poses_by[1]>0);
        CHECK(hits_by[0]==1 && hits_by[1]==1 && n==2);
        CHECK(n==2 && out[0].swing==swing0 && out[1].swing==swing && out[0].target==target && out[1].target==target);
        CHECK(hits.hitOf(swing0,swing)==0 && hits.hitOf(swing,swing)==1 && hits.hitOf(swing0+1000,swing)==-1);
        // Hit 1 again on its own swing: deduplicated.
        const auto again=sweepPlayerMeleeFrame(world,swing,view,r2,blade,{mid,feet,yaw},{mid+1.f/30,feet,yaw},
                                               a.scratch_model,a.player_skin,nullptr,0,nullptr,-1,301);
        CHECK(again.poses>0 && again.hits==0);
        // The judge filter never sweeps the other hit's events.
        const int probe=world.beginSwing(attacker);
        CHECK(sweepPlayerMeleeFrame(world,probe,view,r2,blade,{mid,feet,yaw},{mid+1.f/30,feet,yaw},
                                    a.scratch_model,a.player_skin,nullptr,0,nullptr,-1,300).poses==0);
        CHECK(sweepPlayerMeleeFrame(world,probe,view,r2,blade,{s0,feet,yaw},{s0+1.f/30,feet,yaw},
                                    a.scratch_model,a.player_skin,nullptr,0,nullptr,-1,301).poses==0);
        world.shutdown();
        std::printf("PASS multiHitSwingAppliesEachHitOnce a38_4300 hits=%.6f-%.6f/%.6f-%.6f poses=%u/%u contacts=%u/%u swings=%d/%d frames=%u at 30 FPS\n",
                    s0,e0,mid,e1,poses_by[0],poses_by[1],hits_by[0],hits_by[1],swing0,swing,frames);
        s.r().shutdown();
    }

    // A single-behaviour clip keeps the pre-task-10b path: no judge filter, the attackWindow union,
    // one swing for the whole action, one stamina charge of its row, and sweeps identical to the
    // default-argument call. The damage differential against the base build is
    // player_critical_tests parish-knight-r1-30 / parish-boar-30 (report).
    static void singleHitPathUnchanged(const char* assets) {
        Session s;open(s,assets,kBroadsword);auto& a=s.a();settle(s);
        const auto stats=s.persistent.progression.stats();
        const auto expected=equippedKnightAttack(kBroadsword,233000,stats);
        CHECK(expected.supported && !playerMotionRow(kBroadsword,233000,1) && playerMotionRow(kBroadsword,233000,0));
        CHECK(equippedKnightAttack(kBroadsword,233000,stats,false,0).damage==expected.damage);
        CHECK(!equippedKnightAttack(kBroadsword,233000,stats,false,1).supported);
        // Tripwire: every kPlayerMotions hit-1 row follows a hit-0 row of the same weapon and clip with
        // another judge; the Halberd (group 38) has exactly a38_4300/4301/4310. Critical hit-1 rows belong to the
        // two-hit criticals only: a33_3400 backstab and a33_3201 riposte (the axes of group 30 since
        // Task 11, the hammers of group 33) and a26_3400 backstab (the Ultra Greatswords of group 26;
        // their a26_3201 riposte is a recorded gap without a row), each paired with its weapon's hit-0
        // row of the same clip. The fist weapons (group 42) strike twice in both: a42_3400 and a42_3201.
        unsigned motion_second=0;
        for(const auto& e:combat_source::kEquipment)for(const auto& m:combat_source::playerMotions(&e)) {
            if(m.hit==0)continue;
            const auto* first=playerMotionRow(e.id,m.clip,0);
            CHECK(m.hit==1 && first && &m!=first && first->judge!=m.judge);
            if(e.id!=kHalberd)continue;
            CHECK(m.clip==384300 || m.clip==384301 || m.clip==384310);++motion_second;
        }
        CHECK(motion_second==3);
        unsigned second_hits=0;
        auto criticalRows=[&](const auto& table) {
            for(const auto& m:table) {
                const bool two_hit=m.clip==333400 || m.clip==333201 || m.clip==263400 || m.clip==423400 || m.clip==423201;
                if(m.hit==1){CHECK(two_hit);++second_hits;continue;}
                CHECK(m.hit==0);
                const auto* second=criticalSecondHit(&m);
                CHECK((second!=nullptr)==two_hit);
                if(second)CHECK(second->weapon==m.weapon && second->clip==m.clip && second->hit_start>m.hit_end);
            }
        };
        criticalRows(critical_source::kMotions);criticalRows(critical_source::kRiposteMotions);
        CHECK(second_hits>=4);   // at least the Hand Axe and Battle Axe pairs
        const float sp=s.r().player.stamina();
        step(s,KEY_R,KEY_R);
        CHECK(s.r().player.actionClipId()==233000);
        const int swing=a.attack.swing;
        float p0=0,p1=0;CHECK(attackWindow(playerView(&a),animationIndex(playerView(&a),233000),&p0,&p1));
        CHECK(a.attack.hits.judge==-1 && !a.attack.hits.multi() && a.attack.hits.hit==0 && a.attack.hits.first_swing==-1);
        CHECK(a.attack.window0==p0 && a.attack.window1==p1 && a.attack.damage==expected.damage);
        CHECK(sp-s.r().player.stamina()==expected.stamina);
        CHECK(a.attack.serial()==swing && a.attack.ownsSwing(swing) && !a.attack.ownsSwing(swing+1) && a.attack.hitOf(swing)==0);
        step(s,0,0,KEY_R);
        unsigned frames=0;bool same_swing=true;
        while(s.r().player.state()==CharacterState::Acting && s.r().player.actionClipId()==233000 && frames<120) {
            step(s);++frames;
            // While the R1 plays (the step that ends it ends its swing too).
            if(s.r().player.state()==CharacterState::Acting && s.r().player.actionClipId()==233000)
                same_swing&=a.attack.swing==swing && a.attack.hits.hit==0;
        }
        CHECK(same_swing && frames>0);
        // The AI serial: the swing of hit 0 while hit 1 runs, -1 once the attack's swing ended.
        PlayerAttack ended;ended.hits.hit=1;ended.hits.first_swing=5;ended.swing=9;CHECK(ended.serial()==5);
        ended.swing=-1;CHECK(ended.serial()==-1);
        // judge -1 is the default sweep, sample for sample.
        const CharacterData& c=playerView(&a);const int r1=animationIndex(c,233000);
        CombatWorld w1,w2;CHECK(w1.init(8,8) && w2.init(8,8));
        const Vec3 feet=s.r().player.position();const float yaw=s.r().player.yaw();
        for(auto* w:{&w1,&w2}){w->add({.35f,1.7f,0},feet);w->add({3.f,2.5f,1},feet+Vec3(0,-.5f,0));}
        const int sw1=w1.beginSwing(0),sw2=w2.beginSwing(0);
        unsigned compared=0;bool identical=true;
        for(float t=0;t<p1+.1f;t+=1.f/30) {
            const PlayerMeleeFrame from{t,feet,yaw},to{t+1.f/30,feet,yaw};
            const auto x=sweepPlayerMeleeFrame(w1,sw1,c,r1,a.attack.blade,from,to,a.scratch_model,a.player_skin);
            const auto y=sweepPlayerMeleeFrame(w2,sw2,c,r1,a.attack.blade,from,to,a.scratch_model,a.player_skin,nullptr,0,nullptr,-1,-1);
            identical&=x.hits==y.hits && x.poses==y.poses && x.last_time==y.last_time && x.radius==y.radius &&
                       !std::memcmp(&x.last_a,&y.last_a,sizeof(Vec3)) && !std::memcmp(&x.last_b,&y.last_b,sizeof(Vec3));
            compared+=x.poses;
        }
        CHECK(identical && compared>0);
        w1.shutdown();w2.shutdown();
        std::printf("PASS singleHitPathUnchanged clip=233000 window=%.6f-%.6f damage=%.6f stamina=%.1f swing=%d frames=%u poses_compared=%u\n",
                    p0,p1,expected.damage,expected.stamina,swing,frames,compared);
        settle(s);s.r().shutdown();
    }

    // Review Focus 2: a class change refuses R until the new pack is in the view; the old pack's
    // clips leave the view at the commit that releases them and are never sampled after it.
    static void attackRefusedWhilePackLoading(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        CHECK(!a.solaire_pack_pin);
        CHECK(equip(s,kScimitar));
        CHECK(!a.weapon_packs.ready(28) && !a.weapon_packs.ready(23));
        press(s,KEY_R);                                       // the next frame
        CHECK(s.r().player.state()!=CharacterState::Acting);
        CHECK(a.player_admission && !std::strcmp(a.player_admission,"weapon-pack-loading"));
        CHECK(a.attack.swing<0);
        unsigned frames=0;bool a23_seen_after_release=false;
        for(;frames<600 && !a.weapon_packs.ready(28);++frames) {
            step(s);
            if(!a.weapon_packs.loaded(23)) {
                // Released: none of its clips is in the view, and the pose never indexes one.
                a23_seen_after_release|=viewHas(s,233000);
                const CharacterData& c=playerView(&a);
                if(a.player_anim>=0)a23_seen_after_release|=c.anims[a.player_anim].id/10000==23;
            }
        }
        CHECK(a.weapon_packs.ready(28) && !a.weapon_packs.loaded(23) && !a.weapon_packs.pack(23));
        CHECK(!a23_seen_after_release && !viewHas(s,233000) && viewHas(s,283000));
        settle(s);
        press(s,KEY_R);
        CHECK(s.r().player.actionClipId()==283000);CHECK(!a.player_admission);
        std::printf("PASS attackRefusedWhilePackLoading refused=weapon-pack-loading ready_after=%u frames at 30 FPS steps; a28 clip=283000\n",frames);
        settle(s);
        s.r().shutdown();
    }

    // A pack weapon is present only when its pack declares its material bit and the view holds its
    // blade hit volume (the attack sweeps read the view). Synthetic tables, no bundle.
    static void packWeaponPresentNeedsHitvInView() {
        const auto* dagger=combat_source::equipment(kDagger);CHECK(dagger && dagger->pack_bit==0);
        if(!dagger)return;
        dsf::CharInfo info{};dsf::CharBone bone{};
        dsf::Material own{},other{};own.reserved=uint16_t(dagger->pack_bit+1);other.reserved=uint16_t(dagger->pack_bit+2);
        dsf::CharHitVolume blade{},foreign{};
        std::snprintf(blade.name,sizeof(blade.name),"WP_A_%04u",unsigned(dagger->model));std::strcpy(foreign.name,"WP_A_0204");
        CharacterData pack;pack.info=&info;pack.bones=&bone;pack.bone_count=1;pack.materials=&own;pack.material_count=1;
        pack.hit_volumes=&blade;pack.hit_volume_count=1;
        CharacterData view;view.info=&info;view.bones=&bone;view.bone_count=1;view.hit_volumes=&blade;view.hit_volume_count=1;
        CHECK(packWeaponPresent(pack,view,kDagger));
        CharacterData no_blade=view;no_blade.hit_volumes=&foreign;
        CHECK(!packWeaponPresent(pack,no_blade,kDagger));                      // view lacks its HITV
        CharacterData empty_view=view;empty_view.hit_volumes=nullptr;empty_view.hit_volume_count=0;
        CHECK(!packWeaponPresent(pack,empty_view,kDagger));
        CharacterData pack_no_blade=pack;pack_no_blade.hit_volumes=&foreign;
        CHECK(!packWeaponPresent(pack_no_blade,view,kDagger));                 // the pack does not declare it
        CharacterData wrong_bit=pack;wrong_bit.materials=&other;
        CHECK(!packWeaponPresent(wrong_bit,view,kDagger));                     // its material bit is absent
        CharacterData no_mesh=pack;no_mesh.materials=nullptr;no_mesh.material_count=0;
        CHECK(!packWeaponPresent(no_mesh,view,kDagger));
        CHECK(!packWeaponPresent(pack,view,kBroadsword) && !packWeaponPresent(pack,view,0) && !packWeaponPresent(pack,view,999999));
        std::printf("PASS packWeaponPresentNeedsHitvInView\n");
    }

    // Controller ruling 1 + 4: the Dagger (mesh and blade in wp_a20) equips through the UI transaction
    // while its pack is not loaded, attacks once the pack is in the view, is drawn from the pack with
    // only its own bit, and the pack's GPU copy goes with the pack after a frame boundary.
    static void equipDaggerThroughChangePlayerEquipment(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        PlayerPackDraw draws[WeaponPackResidency::kMaxPacks];
        // Baked weapons: no pack draw and no pack GPU upload (a23 has no geometry).
        CHECK(playerWeaponPackDraws(&a,kBroadsword,s.persistent.progression.shield(),draws,WeaponPackResidency::kMaxPacks)==0);
        const int uploads=runtime_host::character_gpu_uploads,live=runtime_host::character_gpu_live;
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kDagger),1));
        CHECK(!a.weapon_packs.loaded(20) && !a.weapon_packs.pack(20));
        CHECK(playerEquipmentPresent(&a,kDagger,false));                     // allowed while its pack loads
        CHECK(playerEquipmentPresent(&a,kDagger,true));                      // task 9: leftHandEquipable
        CHECK(equip(s,kDagger));CHECK(s.persistent.progression.weapon()==kDagger);
        unsigned frames=0;
        for(;frames<600 && !a.weapon_packs.ready(20);++frames)step(s);
        CHECK(a.weapon_packs.ready(20));
        const CharacterData* pack=a.weapon_packs.pack(20);CHECK(pack && pack->batch_count>0);if(!pack){s.r().shutdown();return;}
        CHECK(playerEquipmentPresent(&a,kDagger,false));                     // the pack declares bit and blade
        CHECK(packWeaponPresent(*pack,playerView(&a),kDagger));
        // One upload when the pack entered the view, none per frame after it.
        CHECK(runtime_host::character_gpu_uploads==uploads+1 && runtime_host::character_gpu_live==live+1);
        for(unsigned i=0;i<5;++i)step(s);
        CHECK(runtime_host::character_gpu_uploads==uploads+1);
        const uint32_t shield=s.persistent.progression.shield();
        const uint32_t n=playerWeaponPackDraws(&a,kDagger,shield,draws,WeaponPackResidency::kMaxPacks);
        CHECK(n==1);
        CharacterDisplayMask measured_mask=0;
        if(n==1) {
            measured_mask=draws[0].mask;
            // The upload is a copy of the equipped part (task 11a): the pack's info, its own tables.
            CHECK(draws[0].group==20 && draws[0].gpu && draws[0].gpu->data && draws[0].gpu->data->info==pack->info &&
                  draws[0].gpu->data->batch_count>0 && draws[0].gpu->data->batch_count<=pack->batch_count);
            CHECK(draws[0].mask==(kCharacterMaskEnabled|1ull));               // only the Dagger part
        }
        // A pack weapon sets no c0000 bit: the base draw keeps the shield and armour only.
        CHECK((equipmentDisplayMask(s.persistent.progression)&equipmentAttachmentBits())==
              (equipmentDisplayMask(0,shield)&equipmentAttachmentBits()));
        settle(s);
        press(s,KEY_R);
        CHECK(s.r().player.actionClipId()==203000);CHECK(!a.player_admission);
        CHECK(a.attack.clip==203000 && a.attack.blade>=0 && a.attack.blade==playerWeaponBlade(playerView(&a),kDagger));
        settle(s);
        // Back to the Broadsword: a20 leaves the view; its GPU copy is no longer drawn and is freed
        // only after the next frame boundary (releasePlayerWeaponPackGpu after beginFrame).
        CHECK(equip(s,kBroadsword));
        for(unsigned i=0;i<600 && a.weapon_packs.loaded(20);++i)step(s);
        CHECK(!a.weapon_packs.loaded(20) && !a.weapon_packs.pack(20));
        CHECK(playerWeaponPackDraws(&a,kDagger,shield,draws,WeaponPackResidency::kMaxPacks)==0);
        CHECK(a.weapon_pack_gpu_pending==1 && runtime_host::character_gpu_live==live+1);
        releasePlayerWeaponPackGpu(&a,&s.r().renderer,false);
        CHECK(a.weapon_pack_gpu_pending==0 && runtime_host::character_gpu_live==live);
        std::printf("PASS equipDaggerThroughChangePlayerEquipment ready_after=%u frames; clip=203000 mask=%016llx\n",
                    frames,(unsigned long long)measured_mask);
        CHECK(equip(s,kDagger));
        for(unsigned i=0;i<600 && !a.weapon_packs.ready(20);++i)step(s);
        CHECK(runtime_host::character_gpu_live==live+1);
        s.r().shutdown();                                                     // map unload frees it too
        CHECK(a.weapon_pack_gpu_pending==0 && !a.weapon_pack_gpu[0].gpu.data && runtime_host::character_gpu_live<=live);
    }

    // A baked weapon of a pack group (Bandit's Knife 103000, a20) loads the a20 clips but never its
    // meshes: no GPU copy while it is equipped; the Dagger uploads one, and going back to the knife
    // releases it (deferred past the next frame boundary) although a20 stays in the view.
    static void bakedWeaponOfPackGroupUploadsNoMesh(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        PlayerPackDraw draws[WeaponPackResidency::kMaxPacks];
        const uint32_t shield=s.persistent.progression.shield();
        const int uploads=runtime_host::character_gpu_uploads,live=runtime_host::character_gpu_live;
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kBanditsKnife),1));
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kDagger),1));
        CHECK(equip(s,kBanditsKnife));CHECK(s.persistent.progression.weapon()==kBanditsKnife);
        for(unsigned i=0;i<600 && !a.weapon_packs.ready(20);++i)step(s);
        CHECK(a.weapon_packs.ready(20) && a.weapon_packs.pack(20) && a.weapon_packs.pack(20)->batch_count>0);
        for(unsigned i=0;i<5;++i)step(s);
        CHECK(runtime_host::character_gpu_uploads==uploads && runtime_host::character_gpu_live==live);
        CHECK(playerWeaponPackDraws(&a,kBanditsKnife,shield,draws,WeaponPackResidency::kMaxPacks)==0);
        CHECK(equip(s,kDagger));step(s);
        CHECK(runtime_host::character_gpu_uploads==uploads+1 && runtime_host::character_gpu_live==live+1);
        // One texture a frame after the vertices: the weapon is drawn once it has all of them.
        for(unsigned i=0;i<16 && !playerWeaponPackDraws(&a,kDagger,shield,draws,WeaponPackResidency::kMaxPacks);++i)step(s);
        CHECK(playerWeaponPackDraws(&a,kDagger,shield,draws,WeaponPackResidency::kMaxPacks)==1);
        CHECK(runtime_host::character_gpu_uploads==uploads+1 && runtime_host::character_gpu_live==live+1);
        CHECK(equip(s,kBanditsKnife));step(s);
        CHECK(a.weapon_packs.ready(20));                                      // the knife still uses a20
        CHECK(a.weapon_pack_gpu_pending==1 && runtime_host::character_gpu_live==live+1);
        releasePlayerWeaponPackGpu(&a,&s.r().renderer,false);
        CHECK(a.weapon_pack_gpu_pending==0 && runtime_host::character_gpu_live==live);
        for(unsigned i=0;i<5;++i)step(s);
        CHECK(runtime_host::character_gpu_uploads==uploads+1);
        s.r().shutdown();
        std::printf("PASS bakedWeaponOfPackGroupUploadsNoMesh uploads=%d\n",runtime_host::character_gpu_uploads-uploads);
    }
    // The Burg sequence: R while a28 streams ("Weapon not ready", posted once), then the stream fails out
    // of memory (linear key blocks refused mid-stream): the next R posts "Not enough memory" once, as the
    // refusal's message changed, and further presses post nothing new.
    static void loadingThenOutOfMemoryPostsBoth(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();auto& r=s.r();
        CHECK(r.ui.initialize());r.ui_ready=true;
        CHECK(equip(s,kScimitar));
        press(s,KEY_R);                                   // a23 released, a28 begun: still loading
        CHECK(!a.weapon_packs.ready(28) && !a.weapon_packs.failed(28) && !a.weapon_packs.outOfMemory(28));
        CHECK(a.player_admission && !std::strcmp(a.player_admission,"weapon-pack-loading"));
        CHECK(!std::strcmp(r.ui.model().message,"Weapon not ready"));
        r.ui.postMessage("",0);
        press(s,KEY_R);                                   // same refusal: nothing new
        CHECK(r.ui.model().message[0]==0);
        // Key blocks past the normal key budget go linear: refused from now on.
        runtime_host::linear_refusals=0;runtime_host::fail_linear_from=1;
        for(unsigned i=0;i<60 && !a.weapon_packs.failed(28);++i)step(s);
        CHECK(a.weapon_packs.failed(28) && a.weapon_packs.outOfMemory(28) && runtime_host::linear_refusals>=1);
        CHECK(r.ui.model().message[0]==0);               // no post without a press
        press(s,KEY_R);
        CHECK(r.player.state()!=CharacterState::Acting);
        CHECK(a.player_admission && !std::strcmp(a.player_admission,"weapon-pack-memory"));
        CHECK(!std::strcmp(r.ui.model().message,"Not enough memory"));
        r.ui.postMessage("",0);
        for(unsigned i=0;i<3;++i)press(s,KEY_R);
        CHECK(r.ui.model().message[0]==0);
        runtime_host::fail_linear_from=0;
        for(unsigned i=0;i<=WeaponPackResidency::kOomRetryWait+60 && !a.weapon_packs.ready(28);++i)step(s);
        CHECK(a.weapon_packs.ready(28) && !a.weapon_packs.outOfMemory(28));
        settle(s);
        press(s,KEY_R);
        CHECK(r.player.actionClipId()==283000);CHECK(!a.player_admission);
        std::printf("PASS loadingThenOutOfMemoryPostsBoth\n");
        settle(s);
        r.ui.shutdown();r.ui_ready=false;
        s.r().shutdown();
    }
    // Every pack refusal reason posts "Weapon not ready" (runtime_player_input.cpp), except a pack
    // that failed out of memory: "Not enough memory".
    static void packRefusalReasonsShowWeaponNotReady() {
        CHECK(weaponPackRefusal("weapon-pack-loading") && weaponPackRefusal("weapon-pack-clips") &&
              weaponPackRefusal("weapon-pack-item") && weaponPackRefusal("weapon-pack-memory"));
        CHECK(!weaponPackRefusal(nullptr) && !weaponPackRefusal("stamina"));
        CHECK(!std::strcmp(weaponPackRefusalMessage("weapon-pack-memory"),"Not enough memory"));
        for(const char* reason:{"weapon-pack-loading","weapon-pack-clips","weapon-pack-item"})
            CHECK(!std::strcmp(weaponPackRefusalMessage(reason),"Weapon not ready"));
        std::printf("PASS packRefusalReasonsShowWeaponNotReady\n");
    }

    // Owner decision 2026-12-15: a class pack whose load fails out of memory is retried while the hand
    // still wants it (WeaponPackResidency::kOomRetryWait, doubling to kOomRetryMaxWait), and its attacks
    // say "Not enough memory" (once per refusal) instead of "Weapon not ready". Injected: every linear
    // block is refused (fake_3ds linearAlloc), so a28's scratch block fails in the stream's begin()
    // (character.cpp, SegmentedCharacterStream::begin).
    // Once linear memory is back the retry loads a28 and R attacks with it.
    static void outOfMemoryPackRetriedAndShown(const char* assets) {
        using W=WeaponPackResidency;
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();auto& r=s.r();
        CHECK(r.ui.initialize());r.ui_ready=true;
        runtime_host::linear_refusals=0;runtime_host::fail_linear_from=1;
        CHECK(equip(s,kScimitar));
        unsigned frame=0;
        for(;frame<20 && !a.weapon_packs.failed(28);++frame)step(s);
        CHECK(a.weapon_packs.failed(28) && a.weapon_packs.outOfMemory(28) && !a.weapon_packs.loaded(23));
        CHECK(runtime_host::linear_refusals==1);
        CHECK(playerWeaponRefusal(&a,kScimitar) && !std::strcmp(playerWeaponRefusal(&a,kScimitar),"weapon-pack-memory"));
        press(s,KEY_R);frame+=2;
        CHECK(r.player.state()!=CharacterState::Acting && a.attack.swing<0);
        CHECK(a.player_admission && !std::strcmp(a.player_admission,"weapon-pack-memory"));
        CHECK(!std::strcmp(r.ui.model().message,"Not enough memory"));
        // Posted once per refusal: further presses while it lasts post nothing.
        r.ui.postMessage("",0);
        for(unsigned i=0;i<3;++i){press(s,KEY_R);frame+=2;}
        CHECK(r.ui.model().message[0]==0 && r.player.state()!=CharacterState::Acting);
        // Retries while memory stays short: one failed attempt per wait, the wait doubling.
        std::vector<unsigned> attempts;unsigned seen=runtime_host::linear_refusals;
        const unsigned window=W::kOomRetryWait*(1+2+4)+W::kOomRetryWait/2;
        for(unsigned i=0;i<window;++i) {
            step(s);
            if(runtime_host::linear_refusals!=seen)attempts.push_back(i);
            seen=runtime_host::linear_refusals;
        }
        CHECK(a.weapon_packs.failed(28) && a.weapon_packs.outOfMemory(28));
        CHECK(attempts.size()==2 || attempts.size()==3);
        // An attempt reads the file's core block in a few updates before it asks for keys.
        for(size_t i=1;i<attempts.size();++i)CHECK(attempts[i]-attempts[i-1]>=(W::kOomRetryWait<<i) && attempts[i]-attempts[i-1]<=(W::kOomRetryWait<<i)+16);
        // Memory back: the next check retries, a28 loads, and R attacks with it.
        runtime_host::fail_linear_from=0;
        unsigned waited=0;
        for(;waited<=W::kOomRetryMaxWait+60 && !a.weapon_packs.ready(28);++waited)step(s);
        CHECK(a.weapon_packs.ready(28) && !a.weapon_packs.failed(28) && !a.weapon_packs.outOfMemory(28));
        CHECK(waited<=W::kOomRetryMaxWait+60);
        CHECK(!playerWeaponRefusal(&a,kScimitar));
        settle(s);
        press(s,KEY_R);
        CHECK(r.player.actionClipId()==283000);CHECK(!a.player_admission);
        std::printf("PASS outOfMemoryPackRetriedAndShown failed_at=%u retries_while_short=%zu ready_after=%u frames at 30 FPS steps\n",
                    frame,attempts.size(),waited);
        settle(s);
        r.ui.shutdown();r.ui_ready=false;
        s.r().shutdown();
    }

    // Owner decision 2026-12-15 (option A): Burg's geometry budget claims the player's weapon pack keys
    // (weaponPackGeometryClaim), counted as the budget's own at the map load, plus what an out-of-memory
    // pack load still needs. While a class swap is under way the claim never drops below its value before
    // the swap, so the bytes the old pack frees never reach the streamer; a pack the map crowded out
    // raises it by the rest of its need; once the swap has settled the claim is what the packs hold.
    // Injected: every linear block is refused while a28 loads; then a23 again with memory to spare.
    static void outOfMemoryPackClaimsBurgBudget(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();auto& r=s.r();
        const bool ambush=r.map_.burg_ambush_ready;r.map_.burg_ambush_ready=true;
        // The host preloadMap is a stub: the Burg gameplay budget it would set (as in the Bell Gargoyle
        // test), with the packs' held keys counted as available and claimed again.
        constexpr uint32_t kLinear=6094u<<10;
        const uint32_t held_at_load=weaponPackLinearHeld(&a);
        CHECK(a.weapon_packs.ready(23) && held_at_load>0 && a.weapon_packs.outOfMemoryNeed()==0 && !a.weapon_packs.busy());
        CHECK(weaponPackGeometryClaim(&a)==held_at_load && a.weapon_pack_settled_claim==held_at_load);
        r.gameplay_geometry_budget=r.gameplay_linear_budget_=kLinear+held_at_load;
        r.afterActorResidency(true);
        r.map_.scfg.geometry_budget=r.gameplayGeometryBudget();
        const uint32_t others=r.residency_claim_-held_at_load,at_load=r.map_.scfg.geometry_budget;
        CHECK(r.residency_claim_>=held_at_load && at_load==kLinear-others);
        // a28 fails out of memory. a23 is released before a28 begins; the budget never rises meanwhile.
        runtime_host::linear_refusals=0;runtime_host::fail_linear_from=1;
        CHECK(equip(s,kScimitar));
        uint32_t highest=0;
        for(unsigned i=0;i<20 && !a.weapon_packs.failed(28);++i){step(s);highest=std::max(highest,r.map_.scfg.geometry_budget);}
        step(s);  // afterActorResidency (updateCombat) runs before the stream: the next frame applies it
        highest=std::max(highest,r.map_.scfg.geometry_budget);
        CHECK(a.weapon_packs.failed(28) && a.weapon_packs.outOfMemory(28) && !a.weapon_packs.loaded(23));
        CHECK(highest<=at_load);
        // a28 was refused its scratch block (begin), yet the claim covers its whole KEYS section and scratch.
        const uint32_t need=a.weapon_packs.outOfMemoryNeed(),held=weaponPackLinearHeld(&a);
        // What stays is the pack of the player's reactions, which every class needs.
        CHECK(a.reaction_pack && need+held>held_at_load && held>0 && held<held_at_load);
        CHECK(weaponPackGeometryClaim(&a)==need+held && r.residency_claim_==others+need+held);
        CHECK(r.map_.scfg.geometry_budget==r.gameplayGeometryBudget());
        const uint32_t short_budget=r.map_.scfg.geometry_budget;
        CHECK(short_budget==at_load+held_at_load-need-held);
        // Memory back: the retry streams with the claim held (its keys move from the need to the held
        // bytes), a28 loads and the claim settles on what the packs hold.
        runtime_host::fail_linear_from=0;
        uint32_t lowest=UINT32_MAX;highest=0;
        for(unsigned i=0;i<=WeaponPackResidency::kOomRetryMaxWait+60 && !a.weapon_packs.ready(28);++i) {
            // A frame's budget comes from the state before its stream step (updateCombat runs first).
            const bool changing=a.weapon_packs.busy();step(s);
            if(changing){lowest=std::min(lowest,r.map_.scfg.geometry_budget);highest=std::max(highest,r.map_.scfg.geometry_budget);}
        }
        step(s);
        const uint32_t held_a28=weaponPackLinearHeld(&a);
        CHECK(a.weapon_packs.ready(28) && a.weapon_packs.outOfMemoryNeed()==0 && !a.weapon_packs.busy() && held_a28>0);
        // Held keys count their 16 B block headers (PackKeyBudget::linear_bytes), the need does not: up to
        // 16 B per clip lower; the normal-heap keys (kWeaponPackNormalKeyBytes) leave the claim higher.
        CHECK(lowest+(8u<<10)>=short_budget && highest<=short_budget+kWeaponPackNormalKeyBytes+(8u<<10));
        CHECK(r.residency_claim_==others+held_a28 && a.weapon_pack_settled_claim==held_a28);
        CHECK(r.map_.scfg.geometry_budget==at_load+held_at_load-held_a28);
        // Back to a23 with memory to spare: the claim holds a28's bytes until a23 has loaded, then a23's.
        const uint32_t before=r.map_.scfg.geometry_budget;highest=0;
        CHECK(equip(s,kBroadsword));
        for(unsigned i=0;i<600 && !(a.weapon_packs.ready(23) && !a.weapon_packs.busy());++i)
            {step(s);highest=std::max(highest,r.map_.scfg.geometry_budget);}
        step(s);
        CHECK(a.weapon_packs.ready(23) && !a.weapon_packs.loaded(28) && highest<=before);
        CHECK(r.map_.scfg.geometry_budget==at_load);
        std::printf("PASS outOfMemoryPackClaimsBurgBudget held_at_load=%u need=%u held_a28=%u at_load_kib=%u short_kib=%u\n",
                    held_at_load,need,held_a28,at_load/1024,short_budget/1024);
        r.map_.burg_ambush_ready=ambush;
        settle(s);
        s.r().shutdown();
    }

    // Review Focus 4: Solaire loaded with the a23 pack pinned; the player switches away from a23; his
    // borrowed clips stay valid and his pose evaluates exactly as before.
    static void solaireKeysSurviveSwordUnequip(const char* assets) {
        Session s;open(s,assets,kBroadsword);auto& a=s.a();
        int solaire=-1;for(int i=0;i<a.model_count;++i)if(!std::strcmp(a.models[i].name,"n6001"))solaire=i;
        CHECK(solaire>=0);if(solaire<0){s.r().shutdown();return;}
        CHECK(a.solaire_pack_pin && a.weapon_packs.pack(23));
        const CharacterData& sol=a.models[solaire].data;
        const int clip=animationIndex(sol,234000);CHECK(clip>=0);if(clip<0){s.r().shutdown();return;}
        CHECK(sol.borrowed_clip_keys && sol.borrowed_clip_keys[clip]);   // borrowed from the a23 pack
        const int common=animationIndex(sol,200);CHECK(common>=0 && sol.borrowed_clip_keys[common]); // and from c0000
        std::vector<Mat34> model(sol.bone_count),before(sol.bone_count),after(sol.bone_count);
        evaluatePose(sol,clip,.4f,model.data(),before.data());
        CHECK(equip(s,kScimitar));
        for(unsigned i=0;i<600 && !a.weapon_packs.ready(28);++i)step(s);
        for(unsigned i=0;i<10;++i)step(s);
        CHECK(a.weapon_packs.ready(28) && viewHas(s,283000));
        CHECK(a.weapon_packs.pack(23) && a.weapon_packs.loaded(23));      // pinned: still resident and in the view
        evaluatePose(sol,clip,.4f,model.data(),after.data());
        CHECK(!std::memcmp(before.data(),after.data(),sizeof(Mat34)*sol.bone_count));
        std::printf("PASS solaireKeysSurviveSwordUnequip clip=234000 borrowed, a23 pinned after the switch to a28\n");
        s.r().shutdown();
        CHECK(!a.weapon_packs.memory().packs && !a.solaire_pack_pin);
    }

    // Solaire's GPU upload fails after his load pinned a23: the pin is released with the failed load,
    // not held until map unload. Burg then rejects the activation (Solaire is a required source NPC),
    // so the check runs between the actor load and the player start, as the map load reaches it.
    static void solairePinReleasedOnGpuFailure(const char* assets) {
        ProgressionState p;p.newGame(7);assert(p.initializeKnightEquipment());assert(p.enterMap(world_maps::Burg));
        Session s;s.runtime=std::make_unique<GameRuntime>(s.app,s.persistent);auto& cfg=s.app.config();
        assert(std::strlen(assets)<sizeof(cfg.data_root));std::strcpy(cfg.data_root,assets);std::strcpy(cfg.map,"m10_01_00_00");
        cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;cfg.game=cfg.original_ai=true;cfg.combat_log=true;
        assert(s.persistent.progression.restore(p.snapshot()));
        auto& m=s.r().map_;m.lifecycle_.begin();std::strcpy(m.map_id_,cfg.map);auto& a=s.a();
        runtime_host::fail_character_upload="n6001";
        const bool scene=s.r().loadScene();
        if(scene)s.r().initializeActors();
        runtime_host::fail_character_upload=nullptr;
        CHECK(scene);if(!scene){s.r().shutdown();return;}
        bool loaded=false;for(int i=0;i<a.model_count;++i)loaded|=!std::strcmp(a.models[i].name,"n6001");
        CHECK(!loaded && !a.solaire_pack_pin);
        // Unpinned: a23 leaves at the commit after its request is withdrawn.
        CHECK(a.weapon_packs_active && a.weapon_packs.loaded(23) && a.player_model>=0);
        if(a.player_model>=0) {
            a.weapon_packs.want(0,0);a.weapon_packs.commit(a.models[a.player_model].data);
            CHECK(!a.weapon_packs.loaded(23) && !a.weapon_packs.pack(23) && a.weapon_packs.memory().packs==unsigned(a.reaction_pack));
        }
        std::printf("PASS solairePinReleasedOnGpuFailure n6001 upload refused; a23 unpinned and released at the next commit\n");
        s.r().shutdown();
    }

    // ---- Task 10: dashboard hand-swap buttons (the UI posts ActivateHandSlot, item 0) ----
    static bool swapHand(Session& s,unsigned slot) {
        ds::ui::UIAction action;action.type=ds::ui::UIActionType::ActivateHandSlot;action.slot=uint8_t(slot);
        return s.r().changePlayerEquipment(action);
    }
    // A swap to the other right slot holding another class: changePlayerEquipment wants the new group
    // (a28 streams in), an R press at once is refused, and once a28 is ready the attack is a28's.
    static void swapToOtherClassRequestsPack(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        CHECK(equip(s,kScimitar,1));                                  // RH2: not active, nothing wanted
        CHECK(s.persistent.progression.weapon()==kBroadsword);
        for(unsigned i=0;i<3;++i)step(s);
        CHECK(a.weapon_packs.ready(23) && !a.weapon_packs.loaded(28) && a.weapon_packs.memory().packs==2);
        CHECK(swapHand(s,1));
        CHECK(s.persistent.progression.activeHand(false)==1 && s.persistent.progression.weapon()==kScimitar);
        press(s,KEY_R);
        CHECK(s.r().player.state()!=CharacterState::Acting);
        CHECK(a.player_admission && !std::strcmp(a.player_admission,"weapon-pack-loading"));
        unsigned frames=0;for(;frames<300 && !a.weapon_packs.ready(28);++frames)step(s);
        for(unsigned i=0;i<3;++i)step(s);
        CHECK(a.weapon_packs.ready(28) && !a.weapon_packs.loaded(23) && a.weapon_packs.memory().packs==2);
        settle(s);press(s,KEY_R);
        CHECK(s.r().player.actionClipId()==283000);CHECK(!a.player_admission);
        settle(s);
        CHECK(swapHand(s,0) && s.persistent.progression.weapon()==kBroadsword);   // and back
        std::printf("PASS swapToOtherClassRequestsPack a28 ready after %u frames at 30 FPS\n",frames);
        s.r().shutdown();
    }
    // Swap and swap back within the same second while a28 streams: the newest request wins. a28's stream
    // is aborted at once; a23, dropped from the view by the commit after the first swap (residency rule:
    // an unrequested pack leaves at the next commit), streams in again. Attacks are refused until it is
    // ready, then are a23's; memory ends where it began (no leaked pack).
    static void rapidDoubleSwapEndsOnOriginalClass(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        CHECK(equip(s,kScimitar,1));
        for(unsigned i=0;i<3;++i)step(s);
        const WeaponPackMemory before=a.weapon_packs.memory();
        CHECK(a.weapon_packs.ready(23) && before.packs==2);  // and the reactions
        CHECK(swapHand(s,1));
        step(s);step(s);                                              // a28 has begun streaming
        CHECK(!a.weapon_packs.ready(28));
        CHECK(swapHand(s,0));                                         // 2 frames (67 ms) later
        CHECK(s.persistent.progression.weapon()==kBroadsword);
        const bool a23_dropped=!a.weapon_packs.ready(23);
        if(a23_dropped) {                                             // refused until a23 is back
            press(s,KEY_R);
            CHECK(s.r().player.state()!=CharacterState::Acting);
            CHECK(a.player_admission && !std::strcmp(a.player_admission,"weapon-pack-loading"));
        }
        unsigned frames=0;bool a28_seen=false;
        for(;frames<60;++frames){step(s);a28_seen|=a.weapon_packs.loaded(28);}
        CHECK(a.weapon_packs.ready(23) && !a28_seen);
        CHECK(!a.weapon_packs.loaded(28) && !a.weapon_packs.failed(28) && !a.weapon_packs.pack(28));
        const WeaponPackMemory after=a.weapon_packs.memory();
        CHECK(after.packs==before.packs && after.key_bytes==before.key_bytes && after.core_bytes==before.core_bytes);
        settle(s);press(s,KEY_R);
        CHECK(s.r().player.state()==CharacterState::Acting && s.r().player.actionClipId()/10000==23);
        CHECK(!a.player_admission);
        std::printf("PASS rapidDoubleSwapEndsOnOriginalClass a23_dropped=%u packs=%u key_bytes=%u\n",
                    unsigned(a23_dropped),after.packs,after.key_bytes);
        settle(s);
        s.r().shutdown();
    }
    // L pressed with a left Dagger (its attack waits for Y), then the game pauses: the pending attack is
    // dropped, so it does not fire after the pause.
    static void leftChordResetWhilePaused(const char* assets) {
        Session s;open(s,assets,kBroadsword,false,kDagger);auto& a=s.a();
        CHECK(a.weapon_packs.ready(20));settle(s);
        step(s,KEY_L,KEY_L);
        CHECK(s.r().left_chord.pending());
        s.r().paused=true;
        step(s,0,0,KEY_L);step(s);step(s);
        CHECK(!s.r().left_chord.pending());
        s.r().paused=false;
        for(unsigned i=0;i<10;++i)step(s);
        CHECK(!a.attack.left_hand && s.r().player.state()!=CharacterState::Acting);
        std::printf("PASS leftChordResetWhilePaused\n");
        s.r().shutdown();
    }
    // A hand swap drops a pending left attack: L with the Dagger, swap to the Bandit's Knife (also a
    // parry weapon) before Y or the window: no attack with either.
    static void handSwapResetsLeftChord(const char* assets) {
        Session s;open(s,assets,kBroadsword,false,kDagger);auto& a=s.a();
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kBanditsKnife),1));
        CHECK(equip(s,kBanditsKnife,3));
        CHECK(a.weapon_packs.ready(20));settle(s);
        step(s,KEY_L,KEY_L);
        CHECK(s.r().left_chord.pending());
        CHECK(swapHand(s,3) && s.persistent.progression.shield()==kBanditsKnife);
        CHECK(!s.r().left_chord.pending());
        step(s,0,0,KEY_L);
        for(unsigned i=0;i<5;++i)step(s);
        CHECK(!a.attack.left_hand && s.r().player.state()!=CharacterState::Acting);
        std::printf("PASS handSwapResetsLeftChord\n");
        s.r().shutdown();
    }

    // ---- Task 11a: per-item GPU upload, no VDAT in the normal heap ----
    // The mesh-only shield pack wp_a48.dsa as the test reads it straight from the file (its own parser,
    // not the runtime's): materials, batches, textures and the VDAT bytes. Only bundles that hold
    // wp_a48 (task 11 shields bundle) run the a48 cases; on others they are counted as skipped (never a
    // pass). The a20 cases and the synthetic two-part pack below run on every bundle.
    struct PackFile {
        std::vector<uint8_t> bytes;
        const dsf::Material* materials=nullptr;uint32_t material_count=0;
        const dsf::SkinBatch* batches=nullptr;uint32_t batch_count=0;
        const dsf::TextureEntry* textures=nullptr;uint32_t texture_count=0;
        uint32_t vdat_offset=0,vdat_size=0,keys_size=0;
        bool read(const char* path) {
            FILE* f=std::fopen(path,"rb");if(!f)return false;
            std::fseek(f,0,SEEK_END);bytes.resize(size_t(std::ftell(f)));std::fseek(f,0,SEEK_SET);
            const bool ok=std::fread(bytes.data(),1,bytes.size(),f)==bytes.size();std::fclose(f);
            if(!ok || bytes.size()<sizeof(dsf::FileHeader))return false;
            dsf::FileHeader h;std::memcpy(&h,bytes.data(),sizeof(h));
            for(uint32_t i=0;i<h.section_count;++i) {
                dsf::SectionEntry e;std::memcpy(&e,bytes.data()+h.section_table_offset+i*sizeof(e),sizeof(e));
                const uint8_t* p=bytes.data()+e.offset;
                if(e.type==dsf::kSecCharMaterials){materials=reinterpret_cast<const dsf::Material*>(p);material_count=e.size/sizeof(dsf::Material);}
                if(e.type==dsf::kSecCharBatches){batches=reinterpret_cast<const dsf::SkinBatch*>(p);batch_count=e.size/sizeof(dsf::SkinBatch);}
                if(e.type==dsf::kSecCharTextures){textures=reinterpret_cast<const dsf::TextureEntry*>(p);texture_count=e.size/sizeof(dsf::TextureEntry);}
                if(e.type==dsf::kSecCharVertexData){vdat_offset=e.offset;vdat_size=e.size;}
                if(e.type==dsf::kSecCharKeys)keys_size=e.size;
            }
            return materials && batches && vdat_size;
        }
        uint16_t part(uint32_t batch)const{return materials[batches[batch].material].reserved;}
        // Vertex and index bytes of the batches drawn under `mask`, and their distinct textures.
        uint32_t payload(CharacterDisplayMask mask,uint32_t* textures_used=nullptr)const {
            uint32_t bytes=0;std::vector<uint16_t> tex;
            for(uint32_t b=0;b<batch_count;++b)if(characterPartVisible(part(b),mask)) {
                bytes+=batches[b].vertex_count*dsf::kSkinnedStride+batches[b].index_count*2u;
                for(uint16_t t:materials[batches[b].material].tex)
                    if(t!=dsf::kNoTexture && std::find(tex.begin(),tex.end(),t)==tex.end())tex.push_back(t);
            }
            if(textures_used)*textures_used=uint32_t(tex.size());
            return bytes;
        }
    };
    static bool openShieldPack(Session& s,const char* assets,PackFile* file,const char* name,uint32_t* core_before=nullptr) {
        char path[512];std::snprintf(path,sizeof(path),"%s/maps/m10_01_00_00/chars/c0000/wp_a48.dsa",assets);
        if(!file->read(path)){++skipped;std::printf("SKIP (not a pass) %s: no wp_a48.dsa in this bundle\n",name);return false;}
        open(s,assets,kBroadsword,false);auto& a=s.a();
        if(core_before)*core_before=a.weapon_packs.memory().core_bytes;
        a.weapon_packs.pin(kShieldPackGroup);
        for(unsigned i=0;i<600 && !a.weapon_packs.ready(kShieldPackGroup);++i)step(s);
        CHECK(a.weapon_packs.ready(kShieldPackGroup));
        return a.weapon_packs.ready(kShieldPackGroup);
    }
    static const WeaponPackGpuSlot* gpuSlot(const Actors& a,uint8_t group) {
        for(const auto& slot:a.weapon_pack_gpu)if(slot.group==group)return &slot;
        return nullptr;
    }
    // The uploaded copy holds exactly the batches of `mask`, each one's vertices and indices equal to
    // the file's, and only the textures their materials name.
    static void checkUploadedParts(const WeaponPackGpuSlot* slot,const PackFile& file,CharacterDisplayMask mask) {
        CHECK(slot && slot->gpu.data);if(!slot || !slot->gpu.data)return;
        const CharacterData& m=*slot->gpu.data;
        uint32_t want_batches=0,want_textures=0;
        for(uint32_t b=0;b<file.batch_count;++b)want_batches+=characterPartVisible(file.part(b),mask);
        const uint32_t payload=file.payload(mask,&want_textures);
        CHECK(m.batch_count==want_batches && m.texture_count==want_textures);
        CHECK(slot->vertex_bytes>=payload && slot->vertex_bytes<=payload+32*want_batches);
        const auto& vdat=runtime_host::last_character_vdat;
        CHECK(vdat.size()==slot->vertex_bytes);
        uint32_t matched=0;
        for(uint32_t i=0;i<m.batch_count && vdat.size()==slot->vertex_bytes;++i) {
            const dsf::SkinBatch& got=m.batches[i];
            CHECK(characterPartVisible(m.materials[got.material].reserved,mask));
            CHECK(got.vertex_offset%16==0 && got.vertex_offset+got.vertex_count*dsf::kSkinnedStride<=vdat.size() &&
                  got.index_offset+got.index_count*2u<=vdat.size());
            for(uint32_t b=0;b<file.batch_count;++b) {
                const dsf::SkinBatch& src=file.batches[b];
                if(!characterPartVisible(file.part(b),mask) || src.vertex_count!=got.vertex_count || src.index_count!=got.index_count ||
                   std::memcmp(src.palette,got.palette,sizeof(src.palette)))continue;
                const uint8_t* fv=file.bytes.data()+file.vdat_offset;
                if(std::memcmp(fv+src.vertex_offset,vdat.data()+got.vertex_offset,src.vertex_count*dsf::kSkinnedStride) ||
                   std::memcmp(fv+src.index_offset,vdat.data()+got.index_offset,src.index_count*2u))continue;
                const dsf::Material& sm=file.materials[src.material];const dsf::Material& gm=m.materials[got.material];
                bool same_textures=sm.reserved==gm.reserved;
                for(int t=0;t<3;++t)same_textures=same_textures && (sm.tex[t]==dsf::kNoTexture?gm.tex[t]==dsf::kNoTexture:
                    gm.tex[t]<m.texture_count && !std::strcmp(file.textures[sm.tex[t]].file,m.textures[gm.tex[t]].file));
                if(same_textures){++matched;break;}
            }
        }
        CHECK(matched==m.batch_count);
    }
    // One equipped a48 shield uploads only its part: its batches' vertices and indices (read again from
    // the file) and its own textures, not the other nine shields'.
    static void uploadOnlyEquippedShieldPart(const char* assets) {
        Session s;PackFile file;
        if(!openShieldPack(s,assets,&file,"uploadOnlyEquippedShieldPart"))return;
        auto& a=s.a();
        // The largest part (the Knight Shield's in the task 11 bundle).
        uint16_t best=0;uint32_t best_bytes=0;
        for(uint32_t b=0;b<file.batch_count;++b) {
            const uint16_t p=file.part(b);if(!p)continue;
            const uint32_t bytes=file.payload((1ull<<(p-1))|kCharacterMaskEnabled);
            if(bytes>best_bytes){best=p;best_bytes=bytes;}
        }
        CHECK(best>0);if(!best){s.r().shutdown();return;}
        const CharacterDisplayMask mask=(1ull<<(best-1))|kCharacterMaskEnabled;
        const int uploads=runtime_host::character_gpu_uploads;
        const PackMeshWant want{kShieldPackGroup,mask};
        syncPlayerWeaponPackGpu(&a,&s.r().renderer,&want,1);
        CHECK(runtime_host::character_gpu_uploads==uploads+1);
        const WeaponPackGpuSlot* slot=gpuSlot(a,kShieldPackGroup);
        checkUploadedParts(slot,file,mask);
        uint32_t all_textures=0;const uint32_t all=file.payload(0,&all_textures);
        CHECK(slot && slot->vertex_bytes<all && all_textures==file.texture_count);
        syncPlayerWeaponPackGpu(&a,&s.r().renderer,&want,1);                       // same parts: no upload
        CHECK(runtime_host::character_gpu_uploads==uploads+1);
        std::printf("PASS uploadOnlyEquippedShieldPart part=%u vertex_bytes=%u of %u textures=%u of %u\n",unsigned(best),
                    slot?slot->vertex_bytes:0u,file.vdat_size,slot && slot->gpu.data?slot->gpu.data->texture_count:0u,file.texture_count);
        s.r().shutdown();
    }
    // Another item of the same pack: the old copy is detached (freed after the next frame boundary) and
    // the new item's part is uploaded; both items at once upload both parts.
    static void itemChangeReuploadsWithinGroup(const char* assets) {
        Session s;PackFile file;
        if(!openShieldPack(s,assets,&file,"itemChangeReuploadsWithinGroup"))return;
        itemChangeSequence(s,file,kShieldPackGroup,"itemChangeReuploadsWithinGroup");
    }
    static void itemChangeSequence(Session& s,const PackFile& file,uint8_t group,const char* name) {
        auto& a=s.a();
        std::vector<uint16_t> parts;
        for(uint32_t b=0;b<file.batch_count;++b){const uint16_t p=file.part(b);if(p && std::find(parts.begin(),parts.end(),p)==parts.end())parts.push_back(p);}
        CHECK(parts.size()>=2);if(parts.size()<2){s.r().shutdown();return;}
        const CharacterDisplayMask first=(1ull<<(parts[0]-1))|kCharacterMaskEnabled,second=(1ull<<(parts[1]-1))|kCharacterMaskEnabled;
        const int uploads=runtime_host::character_gpu_uploads,live=runtime_host::character_gpu_live;
        PackMeshWant want{group,first};
        syncPlayerWeaponPackGpu(&a,&s.r().renderer,&want,1);
        CHECK(runtime_host::character_gpu_uploads==uploads+1 && runtime_host::character_gpu_live==live+1);
        checkUploadedParts(gpuSlot(a,group),file,first);
        want.parts=second;
        syncPlayerWeaponPackGpu(&a,&s.r().renderer,&want,1);
        CHECK(runtime_host::character_gpu_uploads==uploads+2);
        CHECK(a.weapon_pack_gpu_pending==1 && runtime_host::character_gpu_live==live+2);  // old one until beginFrame
        checkUploadedParts(gpuSlot(a,group),file,second);
        releasePlayerWeaponPackGpu(&a,&s.r().renderer,false);
        CHECK(a.weapon_pack_gpu_pending==0 && runtime_host::character_gpu_live==live+1);
        want.parts=first|second;
        syncPlayerWeaponPackGpu(&a,&s.r().renderer,&want,1);
        CHECK(runtime_host::character_gpu_uploads==uploads+3);
        checkUploadedParts(gpuSlot(a,group),file,first|second);
        syncPlayerWeaponPackGpu(&a,&s.r().renderer,nullptr,0);                     // nothing equipped from it
        CHECK(!gpuSlot(a,group) && a.weapon_pack_gpu_pending==2);
        releasePlayerWeaponPackGpu(&a,&s.r().renderer,false);
        CHECK(runtime_host::character_gpu_live==live);
        CHECK(runtime_host::character_vertices_live==0);                          // every vertex block went with its upload
        std::printf("PASS %s group=%u parts=%u,%u uploads=%d\n",name,unsigned(group),unsigned(parts[0]),unsigned(parts[1]),
                    runtime_host::character_gpu_uploads-uploads);
        s.r().shutdown();
    }
    // A pack's VDAT leaves the normal heap when it loads: the core block keeps tables only, and the
    // upload reads the part's vertices from the file (the a20 pack: daggerPackUploadsWithoutVdat).
    static void meshOnlyPackHoldsNoVdatAfterUpload(const char* assets) {
        Session s;PackFile file;uint32_t core_before=0;
        if(!openShieldPack(s,assets,&file,"meshOnlyPackHoldsNoVdatAfterUpload",&core_before))return;
        auto& a=s.a();
        const CharacterData* pack=a.weapon_packs.pack(kShieldPackGroup);CHECK(pack);if(!pack){s.r().shutdown();return;}
        CHECK(pack->batch_count==file.batch_count && !pack->vdat && pack->vdat_size==0);
        const uint32_t a48_core=a.weapon_packs.memory().core_bytes-core_before;
        CHECK(a48_core+file.vdat_size==uint32_t(file.bytes.size()));      // a mesh-only pack: file minus VDAT
        const PackMeshWant want{kShieldPackGroup,(1ull<<(file.part(0)-1))|kCharacterMaskEnabled};
        syncPlayerWeaponPackGpu(&a,&s.r().renderer,&want,1);
        checkUploadedParts(gpuSlot(a,kShieldPackGroup),file,want.parts);
        CHECK(!a.weapon_packs.pack(kShieldPackGroup)->vdat);
        std::printf("PASS meshOnlyPackHoldsNoVdatAfterUpload a48_core=%u file=%zu vdat=%u\n",a48_core,file.bytes.size(),file.vdat_size);
        s.r().shutdown();
    }

    // ---- Task 11a fix 1: the same properties on every bundle (a20 and a synthetic two-part pack) ----
    // The left Dagger (a20, pack bit 0): the pack keeps no VDAT (core block = file minus keys and VDAT),
    // and its GPU copy holds the file's vertices and indices, read straight into the block the upload
    // keeps (no second copy, no normal-heap staging). Unequipped: the block goes with the upload.
    static void daggerPackUploadsWithoutVdat(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        char path[512];std::snprintf(path,sizeof(path),"%s/maps/m10_01_00_00/chars/c0000/wp_a20.dsa",assets);
        PackFile file;CHECK(file.read(path));
        const uint32_t core_before=a.weapon_packs.memory().core_bytes;const int uploads=runtime_host::character_gpu_uploads;
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kDagger),1));
        CHECK(equipLeft(s,kDagger));waitReady(s,20);
        const CharacterData* a20=a.weapon_packs.pack(20);
        CHECK(a20 && a20->batch_count==file.batch_count && !a20->vdat && a20->vdat_size==0);
        const uint32_t a20_core=a.weapon_packs.memory().core_bytes-core_before;
        CHECK(a20_core+file.vdat_size+file.keys_size==uint32_t(file.bytes.size()));
        const WeaponPackGpuSlot* slot=gpuSlot(a,20);
        CHECK(runtime_host::character_gpu_uploads==uploads+1);
        CHECK(slot && slot->parts==(packDisplayMask(20,kBroadsword,kDagger)|leftWeaponPackMask(20,kDagger)));
        if(slot)checkUploadedParts(slot,file,slot->parts);
        CHECK(slot && slot->gpu.vdat && slot->gpu.vdat==runtime_host::last_adopted_vertices);
        CHECK(slot && slot->gpu.data && !slot->gpu.data->vdat);                    // no CPU copy kept
        CHECK(runtime_host::character_vertices_live==1);
        const uint32_t vertex_bytes=slot?slot->vertex_bytes:0;
        CHECK(equipLeft(s,0));for(unsigned i=0;i<3;++i)step(s);
        releasePlayerWeaponPackGpu(&a,&s.r().renderer,false);
        CHECK(!gpuSlot(a,20) && runtime_host::character_vertices_live==0);
        std::printf("PASS daggerPackUploadsWithoutVdat a20_core=%u file=%zu keys=%u vdat=%u vertex_bytes=%u\n",a20_core,
                    file.bytes.size(),file.keys_size,file.vdat_size,vertex_bytes);
        s.r().shutdown();
    }
    // Pack keys take the normal-heap budget (kWeaponPackNormalKeyBytes) first, then linear memory, in load
    // order (right pack at map load, then the left one): every key block is in one of the two, a
    // released pack returns its blocks to their heaps and its normal bytes to the budget, and loading
    // the same pack again places its keys the same way.
    static void packKeysHonourNormalBudget(const char* assets) {
        Session s;open(s,assets,kBroadsword,false);auto& a=s.a();
        const PackKeyBudget& budget=a.weapon_pack_key_budget;
        const uint32_t key_bytes_a23=a.weapon_packs.memory().key_bytes;
        CHECK(budget.limit==kWeaponPackNormalKeyBytes && budget.remaining==budget.limit-budget.normal_bytes);
        CHECK(budget.normal_bytes>0 && budget.normal_bytes<=budget.limit && budget.linear_bytes>0);
        // Each block carries a 16-byte prefix: the budget counts blocks, the residency their key bytes.
        CHECK(budget.normal_bytes+budget.linear_bytes>key_bytes_a23);
        const size_t a23_normal=budget.normal_bytes,a23_linear=budget.linear_bytes;
        CHECK(s.persistent.progression.add(inventoryKey(ItemKind::Weapon,kDagger),1));
        CHECK(equipLeft(s,kDagger));waitReady(s,20);
        const size_t a20_normal=budget.normal_bytes-a23_normal,a20_linear=budget.linear_bytes-a23_linear;
        CHECK(budget.normal_bytes<=budget.limit && a20_linear>0);
        CHECK(a20_normal+a20_linear>a.weapon_packs.memory().key_bytes-key_bytes_a23);
        CHECK(equipLeft(s,0));for(unsigned i=0;i<3;++i)step(s);
        CHECK(!a.weapon_packs.loaded(20));
        CHECK(budget.normal_bytes==a23_normal && budget.linear_bytes==a23_linear);   // a20's blocks went back
        CHECK(equipLeft(s,kDagger));waitReady(s,20);
        CHECK(budget.normal_bytes-a23_normal==a20_normal && budget.linear_bytes-a23_linear==a20_linear);  // same placement
        std::printf("PASS packKeysHonourNormalBudget limit=%zu a23_normal=%zu a23_linear=%zu a20_normal=%zu a20_linear=%zu\n",
                    budget.limit,a23_normal,a23_linear,a20_normal,a20_linear);
        s.r().shutdown();
        CHECK(budget.normal_bytes==0 && budget.linear_bytes==0 && budget.remaining==budget.limit);
    }
    // A mesh-only pack with two parts made from wp_a20's mesh (material 0 = part bit 0 on batch 0, a
    // copy of it = part bit 1 on batch 1), in the layout of the converter's mesh-only packs (wp_a48):
    // INFO BONE TEXT MATL SBAT VDAT, then empty ANIM KEYS EVNT INST. vdat_xor != 0 changes the vertex
    // bytes (a re-converted file: new meta_crc32).
    static constexpr uint8_t kSyntheticGroup=47;
    static std::vector<uint8_t> twoPartPack(const PackFile& src,uint8_t vdat_xor) {
        dsf::FileHeader h;std::memcpy(&h,src.bytes.data(),sizeof(h));
        auto payload=[&](uint32_t type,uint32_t* count) {
            for(uint32_t i=0;i<h.section_count;++i) {
                dsf::SectionEntry e;std::memcpy(&e,src.bytes.data()+h.section_table_offset+i*sizeof(e),sizeof(e));
                if(e.type==type){*count=e.count;return std::vector<uint8_t>(src.bytes.begin()+e.offset,src.bytes.begin()+e.offset+e.size);}
            }
            *count=0;return std::vector<uint8_t>();
        };
        const uint32_t types[10]={dsf::kSecCharInfo,dsf::kSecCharBones,dsf::kSecCharTextures,dsf::kSecCharMaterials,dsf::kSecCharBatches,
                                  dsf::kSecCharVertexData,dsf::kSecCharAnims,dsf::kSecCharKeys,dsf::kSecCharEvents,dsf::kSecCharInstances};
        std::vector<uint8_t> sections[10];uint32_t counts[10]={};
        for(int i=0;i<6;++i)sections[i]=payload(types[i],&counts[i]);
        dsf::Material m[2];std::memcpy(&m[0],sections[3].data(),sizeof(dsf::Material));m[1]=m[0];m[0].reserved=1;m[1].reserved=2;
        sections[3].assign(reinterpret_cast<uint8_t*>(m),reinterpret_cast<uint8_t*>(m)+sizeof(m));counts[3]=2;
        // One batch per part, whatever the converter made of the source weapon (a lighter model may have a single batch).
        CHECK(counts[4]>=1);
        if(counts[4]>=1) {
            dsf::SkinBatch b[2];std::memcpy(&b[0],sections[4].data(),sizeof(b[0]));
            std::memcpy(&b[1],sections[4].data()+(counts[4]>1?sizeof(b[0]):0),sizeof(b[1]));
            b[0].material=0;b[1].material=1;
            sections[4].assign(reinterpret_cast<uint8_t*>(b),reinterpret_cast<uint8_t*>(b)+sizeof(b));counts[4]=2;
        }
        for(uint8_t& v:sections[5])v^=vdat_xor;
        std::vector<uint8_t> out(sizeof(h)+10*sizeof(dsf::SectionEntry));
        for(int i=0;i<10;++i) {
            const dsf::SectionEntry e{types[i],uint32_t(i<6?out.size():0),uint32_t(sections[i].size()),counts[i]};
            std::memcpy(out.data()+sizeof(h)+i*sizeof(e),&e,sizeof(e));
            out.insert(out.end(),sections[i].begin(),sections[i].end());
        }
        for(int i=6;i<10;++i){dsf::SectionEntry e{types[i],uint32_t(out.size()),0,0};std::memcpy(out.data()+sizeof(h)+i*sizeof(e),&e,sizeof(e));}
        h.section_count=10;h.file_size=h.meta_end=uint32_t(out.size());
        h.meta_crc32=ds::crc32(out.data()+sizeof(h),out.size()-sizeof(h),0);
        h.version&=~dsf::kCharCompactKeys;   // no clips, so no clip channels either
        std::memcpy(out.data(),&h,sizeof(h));
        return out;
    }
    static bool writeFile(const std::string& path,const std::vector<uint8_t>& bytes) {
        std::remove(path.c_str());   // the copy holds symlinks: never write through one into the bundle
        FILE* f=std::fopen(path.c_str(),"wb");if(!f)return false;
        const bool ok=std::fwrite(bytes.data(),1,bytes.size(),f)==bytes.size();
        return std::fclose(f)==0 && ok;
    }
    // A copy of the bundle made of symlinks, with the synthetic pack as wp_a47.dsa in chars/c0000.
    struct SyntheticBundle {
        std::filesystem::path root;std::string c0000;PackFile a20;std::vector<uint8_t> pack;
        bool make(const char* assets) {
            namespace fs=std::filesystem;
            char path[512];std::snprintf(path,sizeof(path),"%s/maps/m10_01_00_00/chars/c0000/wp_a20.dsa",assets);
            if(!a20.read(path))return false;
            char tmpl[]="/tmp/wpr-synthetic-XXXXXX";if(!mkdtemp(tmpl))return false;
            root=tmpl;fs::path src=fs::absolute(assets),dst=root;std::error_code ec;
            for(const char* part:{"maps","m10_01_00_00","chars","c0000",""}) {
                for(const auto& e:fs::directory_iterator(src,ec))
                    if(e.path().filename()!=part)fs::create_symlink(e.path(),dst/e.path().filename(),ec);
                if(ec || !*part)break;
                src/=part;dst/=part;fs::create_directory(dst,ec);
            }
            c0000=(root/"maps/m10_01_00_00/chars/c0000").string();pack=twoPartPack(a20,0);
            return !ec && writeFile(c0000+"/wp_a47.dsa",pack);
        }
        ~SyntheticBundle(){std::error_code ec;if(!root.empty())std::filesystem::remove_all(root,ec);}
    };
    static bool openSynthetic(Session& s,SyntheticBundle& b,const char* assets,PackFile* file) {
        CHECK(b.make(assets));if(b.c0000.empty())return false;
        CHECK(file->read((b.c0000+"/wp_a47.dsa").c_str()));
        open(s,b.root.c_str(),kBroadsword,false);auto& a=s.a();
        a.weapon_packs.pin(kSyntheticGroup);
        for(unsigned i=0;i<600 && !a.weapon_packs.ready(kSyntheticGroup);++i)step(s);
        CHECK(a.weapon_packs.ready(kSyntheticGroup));
        const CharacterData* pack=a.weapon_packs.pack(kSyntheticGroup);
        CHECK(pack && pack->batch_count==2 && pack->material_count==2 && !pack->vdat);
        return pack!=nullptr;
    }
    // itemChangeReuploadsWithinGroup on every bundle: two parts of one pack, one after the other and both.
    static void syntheticPackItemChangeReuploads(const char* assets) {
        Session s;SyntheticBundle b;PackFile file;
        if(!openSynthetic(s,b,assets,&file)){s.runtime.reset();return;}
        itemChangeSequence(s,file,kSyntheticGroup,"syntheticPackItemChangeReuploads");
    }
    // The pack file changed on SD after the pack loaded (another conversion: new meta_crc32): its
    // vertices are not used. The upload fails once (logged, no retry for these parts), nothing leaks,
    // and the pack stays ready, so the weapon keeps its moveset and blade.
    static void changedPackFileFailsUpload(const char* assets) {
        Session s;SyntheticBundle b;PackFile file;
        if(!openSynthetic(s,b,assets,&file)){s.runtime.reset();return;}
        auto& a=s.a();
        CHECK(writeFile(b.c0000+"/wp_a47.dsa",twoPartPack(b.a20,0x5A)));
        const int uploads=runtime_host::character_gpu_uploads,live=runtime_host::character_gpu_live;
        const PackMeshWant want{kSyntheticGroup,1ull|kCharacterMaskEnabled};
        syncPlayerWeaponPackGpu(&a,&s.r().renderer,&want,1);
        const WeaponPackGpuSlot* slot=gpuSlot(a,kSyntheticGroup);
        CHECK(slot && !slot->gpu.data && slot->vertex_bytes==0);
        CHECK(runtime_host::character_gpu_uploads==uploads && runtime_host::character_gpu_live==live);
        CHECK(runtime_host::character_vertices_live==0);
        syncPlayerWeaponPackGpu(&a,&s.r().renderer,&want,1);                       // not retried for these parts
        CHECK(runtime_host::character_gpu_uploads==uploads && gpuSlot(a,kSyntheticGroup)==slot);
        CHECK(a.weapon_packs.ready(kSyntheticGroup) && a.weapon_packs.pack(kSyntheticGroup));
        // The original file back: another part uploads again.
        CHECK(writeFile(b.c0000+"/wp_a47.dsa",b.pack));
        const PackMeshWant other{kSyntheticGroup,2ull|kCharacterMaskEnabled};
        syncPlayerWeaponPackGpu(&a,&s.r().renderer,&other,1);
        CHECK(runtime_host::character_gpu_uploads==uploads+1);
        checkUploadedParts(gpuSlot(a,kSyntheticGroup),file,other.parts);
        releasePlayerWeaponPackGpu(&a,&s.r().renderer,true);
        CHECK(runtime_host::character_vertices_live==0);
        std::printf("PASS changedPackFileFailsUpload\n");
        s.r().shutdown();
    }

    // ---- Task 11a: differential trace (ruling 3) ----
    // Per 30 FPS frame of a Broadsword R1 and of a left Dagger attack: the player's skin matrices, the
    // blade capsule of the attack, the TAE events active at the player's clip time, the attack record
    // and the root-motion-driven position, as CRC-32s. Built unchanged against the base 4047497 and
    // this tree; the two outputs must be identical (diff of the TRACE lines).
    static uint32_t hashBytes(const void* p,size_t n,uint32_t crc){return ds::crc32(p,n,crc);}
    static void traceFrame(Session& s,const char* name,unsigned frame) {
        auto& a=s.a();const CharacterData& c=playerView(&a);
        uint32_t pose=0,blade=0,events=0,attack=0;
        if(a.player_skin)pose=hashBytes(a.player_skin,sizeof(Mat34)*c.bone_count,0);
        const int clip=a.player_anim;
        const unsigned long clip_id=clip>=0 && uint32_t(clip)<c.anim_count?(unsigned long)c.anims[clip].id:0ul;
        if(clip>=0 && uint32_t(clip)<c.anim_count) {
            const dsf::TaeEvent* active[32];
            const uint32_t n=activeEvents(c,clip,a.player_time,active,32);
            for(uint32_t i=0;i<n;++i)events=hashBytes(active[i],sizeof(dsf::TaeEvent),events);
            events=hashBytes(&n,sizeof(n),events);
        }
        if(a.attack.blade>=0 && uint32_t(a.attack.blade)<c.hit_volume_count && a.player_skin) {
            const auto& v=c.hit_volumes[a.attack.blade];
            const Mat34& m=(a.attack.left_hand && a.player_left_skin)?a.player_left_skin[v.bone]:a.player_skin[v.bone];
            float pts[6];
            for(int k=0;k<3;++k){pts[k]=m.m[k][0]*v.a[0]+m.m[k][1]*v.a[1]+m.m[k][2]*v.a[2]+m.m[k][3];
                                 pts[3+k]=m.m[k][0]*v.b[0]+m.m[k][1]*v.b[1]+m.m[k][2]*v.b[2]+m.m[k][3];}
            blade=hashBytes(pts,sizeof(pts),hashBytes(&v,sizeof(v),0));
        }
        const float att[4]={a.attack.window0,a.attack.window1,a.attack.damage,a.attack.source_physical};
        attack=hashBytes(att,sizeof(att),hashBytes(&a.attack.clip,sizeof(a.attack.clip),0));
        const int swing=a.attack.swing>=0 && a.combat.swingActive(a.attack.swing);attack=hashBytes(&swing,sizeof(swing),attack);
        const Vec3 p=s.r().player.position();const float place[4]={p.x,p.y,p.z,s.r().player.yaw()};
        std::printf("TRACE %s frame=%u state=%d action=%lu anim=%lu time=%.6f pose=%08x blade=%08x events=%08x attack=%08x place=%08x\n",
                    name,frame,int(s.r().player.state()),(unsigned long)s.r().player.actionClipId(),clip_id,a.player_time,
                    unsigned(pose),unsigned(blade),unsigned(events),unsigned(attack),unsigned(hashBytes(place,sizeof(place),0)));
    }
    static void viewDifferentialTrace(const char* assets) {
        {
            Session s;open(s,assets,kBroadsword,false);settle(s);
            step(s,KEY_R,KEY_R);traceFrame(s,"broadsword-r1",0);
            step(s,0,0,KEY_R);traceFrame(s,"broadsword-r1",1);
            for(unsigned f=2;f<60;++f){step(s);traceFrame(s,"broadsword-r1",f);}
            CHECK(s.a().attack.clip==233000);
            s.r().shutdown();
        }
        {
            Session s;open(s,assets,kBroadsword,false,kDagger);auto& a=s.a();
            waitReady(s,20);CHECK(a.weapon_packs.ready(20));settle(s);
            step(s,KEY_L,KEY_L);traceFrame(s,"dagger-left",0);
            step(s,0,0,KEY_L);traceFrame(s,"dagger-left",1);
            for(unsigned f=2;f<60;++f){step(s);traceFrame(s,"dagger-left",f);}
            CHECK(a.attack.left_hand && a.attack.clip==205000);
            s.r().shutdown();
        }
        std::printf("PASS viewDifferentialTrace\n");
    }
};
}
int main(int argc,char** argv){
    if(argc!=2 && argc!=3){std::fprintf(stderr,"usage: %s <bundle root with slim c0000 and weapon packs> [case name filter]\n",argv[0]);return 2;}
    setvbuf(stdout,nullptr,_IOLBF,0);
    using H=ds::runtime::RuntimeInputHarness;
    // An optional filter runs only the cases whose name contains it.
    const char* only=argc==3?argv[2]:nullptr;
#define RUN(name,...) do{if(!only || std::strstr(#name,only))H::name(__VA_ARGS__);}while(0)
    RUN(savedClassWeaponReadyOnFirstFrame,argv[1]);
    RUN(broadswordAttackUnchanged,argv[1]);
    RUN(multiHitSwingAppliesEachHitOnce,argv[1]);
    RUN(singleHitPathUnchanged,argv[1]);
    RUN(attackRefusedWhilePackLoading,argv[1]);
    RUN(solaireKeysSurviveSwordUnequip,argv[1]);
    RUN(solairePinReleasedOnGpuFailure,argv[1]);
    RUN(packWeaponPresentNeedsHitvInView);
    RUN(equipDaggerThroughChangePlayerEquipment,argv[1]);
    RUN(bakedWeaponOfPackGroupUploadsNoMesh,argv[1]);
    RUN(packRefusalReasonsShowWeaponNotReady);
    RUN(outOfMemoryPackRetriedAndShown,argv[1]);
    RUN(loadingThenOutOfMemoryPostsBoth,argv[1]);
    RUN(outOfMemoryPackClaimsBurgBudget,argv[1]);
    RUN(leftDaggerAttacks,argv[1]);
    RUN(leftShieldStillGuards,argv[1]);
    RUN(twoHandIgnoresLeftAttack,argv[1]);
    RUN(twoHandGuardFollowsTheWeapon,argv[1]);
    RUN(leftCatalystNeverGuards,argv[1]);
    RUN(crossbowFiresBehindShield,argv[1]);
    RUN(stanceReachesTheScreen,argv[1]);
    RUN(clawsStayInOneHand,argv[1]);
    RUN(fallingAttackKeepsItsLine,argv[1]);
    RUN(arrowsChangeWhileAiming,argv[1]);
    RUN(whipModelRetriedAndShown,argv[1]);
    RUN(leftParryWithBanditsKnife,argv[1]);
    RUN(leftWeaponPackWantedAsLeftGroup,argv[1]);
    RUN(leftParryWithLThenY,argv[1]);
    RUN(leftAttackAfterChordWindow,argv[1]);
    RUN(leftShieldGuardImmediate,argv[1]);
    RUN(specialPackAndGreatshield,argv[1]);
    RUN(savedLeftWeaponReadyOnFirstFrame,argv[1]);
    RUN(swapToOtherClassRequestsPack,argv[1]);
    RUN(rapidDoubleSwapEndsOnOriginalClass,argv[1]);
    RUN(leftChordResetWhilePaused,argv[1]);
    RUN(handSwapResetsLeftChord,argv[1]);
    RUN(uploadOnlyEquippedShieldPart,argv[1]);
    RUN(itemChangeReuploadsWithinGroup,argv[1]);
    RUN(meshOnlyPackHoldsNoVdatAfterUpload,argv[1]);
    RUN(daggerPackUploadsWithoutVdat,argv[1]);
    RUN(packKeysHonourNormalBudget,argv[1]);
    RUN(syntheticPackItemChangeReuploads,argv[1]);
    RUN(changedPackFileFailsUpload,argv[1]);
    RUN(viewDifferentialTrace,argv[1]);
#undef RUN
    if(ds::runtime::skipped)
        std::printf("weapon pack runtime: %d checks, %d failed, %d skipped (no wp_a48.dsa; not a pass)\n",ds::runtime::checks,
                    ds::runtime::failures,ds::runtime::skipped);
    else std::printf("weapon pack runtime: %d checks, %d failed, 0 skipped\n",ds::runtime::checks,ds::runtime::failures);
    // A case asked for by name that could not run is not a pass.
    return ds::runtime::failures || (only && ds::runtime::skipped)?1:0;
}
