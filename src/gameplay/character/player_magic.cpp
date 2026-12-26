#include "player_magic.h"
#include "../combat/equipment_combat.h"
#include "../../engine/core/finite.h"
#include <algorithm>
#include <cmath>

namespace ds::gameplay {

bool catalystCasts(uint32_t catalyst, uint8_t school) {
    const auto* c=magic_source::catalyst(catalyst);
    return c && school<8 && (c->schools&(1u<<school))!=0;
}

bool meetsSpellRequirement(const magic_source::Spell& spell, const CharacterStats& stats) {
    return stats.get(Attribute::Intelligence)>=spell.intelligence && stats.get(Attribute::Faith)>=spell.faith;
}

ProjectileSpec playerSpellSpec(const magic_source::Spell& s, float adjust) {
    ProjectileSpec p;
    if(!s.bullet)return p;
    const float scale=std::max(0.f,adjust)/100.f;
    const auto* flow=s.kind==magic_source::kFlow?magic_source::flow(s.id):nullptr;
    const bool burst=s.kind==magic_source::kBurst || (flow && (flow->still || flow->placed));
    // A burst never travels: its blast opens where it starts on the first step.
    p.speed=burst?1.f:s.initial;p.minimum_speed=std::min(s.minimum,p.speed);p.max_speed=std::max(s.maximum,p.speed);
    p.acceleration=p.far_acceleration=s.acceleration;p.accel_delay=s.accel_time;
    p.gravity=p.far_gravity=s.gravity;if(s.far_gravity>=0)p.far_gravity=s.far_gravity;p.range=s.range;p.lifetime=s.lifetime;p.radius=s.radius;
    p.source_bullet=s.bullet;p.source_attack=s.attack;p.impact_attack=s.attack;
    p.source_physical=s.physical*scale;p.damage=p.source_physical;
    p.element[0]=s.magic*scale;p.element[1]=s.fire*scale;p.element[2]=s.lightning*scale;
    p.penetrate=s.pierce;p.homing=s.homing;p.homing_begin=s.homing_begin;p.homing_stop=s.homing_stop;
    p.stamina_damage=s.stamina;p.source_poise=s.poise;p.damage_level=s.level;
    p.attribute=4; // AtkParam_Pc.atkAttribute 4 (neutral)
    if(s.child || burst) {
        p.hit_bullet=s.child?s.child:s.bullet;p.blast_at_origin=burst;p.blast_on_expiry=s.expiry;p.blast_radius=s.blast;p.blast_max_radius=s.blast_max;
        p.blast_spread=s.spread;p.blast_lifetime=s.life;
    }
    if(!flow)return p;
    const auto& f=*flow;
    if(f.lure>0) { // the lure child is no blast
        p.lure=f.lure;p.decoy=true;p.pitch=f.pitch;p.blast_on_expiry=false;
        p.blast_radius=p.blast_max_radius=p.blast_spread=p.blast_lifetime=0;
        return p;
    }
    p.count=f.count;p.placed=f.placed;p.interval=f.interval;p.pitch=f.pitch;
    p.shared=f.shared;p.hit_record=f.record;p.blast_shares=f.handed;p.blast_record=f.child_record;
    p.linger_bullet=f.linger;p.linger_radius=f.linger_radius;p.linger_life=f.linger_life;p.linger_record=f.linger_record;
    p.linger_shares=f.linger_handed;p.effect=f.effect;p.colour=f.colour;
    if(f.after_from) {
        p.after=p.lies=f.after_from;
        p.later.attack=f.after_attack;p.later.physical=f.after_physical*scale;
        p.later.element[0]=f.after_magic*scale;p.later.element[1]=f.after_fire*scale;p.later.element[2]=f.after_lightning*scale;
        p.later.stamina=f.after_stamina;p.later.poise=f.after_poise;p.later.level=f.after_level;
        if(f.after_from==1){p.own_attacks=true;p.blast_attack=f.after_attack;}
    }
    if(f.effect)p.lies=3; // a mist stands, whatever its time
    return p;
}

int SpellUse::slotOf(uint32_t clip) const {
    for(unsigned i=0;i<count_;++i)if(clips_[i].clip_id==clip)return int(i);
    return -1;
}

bool SpellUse::configure(const CharacterController::ActionClip& clip) {
    if(!ds::isFinite(clip.duration) || clip.duration<=0)return false;
    bool known=clip.clip_id==magic_source::kFailedClips[0] || clip.clip_id==magic_source::kFailedClips[1],round=false;
    for(const auto& c:magic_source::kCastClips) {
        if(c.clip==clip.clip_id) {
            if(!c.release && std::max(c.cue,c.until)>=clip.duration)return false;
            known=true;round=c.release!=0;
        }
        known|=c.wind==clip.clip_id || (c.release && c.release==clip.clip_id);
    }
    int at=slotOf(clip.clip_id);
    if(!known || (at<0 && count_>=kClips))return false;
    if(at<0)at=count_++;
    clips_[at]=clip;
    if(round) { // it goes round until the button is let go: no way out of it by moving
        clips_[at].loop_in_place=true;clips_[at].count=0;clips_[at].stamina_cost=0;clips_[at].window_count=0;
        clips_[at].cancel_time=clips_[at].chain_time=-1;
    }
    return true;
}

bool SpellUse::ready(uint32_t spell, uint8_t hand) const {
    const auto* s=magic_source::spell(spell);
    const auto* c=s && hand<2?magic_source::castClip(s->motion,hand):nullptr;
    return c && holds(c->clip) && holds(c->wind) && (!c->release || holds(c->release));
}

bool SpellUse::play(CharacterController& player, uint32_t clip) {
    const int at=slotOf(clip);
    if(at<0 || !player.startAction(clips_[at],player.position(),player.yaw(),CharacterController::ActionClip::Item))return false;
    playing_=at;elapsed_=0;return true;
}

bool SpellUse::begin(CharacterController& player, uint32_t spell, uint8_t hand, bool failed, float skill) {
    if(active_ || hand>1 || player.guarding() || (!failed && !ready(spell,hand)))return false;
    const auto* s=magic_source::spell(spell);
    cast_=failed?nullptr:magic_source::castClip(s->motion,hand);
    if(!play(player,failed?magic_source::kFailedClips[hand]:cast_->wind))return false;
    hand_=hand;spell_=spell;failed_=failed;pending_=released_=flows_=paid_=false;active_=true;stage_=Stage::Wind;
    dummy_=failed?0:cast_->dummy;
    wind_=clips_[playing_].duration;
    if(!failed && cast_->latest>0)
        wind_=std::min(wind_,cast_->latest+(cast_->soonest-cast_->latest)*std::clamp(ds::isFinite(skill)?skill:0.f,0.f,1.f));
    return true;
}

void SpellUse::update(float dt, CharacterController& player, bool held) {
    if(!active_ || !ds::isFinite(dt) || dt<=0)return;
    const auto& clip=clips_[playing_];
    const bool same=player.state()==CharacterState::Acting && player.actionClipId()==clip.clip_id;
    const bool over=!clip.loop_in_place && elapsed_+dt+.0001f>=clip.duration;
    const bool ended=over && (player.state()==CharacterState::Idle || player.moving());
    if(player.health()<=0 || (!same && !ended)){cancel();return;}
    elapsed_+=dt;
    if(failed_){active_=!ended;return;}
    if(stage_==Stage::Wind) {
        if(elapsed_+.0001f<wind_ && !ended)return;
        if(same)player.cancelAction(clip.clip_id);
        stage_=Stage::Cast;
        if(!play(player,cast_->clip))cancel();
        return;
    }
    if(stage_==Stage::Cast) {
        if(!released_ && elapsed_>=cast_->cue){pending_=released_=true;flows_=cast_->until>0;}
        if(cast_->release) {
            if((held && flows_) || pending_)return;
            flows_=false;stage_=Stage::Release;
            player.cancelAction(clip.clip_id);
            if(!play(player,cast_->release))cancel();
            return;
        }
        if(elapsed_>=cast_->until)flows_=false;
    }
    if(ended)active_=false;
}

uint32_t SpellUse::takeRelease() {
    if(!pending_)return 0;
    pending_=false;return spell_;
}
} // namespace ds::gameplay
