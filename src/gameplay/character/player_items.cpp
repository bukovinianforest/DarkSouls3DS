#include "player_items.h"
#include "../progression/player_source_tables.h"
#include "bow_source_tables.h"
#include "bomb_source_tables.h"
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
    cancel(); ready_ = false;
    if (clip.clip_id != player_source::kSoulClip || !std::isfinite(clip.duration) || clip.duration <= 0 ||
        !std::isfinite(consume_time) || consume_time < 0 || consume_time >= clip.duration) return false;
    clip_ = clip;
    clip_.chain_time = -1; // port policy: no attack cancellation during item use
    consume_time_ = consume_time;
    ready_ = true;
    return true;
}

bool SoulItemUse::begin(CharacterController& player, const ProgressionState& inventory, uint32_t goods) {
    if (!ready_ || active_ || !inventory.canConsumeResourceItem(goods) ||
        player.guarding() || (player.state() == CharacterState::Acting && !player.canTransition(CharacterController::ActionClip::Item)) || player.state() == CharacterState::Climbing ||
        !player.startAction(clip_,player.position(),player.yaw(),CharacterController::ActionClip::Item)) return false;
    goods_ = goods; elapsed_ = 0; consumed_ = false; active_ = true;
    return true;
}

uint32_t SoulItemUse::update(float dt, CharacterController& player, ProgressionState& inventory) {
    return updateItem(dt,player,inventory).souls;
}

SoulItemUse::Result SoulItemUse::updateItem(float dt, CharacterController& player, ProgressionState& inventory) {
    if (!active_ || !std::isfinite(dt) || dt <= 0) return {};
    const bool same = player.state() == CharacterState::Acting && player.actionClipId() == clip_.clip_id;
    const bool ended = elapsed_ + dt + 0.0001f >= clip_.duration &&
        (player.state() == CharacterState::Idle || player.moving());
    if (!same && !ended) { cancel(); return {}; }
    elapsed_ += dt;
    Result result;
    if (!consumed_ && elapsed_ >= consume_time_) {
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
    effects.curePoison();return true;
}
bool consumeWeaponResin(ProgressionState& inventory,PlayerEffects& effects,uint32_t goods,
                        uint32_t weapon,unsigned slot) {
    if(inventory.weapon()!=weapon || inventory.activeHand(false)!=slot)return false;
    // Validate on a bounded value copy. Only the inventory debit may fail; once
    // it succeeds, publishing the prepared effect cannot fail or allocate.
    auto next=effects;
    if(!next.coat(goods,weapon,slot) || !inventory.consume(goods))return false;
    effects=next;return true;
}

unsigned BowUse::index() const {
    return phase_==Phase::Draw?0:phase_==Phase::Hold?1:phase_==Phase::Fire?(under_stats_?3:2):4;
}
bool BowUse::configure(const CharacterController::ActionClip* clips, bool under_stats) {
    cancel();ready_=false;
    const uint32_t ids[]={bow_source::kDraw,bow_source::kHold,bow_source::kFire,bow_source::kWeakFire,bow_source::kEmpty};
    if(!clips)return false;
    for(unsigned i=0;i<5;++i) {
        if(clips[i].clip_id!=ids[i] || !std::isfinite(clips[i].duration) || clips[i].duration<=0)return false;
        clips_[i]=clips[i];clips_[i].stamina_cost=0;clips_[i].chain_time=-1;clips_[i].cancel_time=-1;
        // Source ESD 65/66 enable BowTurn, 67 clears it only on exit. The empty
        // animation is outside that chain and never inherits the option.
        clips_[i].track_lock_target=i<4;
    }
    if(bow_source::kFireTime>=clips_[2].duration || bow_source::kWeakFireTime>=clips_[3].duration ||
       bow_source::kCancel>=clips_[2].duration || bow_source::kWeakCancel>=clips_[3].duration)return false;
    // The held pose can be replaced by release. Attack recovery cancellation is TAE0 id 4.
    clips_[1].chain_time=0;
    clips_[1].cancel_time=0; // port input policy: moving/evading safely lowers a held bow, without firing
    // Source-window clips retain separate Move/Evade/Guard flags. Legacy bundles
    // keep the old timing contract; no type-4 flag is relabelled as movement.
    if(!clips_[2].source_windows)clips_[2].cancel_time=bow_source::kCancel;
    if(!clips_[3].source_windows)clips_[3].cancel_time=bow_source::kWeakCancel;
    clips_[2].stamina_cost=clips_[3].stamina_cost=bow_source::kStamina;
    clips_[2].source_stamina=clips_[2].source_windows;
    clips_[3].source_stamina=clips_[3].source_windows;
    under_stats_=under_stats;ready_=true;return true;
}
bool BowUse::begin(CharacterController& player, const ProgressionState& inventory, float yaw) {
    if(!ready_ || active() || inventory.weapon()!=bow_source::kWeapon || player.guarding() ||
       player.state()==CharacterState::Acting || player.state()==CharacterState::Climbing)return false;
    if(!bow_source::ammo(inventory.ammo()))return false;
    const bool empty=!inventory.quantity(ItemKind::Weapon,inventory.ammo());
    if(!empty && player.stamina()<=0)return false;
    if(!player.startAction(clips_[empty?4:0],player.position(),yaw))return false;
    ammo_=inventory.ammo();phase_=empty?Phase::Empty:Phase::Draw;elapsed_=0;emitted_=false;return true;
}
bool BowUse::start(Phase next, CharacterController& player) {
    phase_=next;elapsed_=0;emitted_=false;
    if(!player.startAction(clips_[index()],player.position(),player.yaw())){cancel();return false;}
    return true;
}
void BowUse::update(float dt, bool held, CharacterController& player, const ProgressionState& inventory) {
    if(!active() || !std::isfinite(dt) || dt<=0)return;
    const auto& clip=clips_[index()];
    const bool same=player.state()==CharacterState::Acting && player.actionClipId()==clip.clip_id;
    const bool ended=elapsed_+dt+0.0001f>=clip.duration &&
        (player.state()==CharacterState::Idle || player.moving());
    if(inventory.weapon()!=bow_source::kWeapon || inventory.ammo()!=ammo_ || (!same && !ended)){cancel();return;}
    elapsed_+=dt;
    if(phase_==Phase::Hold && !held && same) {
        start(inventory.quantity(ItemKind::Weapon,ammo_)?Phase::Fire:Phase::Empty,player);
    } else if(ended) {
        if(phase_==Phase::Draw || phase_==Phase::Hold)
            start(!held ? (inventory.quantity(ItemKind::Weapon,ammo_)?Phase::Fire:Phase::Empty):Phase::Hold,player);
        else cancel();
    }
}
bool BowUse::takeShot(const CharacterController& player, const ProgressionState& inventory) {
    if(phase_!=Phase::Fire || emitted_ || player.state()!=CharacterState::Acting ||
       player.actionClipId()!=clips_[index()].clip_id || player.health()<=0 ||
       inventory.weapon()!=bow_source::kWeapon || inventory.ammo()!=ammo_)return false;
    if(elapsed_<(under_stats_?bow_source::kWeakFireTime:bow_source::kFireTime))return false;
    // Exactly one launch attempt at the source event, including when the fixed pool is full.
    emitted_=true;
    return inventory.quantity(ItemKind::Weapon,ammo_)>0;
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
