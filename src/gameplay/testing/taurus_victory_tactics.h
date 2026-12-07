#pragma once
#include "gameplay/testing/taurus_input_test.h"

// Shared development-only ordinary HID tactics. Observes source animation/feet/HP/SP only; owns no
// actor, animation, physics, combat or progression state. Strategy constants are
// player choices, never source AI/damage/collision overrides.
class TaurusVictoryInput {
public:
    using View=ds::gameplay::TaurusInputTest::View;
    using Input=ds::gameplay::BurgCombatTest::Input;
    struct Feedback {
        bool acting=false,item_ready=false,using_item=false;
        uint32_t estus=0;
        // Extra observation-to-poll latency of a native queued request. The
        // external HOST HID caller has zero extra polls and keeps the old timing.
        float poll_delay=0;
    };
    static float bridgeCenterZ(float x) {
        // Read-only NVM + physical support grid, source collision bundle44d6….
        // The bridge is curved; a fixed world-Z target walks onto its parapet.
        static constexpr float centres[]={113.199921f,114.199905f,114.999893f,115.899879f,
            116.649872f,117.399857f,117.999847f,118.699837f,119.249832f,119.649826f,
            120.149811f,120.499809f,120.799805f,120.999802f,121.199799f,121.349792f,
            121.449799f,121.499794f,121.399796f,121.299797f,121.199799f,121.049805f,
            120.849808f,120.499809f,119.699821f,118.649841f};
        const float at=std::clamp((x+2.f)*.5f,0.f,25.f);const unsigned i=unsigned(at);
        return centres[i]+(centres[std::min(i+1,25u)]-centres[i])*(at-i);
    }
    Input tick(float dt,const View& v,const Feedback& feedback) {
        using namespace ds;Input out;if(!(dt>0 && dt<=.25f))return out;
        attack_wait_-=dt;heal_wait_-=dt;lock_wait_-=dt;
        if(v.hp<=0)return out;
        if(v.defeated){victory_wait_+=dt;out.exit=victory_wait_>4;return out;}
        if(v.boss_hp<=0 || !v.active)return out;
        if(!v.locked && lock_wait_<=0){out.lock=true;lock_wait_=.75f;}
        if(v.clip!=previous_clip_ || v.clip_time<previous_time_)rolled_=false;
        previous_clip_=v.clip;previous_time_=v.clip_time;
        Vec3 gap=v.boss-v.player;gap.y=0;const float distance=length(gap);
        const bool swing=v.clip>=3000 && v.clip<=3006 && v.first_window>=0;
        const bool danger=swing && v.clip_time<=v.last_window+.08f;
        // Ordinary-input strategy, not a combat timing change: the60Hz queued
        // caller's old early dodge expired before the actual club contact
        // (0.3667/0.4s after B-up). Delay its request by three fixed ticks.
        // External callers and the accepted30/20Hz queue timing retain their
        // previous lead; the runtime still admits every B edge and source roll.
        const float dodge_lead=feedback.poll_delay>0 && feedback.poll_delay<.025f?.05f:.10f;
        // Fight on the middle section. Let a backstepping Taurus approach again
        // instead of following him all the way to the source lethal ledges.
        const float centre=bridgeCenterZ(v.player.x);
        const bool recenter=v.player.x<8 || v.player.x>42 || std::fabs(v.player.z-centre)>.65f;
        if(recenter) {
            const float target_x=std::clamp(v.player.x,15.f,35.f);
            Vec3 target(target_x,v.player.y,bridgeCenterZ(target_x));
            Vec3 step=target-v.player;step.y=0;if(length(step)>.1f)out.direction=normalize(step);
        } else if(distance>2.1f && v.boss.x>6 && v.boss.x<44 && v.stamina>50) {
            Vec3 direction=gap;
            direction.z+=std::clamp(centre-v.player.z,-.5f,.5f)*2;
            out.direction=normalize(direction);
        }
        if(danger) {
            if(!rolled_ && v.grounded && distance<8 && v.stamina>15 &&
               v.clip_time>=v.first_window-dodge_lead-std::clamp(feedback.poll_delay,0.f,.1f) && v.clip_time<v.first_window+.10f) {
                rolled_=true;out.roll=true;out.guard=false;
                float sign=v.player.x>v.boss.x?-1.f:1.f;
                if(v.player.x<11)sign=1;
                if(v.player.x>39)sign=-1;
                const float target_x=v.player.x+3*sign;
                out.direction=normalize(Vec3(3*sign,0,bridgeCenterZ(target_x)-v.player.z));
            } else if(distance<8 && v.clip_time>=v.first_window-.04f &&
                      (!rolled_ || v.clip_time>v.first_window+.17f)) {
                out.guard=true;out.direction={};
            } else if(!recenter && v.clip_time>=v.first_window-.35f)out.direction={};
            return out;
        }
        // Release guard throughout recovery so normal source stamina regen can
        // pay for the next action. The runtime admits/finishes every action.
        if(feedback.using_item){out.direction={};return out;}
        if(v.hp<60 && feedback.estus) {
            out.direction={};
            // A request made before an Item gate is not an admitted Estus use.
            // Wait for actual source admission; retry only ordinary button taps.
            if(feedback.item_ready && heal_wait_<=0){out.item=true;heal_wait_=.3f;}
            return out;
        }
        // Keep the stick still during the admitted sword action; R may chain
        // only through the runtime's existing source admission windows.
        if(feedback.acting)out.direction={};
        const bool unsafe=v.player.x<5 || v.player.x>45 || std::fabs(v.player.z-centre)>1.5f;
        if(v.stamina>35 && distance<2.9f && !unsafe && attack_wait_<=0) {
            out.attack=true;out.direction={};attack_wait_=.8f;
        }
        return out;
    }
private:
    float attack_wait_=0,heal_wait_=0,lock_wait_=0,victory_wait_=0,previous_time_=-1;
    uint32_t previous_clip_=0;bool rolled_=false;
};
