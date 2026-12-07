#pragma once
#include "progression_state.h"
#include "bonfire_source_tables.h"
#include "level_up_service.h"
#include "../character/character_controller.h"
#include <cmath>

namespace ds::gameplay {

// Small adapter for the two supported source talk actions. It owns no inventory,
// does not pause the world and never persists transient ESD request flags.
class BonfireMenu {
public:
    enum class Stage : uint8_t { Closed, Actions, Confirm, Notice, Performing, Leaving, Entering, Leveling };
    using Action=BonfireController::Action;
    using Result=BonfireController::ActionResult;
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
    void close() { leveling_.cancel();stage_=Stage::Closed;bonfire_=0;result_=Result::Ready;elapsed_=0;committed_=seated_active_=false; }
    void interrupt(CharacterController& player) {
        if(stage_==Stage::Entering)player.cancelAction(enter_.clip_id);
        if(stage_==Stage::Performing)player.cancelAction(ritual().clip_id);
        if(stage_==Stage::Leaving)player.cancelAction(leave_.clip_id);
        if(seated_active_)player.cancelAction(seated_.clip_id);
        close();
    }
    bool active() const { return stage_!=Stage::Closed; }
    Stage stage() const { return stage_; }
    uint32_t bonfire() const { return bonfire_; }
    Action action() const { return action_; }
    Result result() const { return result_; }
    void back(CharacterController* player=nullptr) {
        if(stage_==Stage::Entering || stage_==Stage::Performing || stage_==Stage::Leaving)return;
        if(stage_==Stage::Leveling){finishLeveling();return;}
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
        if(!active() || choice>2 || stage_==Stage::Entering || stage_==Stage::Leveling || stage_==Stage::Performing || stage_==Stage::Leaving)return Result::Locked;
        if(!BonfireController::actionsAvailable(bonfire_,state)){close();return Result::Locked;}
        if(stage_==Stage::Notice){back(player);return Result::Ready;}
        if(stage_==Stage::Actions) {
            if(choice==2) {
                if(seated_active_ && leveling_.begin(state,bonfire_))stage_=Stage::Leveling;
                return Result::Ready;
            }
            action_=choice==0 ? Action::ReverseHollowing : Action::Kindle;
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
            stage_=Stage::Actions;return true;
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
    bool enter_ready_=false;
    bool ready_=false,committed_=false,seated_active_=false;
    float elapsed_=0;
    uint32_t bonfire_=0;
    Stage stage_=Stage::Closed;
    Action action_=Action::ReverseHollowing;
    Result result_=Result::Ready;
};

} // namespace ds::gameplay
