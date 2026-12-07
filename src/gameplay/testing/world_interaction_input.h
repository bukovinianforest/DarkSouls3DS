#pragma once
#include "engine/math3d.h"
#include <cmath>
#include <cstdint>
namespace ds::gameplay {
// Observations in, ordinary HID intentions out. No actor/gameplay owners.
class WorldInteractionInput {
public:
    static constexpr bool enabled(int m){return m>=89 && m<=107;}
    struct View {
        Vec3 feet{},foot{},facing{},stand{},push{};
        float top=0,hp=0;bool grounded=false,climbing=false,acting=false;
        bool ladder_hint=false,door_hint=false,door_open=false,key_hint=false,key_owned=false;
        bool shortcut_hint=false,shortcut_complete=false;
        bool chest_opened=false,chest_collected=false,chest_loot_hint=false;
        Vec3 npc_feet{};float npc_hp=0;uint32_t npc_clip=0;
        bool npc_present=false,npc_hostile=false,npc_dead=false,locked=false,talking=false;
        uint32_t clip=0,entity=0;
    };
    struct Input {Vec3 direction{};bool a=false,b=false,heavy=false,light=false,lock=false,guard=false,exit=false;int ladder=0;};
    Input tick(float dt,const View& v,int mode) {
        Input out;if(!(dt>0) || !std::isfinite(dt) || dt>.025f)return out;
        time_+=dt;phase_time_+=dt;
        if(v.hp<=0)fail("player-death");
        if(time_>(mode>=100?240:140) || phase_time_>65)fail("bounded-no-progress");
        if(phase_==0 && phase_time_>.75f){origin_=v.feet;enter(1);}
        if(mode==107) {
            if(phase_==1){out.a=true;enter(2);}
            else if(phase_==2) {
                if(v.door_open || v.chest_opened || v.chest_collected || v.acting)fail("invalid-chest-interaction-admitted");
                else if(phase_time_>2)done("source-chest-invalid-A-rejected");
            }
        } else if(mode==104) {
            if(phase_==1) {
                if(!v.npc_present || v.npc_hostile || v.npc_dead)fail("neutral-miss-fixture-unavailable");
                else if(!v.acting){miss_hp_=v.npc_hp;out.heavy=true;enter(2);}
            } else if(phase_==2 && phase_time_>2 && !v.acting) {
                if(v.npc_hp!=miss_hp_ || v.npc_hostile || v.npc_dead)fail("miss-changed-NPC-state");
                else done("source-NPC-missed-player-swing-no-contact");
            }
        } else if(mode==106) {
            if(phase_==1) {
                if(!v.npc_present || !v.npc_hostile || v.npc_dead)fail("hostile-talk-fixture-unavailable");
                else {Vec3 gap=v.npc_feet-v.feet;gap.y=0;const float distance=length(gap);
                    if(distance>1.1f)out.direction=gap*(std::fmin(1.f,(distance-1.f)*2)/distance);
                    else {out.a=true;enter(2);}}
            } else if(phase_==2) {
                out.guard=true;
                if(v.talking)fail("hostile-NPC-dialogue-admitted");
                else if(phase_time_>2)done("source-hostile-NPC-ordinary-A-dialogue-rejected");
            }
        } else if(mode>=100 && mode<=103) {
            if(mode==103) {
                if(phase_==1){if(!v.npc_dead || v.npc_present)fail("permanent-NPC-reload-state");else done("permanent-NPC-death-reload");}
            } else if(mode==102) {
                if(phase_==1){if(!v.npc_hostile || v.npc_dead || !v.npc_present)fail("hostile-NPC-reload-state");else enter(3);}
            } else if(phase_==1) {
                if(v.npc_dead){if(mode==101)done("source-NPC-player-hit-permanent-death");else fail("hostility-test-killed-NPC");}
                else if(v.npc_hostile && mode==100)enter(3);
                else if(!v.npc_present)fail("source-NPC-unavailable");
                else if(!v.locked && !npc_lock_requested_){out.lock=true;npc_lock_requested_=true;}
                else if(!v.acting && phase_time_>.4f) {
                    Vec3 gap=v.npc_feet-v.feet;gap.y=0;const float distance=length(gap);
                    if(distance>1.15f)out.direction=gap*(std::fmin(1.f,(distance-1.1f)*2)/distance);
                    else {out.heavy=true;enter(2);}
                }
            } else if(phase_==2 && phase_time_>1 && !v.acting)enter(1);
            if(phase_==3) {
                out.guard=true;
                npc_combat_seen_|=v.npc_clip>=233000 && v.npc_clip<=234600;
                if(v.npc_dead)fail("hostile-NPC-died-unexpectedly");
                else if(npc_combat_seen_ && phase_time_>2)done("source-player-contact-hostility-original-AI-motion");
            }
        } else if(mode>=96 && mode<=98) {
            if(phase_==1) {
                if(mode==98) {
                    if(!v.chest_opened || !v.door_open)fail("reload-chest-not-open");
                    else if(v.chest_collected)enter(6);
                    else enter(3);
                } else if(v.door_hint){out.a=true;enter(2);}
                else if(mode==96) {
                    out.direction=toward(v.feet,v.stand-v.push*.85f,.08f);
                    if(length(out.direction)<.01f)out.direction=v.push*.15f;
                }
            } else if(phase_==2 && v.door_open && !v.acting) {
                if(!v.chest_opened)fail("chest-event-not-enabled");
                else if(mode==97)done("source-chest-open-no-automatic-loot");
                else enter(3);
            } else if(phase_==3) {
                if(v.chest_loot_hint){out.a=true;enter(4);}
                else {
                    // The pickup anchor is behind retained chest collision. A
                    // straight retreat from a chest-top fixture can wedge the
                    // capsule on its rim. Walk around either side with ordinary
                    // input; these are driver waypoints, not interaction ranges.
                    const Vec3 side(-v.push.z,0,v.push.x);
                    const unsigned leg=unsigned(phase_time_/2.5f)%4;
                    const float sign=leg<2?1.f:-1.f;
                    const float back=(leg&1)?1.1f:.2f;
                    out.direction=toward(v.feet,v.stand-v.push*back+side*(sign*1.2f),.08f);
                }
            }
            else if(phase_==4 && v.chest_collected){
                if(v.entity>=1021650 && v.entity<=1021653){chestWalkAway(v);enter(5);}
                else enter(6);
            }
            else if(phase_==5) {
                out.direction=toward(v.feet,target_,.08f);
                Vec3 moved=v.feet-origin_;moved.y=0;
                if(length(moved)>.35f)enter(6);
            } else if(phase_==6) {
                if(phase_time_>.4f && phase_time_<.45f)out.a=true;
                if(phase_time_>1.5f){if(!v.chest_collected)fail("chest-collection-lost");else done("source-chest-open-loot-repeat");}
            }
        } else if(mode==89 || mode==99 || mode==105) {
            if(phase_==1){target_=v.foot-v.facing*.45f;target_.y=v.feet.y;
                out.direction=toward(v.feet,target_,.08f);if(v.ladder_hint){out.direction={};out.a=true;enter(2);}
                else if(length(out.direction)<.01f)out.direction=v.facing*.15f;}
            else if(phase_==2){if(v.climbing){out.ladder=1;up_seen_=true;
                    if(mode==105 && phase_time_>2 && !ladder_light_){out.light=true;ladder_light_=true;}
                    if(mode==105 && phase_time_>3 && !ladder_heavy_){out.heavy=true;ladder_heavy_=true;}}
                else if(up_seen_ && v.grounded && std::fabs(v.feet.y-v.top)<.5f)enter(3);}
            else if(phase_==3){target_=v.foot+v.facing*.5f;target_.y=v.feet.y;
                out.direction=toward(v.feet,target_,.08f);if(v.ladder_hint){out.direction={};out.a=true;enter(4);}
                else if(length(out.direction)<.01f)out.direction=v.facing*-.15f;}
            else if(phase_==4){if(v.climbing){out.ladder=-1;down_seen_=true;
                    if((mode==99 || mode==105) && v.clip!=7020 && phase_time_>1){out.b=true;enter(6);}}
                else if(down_seen_ && v.grounded && std::fabs(v.feet.y-v.foot.y)<.5f){target_=v.feet-v.facing*.75f;enter(5);}}
            else if(phase_==6){slide_seen_|=v.clip==7001 || v.clip==7005;out.ladder=-1;
                if(v.grounded && !v.climbing){if(!slide_seen_)fail("slide-clips-not-observed");
                    else {target_=v.feet-v.facing*.75f;enter(5);}}}
            else if(phase_==5){out.direction=toward(v.feet,target_,.15f);if(length(out.direction)<.01f){
                if(mode==105 && (!ladder_light_ || !ladder_heavy_))fail("ladder-negative-inputs-not-issued");
                else done(mode==105?"ladder-competing-inputs-slide-exit-move":"ordinary-up-exit-down-exit-move");}}
        } else if(mode==95) {
            if(phase_==1 && v.shortcut_hint){out.a=true;enter(2);}
            else if(phase_==2 && v.shortcut_complete && !v.acting && v.grounded)enter(3);
            else if(phase_==3){target_=v.foot+v.facing*.5f;target_.y=v.feet.y;
                out.direction=toward(v.feet,target_,.08f);if(v.ladder_hint){out.direction={};out.a=true;enter(4);}
                else if(length(out.direction)<.01f)out.direction=v.facing*-.15f;}
            else if(phase_==4){if(v.climbing){out.ladder=-1;down_seen_=true;}
                else if(down_seen_ && v.grounded && std::fabs(v.feet.y-v.foot.y)<.5f)done("source-kick-complete-ordinary-descent");}
        } else if(mode==94) {
            if(phase_==1){out.a=true;enter(2);}
            if(phase_==2 && v.climbing)fail("unregistered-ladder-admitted");
            if(phase_==2 && phase_time_>2)done("negative-registration-observation-requires-rejection-log");
        } else if(mode==93) {
            if(phase_==1){if(v.key_owned)enter(2);else if(v.key_hint && phase_time_>.2f){out.a=true;enter(6);}}
            else if(phase_==6){if(v.key_owned)enter(2);}
            else if(phase_==2){out.direction=toward(v.feet,v.stand,.08f);
                if(length(out.direction)<.01f){out.direction=v.push*.15f;if(v.door_hint){out.a=true;enter(3);}}}
            else if(phase_==3 && !v.acting && v.door_open){target_=v.stand+v.push*2;enter(4);}
            else if(phase_==4){out.direction=toward(v.feet,target_,.2f);if(length(out.direction)<.01f)done("key-pickup-door-traverse");}
        } else {
            if(phase_==1){if(mode==92){if(!v.door_open)fail("reload-door-not-open");else{target_=v.stand+v.push*2;enter(3);}}
                else if(v.door_hint){out.a=true;enter(2);}}
            else if(phase_==2){if(mode==90){if(v.door_open || v.acting)fail("keyless-door-admitted");
                    else if(phase_time_>2)done("keyless-rejection-requires-source-log");}
                else if(!v.acting && v.door_open){target_=v.stand+v.push*2;enter(3);}}
            else if(phase_==3){out.direction=toward(v.feet,target_,.2f);if(length(out.direction)<.01f)done("ordinary-door-traverse");}
        }
        if(phase_>=100)out.exit=true;
        return out;
    }
    unsigned phase()const{return phase_;}bool complete()const{return phase_==100;}bool failed()const{return phase_==101;}
    const char* reason()const{return reason_;}float seconds()const{return time_;}
private:
    static Vec3 toward(Vec3 feet,Vec3 target,float tolerance){Vec3 gap=target-feet;gap.y=0;const float d=length(gap);return d>tolerance?gap*(std::fmin(1.0f,d*2)/d):Vec3{};}
    void chestWalkAway(const View& v) {
        origin_=v.feet;Vec3 away=v.feet-v.stand;away.y=0;
        const float distance=length(away);
        target_=v.feet+(distance>.01f?away*(.7f/distance):v.push*-.7f);
    }
    void enter(unsigned p){phase_=p;phase_time_=0;}void done(const char* r){reason_=r;enter(100);}void fail(const char* r){reason_=r;enter(101);}
    unsigned phase_=0;float time_=0,phase_time_=0,miss_hp_=0;Vec3 origin_{},target_{};bool up_seen_=false,down_seen_=false,slide_seen_=false,npc_combat_seen_=false,npc_lock_requested_=false,ladder_light_=false,ladder_heavy_=false;const char* reason_="running";
};
}
