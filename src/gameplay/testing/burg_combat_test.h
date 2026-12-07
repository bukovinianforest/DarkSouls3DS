#pragma once
#include "burg_input_test.h"
#include "gameplay/progression/burg_encounter_tables.h"
#include "gameplay/progression/burg_encounters.h"
#include "gameplay/progression/optional_encounter_tables.h"
#include "gameplay/progression/asylum_source_tables.h"
namespace ds::gameplay {
// Isolated acceptance inputs only. Reads runtime observations; never mutates
// combat, positions, progression, inventory, checkpoint or recovery state.
class BurgCombatTest {
public:
    static bool optionalFixtureSaves(unsigned mode,const char* assets,const char* saves) {
        return ((mode>=15 && mode<=18) || (mode>=27 && mode<=32) || mode==34 || mode==35) && BurgInputTest::isolated(assets,saves);
    }
    struct Enemy {
        uint32_t key=0; Vec3 feet{}; float hp=0; bool alive=false,attacking=false;
        // Read-only animation observations for ordinary dodge/recovery inputs.
        float attack_time=0,first_window=-1,last_window=-1;
    };
    struct View {
        Vec3 feet{},recovery{};uint32_t map=0,souls=0,recovery_souls=0,recovery_map=0,checkpoint=0;
        float hp=0,max_hp=0,stamina=0;bool alive=false,locked=false,menu=false,grounded=false,treasure=false;
        bool treasure70=false;uint32_t treasure70_count=0;
        bool blue_ring=false,oscar_defeated=false;uint32_t crest_count=0;
        bool burg_bonfire=false,black_defeated=false;
        uint32_t loot_count=0;Vec3 loot{};
        uint32_t bonfire_hint=0;
        float firebomb_age=-1;
        uint32_t estus_count=0;
        Enemy enemies[12]{};unsigned count=0;
    };
    struct Input { Vec3 direction{};bool attack=false,heavy=false,guard=false,roll=false,lock=false,a=false,b=false,exit=false,item=false,run=false; };
    enum class Phase { Settle,Observe,Guard,Fight,Walk,AwaitDeath,Recover,Done,Failed };
    Input tick(float dt,const View& v,unsigned mode) {
        Input o;if(!std::isfinite(dt)||dt<=0)return o;
        observed_mode_=mode;time_+=dt;phase_time_+=dt;tap_-=dt;
        if(time_>420){enter(Phase::Failed);o.exit=true;return o;}
        if(!started_){started_=true;if(mode==36 || mode==38)route_=0;initial_souls_=v.souls;initial_hp_=v.hp;initial_feet_=v.feet;}
        // Lifecycle acceptance starts from a completed Asylum INITIAL save.
        // Existing crow events own both map changes. Do not emit any input or
        // mutate state while the departure is still pending.
        if(mode==19 && v.map==1801) {
            if(!v.alive || time_>15){enter(Phase::Failed);o.exit=true;}
            return o;
        }
        if(mode>=27 && mode<=32) {
            if(v.map!=1801){enter(Phase::Failed);o.exit=true;return o;}
            if(mode==30) {
                if(!v.alive){oscar_player_died_=true;enterIf(Phase::AwaitDeath);return o;}
                if(oscar_player_died_){enterIf(Phase::Done);if(phase_time_>4)o.exit=true;return o;}
                if(time_>115){enter(Phase::Failed);o.exit=true;}
                return o;
            }
            if(!v.alive){enter(Phase::Failed);o.exit=true;return o;}
            if(time_<2)return o;
            const Enemy* oscar=nullptr;
            for(unsigned i=0;i<v.count;++i)if(v.enemies[i].key==6024)oscar=&v.enemies[i];
            if(mode==32) {if(time_>8)o.exit=true;return o;}
            if(v.oscar_defeated) {
                if(v.crest_count) {enterIf(Phase::Done);if(phase_time_>5)o.exit=true;return o;}
                enterIf(Phase::Recover);
                if(oscar && length(oscar->feet-v.feet)>1.0f)walk(v.feet,oscar->feet,o,.3f);
                else if(tap_<=0){o.a=true;tap_=.8f;}
                return o;
            }
            if(!oscar || !oscar->alive){enter(Phase::Failed);o.exit=true;return o;}
            if(!v.locked && tap_<=0){o.lock=true;tap_=.6f;}
            const float distance=length(oscar->feet-v.feet);
            if(mode==27) {enterIf(Phase::Observe);if(time_>28)o.exit=true;return o;}
            if(mode==29) {
                enterIf(Phase::Guard);o.guard=true;
                if(time_>14 && !firebomb_rolled_ && v.stamina>30) {o.guard=false;o.roll=true;firebomb_rolled_=true;}
                if(time_>25)o.exit=true;return o;
            }
            enterIf(mode==28 && oscar_reposition_time_>0 ? Phase::Walk : Phase::Fight);
            if(mode==31 && time_>150){o.exit=true;return o;}
            if(!oscar->attacking || oscar->attack_time<oscar_previous_time_)oscar_rolled_=false;
            oscar_previous_time_=oscar->attack_time;
            const bool recovery=oscar->attacking && oscar->last_window>=0 && oscar->attack_time>oscar->last_window+.08f;
            const bool danger=oscar->attacking && !recovery && distance<2.8f;
            if(danger && !oscar_rolled_ && oscar->first_window>=0 &&
               oscar->attack_time>=oscar->first_window-.20f && v.stamina>=30) {
                o.roll=true;oscar_rolled_=true;
                Vec3 side=v.feet-oscar->feet;side.y=0;
                if(length(side)>.001f)o.direction=Vec3(-side.z,0,side.x)*(1.f/length(side));
                return o;
            }
            // Holding guard throughout every recovery starves the player's
            // regen and is not a useful long-combat acceptance driver.
            o.guard=danger && v.stamina>50 && !oscar_rolled_;
            if(v.stamina<40)resting_=true;if(v.stamina>=75)resting_=false;
            const bool healing=v.hp<v.max_hp*.6f && v.estus_count;
            if((healing || resting_) && distance<3.5f) {
                walk(oscar->feet,v.feet,o,.7f);return o;
            }
            if(healing && !danger && tap_<=0) {o.item=true;o.guard=false;tap_=4;return o;}
            if(mode==31)return o;
            if(mode==28) {
                // A physical run reached the room's rubble, then kept walking
                // towards Oscar from the same blocked position for 160s. Use
                // ordinary movement back towards this run's initial supported
                // position. Collision and the controller still decide movement.
                if(oscar_approaching_) {
                    if(length(v.feet-oscar_progress_anchor_)>.25f) {
                        oscar_progress_anchor_=v.feet;oscar_blocked_time_=0;
                    } else oscar_blocked_time_+=dt;
                } else {oscar_progress_anchor_=v.feet;oscar_blocked_time_=0;}
                oscar_approaching_=false;
                if(oscar_blocked_time_>2) {oscar_reposition_time_=4;oscar_blocked_time_=0;}
                if(oscar_reposition_time_>0) {
                    oscar_reposition_time_-=dt;enterIf(Phase::Walk);
                    if(walk(v.feet,initial_feet_,o,.3f))oscar_reposition_time_=0;
                    return o;
                }
            }
            if(!resting_ && distance>1.3f)walk(v.feet,oscar->feet,o,.35f);
            if(mode==28)oscar_approaching_=length(o.direction)>.1f;
            if(!resting_ && (!oscar->attacking || recovery) && distance<2.0f && tap_<=0) {o.attack=true;tap_=.6f;}
            if(time_>310)o.exit=true;return o;
        }
        if(mode==36) {
            if(!v.alive || v.map!=1001){enterIf(Phase::Failed);o.exit=true;return o;}
            if(time_<2)return o;
            if(route_<6) {
                enterIf(Phase::Walk);
                if(walk(v.feet,kDropApproach[route_],o,.16f)) {
                    if(!v.grounded || std::fabs(v.feet.y-kDropApproach[route_].y)>.75f){enterIf(Phase::Failed);o.exit=true;return o;}
                    ++route_;
                }
            } else if(route_==6) {
                if(!route_drop_started_) {route_drop_started_=true;route_drop_direction_=normalize(Vec3(-4.35f-v.feet.x,0,91.98f-v.feet.z));}
                o.run=true;o.direction=route_drop_direction_;route_drop_airborne_|=!v.grounded;
                if(v.feet.y< -18){enterIf(Phase::Failed);o.exit=true;return o;}
                if(route_drop_airborne_ && v.grounded && v.feet.y< -15) {++route_;o.run=false;o.direction={};}
            } else if(route_==7) {
                if(walk(v.feet,Vec3(5.7f,-15.725496f,99.5f),o,.25f) && v.grounded && std::fabs(v.feet.y+15.725496f)<.6f) {
                    ++route_;enterIf(Phase::Done);
                }
            } else {
                enterIf(Phase::Done);o.guard=true;
                if(phase_time_>5 && phase_time_<10)walk(v.feet,Vec3(-1.5f,-16.39f,93.9f),o,.25f);
                if(phase_time_>12)o.exit=true;
            }
            return o;
        }
        if(mode==38) {
            if(!v.alive || v.map!=1001){enterIf(Phase::Failed);o.exit=true;return o;}
            if(time_<2)return o;
            const unsigned count=13;
            if(route_<count) {
                enterIf(Phase::Walk);if(walk(v.feet,kAlleyRoute[route_],o,.22f))++route_;
            } else if(route_==count) {
                enterIf(Phase::Observe);if(phase_time_>7)++route_;
            } else if(route_<count*2) {
                enterIf(Phase::Walk);const unsigned i=count*2-route_-1;
                if(walk(v.feet,kAlleyRoute[i],o,.22f))++route_;
            } else if(!v.menu && phase_!=Phase::Done && !walk(v.feet,BurgInputTest::kRoute[18],o,.24f))return o;
            else if(v.menu){enterIf(Phase::Done);if(phase_time_>3 && tap_<=0){o.b=true;tap_=1;}}
            else if(phase_==Phase::Done){if(phase_time_>6)o.exit=true;}
            else if(tap_<=0){o.a=true;tap_=2;}
            if(v.hp<v.max_hp*.6f && v.estus_count && tap_<=0){o.item=true;tap_=5;}
            return o;
        }
        if(mode==37) {
            if(!v.alive || v.map!=1001){enterIf(Phase::Failed);o.exit=true;return o;}
            if(time_<2)return o;
            if(!v.menu && phase_!=Phase::Done && !walk(v.feet,BurgInputTest::kRoute[18],o,.24f))return o;
            if(v.menu){enterIf(Phase::Done);if(phase_time_>3 && tap_<=0){o.b=true;tap_=1;}}
            else if(phase_==Phase::Done){if(phase_time_>6)o.exit=true;}
            else if(tap_<=0){o.a=true;tap_=2;}
            return o;
        }
        // Reload an actual Oscar victory save, walk to the source bonfire and
        // rest using A/B. This driver only observes progression and emits HID.
        if(mode==39) {
            if(!v.alive || v.map!=1801 || !v.oscar_defeated || v.crest_count!=1 || time_>40 ||
               !std::isfinite(v.feet.x) || !std::isfinite(v.feet.y) || !std::isfinite(v.feet.z)) {
                enterIf(Phase::Failed);o.exit=true;return o;
            }
            for(unsigned i=0;i<v.count;++i)if(v.enemies[i].key==6024 && v.enemies[i].alive) {
                enterIf(Phase::Failed);o.exit=true;return o;
            }
            if(time_<2)return o;
            const auto& bonfire=asylum_source::kBonfires[0];
            if(!v.menu && phase_!=Phase::Done) {
                if(!v.grounded || std::fabs(v.feet.y-bonfire.y)>.75f) {
                    enterIf(Phase::Failed);o.exit=true;return o;
                }
                // The bonfire's solid base blocks walking to its exact centre.
                // Observe the existing source interaction, then press ordinary A.
                if(v.bonfire_hint!=bonfire.object) {
                    walk(v.feet,Vec3(bonfire.x,bonfire.y,bonfire.z),o,.24f);return o;
                }
            }
            if(v.menu && v.checkpoint==bonfire.spawn_point) {
                enterIf(Phase::Done);if(phase_time_>3 && tap_<=0){o.b=true;tap_=1;}
            } else if(phase_==Phase::Done) {if(phase_time_>6)o.exit=true;}
            else if(tap_<=0){o.a=true;tap_=2;}
            return o;
        }
        if(mode==9 || mode==19)return returnFromFirelink(v);
        if(mode==10)return treasure70(v);
        if(mode==11)return treasureRoundTrip(dt,v);
        if(mode==17) {
            if(!v.alive || v.map!=1001){enter(Phase::Failed);o.exit=true;return o;}
            if(time_<2)return o;
            const auto& t=optional_encounter::kTreasures[0];const Vec3 point(t.x,t.y,t.z);
            if(v.blue_ring && ring_taps_>=3){enterIf(Phase::Done);if(phase_time_>2)o.exit=true;return o;}
            if(length(point-v.feet)<1.2f){if(tap_<=0){o.a=true;tap_=.6f;++ring_taps_;}}
            else walk(v.feet,point,o);
            return o;
        }
        if(mode==12 || mode==13) {
            if(!v.alive || v.map!=1001){enter(Phase::Failed);o.exit=true;return o;}
            if(time_>12){enter(Phase::Done);o.exit=true;return o;}
            if(!v.locked && tap_<=0){o.lock=true;tap_=1;}
            if(mode==12)o.guard=time_>.2f;
            else if(!firebomb_rolled_ && v.firebomb_age>=.16f) {
                o.roll=true;firebomb_rolled_=true;
                if(v.count){const auto d=v.enemies[0].feet-v.feet;o.direction=normalize(Vec3(d.z,0,-d.x));}
            }
            return o;
        }
        if(v.map==1002 && mode==8 && v.recovery_souls && v.recovery_map==1001 && v.alive) {
            if(phase_!=Phase::Done)enter(Phase::Done);
            if(phase_time_>6)o.exit=true;
            return o;
        }
        if(v.map!=1001){enter(Phase::Failed);o.exit=true;return o;}
        if(mode==6) {
            if(!v.alive){enter(Phase::Failed);o.exit=true;return o;}
            if(!v.treasure) {
                if(time_<2)return o;
                enterIf(Phase::Walk);
                // Existing walk-only NavQuery corner around collision part 47, triangle 53649.
                // Direct beelining into the wall is not a traversal test.
                if(!treasure_corner_) {
                    if(walk(v.feet,{-44.119995f,-21.844254f,36.126282f},o))treasure_corner_=true;
                    return o;
                }
                const auto& source=burg_encounter::kTreasures[0];const Vec3 point(source.x,source.y,source.z);
                if(length(point-v.feet)<1.45f){if(tap_<=0){o.a=true;tap_=.6f;}}
                else walk(v.feet,point,o);
                return o;
            }
            BurgInputTest::View route;route.feet=v.feet;route.alive=v.alive;route.grounded=v.grounded;
            route.map=v.map;route.checkpoint=v.checkpoint;route.menu=v.menu;
            const auto input=treasure_route_.tick(dt,route,1);
            o.direction=input.direction;o.a=input.a;o.b=input.b;o.exit=input.exit;
            if(treasure_route_.phase()==BurgInputTest::Phase::Done)enterIf(Phase::Done);
            return o;
        }
        if(mode==7||mode==8) {
            if(!v.alive){enterIf(Phase::AwaitDeath);return o;}
            if(v.recovery_souls && v.recovery_map==1001) {
                enterIf(Phase::Recover);
                if(mode==8){o.exit=true;return o;} // a live Burg reset is an invalid cross-map result
                // Follow the same stair corners on the return. The NPC faces
                // west, so waiting above it on the east side never tests death.
                if(recovery_waypoint_<kDeathRouteCount) {
                    if(walk(v.feet,kDeathRoute[recovery_waypoint_],o))++recovery_waypoint_;
                } else if(walk(v.feet,v.recovery,o) || length(v.feet-v.recovery)<1.25f) {
                    o.direction={};if(tap_<=0){o.a=true;tap_=.6f;}
                }
                return o;
            }
            if(phase_==Phase::Recover && !v.recovery_souls && v.souls>=initial_souls_)enter(Phase::Done);
            if(phase_==Phase::Done){if(phase_time_>5)o.exit=true;return o;}
            if(time_<2)return o;
            if(phase_!=Phase::AwaitDeath)enterIf(Phase::Walk);
            if(mode==7 && death_waypoint_<kDeathRouteCount) {
                if(walk(v.feet,kDeathRoute[death_waypoint_],o))++death_waypoint_;
            } else if(mode==8 && route_<13) {
                if(walk(v.feet,BurgInputTest::kRoute[route_],o))++route_;
            } else {
                const Vec3 stand(-17,-13.36f,64);
                if(!walk(v.feet,stand,o))return o;
                enterIf(Phase::AwaitDeath);
            }
            return o;
        }
        const Enemy* target=nullptr;
        unsigned alive=0;float nearest=1e9f;
        for(unsigned i=0;i<v.count;++i)if(v.enemies[i].alive) {
            if((mode==15 || mode==16 || mode==18 || mode==35) && v.enemies[i].key!=optional_encounter::kBlackKnight)continue;
            // The controlled player fights the existing street group. All nine
            // world actors/AI remain active; distant actors are not route goals.
            const auto* source=burg_encounter::byKey(v.enemies[i].key);
            if((mode==5 || mode==14) && (!source || !burgNpcSelected(*source,3,2)))continue;
            ++alive;const float distance=length(v.enemies[i].feet-v.feet);
            if(distance<nearest){nearest=distance;target=&v.enemies[i];}
        }
        if(mode==14 && (rest_after_fight_ || (!alive && v.souls>initial_souls_))) {
            rest_after_fight_=true;
            if(!v.alive){enter(Phase::Failed);o.exit=true;return o;}
            // Use the selected Estus through ordinary D-pad Down, then verify
            // an actual refill from below the unkindled Burg capacity (5).
            if(!estus_prepared_) {
                if(v.estus_count<=4)estus_prepared_=true;
                else if(tap_<=0){o.item=true;tap_=6;}
                return o;
            }
            if(rest_waypoint_<19) {
                enterIf(Phase::Walk);
                if(walk(v.feet,BurgInputTest::kRoute[rest_waypoint_],o,.24f))++rest_waypoint_;
            } else if(v.burg_bonfire && alive==3) {
                enterIf(Phase::Done);
                if(v.menu && phase_time_>3 && tap_<=0){o.b=true;tap_=1;}
                if(!v.menu && phase_time_>8)o.exit=true;
            } else if(tap_<=0){o.a=true;tap_=1;}
            return o;
        }
        if(mode==35) {
            if(!v.alive){enterIf(Phase::Failed);o.exit=true;return o;}
            if(!target) {
                if(!v.black_defeated){enterIf(Phase::Failed);o.exit=true;return o;}
                if(v.loot_count) {
                    enterIf(Phase::Recover);
                    if(length(v.loot-v.feet)<1.2f){if(tap_<=0){o.a=true;tap_=.8f;}}
                    else walk(v.feet,v.loot,o,.5f);
                } else {enterIf(Phase::Done);if(phase_time_>8)o.exit=true;}
                return o;
            }
            if(time_<2){o.guard=true;return o;}
            if(std::fabs(target->feet.y-v.feet.y)>3){enterIf(Phase::Failed);o.exit=true;return o;}
            enterIf(Phase::Fight);
            if(!v.locked && tap_<=0){o.lock=true;tap_=.5f;}
            const bool recovery=target->attacking && target->last_window>=0 &&
                target->attack_time>target->last_window+.06f;
            const bool danger=target->attacking && !recovery;
            // Read-only TAE observation; send ordinary guard through the swing,
            // then move into sword range and punish its real recovery.
            o.guard=danger;
            if(v.stamina<35)resting_=true;if(v.stamina>=80)resting_=false;
            if(v.hp<v.max_hp*.55f && v.estus_count && !danger && tap_<=0) {
                o.item=true;tap_=4;return o;
            }
            if(!danger && !resting_) {
                Vec3 displacement=v.feet-initial_feet_;displacement.y=0;
                if(length(displacement)>1.0f)walk(v.feet,initial_feet_,o,.25f);
                else if(nearest>1.1f)walk(v.feet,target->feet,o,.9f);
                if(nearest<1.45f && tap_<=0 && length(displacement)<1.3f){o.direction={};o.attack=true;tap_=.85f;}
            }
            return o;
        }
        if((mode==16 || mode==18) && target && v.alive) {
            if(!v.locked && tap_<=0){o.lock=true;tap_=.5f;}
            o.guard=true;
            if(mode==16) {
                enterIf(Phase::Guard);
                if(time_>12 && !firebomb_rolled_ && v.stamina>=25) {
                    o.guard=false;o.roll=true;firebomb_rolled_=true;
                    const auto& corpse=optional_encounter::kTreasures[0];
                    Vec3 away=Vec3(corpse.x,0,corpse.z)-Vec3(v.feet.x,0,v.feet.z);
                    if(length(away)>.01f)evade_input_=normalize(away);
                    evade_input_until_=time_+.25f;
                }
                // B is released by the real tap adapter on a later frame.
                // Keep the requested stick direction through that release.
                if(time_<evade_input_until_)o.direction=evade_input_;
                if(time_>20)o.exit=true;
            } else {
                enterIf(Phase::Fight);o.guard=target->attacking;
                // Ordinary defensive inputs only: block, heal in recovery, then
                // punish. No NPC/player state, resources or animation mutation.
                if(v.hp<v.max_hp*.55f && v.estus_count && !target->attacking && tap_<=0) {
                    o.guard=false;o.item=true;tap_=4;
                } else if(!target->attacking) {
                    // Return by ordinary movement to the verified starting
                    // floor instead of following an evasion over the alley edge.
                    walk(v.feet,initial_feet_,o,.25f);
                    if(v.stamina>=40 && tap_<=0 && nearest<2.0f){o.attack=true;tap_=.85f;}
                }
            }
            return o;
        }
        if(phase_==Phase::Settle){if(phase_time_>2)enter(Phase::Observe);return o;}
        if(!v.alive){enter(Phase::Failed);o.exit=true;return o;}
        if(phase_==Phase::Done){if(phase_time_>5)o.exit=true;return o;}
        if(!alive && v.souls>initial_souls_){enter(Phase::Done);return o;}
        if(!target){enter(Phase::Failed);o.exit=true;return o;}
        if(!v.locked && tap_<=0){o.lock=true;tap_=1;}
        if(phase_==Phase::Observe) {
            if(mode==18){enter(Phase::Fight);return o;}
            if(mode==16){enter(Phase::Guard);return o;}
            if(v.hp<initial_hp_-.01f)enter(Phase::Guard);
            else if(phase_time_>70)enter(Phase::Fight);
            return o;
        }
        if(phase_==Phase::Guard) {
            o.guard=true;
            if(phase_time_>5){o.guard=false;o.roll=true;enter(Phase::Fight);}
            return o;
        }
        if(phase_==Phase::Fight) {
            if(nearest>1.1f)walk(v.feet,target->feet,o);
            if(v.stamina<20)resting_=true;
            if(v.stamina>=80)resting_=false;
            if(!resting_ && tap_<=0 && nearest<2.0f){o.attack=true;tap_=.5f;}
        }
        return o;
    }
    Phase phase()const{return phase_;}float seconds()const{return time_;}
    unsigned waypoint()const{return observed_mode_==36 || observed_mode_==38?route_:return_waypoint_;}
    // Walk-only source-NVM corners from native Firelink checkpoint1022960.
    // The last arch corner is inset for Knight's capsule, verified against HKX.
    // Diagnostic route follows source NVM corners, inset at the real o1318 door.
    bool route_drop_started_=false,route_drop_airborne_=false;Vec3 route_drop_direction_{};
    inline static const Vec3 kDropApproach[]={
        {.025058f,-10.020437f,59.302578f},{-4.685202f,-9.935600f,69.840286f},
        {-6.289610f,-9.931751f,75.311981f},{-6.715937f,-9.894456f,80.426720f},
        {-6.955850f,-10.038053f,85.474785f},{-6.9548f,-10.0945f,86.9f}};
    inline static const Vec3 kAlleyRoute[]={
        {-.025f,-10.02f,59.3f},{-4.685202f,-9.9356f,69.840286f},
        {-6.289610f,-9.931751f,75.311981f},{-6.715937f,-9.894456f,80.42672f},
        {-6.95585f,-10.038053f,85.474785f},{-7.221906f,-9.875946f,93.105705f},
        {-5.735703f,-9.884539f,94.664307f},{-3.688191f,-9.886597f,96.724884f},
        {-2.513f,-9.889f,96.7f},{-2.585f,-9.888f,96.19f},{-1.917f,-9.955f,95.522f},
        {-1.4f,-10.023f,95.583f},{5.535801f,-10.957024f,88.031235f},
        {18.371078f,-5.721889f,98.871048f},{19.538715f,-5.721854f,99.321472f},
        {27.95159f,-5.726854f,99.031792f},{34.215549f,-9.143225f,101.216179f},
        {35.171516f,-9.149717f,102.660545f},{34.569176f,-9.152514f,106.822243f},
        {32.730331f,-9.151375f,108.17202f},{31.002007f,-9.637794f,108.151657f},
        {29.076694f,-10.70073f,108.040825f},{27.667648f,-11.665972f,107.773453f},
        {26.028275f,-12.935112f,107.315369f},{23.371372f,-12.918706f,106.417503f},
        {18.450821f,-15.719757f,104.619164f},{9.6f,-15.73f,100.8f}
    };
    static constexpr unsigned kAlleyRouteCount=sizeof(kAlleyRoute)/sizeof(kAlleyRoute[0]);
    inline static const Vec3 kFirelinkReturn[]={
        {-40.44291f,-59.13514f,-50.99228f},{-31.90057f,-58.85123f,-53.21117f},
        {-29.44465f,-58.80562f,-52.96660f},{-28.58800f,-58.69742f,-52.39430f},
        {-27.72324f,-58.56552f,-51.48577f},{-31.33599f,-53.89874f,-40.36011f},
        {-32.51490f,-53.12067f,-37.52628f},{-33.67912f,-51.93252f,-35.73648f},
        {-33.80149f,-51.22913f,-34.22383f},{-25.15483f,-47.06499f,-28.88443f},
        {-23.69959f,-46.13768f,-27.53322f},{-23.20759f,-45.80553f,-26.93550f},
        {-23.35896f,-42.97826f,-22.65891f},{-23.55f,-42.5f,-21.7f},
        {-21.97195f,-41.26645f,-20.60136f},
        {-16.82215f,-39.26694f,-15.49869f},{-16.37244f,-39.25456f,-14.86152f},
        {-26.03394f,-33.49988f,-8.15451f},{-25.66959f,-33.70098f,-6.60726f},
        {-43.31460f,-33.70002f,5.24180f},{-43.0f,-33.58f,7.65f},
        {-45.0f,-33.58f,8.2f},{-48.3f,-33.6f,10.9f}
    };
    static constexpr unsigned kFirelinkReturnCount=sizeof(kFirelinkReturn)/sizeof(kFirelinkReturn[0]);
    inline static const Vec3 kDeathRoute[]={
        {-3,-10,65.5f},{-5,-10,70},{-7.5f,-9.966f,71},
        {-13.5192f,-13.6681f,67.7517f},{-14.3661f,-13.4046f,67.2798f},{-17,-13.36f,64}
    };
    static constexpr unsigned kDeathRouteCount=sizeof(kDeathRoute)/sizeof(kDeathRoute[0]);
    // Source NVM corners to the upper ledge, then an ordinary player drop.
    // Walk-only AI correctly cannot reverse this ledge.
    inline static const Vec3 kTreasure70Route[]={
        {-53.19894f,-22.76180f,29.50195f},{-56.55820f,-22.76866f,29.74022f},
        {-59.69746f,-23.28113f,29.64438f},{-60.22218f,-23.27587f,29.85810f},
        {-60.00440f,-23.27269f,31.93272f},{-59.05559f,-23.27652f,32.15409f},
        {-57.19f,-25.75f,34.17f}
    };
    static constexpr unsigned kTreasure70Count=sizeof(kTreasure70Route)/sizeof(kTreasure70Route[0]);
private:
    bool oscar_player_died_=false;
    bool oscar_rolled_=false;
    float oscar_previous_time_=0;
    Vec3 oscar_progress_anchor_{};
    float oscar_blocked_time_=0,oscar_reposition_time_=0;
    bool oscar_approaching_=false;
    Input treasure70(const View& v) {
        Input out;
        if(!v.alive || v.map!=1001 || (v.treasure70 && v.treasure70_count!=1)) {
            enterIf(Phase::Failed);out.exit=true;return out;
        }
        if(time_<2)return out;
        if(treasure70_waypoint_<kTreasure70Count) {
            enterIf(Phase::Walk);
            if(walk(v.feet,kTreasure70Route[treasure70_waypoint_],out,.26f))++treasure70_waypoint_;
            return out;
        }
        if(!v.grounded || std::fabs(v.feet.y+25.75f)>.8f)return out;
        if(v.treasure70) {
            enterIf(Phase::Done);
            if(phase_time_>6){out.exit=true;return out;}
        }
        if(tap_<=0){out.a=true;tap_=.6f;}
        return out;
    }
    Input treasureRoundTrip(float dt,const View& v) {
        Input out;
        if(!v.alive || !v.treasure70 || v.treasure70_count!=1 || (v.map!=1001 && v.map!=1002)) {
            if(!v.alive && v.treasure70 && v.treasure70_count==1) {enterIf(Phase::AwaitDeath);return out;}
            enterIf(Phase::Failed);out.exit=true;return out;
        }
        if(treasure_trip_==0) {
            if(v.map==1002 && v.recovery_map==1001 && v.recovery_souls) {
                treasure_trip_=1;enter(Phase::Walk);
            } else if(v.map!=1001 || v.checkpoint!=1022960) {
                enter(Phase::Failed);out.exit=true;
            } else if(time_>2 && route_<13) {
                enterIf(Phase::Walk);if(walk(v.feet,BurgInputTest::kRoute[route_],out,.24f))++route_;
            } else if(time_>2 && walk(v.feet,{-17,-13.36f,64},out,.24f))enterIf(Phase::AwaitDeath);
        } else if(treasure_trip_==1) {
            out=returnFromFirelink(v);
            if(phase_==Phase::Done){treasure_trip_=2;treasure_forward_=13;enter(Phase::Walk);out.exit=false;}
        } else if(treasure_trip_==2) {
            if(v.map!=1001){enter(Phase::Failed);out.exit=true;return out;}
            if(treasure_forward_<sizeof(BurgInputTest::kRoute)/sizeof(BurgInputTest::kRoute[0])) {
                if(walk(v.feet,BurgInputTest::kRoute[treasure_forward_],out,.24f))++treasure_forward_;
            } else if(v.checkpoint==1012962) {treasure_trip_=3;enter(Phase::Done);}
            else if(tap_<=0){out.a=true;tap_=1;}
        } else {
            if(v.menu && phase_time_>3 && tap_<=0){out.b=true;tap_=1;}
            if(!v.menu && phase_time_>8)out.exit=true;
        }
        (void)dt;
        return out;
    }
    Input returnFromFirelink(const View& v) {
        Input out;
        if(phase_==Phase::Failed || !v.alive || (v.map!=1001 && v.map!=1002) ||
           !std::isfinite(v.feet.x) || !std::isfinite(v.feet.y) || !std::isfinite(v.feet.z)) {
            enterIf(Phase::Failed);out.exit=true;return out;
        }
        if(!return_souls_) {
            if(v.recovery_map!=1001 || !v.recovery_souls){enter(Phase::Failed);out.exit=true;return out;}
            return_souls_=v.recovery_souls;return_map_=v.map;return_basis_=v.souls;
        }
        if(!v.recovery_souls) {
            if(v.map!=1001 || uint64_t(v.souls)<uint64_t(return_basis_)+return_souls_) {
                enter(Phase::Failed);out.exit=true;return out;
            }
            enterIf(Phase::Done);if(phase_time_>5)out.exit=true;return out;
        }
        if(v.recovery_map!=1001 || v.recovery_souls!=return_souls_) {
            enter(Phase::Failed);out.exit=true;return out;
        }
        if(return_map_!=v.map){return_map_=v.map;return_waypoint_=0;}
        if(time_<2)return out;
        enterIf(v.map==1002?Phase::Walk:Phase::Recover);
        if(v.map==1002) {
            if(return_waypoint_<kFirelinkReturnCount) {
                if(walk(v.feet,kFirelinkReturn[return_waypoint_],out,.24f))++return_waypoint_;
            } else {enter(Phase::Failed);out.exit=true;} // seam must occur by normal movement
        } else if(return_waypoint_<13) {
            if(walk(v.feet,BurgInputTest::kRoute[return_waypoint_],out,.24f))++return_waypoint_;
        } else if(length(v.feet-v.recovery)<1.25f) {
            if(tap_<=0){out.a=true;tap_=.6f;}
        } else walk(v.feet,v.recovery,out);
        return out;
    }
    static bool walk(Vec3 from,Vec3 to,Input& out,float arrival=.28f) {
        Vec3 d=to-from;d.y=0;const float n=length(d);if(n<arrival)return true;
        out.direction=d*(std::min(1.f,n*2.f)/n);return false;
    }
    void enter(Phase phase){phase_=phase;phase_time_=0;}
    void enterIf(Phase phase){if(phase_!=phase)enter(phase);}
    BurgInputTest treasure_route_{};
    Phase phase_=Phase::Settle;float time_=0,phase_time_=0,tap_=0,initial_hp_=0;
    Vec3 initial_feet_{};
    Vec3 evade_input_{};float evade_input_until_=0;
    unsigned observed_mode_=0;uint32_t initial_souls_=0;bool started_=false,resting_=false,treasure_corner_=false;unsigned route_=8,recovery_waypoint_=0,death_waypoint_=0;
    uint32_t return_souls_=0,return_map_=0,return_basis_=0;unsigned return_waypoint_=0;
    unsigned treasure70_waypoint_=0,treasure_trip_=0,treasure_forward_=0,ring_taps_=0;
    bool firebomb_rolled_=false;
    bool rest_after_fight_=false,estus_prepared_=false;unsigned rest_waypoint_=12;
};
}
