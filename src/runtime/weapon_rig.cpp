// The player's animated weapons: bows, crossbows and whips have a skeleton and clips of their own
// (chars/c0000/we_<model>.dsa, dsconv/weapon_rigs.py). Each hand has one slot; its model follows the clip
// the player plays and hangs on the hand bone. See actor_integration.h.
#include "actor_integration.h"
#include "player_files.h"
#include "app/app_platform.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace ds::runtime {
using namespace ds::app;

namespace {
Mat34 s_rig_model[kWeaponRigBones],s_rig_skin[kWeaponRigBones];  // one rig is posed at a time

void freeRig(Renderer* r,WeaponRigSlot& slot) {
    r->freeCharacter(&slot.gpu);freeCharacter(&slot.data);slot=WeaponRigSlot();
}

// Null when it worked. "memory" may work later; the other failures are of the file itself.
const char* loadRig(Renderer* r,const char* packs,uint16_t model,WeaponRigSlot* slot) {
    char file[24],dir[224],path[256];
    std::snprintf(file,sizeof(file),"we_%04u.dsa",unsigned(model));
    if(!playerFileDir(packs,file,dir,sizeof(dir)))return "path";
    const int length=std::snprintf(path,sizeof(path),"%s/%s",dir,file);
    if(length<=0 || size_t(length)>=sizeof(path))return "path";
    if(const LoadError error=loadCharacter(path,&slot->data);error!=LoadError::None)return error==LoadError::OutOfMemory?"memory":"load";
    if(!slot->data.bone_count || slot->data.bone_count>kWeaponRigBones)return "skeleton";
    if(!r->loadCharacter(slot->data,dir,&slot->gpu))return "memory";
    releaseCharacterUploadData(&slot->data);
    return nullptr;
}

// The clips in which the left weapon acts: its attacks, its parry and the crossbow states of the left hand.
bool leftHandClip(uint32_t clip) {
    const uint32_t id=clip%10000;
    return (id>=5000 && id<5200) || id==5501 || id==5511 || id==5521;
}
}  // namespace

void syncPlayerWeaponRigs(Actors* A,Renderer* r,uint32_t right,uint32_t left) {
    if(!A->weapon_packs_active)return;
    const uint32_t items[2]={right,left};
    for(unsigned hand=0;hand<2;++hand) {
        auto& slot=A->weapon_rigs[hand];
        const uint16_t want=weaponRigModel(items[hand]);
        const bool retry=slot.model==want && slot.wait && !--slot.countdown;
        if(slot.model==want && !retry)continue;
        if(slot.model && !retry) {
            // The previous frame may still draw it: freed after the next beginFrame.
            logf("player weapon rig model=%u hand=%u event=release",unsigned(slot.model),hand);
            if(A->weapon_rigs_pending<2) {
                auto& released=A->weapon_rigs_released[A->weapon_rigs_pending++];
                released=slot;
                if(released.gpu.data)released.gpu.data=&released.data;  // not the live slot: freeCharacter counts its textures
            } else {r->waitIdle();freeRig(r,slot);}
            slot=WeaponRigSlot();
        }
        if(!want)continue;
        const uint64_t started=ticks();
        // As the class packs: out of memory it is tried again after a wait that doubles, any other failure stands until the
        // hand changes.
        using Packs=WeaponPackResidency;
        const uint32_t wait=std::min(slot.wait?slot.wait*2u:Packs::kOomRetryWait,Packs::kOomRetryMaxWait);
        if(retry && slot.refused) {
            // The block its vertices need, first: without one the file is not read again.
            uint8_t* room=r->allocCharacterVertices(slot.refused);
            r->freeCharacterVertices(room);
            if(!room){slot.wait=slot.countdown=uint16_t(wait);continue;}
        }
        const char* why=loadRig(r,A->weapon_packs.packDir(),want,&slot);
        const uint32_t vertices=slot.data.vdat_size;
        if(why)freeRig(r,slot);
        slot.model=want;
        slot.refused=why?vertices:0;
        slot.wait=slot.countdown=why && !std::strcmp(why,"memory")?uint16_t(wait):uint16_t(0);
        logf("player weapon rig model=%u hand=%u event=load result=%s wait=%u bytes=%lu gpu=%lu clips=%lu ms=%.2f linear_free=%lu",
             unsigned(want),hand,why?why:"ok",unsigned(slot.wait),(unsigned long)slot.data.size,(unsigned long)slot.gpu.gpu_bytes,
             (unsigned long)slot.data.anim_count,msSince(started),(unsigned long)linearSpaceFree());
    }
}

void releasePlayerWeaponRigs(Actors* A,Renderer* r,bool all) {
    for(int i=0;i<A->weapon_rigs_pending;++i)freeRig(r,A->weapon_rigs_released[i]);
    A->weapon_rigs_pending=0;
    if(all)for(auto& slot:A->weapon_rigs)if(slot.model)freeRig(r,slot);
}

const CharacterData* playerWeaponRig(const Actors* A,uint32_t item,bool left) {
    const auto& slot=A->weapon_rigs[left?1:0];
    return slot.model && slot.model==weaponRigModel(item) && slot.data.bone_count?&slot.data:nullptr;
}

const char* weaponRigRefusal(const Actors* A,uint32_t item,bool left) {
    if(playerWeaponRig(A,item,left))return nullptr;
    return A->weapon_rigs[left?1:0].wait?"weapon-pack-memory":"weapon-pack-loading";
}

int weaponRigHand(const Actors* A,uint32_t item,bool left) {
    return left || heldBow(item)?A->left_hand_bone:A->right_hand_bone;
}

void posePlayerWeaponRigs(Actors* A,uint32_t clip,float time) {
    const uint32_t items[2]={A->player_loadout?A->player_loadout->weapon():0,A->player_loadout?A->player_loadout->shield():0};
    for(unsigned hand=0;hand<2;++hand) {
        auto& slot=A->weapon_rigs[hand];slot.posed=false;
        const CharacterData* rig=playerWeaponRig(A,items[hand],hand==1);
        const int bone=weaponRigHand(A,items[hand],hand==1);
        if(!rig || bone<0)continue;
        const int follow=leftHandClip(clip)==(hand==1)?animationIndex(*rig,clip):-1;
        evaluatePose(*rig,follow>=0?follow:animationIndex(*rig,0),follow>=0?time:0.f,s_rig_model,s_rig_skin);
        const Mat34 held=mul34(A->scratch_model[bone],heldPartFrame());
        for(uint32_t i=0;i<rig->bone_count;++i)slot.skin[i]=mul34(held,s_rig_skin[i]);
        slot.posed=true;
    }
}

WhipPose playerWhipPose(const Actors* A,uint32_t item,bool left,uint32_t clip) {
    WhipPose pose;
    pose.rig=playerWeaponRig(A,item,left);
    if(!pose.rig)return pose;
    pose.animation=animationIndex(*pose.rig,clip);
    if(pose.animation<0)pose.animation=animationIndex(*pose.rig,0);  // as posePlayerWeaponRigs draws it
    pose.hand_bone=weaponRigHand(A,item,left);
    pose.model=s_rig_model;pose.skin=s_rig_skin;
    return pose;
}
}  // namespace ds::runtime
