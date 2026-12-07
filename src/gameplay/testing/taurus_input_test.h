#pragma once
#include "burg_combat_test.h"
namespace ds::gameplay {
// Ordinary input only. No progression, HP, actor placement or animation mutation.
class TaurusInputTest {
public:
    static bool fixtureSaves(unsigned mode,const char* assets,const char* saves) {
        return ((mode>=20 && mode<=26) || mode==BurgInputTest::kTowerPursuit || mode==BurgInputTest::kTaurusVictory || mode==BurgInputTest::kPlungeFixture || mode==BurgInputTest::kSeamResidency || mode==BurgInputTest::kPlungeMissFixture || mode==BurgInputTest::kPlungeVictoryFixture) && BurgInputTest::isolated(assets,saves);
    }
    struct View {Vec3 player,boss;float hp=0,boss_hp=0,clip_time=0,stamina=0,first_window=-1,last_window=-1;uint32_t clip=0;bool active=false,grounded=false,locked=false,climbing=false,defeated=false,source_upper=false,running=false;};
    BurgCombatTest::Input tick(float dt,const View& v,unsigned mode,bool miss=false) {
        BurgCombatTest::Input out;
        if(!(dt>0 && dt<=.25f))return out;
        seconds_+=dt;attack_+=dt;
        if(seconds_<2 || v.hp<=0)return out;
        if(v.defeated){victory_wait_+=dt;if(victory_wait_>3)out.exit=true;return out;}
        if(v.boss_hp<=0 && v.active)return out;
        if(mode==24 && plunge_phase_>=1)return plunge(v,miss);
        if(!v.active) {
            const Vec3 goal(22.8f,v.player.y,120.7f);Vec3 gap=goal-v.player;gap.y=0;
            if(length(gap)>.25f)out.direction=normalize(gap);
            return out;
        }
        if(mode==20 || mode==26)return out;
        if(mode==24){plunge_phase_=1;return plunge(v,miss);}
        if(!v.locked && !lock_sent_){out.lock=true;lock_sent_=true;}
        Vec3 gap=v.boss-v.player;gap.y=0;const float distance=length(gap);
        if(distance>2.1f && mode!=24)out.direction=normalize(gap);
        if(mode==22){out.guard=true;return out;}
        if(mode==23) {
            if(v.clip>=3000 && v.clip<3008 && v.first_window>=0 && v.clip_time>=v.first_window-.12f && roll_clip_!=v.clip) {out.roll=true;out.direction=normalize(gap);roll_clip_=v.clip;}
            if(v.clip<3000)roll_clip_=0;
            return out;
        }
        if(mode==25) {
            heal_-=dt;
            const bool danger=v.first_window>=0 && v.clip>=3000 && v.clip<3014 && v.clip_time<=v.last_window+.25f;
            if(danger){out.guard=true;return out;}
            if(v.hp<60 && heal_<=0){out.item=true;heal_=5;return out;}
            if(v.stamina>45 && attack_>1.1f){out.attack=true;attack_=0;}
        } else if(attack_>.65f){out.attack=true;attack_=0;}
        return out;
    }
private:
    BurgCombatTest::Input plunge(const View& v,bool miss) {
        BurgCombatTest::Input out;
        const Vec3 aim=v.boss+(miss?Vec3(0,0,3.5f):Vec3()); // deliberate ordinary-input miss, not a moved target
        const Vec3 face(.976281f,0,-.216507f);
        if(plunge_phase_==1 || plunge_phase_==4) {
            if(v.climbing){out.direction=face;return out;}
            if((v.source_upper || v.player.y>24.3f) && v.grounded){plunge_phase_=2;waypoint_=0;return out;}
            // Real Burg movement trace, grounded against the source collision.
            // The former straight segment cut into the tower corner at x44.1.
            const Vec3 approach[]={{38.0169f,15.8192f,120.5462f},{41.647f,15.8102f,120.098f},
                {44.3735f,15.84f,118.8517f},{46.4094f,15.8643f,117.9818f},{48.75f,15.85f,117.15f}};
            if(plunge_phase_==4){if(v.grounded && attack_>.7f){out.a=true;attack_=0;}return out;}
            Vec3 gap=approach[waypoint_]-v.player;gap.y=0;
            if(length(gap)<=.30f) {
                if(waypoint_<4)++waypoint_;
                else plunge_phase_=4;
            } else out.direction=normalize(gap);
        } else if(plunge_phase_==2) {
            // Walk off the real platform through the ladder opening; collision remains enabled.
            if(!v.locked && attack_>1){out.lock=true;attack_=0;}
            const Vec3 roof[]={{52.33881f,23.66607f,116.98672f},{51.67499f,23.6977f,117.91042f},{50.02177f,23.64462f,120.5f},{47.2f,15.85f,120.5f}};
            Vec3 gap=roof[waypoint_]-v.player;gap.y=0;
            if(length(gap)<.28f && waypoint_<2){++waypoint_;gap=roof[waypoint_]-v.player;gap.y=0;}
            if(waypoint_==3){gap=aim-v.player;gap.y=0;}
            if(length(gap)>.1f)out.direction=normalize(gap);
            if(waypoint_>=1)out.run=true; // keep ordinary B held through the ledge descent
            if(waypoint_==2 && length(gap)<1.3f && v.source_upper && v.grounded && v.running && !jump_sent_) {
                out.roll=true;jump_sent_=true;waypoint_=3;
                gap=aim-v.player;gap.y=0;if(length(gap)>.1f)out.direction=normalize(gap);
            }
            // Clear the real parapet before committing to the downward action.
            // The preceding descent uses normal airborne movement and collision.
            // Test strategy, not gameplay admission: queue R1 while descending
            // towards the boss rather than waiting until his body capsule has
            // already stopped the player at bridge height. Production still
            // checks descending state, source clips, windows and actual contact.
            if(waypoint_==3 && !v.grounded && !v.climbing && v.player.y>v.boss.y+.7f && length(gap)<.9f){out.attack=true;plunge_phase_=3;}
        } else if(plunge_phase_==5) {
            Vec3 gap=v.boss-v.player;gap.y=0;if(length(gap)>.01f)out.direction=normalize(gap);
            out.attack=true;plunge_phase_=3; // R after the preceding ordinary lock press
        }
        return out;
    }
    unsigned plunge_phase_=0,waypoint_=0;
    float heal_=0,victory_wait_=0;
    float seconds_=0,attack_=0;uint32_t roll_clip_=0;bool lock_sent_=false,jump_sent_=false;
};
}
