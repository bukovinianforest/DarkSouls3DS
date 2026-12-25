#include "player_items.h"
#include "../progression/player_source_tables.h"
#include "bow_source_tables.h"
#include "bomb_source_tables.h"
#include "../combat/equipment_combat.h"
#include <cmath>
namespace ds::gameplay {
bool EstusUse::configure(const CharacterController::ActionClip* phases, float consume_time, float heal_amount) {
    cancel(); ready_ = false;
    if (!phases || !std::isfinite(consume_time) || consume_time < 0 ||
        !std::isfinite(heal_amount) || heal_amount <= 0) return false;
    for (int i = 0; i < 3; ++i) {
        if (phases[i].clip_id != uint32_t(7585 + i) || !std::isfinite(phases[i].duration) ||
            phases[i].duration <= 0) return false;
    }
    if (consume_time >= phases[1].duration) return false;
    for (int i = 0; i < 3; ++i) { clips_[i] = phases[i]; clips_[i].chain_time = -1; }
    consume_time_ = consume_time; heal_amount_ = heal_amount; ready_ = true;
    return true;
}
bool EstusUse::begin(CharacterController& player, const ProgressionState& inventory) {
    if (!ready_ || active() || !inventory.has(201) || player.health() >= player.maxHealth() ||
        player.guarding() || (player.state() == CharacterState::Acting && !player.canTransition(CharacterController::ActionClip::Item)) ||
        player.state() == CharacterState::Climbing || !player.startAction(clips_[0], player.position(), player.yaw(),CharacterController::ActionClip::Item))
        return false;
    phase_ = 0; elapsed_ = 0; consumed_ = false;end_=End::None;
    return true;
}
float EstusUse::update(float dt, CharacterController& player, ProgressionState& inventory) {
    if (!active() || !std::isfinite(dt) || dt <= 0) return 0;
    const bool same = player.state() == CharacterState::Acting && player.actionClipId() == clips_[phase_].clip_id;
    const bool ended = elapsed_ + dt + 0.0001f >= clips_[phase_].duration &&
        (player.state() == CharacterState::Idle || player.moving());
    if (!same && !ended) { cancel(); return 0; }
    elapsed_ += dt;
    float healed = 0;
    if (phase_ == 1 && !consumed_ && elapsed_ >= consume_time_) {
        if (player.health() <= 0 || !inventory.consume(201)) { cancel(); return 0; }
        consumed_ = true;
        healed = player.heal(heal_amount_);
    }
    if (ended) {
        if (++phase_ == 3) {cancel();end_=End::Completed;}
        else {
            elapsed_ = 0;
            if (!player.startAction(clips_[phase_], player.position(), player.yaw())) cancel();
        }
    }
    return healed;
}
bool SoulItemUse::configure(const CharacterController::ActionClip& clip, float consume_time) {
    cancel();
    if(clip.clip_id!=player_source::kSoulClip && clip.clip_id!=player_source::kKeeperSoulClip)return false;
    const unsigned index=clip.clip_id==player_source::kKeeperSoulClip;
    ready_[index] = false;
    if (!std::isfinite(clip.duration) || clip.duration <= 0 ||
        !std::isfinite(consume_time) || consume_time < 0 || consume_time >= clip.duration) return false;
    clips_[index] = clip;
    clips_[index].chain_time = -1; // port policy: no attack cancellation during item use
    consume_time_[index] = consume_time;
    ready_[index] = true;
    return true;
}

bool SoulItemUse::begin(CharacterController& player, const ProgressionState& inventory, uint32_t goods) {
    const auto* item=player_source::resourceItem(goods);
    const unsigned index=item && item->clip==player_source::kKeeperSoulClip;
    if (!ready_[index] || active_ || !inventory.canConsumeResourceItem(goods) ||
        player.guarding() || (player.state() == CharacterState::Acting && !player.canTransition(CharacterController::ActionClip::Item)) || player.state() == CharacterState::Climbing ||
        !player.startAction(clips_[index],player.position(),player.yaw(),CharacterController::ActionClip::Item)) return false;
    index_ = index; goods_ = goods; elapsed_ = 0; consumed_ = false; active_ = true;
    return true;
}

uint32_t SoulItemUse::update(float dt, CharacterController& player, ProgressionState& inventory) {
    return updateItem(dt,player,inventory).souls;
}

SoulItemUse::Result SoulItemUse::updateItem(float dt, CharacterController& player, ProgressionState& inventory) {
    if (!active_ || !std::isfinite(dt) || dt <= 0) return {};
    const bool same = player.state() == CharacterState::Acting && player.actionClipId() == clips_[index_].clip_id;
    const bool ended = elapsed_ + dt + 0.0001f >= clips_[index_].duration &&
        (player.state() == CharacterState::Idle || player.moving());
    if (!same && !ended) { cancel(); return {}; }
    elapsed_ += dt;
    Result result;
    if (!consumed_ && elapsed_ >= consume_time_[index_]) {
        const auto credited=inventory.consumeResourceItem(goods_);
        result.consumed=credited.consumed;result.goods=goods_;
        result.souls=credited.souls;result.humanity=credited.humanity;
        if(credited.consumed)result.healed=player.heal(player.maxHealth()*credited.heal_fraction);
        consumed_ = true;
    }
    if (ended) cancel();
    return result;
}

bool BombUse::configure(const CharacterController::ActionClip& clip,float release_time,unsigned style) {
    cancel();
    if(style>=kStyles)return false;
    ready_[style]=false;
    const auto& source=bomb_source::kStyles[style];
    if(clip.clip_id!=source.clip || !std::isfinite(clip.duration) || clip.duration<=0 ||
       !std::isfinite(release_time) || std::fabs(release_time-source.release)>1e-5f ||
       release_time>=clip.duration)return false;
    clips_[style]=clip;release_[style]=release_time;ready_[style]=true;return true;
}
bool BombUse::begin(CharacterController& player,const ProgressionState& inventory,uint32_t goods) {
    const auto* item=bomb_source::item(goods);
    if(!item || item->style>=kStyles || !ready_[item->style] || active_ || !inventory.has(goods) || player.guarding() ||
       !player.startAction(clips_[item->style],player.position(),player.yaw(),CharacterController::ActionClip::Item))return false;
    goods_=goods;style_=item->style;elapsed_=0;pending_=released_=false;active_=true;return true;
}
void BombUse::update(float dt,const CharacterController& player) {
    if(!active_ || !std::isfinite(dt) || dt<=0)return;
    const auto& clip=clips_[style_];
    const bool same=player.state()==CharacterState::Acting && player.actionClipId()==clip.clip_id;
    const bool ended=elapsed_+dt+.0001f>=clip.duration && (player.state()==CharacterState::Idle || player.moving());
    if(player.health()<=0 || (!same && !ended)){cancel();return;}
    elapsed_+=dt;
    if(!released_ && elapsed_>=release_[style_]){pending_=released_=true;}
    if(ended)active_=false;
}
uint32_t BombUse::takeRelease() {
    if(!pending_)return 0;
    pending_=false;return goods_;
}

bool EffectItemUse::begin(CharacterController& player,const ProgressionState& inventory,uint32_t goods,
                         const CharacterController::ActionClip& clip,float commit_time,uint32_t target,unsigned target_slot) {
    if(active_ || pending_ || target_slot>1 || !inventory.has(goods) || !clip.clip_id ||
       !std::isfinite(clip.duration) || clip.duration<=0 || !std::isfinite(commit_time) ||
       commit_time<0 || commit_time>=clip.duration || player.guarding() ||
       !player.startAction(clip,player.position(),player.yaw(),CharacterController::ActionClip::Item))return false;
    goods_=goods;target_=target;clip_=clip.clip_id;duration_=clip.duration;commit_time_=commit_time;
    serial_=player.actionSerial();target_slot_=uint8_t(target_slot);
    elapsed_=0;active_=true;pending_=emitted_=false;return true;
}
void EffectItemUse::update(float dt,const CharacterController& player) {
    if(!active_ || !std::isfinite(dt) || dt<=0 || dt>1.f/60.f)return;
    const bool same=player.state()==CharacterState::Acting && player.actionClipId()==clip_;
    const bool ended=elapsed_+dt+.0001f>=duration_ && (player.state()==CharacterState::Idle || player.moving());
    if(player.health()<=0 || player.actionSerial()!=serial_ || (!same && !ended)){cancel();return;}
    elapsed_+=dt;
    if(!emitted_ && elapsed_>=commit_time_){pending_=emitted_=true;}
    if(ended)active_=false;
}
EffectItemUse::Commit EffectItemUse::takeCommit() {
    if(!pending_)return {};
    pending_=false;return {goods_,target_,target_slot_};
}
bool consumePurpleMoss(ProgressionState& inventory,PlayerEffects& effects,uint32_t goods) {
    if(goods!=status_source::kMossGoods || !inventory.consume(goods))return false;
    // Bullet180's cure and child181's tolerance clear are one finite port
    // transaction at TAE65. No fallible operation follows the inventory debit.
    effects.cure(effect_source::kCurePoison);return true;
}
float applySelfEffect(const effect_source::Effect& e,float power,CharacterController& player,PlayerEffects& effects,uint32_t left_item) {
    if(!effects.apply(e.source,power,left_item))return 0;
    if(e.duration!=0)return 0; // the ticks of PlayerEffects::advance
    const float heal=float(e.hp)*kNpcPhysicalScale*(e.adjust?power:1.f)+player.maxHealth()*e.hp_rate*.01f;
    return heal>0?player.heal(heal):0;
}
void liftCurse(const effect_source::Effect& e,ProgressionState& progression) {
    if(e.cures&effect_source::kCureCurse)progression.setFlag(bonfire_source::kCurseFlag,false);
}
bool consumeEffectGoods(ProgressionState& inventory,PlayerEffects& effects,CharacterController& player,
                        uint32_t goods,float* healed) {
    const auto* e=effect_source::goods(goods)?effect_source::effect(goods):nullptr;
    if(!e || !effects.canApply(goods) || player.health()<=0 || !inventory.consume(goods))return false;
    const float restored=applySelfEffect(*e,1,player,effects);
    liftCurse(*e,inventory);
    if(healed)*healed=restored;
    return true;
}
bool consumeWeaponResin(ProgressionState& inventory,PlayerEffects& effects,uint32_t goods,
                        uint32_t weapon,unsigned slot) {
    if(inventory.weapon()!=weapon || inventory.activeHand(false)!=slot)return false;
    // Validate on a bounded value copy. Only the inventory debit may fail; once
    // it succeeds, publishing the prepared effect cannot fail or allocate.
    auto next=effects;
    if(!coating_source::resin(goods) || !next.coat(goods,weapon,slot) || !inventory.consume(goods))return false;
    effects=next;return true;
}

void BowUse::clipIds(const bow_source::Stance& stance, bool under_stats, uint32_t (&ids)[kClips]) {
    ids[0]=stance.draw;ids[1]=stance.hold;ids[2]=under_stats?stance.weak_fire:stance.fire;ids[3]=stance.reload;ids[4]=stance.empty;
}
bool BowUse::configure(const bow_source::Launcher& launcher, Hand hand, bool under_stats, const CharacterController::ActionClip* clips) {
    cancel();launcher_=nullptr;
    const auto& stance=launcher.stance[unsigned(hand)];
    uint32_t ids[kClips];clipIds(stance,under_stats,ids);
    if(!clips || !stance.draw)return false;
    for(unsigned i=0;i<kClips;++i) {
        clips_[i]=CharacterController::ActionClip();
        if(!ids[i])continue;
        if(clips[i].clip_id!=ids[i] || !std::isfinite(clips[i].duration) || clips[i].duration<=0)return false;
        clips_[i]=clips[i];clips_[i].stamina_cost=0;
        if(!clips_[i].source_windows)clips_[i].chain_time=clips_[i].cancel_time=-1;
        // Source ESD 65/66 enable BowTurn, 67 clears it only on exit. The empty and the reload
        // animation are outside that chain and never inherit the option.
        clips_[i].track_lock_target=i<3;
    }
    const auto* shot=under_stats?stance.weak_shot:stance.shot;
    const unsigned shots=under_stats?stance.weak_shots:stance.shots;
    if(!shots || shot[shots-1].time>=clips_[2].duration)return false;
    // The held pose can be replaced by release. Attack recovery cancellation is TAE0 id 4.
    clips_[1].chain_time=0;
    clips_[1].cancel_time=0; // port input policy: moving/evading safely lowers a held bow, without firing
    clips_[2].stamina_cost=stance.stamina;
    clips_[2].source_stamina=clips_[2].source_windows;
    launcher_=&launcher;hand_=hand;under_stats_=under_stats;return true;
}
bool BowUse::wielded(const ProgressionState& inventory) const {
    return launcher_ && weaponBase(hand_==Hand::Left?inventory.shield():inventory.weapon())==launcher_->id;
}
bool BowUse::begin(CharacterController& player, const ProgressionState& inventory, float yaw) {
    // A bow needs both hands; a crossbow fires from behind a raised shield (ESD chr/c0000 1:75 23.3 and 1:76 21.3 -> 69).
    if(active() || !wielded(inventory) || (launcher_->bow && player.guarding()) ||
       player.state()==CharacterState::Acting || player.state()==CharacterState::Climbing)return false;
    const uint32_t chosen=inventory.ammo(launcher_->ammo);
    const bool empty=!inventory.quantity(ItemKind::Weapon,chosen);
    if(!empty && player.stamina()<=0)return false;
    if(!player.startAction(clips_[empty?4:0],player.position(),yaw))return false;
    ammo_=chosen;phase_=empty?Phase::Empty:Phase::Draw;elapsed_=0;emitted_=0;return true;
}
bool BowUse::start(Phase next, CharacterController& player) {
    phase_=next;elapsed_=0;emitted_=0;
    if(!clip().clip_id || !player.startAction(clip(),player.position(),player.yaw())){cancel();return false;}
    return true;
}
void BowUse::update(float dt, bool held, CharacterController& player, const ProgressionState& inventory) {
    if(!active() || !std::isfinite(dt) || dt<=0)return;
    const bool same=player.state()==CharacterState::Acting && player.actionClipId()==clip().clip_id;
    const bool ended=elapsed_+dt+0.0001f>=clip().duration &&
        (player.state()==CharacterState::Idle || player.moving());
    if(!wielded(inventory) || inventory.ammo(launcher_->ammo)!=ammo_ || (!same && !ended)){cancel();return;}
    elapsed_+=dt;
    const Phase release=inventory.quantity(ItemKind::Weapon,ammo_)?Phase::Fire:Phase::Empty;
    if(phase_==Phase::Hold && !held && same)start(release,player);
    else if(ended) {
        if(phase_==Phase::Draw || phase_==Phase::Hold)start(held && clips_[1].clip_id?Phase::Hold:release,player);
        else if(phase_==Phase::Fire && clips_[3].clip_id)start(Phase::Reload,player);
        else cancel();
    }
}
const bow_source::Shot* BowUse::takeShot(const CharacterController& player, const ProgressionState& inventory) {
    if(phase_!=Phase::Fire || player.state()!=CharacterState::Acting || player.actionClipId()!=clip().clip_id ||
       player.health()<=0 || !wielded(inventory) || inventory.ammo(launcher_->ammo)!=ammo_)return nullptr;
    const auto& stance=launcher_->stance[unsigned(hand_)];
    if(emitted_>=(under_stats_?stance.weak_shots:stance.shots))return nullptr;
    const auto& shot=(under_stats_?stance.weak_shot:stance.shot)[emitted_];
    if(elapsed_<shot.time)return nullptr;
    // Exactly one launch attempt per source event, including when the fixed pool is full.
    ++emitted_;
    return inventory.quantity(ItemKind::Weapon,ammo_)?&shot:nullptr;
}

bool canInteractAt(const CharacterController& player, const WorldCollision& collision, Vec3 position) {
    if (!collision.valid() || !std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
        player.health() <= 0 || !player.grounded() ||
        (player.state() != CharacterState::Idle && !player.moving())) return false;
    const Vec3 delta = position - player.position();
    if (std::fabs(delta.y) > 0.8f || length(delta) > 1.5f) return false;
    SurfaceHit hit;
    const float distance = length(delta);
    return distance < 0.01f || !collision.raycast(player.position() + Vec3(0,0.5f,0),
                                                delta * (1.0f / distance), distance, &hit);
}

bool canRecoverSouls(const ProgressionState& state, const CharacterController& player, const WorldCollision& collision) {
    return state.hasRecovery() && canInteractAt(player,collision,state.recovery().position);
}
} // namespace ds::gameplay
