#pragma once
#include "progression_state.h"
#include "bonfire_source_tables.h"
#include "level_up_service.h"
#include "equipment_improvement.h"
#include "warp_source_tables.h"
#include "../character/character_controller.h"
#include <cmath>

namespace ds::gameplay {

// What a bonfire's talk list (ESD t100000 state 4) offers here. It owns no inventory,
// does not pause the world and never persists transient ESD request flags.
class BonfireMenu {
public:
    using Action=BonfireController::Action;
    using Result=BonfireController::ActionResult;
    enum class Stage : uint8_t { Closed, Actions, Confirm, Notice, Performing, Leaving, Entering, Leveling, Attuning, Improving, Places, PlaceConfirm, Warping, Offering };
    // The value is choose()'s argument.
    enum class Entry : uint8_t { ReverseHollowing, Kindle, LevelUp, AttuneMagic, ReinforceWeapon, ReinforceArmor, Warp, Leave, Repair, OfferSouls, Count };
    static constexpr unsigned kMaxEntries=unsigned(Entry::Count);
    // The rows of Stage::Actions in the order of the talk list. Common event 719 sets the flag that opens
    // attunement once any spell is held; the smithboxes (goods 2600, 2601) open reinforcement by flags 250 and 251, the
    // Repairbox (2602) repair by flag 252.
    static constexpr uint32_t kWeaponSmithbox=2600,kArmorSmithbox=2601,kRepairbox=2602;
    // The altar of the Lordvessel alone (ESD t180100): from the vessel's place until its door opens (event 11800210) the
    // list begins with the lord souls (goods 2500 to 2503). The answer sets flag 756, and event 11800200 takes one after another.
    static constexpr uint32_t kAltar=1801960,kFirstSoul=2500,kLastSoul=2503,kOffering=756,kDoorOpen=11800210,kAllGiven=11800211;
    static bool lordSoul(const ProgressionState& state) {
        for(uint32_t id=kFirstSoul;id<=kLastSoul;++id)if(state.has(id))return true;
        return false;
    }
    static unsigned entries(const ProgressionState& state,Entry* out,uint32_t bonfire=0) {
        unsigned n=0;
        if(bonfire==kAltar && !state.flag(kDoorOpen))out[n++]=Entry::OfferSouls;
        out[n++]=Entry::LevelUp;
        if(state.has(kWeaponSmithbox))out[n++]=Entry::ReinforceWeapon;
        if(state.has(kArmorSmithbox))out[n++]=Entry::ReinforceArmor;
        if(state.has(kRepairbox))out[n++]=Entry::Repair;
        if(state.knownSpells(nullptr,0))out[n++]=Entry::AttuneMagic;
        if(warp_source::offered(state))out[n++]=Entry::Warp;
        out[n++]=Entry::Kindle;out[n++]=Entry::ReverseHollowing;out[n++]=Entry::Leave;
        return n;
    }
    unsigned cursor() const { return cursor_.index; }
    void move(int rows,const ProgressionState& state) {
        Entry list[kMaxEntries];
        if(stage_==Stage::Actions)cursor_.move(rows,entries(state,list,bonfire_));
        else if(stage_==Stage::Improving)improving_.move(rows,state);
        else if(stage_==Stage::Places)cursor_.move(rows,places(state,nullptr));
        else if(stage_==Stage::Attuning){cursor_.move(rows,state.knownSpells(nullptr,0));attuned_=ProgressionState::AttuneResult::Unknown;}
    }
    void setCursor(unsigned index) { if(stage_==Stage::Improving)improving_.setCursor(index);else cursor_.index=index; }
    ImproveMenu& improving() { return improving_; }
    const ImproveMenu& improving() const { return improving_; }
    // The row under the cursor: an action, a spell to attune or to put away, a piece to reinforce.
    Result pick(ProgressionState& state,CharacterController* player=nullptr) {
        if(stage_==Stage::Improving){improving_.pick(state);return Result::Ready;}
        if(stage_==Stage::Attuning) {
            uint32_t spells[ProgressionState::kMaxKnownSpells];
            const unsigned n=state.knownSpells(spells,ProgressionState::kMaxKnownSpells);
            attuned_=cursor_.index<n?state.toggleSpell(spells[cursor_.index]):ProgressionState::AttuneResult::Unknown;
            return Result::Ready;
        }
        if(stage_==Stage::Places) {
            const warp_source::Place* list[warp_source::kPlaceCount];
            if(cursor_.index>=places(state,list))return Result::Locked;
            target_=list[cursor_.index]->bonfire;stage_=Stage::PlaceConfirm;return Result::Ready;
        }
        Entry list[kMaxEntries];
        const unsigned n=stage_==Stage::Actions?entries(state,list,bonfire_):0;
        if(cursor_.index>=n)return Result::Locked;
        if(list[cursor_.index]==Entry::Leave){back(player);return Result::Ready;}
        return choose(uint8_t(list[cursor_.index]),state,player);
    }
    ProgressionState::AttuneResult attuneResult() const { return attuned_; }
    // Stage::Places: where the player can go from here; `out` (may be null) holds warp_source::kPlaceCount.
    unsigned places(const ProgressionState& state,const warp_source::Place** out) const {
        const warp_source::Place* list[warp_source::kPlaceCount];
        return warp_source::places(state,bonfire_,out?out:list,absent_maps_);
    }
    void setAbsentMaps(uint32_t maps) { absent_maps_=maps; } // of warp_source::places; stays while the menu opens and closes
    uint32_t target() const { return target_; }
    // The list or its question is up: the clip that leaves should be in memory (warp_source::kPack).
    bool wantsWarpClip() const { return stage_==Stage::Places || stage_==Stage::PlaceConfirm || stage_==Stage::Warping; }
    void configureWarp(const CharacterController::ActionClip& clip) {
        warp_=clip;warp_.cancel_time=warp_.chain_time=-1;
        warp_ready_=clip.clip_id==warp_source::kClip && std::isfinite(clip.duration) && clip.duration>warp_source::kLeave;
    }
    // Once, when the player has gone: the bonfire to come out at. The menu stays (nothing else begins, the clip and its
    // pack stay) until the map goes or the departure is called off (interrupt).
    uint32_t takeWarp() { const uint32_t to=leaving_to_;leaving_to_=0;return to; }
    // Stage::Offering: the event script of the altar plays its part (scripted_module.cpp). takeOffering() is true once,
    // when flag 756 is to be set; offered() ends the stage: back to the list, or away from the bonfire once all four lie there.
    bool offering() const { return stage_==Stage::Offering; }
    bool takeOffering() { const bool asked=offering_;offering_=false;return asked; }
    void offered(bool all,CharacterController& player) {
        if(stage_!=Stage::Offering)return;
        if(all){close();return;}
        stage_=Stage::Actions;cursor_.index=0;
        player.cancelAction(seated_.clip_id);       // the script sat the player down again with the same clip
        seated_active_=player.startAction(seated_,player.position(),player.yaw());
        if(!seated_active_)close();
    }
    bool soulless() const { return stage_==Stage::Notice && soulless_; } // the notice: no lord soul to offer
    bool cutOff() const { return stage_==Stage::Notice && cut_off_; } // the notice: no warping from this bonfire
    bool configure(const CharacterController::ActionClip& reverse,const CharacterController::ActionClip& seated,
                   const CharacterController::ActionClip& kindle,const CharacterController::ActionClip& leave) {
        ready_=reverse.clip_id==bonfire_source::kReverseClip && seated.clip_id==bonfire_source::kSeatedClip &&
            kindle.clip_id==bonfire_source::kKindleClip && leave.clip_id==bonfire_source::kLeaveClip &&
            reverse.duration>=bonfire_source::kReverseSeated && seated.duration>0 &&
            kindle.duration>bonfire_source::kKindleCommit && leave.duration>0 &&
            std::isfinite(reverse.duration) && std::isfinite(seated.duration) &&
            std::isfinite(kindle.duration) && std::isfinite(leave.duration);
        if(ready_) {
            reverse_=reverse;seated_=seated;kindle_=kindle;leave_=leave;
            seated_.loop_in_place=true;seated_.count=0;seated_.window_count=0;seated_.stamina_cost=0;
            reverse_.duration=bonfire_source::kReverseSeated;
            for(unsigned i=0;i<reverse_.window_count;++i)
                reverse_.windows[i].end=std::fmin(reverse_.windows[i].end,reverse_.duration);
            reverse_.cancel_time=reverse_.chain_time=seated_.cancel_time=seated_.chain_time=-1;
            kindle_.cancel_time=kindle_.chain_time=leave_.cancel_time=leave_.chain_time=-1;
        }
        return ready_;
    }
    bool configureEnter(const CharacterController::ActionClip& enter) {
        enter_ready_=enter.clip_id==7700 && enter.duration>0 && std::isfinite(enter.duration);
        if(enter_ready_){enter_=enter;enter_.cancel_time=enter_.chain_time=-1;enter_.window_count=0;}
        return enter_ready_;
    }
    bool open(uint32_t bonfire,const ProgressionState& state,CharacterController& player) {
        if(!ready_ || !enter_ready_ || !BonfireController::actionsAvailable(bonfire,state))return false;
        if(!player.startAction(enter_,player.position(),player.yaw()))return false;
        close();bonfire_=bonfire;stage_=Stage::Entering;return true;
    }
    LevelUpService& leveling(){return leveling_;}
    const LevelUpService& leveling() const{return leveling_;}
    void finishLeveling(){leveling_.cancel();if(stage_==Stage::Leveling)stage_=Stage::Actions;}
    bool open(uint32_t bonfire,const ProgressionState& state) {
        close();
        if(!BonfireController::actionsAvailable(bonfire,state))return false;
        bonfire_=bonfire;stage_=Stage::Actions;return true;
    }
    void close() { offering_=false;leveling_.cancel();improving_.close();stage_=Stage::Closed;bonfire_=0;cursor_={};action_row_=0;result_=Result::Ready;elapsed_=0;committed_=seated_active_=false;target_=leaving_to_=0; }
    void interrupt(CharacterController& player) {
        if(stage_==Stage::Entering)player.cancelAction(enter_.clip_id);
        if(stage_==Stage::Performing)player.cancelAction(ritual().clip_id);
        if(stage_==Stage::Leaving)player.cancelAction(leave_.clip_id);
        if(stage_==Stage::Warping)player.cancelAction(warp_.clip_id);
        if(seated_active_)player.cancelAction(seated_.clip_id);
        close();
    }
    bool active() const { return stage_!=Stage::Closed; }
    Stage stage() const { return stage_; }
    uint32_t bonfire() const { return bonfire_; }
    Action action() const { return action_; }
    Result result() const { return result_; }
    void back(CharacterController* player=nullptr) {
        if(stage_==Stage::Entering || stage_==Stage::Performing || stage_==Stage::Leaving || stage_==Stage::Warping || stage_==Stage::Offering)return;
        if(stage_==Stage::PlaceConfirm){stage_=Stage::Places;target_=0;return;}
        if(stage_==Stage::Places){stage_=Stage::Actions;cursor_.index=action_row_;return;}
        if(stage_==Stage::Leveling){finishLeveling();return;}
        if(stage_==Stage::Attuning || stage_==Stage::Improving){improving_.close();stage_=Stage::Actions;cursor_.index=action_row_;return;}
        if(stage_==Stage::Actions) {
            if(seated_active_ && player) {
                player->cancelAction(seated_.clip_id);seated_active_=false;
                if(player->startAction(leave_,player->position(),player->yaw())) {
                    stage_=Stage::Leaving;elapsed_=0;return;
                }
            }
            close();
        }
        else if(active()){stage_=Stage::Actions;result_=Result::Ready;}
    }
    Result choose(uint8_t choice,ProgressionState& state,CharacterController* player=nullptr) {
        if(!active() || choice==uint8_t(Entry::Leave) || choice>=uint8_t(Entry::Count) || stage_==Stage::Entering || stage_==Stage::Leveling || stage_==Stage::Attuning || stage_==Stage::Improving || stage_==Stage::Performing || stage_==Stage::Offering || stage_==Stage::Leaving || stage_==Stage::Places || stage_==Stage::Warping)return Result::Locked;
        if(!BonfireController::actionsAvailable(bonfire_,state)){close();return Result::Locked;}
        if(stage_==Stage::Notice){back(player);return Result::Ready;}
        if(stage_==Stage::PlaceConfirm) {
            if(choice!=0){back(player);return Result::Ready;}
            if(!player || !warp_ready_)return Result::Locked;       // the question stays until the clip is there
            if(seated_active_){player->cancelAction(seated_.clip_id);seated_active_=false;}
            if(player->startAction(warp_,player->position(),player->yaw())){stage_=Stage::Warping;elapsed_=0;}
            return Result::Ready;
        }
        if(stage_==Stage::Actions) {
            soulless_=false;
            if(choice==uint8_t(Entry::OfferSouls)) {
                if(bonfire_!=kAltar || state.flag(kDoorOpen))return Result::Locked;
                if(!lordSoul(state)){result_=Result::Locked;cut_off_=false;soulless_=true;stage_=Stage::Notice;return result_;}
                if(seated_active_ && player){player->cancelAction(seated_.clip_id);seated_active_=false;}
                offering_=true;stage_=Stage::Offering;return Result::Ready;
            }
            if(choice==uint8_t(Entry::Warp)) {
                if(!warp_source::offered(state))return Result::Locked;
                if(!warp_source::possible(state)){result_=Result::Locked;cut_off_=true;stage_=Stage::Notice;return result_;}
                action_row_=cursor_.index;cursor_={};target_=0;stage_=Stage::Places;return Result::Ready;
            }
            if(choice==2) {
                if(seated_active_ && leveling_.begin(state,bonfire_))stage_=Stage::Leveling;
                return Result::Ready;
            }
            if(choice==3) {
                if(!state.knownSpells(nullptr,0))return Result::Locked;
                action_row_=cursor_.index;cursor_={};attuned_=ProgressionState::AttuneResult::Unknown;
                stage_=Stage::Attuning;return Result::Ready;
            }
            if(choice==uint8_t(Entry::Repair)) {
                if(!state.has(kRepairbox))return Result::Locked;
                action_row_=cursor_.index;improving_.open(ImproveList::Repair);
                stage_=Stage::Improving;return Result::Ready;
            }
            if(choice==uint8_t(Entry::ReinforceWeapon) || choice==uint8_t(Entry::ReinforceArmor)) {
                const bool armor=choice==uint8_t(Entry::ReinforceArmor);
                if(!state.has(armor?kArmorSmithbox:kWeaponSmithbox))return Result::Locked;
                action_row_=cursor_.index;improving_.open(armor?ImproveList::Armor:ImproveList::Weapons);
                stage_=Stage::Improving;return Result::Ready;
            }
            action_=choice==0 ? Action::ReverseHollowing : Action::Kindle;cut_off_=false;
            result_=BonfireController::checkAction(bonfire_,action_,state);
            stage_=result_==Result::Ready ? Stage::Confirm : Stage::Notice;
        } else if(stage_==Stage::Confirm) {
            if(choice>1)return Result::Locked;
            if(choice==1){back(player);return Result::Ready;}
            if(player) {
                result_=BonfireController::checkAction(bonfire_,action_,state);
                if(result_!=Result::Ready || !ready_)return result_;
                if(seated_active_) {player->cancelAction(seated_.clip_id);seated_active_=false;}
                if(!player->startAction(ritual(),player->position(),player->yaw()))
                    return result_; // retain confirmation; no spend without the source animation
                stage_=Stage::Performing;elapsed_=0;committed_=false;return result_;
            }
            // Revalidate at confirmation: an old UI snapshot cannot spend twice.
            result_=BonfireController().perform(bonfire_,action_,state);
            stage_=Stage::Notice;
        }
        return result_;
    }
    // Same fixed-step clock as CharacterController. Returns true only for a new UI state.
    bool update(float dt,CharacterController& player,ProgressionState& state) {
        if(!std::isfinite(dt)||dt<=0)return false;
        if(stage_==Stage::Entering) {
            elapsed_+=dt;
            if(player.state()==CharacterState::Acting && player.actionClipId()==enter_.clip_id)return false;
            if(elapsed_+1e-4f<enter_.duration || (player.state()!=CharacterState::Idle && !player.moving())) {
                interrupt(player);return true;
            }
            seated_active_=player.startAction(seated_,player.position(),player.yaw());
            if(!seated_active_){close();return true;}
            // The talk list opens: from now on the bonfire can be travelled to.
            if(const auto* here=warp_source::place(bonfire_);here && !state.flag(here->flag))state.setFlag(here->flag);
            stage_=Stage::Actions;return true;
        }
        if(stage_==Stage::Warping) {
            elapsed_+=dt;
            if(player.state()!=CharacterState::Acting || player.actionClipId()!=warp_.clip_id){close();return true;}
            if(elapsed_+1e-5f<warp_source::kLeave || !target_)return false;
            leaving_to_=target_;target_=0;return false;
        }
        if(stage_==Stage::Performing) {
            elapsed_+=dt;
            const auto& clip=ritual();
            const bool acting=player.state()==CharacterState::Acting && player.actionClipId()==clip.clip_id;
            const bool ended=elapsed_+1e-4f>=clip.duration &&
                (player.state()==CharacterState::Idle || player.moving());
            if(!acting && !ended){interrupt(player);return true;}
            const float commit=action_==Action::ReverseHollowing?bonfire_source::kReverseCommit:bonfire_source::kKindleCommit;
            if(!committed_ && elapsed_+1e-5f>=commit) {
                result_=BonfireController().perform(bonfire_,action_,state);
                committed_=true;
                if(result_!=Result::Reversed && result_!=Result::Kindled){player.cancelAction(clip.clip_id);stage_=Stage::Notice;return true;}
                if(result_==Result::Reversed)player.heal(player.maxHealth()); // source PlayerRespawn
            }
            if(ended) {
                seated_active_=player.startAction(seated_,player.position(),player.yaw());
                stage_=Stage::Notice;return true;
            }
        } else if(stage_==Stage::Leaving) {
            elapsed_+=dt;
            if(player.state()==CharacterState::Acting && player.actionClipId()==leave_.clip_id)return false;
            // A stagger/death already owns the player; close without overwriting it.
            close();return true;
        } else if(seated_active_) {
            if(player.state()==CharacterState::Idle)seated_active_=player.startAction(seated_,player.position(),player.yaw());
            else if(player.state()!=CharacterState::Acting || player.actionClipId()!=seated_.clip_id) {
                interrupt(player);return true;
            }
        }
        return false;
    }
private:
    const CharacterController::ActionClip& ritual() const {return action_==Action::ReverseHollowing?reverse_:kindle_;}
    CharacterController::ActionClip reverse_{},seated_{},kindle_{},leave_{},enter_{};
    LevelUpService leveling_{};
    ImproveMenu improving_{};
    CharacterController::ActionClip warp_{};
    bool enter_ready_=false,warp_ready_=false,cut_off_=false,soulless_=false,offering_=false;
    uint32_t target_=0,leaving_to_=0;   // Stage::Places: the bonfire chosen; where the warp has taken the player
    bool ready_=false,committed_=false,seated_active_=false;
    float elapsed_=0;
    uint32_t bonfire_=0,absent_maps_=0;
    Stage stage_=Stage::Closed;
    Action action_=Action::ReverseHollowing;
    Result result_=Result::Ready;
    ListCursor cursor_{};
    unsigned action_row_=0;   // where the cursor returns to from a list opened by an action
    ProgressionState::AttuneResult attuned_=ProgressionState::AttuneResult::Unknown;
};

} // namespace ds::gameplay
