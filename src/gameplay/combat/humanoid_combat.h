#pragma once
#include "humanoid_profile.h"
#include "../progression/burg_encounter_tables.h"
#include "../progression/map_encounters.h"
#include "../ai/humanoid_motion.h"
#include "engine/anim/character.h"
#include <cstring>
#include <cstdio>
#include <initializer_list>

namespace ds::gameplay {
inline bool sourceHumanoid(uint32_t entity) {return humanoidProfile(entity)!=nullptr;}
inline const burg_encounter::Npc* sourceHumanoidEncounter(uint32_t entity) {
    if(!sourceHumanoid(entity))return nullptr;
    if(people::byKey(entity))return map_encounter::byKey(entity);
    if(entity==6001) {
        static const burg_encounter::Npc npc=[] {
            const auto& profile=*humanoidProfile(6001);
            burg_encounter::Npc n{};n.part="c0000_0002";n.model="n6001";n.entity=n.key=6001;
            n.mask=0xffffffffu;n.souls=1000;n.radius=.35f;n.height=1.7f;n.guard_start=0;n.guard_end=1;
            auto& p=n.profile;p.entity=6001;p.npc=p.think=p.goal=6000;p.hp=float(profile.stats->sourceHp());
            p.eye=20;p.fov=120;p.no_respawn=true;p.stamina=profile.stamina;
            p.stamina_regen=combat_source::kNativeStaminaRegen+profile.regen_add;
            p.guard=profile.shield_guard[0];p.guard_stability=profile.shield_stability;
            for(unsigned i=0;i<7;++i)p.defense[i]=profile.stats->naturalDefense(i<4?0:i-3,profile.humanity);
            float recovery=1;
            for(unsigned a=0;a<profile.armor_count;++a) {
                const auto& armor=profile.armor[a];
                for(unsigned i=0;i<7;++i)p.defense[i]+=armor.defense[i];
                p.poise+=armor.poise;recovery*=1+armor.poise_recovery;
            }
            p.poise_recovery=recovery-1;
            const uint32_t clips[]={233000,233001,233002,233300,234000,234001,234002,234300};
            n.count=sizeof(clips)/sizeof(clips[0]);for(unsigned i=0;i<n.count;++i)n.clips[i]=clips[i];
            return n;
        }();
        return &npc;
    }
    if(entity==6270) {
        static const burg_encounter::Npc npc=[] {
            const auto& profile=*humanoidProfile(6270);
            burg_encounter::Npc n{};n.part="c0000_0018";n.model="n6270";n.entity=n.key=6270;
            n.mask=0xffffffffu;n.souls=1000;n.radius=.35f;n.height=1.7f;n.guard_start=0;n.guard_end=1;
            auto& p=n.profile;p.entity=p.npc=p.think=p.goal=6270;p.hp=float(profile.stats->sourceHp());
            p.eye=20;p.fov=120;p.no_respawn=true;p.stamina=profile.stamina;
            p.stamina_regen=combat_source::kNativeStaminaRegen+profile.regen_add;
            p.guard=profile.shield_guard[0];p.guard_stability=profile.shield_stability;
            for(unsigned i=0;i<7;++i)p.defense[i]=profile.stats->naturalDefense(i<4?0:i-3,profile.humanity);
            float recovery=1;
            for(unsigned a=0;a<profile.armor_count;++a) {
                const auto& armor=profile.armor[a];
                for(unsigned i=0;i<7;++i)p.defense[i]+=armor.defense[i];
                p.poise+=armor.poise;recovery*=1+armor.poise_recovery;
            }
            p.poise_recovery=recovery-1;
            const uint32_t clips[]={233000,233001,233002,233300,234000,234001,234002,234300};
            n.count=sizeof(clips)/sizeof(clips[0]);for(unsigned i=0;i<n.count;++i)n.clips[i]=clips[i];
            return n;
        }();
        return &npc;
    }
    // Reuse the source encounter/CombatWorld capsule contract. c0000's NpcParam
    // has zero body fields; the existing port humanoid capsule is explicit here,
    // not presented as a recovered nonzero NpcParam value.
    static const burg_encounter::Npc npc=[] {
        burg_encounter::Npc n{};n.part="c0000_0003";n.model="n6024";
        n.entity=n.key=6024;n.mask=0xffffffffu;n.souls=1000;
        auto& p=n.profile;p.entity=6024;p.npc=6021;p.think=p.goal=6020;p.hp=793;
        p.eye=20;p.fov=120;p.no_respawn=true;p.stamina=humanoid_source::kStamina;
        p.stamina_regen=combat_source::kNativeStaminaRegen+humanoid_source::kRegenAdd;
        p.guard=humanoid_source::kShieldGuard[0];p.guard_stability=humanoid_source::kShieldStability;
        for(unsigned i=0;i<7;++i)p.defense[i]=humanoid_source::kOscarStats.naturalDefense(i<4?0:i-3,humanoid_source::kHumanity);
        float recovery=1;
        for(const auto& armor:humanoid_source::kArmor) {
            for(unsigned i=0;i<7;++i)p.defense[i]+=armor.defense[i];
            p.poise+=armor.poise;recovery*=1+armor.poise_recovery;
        }
        p.poise_recovery=recovery-1;
        const uint32_t clips[]={233000,233001,233002,233300,234000,234001,234002,234300};
        n.count=sizeof(clips)/sizeof(clips[0]);
        for(unsigned i=0;i<n.count;++i)n.clips[i]=clips[i];
        n.radius=.35f;n.height=1.7f;n.guard_start=0;n.guard_end=1;
        return n;
    }();
    return &npc;
}
inline float sourceHumanoidAttackCost(uint32_t clip,uint32_t entity=6024) {
    if(const auto* p=people::byKey(entity)) {
        const auto* m=p->byClip(clip);
        return m?m->stamina:-1;
    }
    if(entity==6001){for(const auto& motion:solaire_source::kCosts)if(motion.clip==clip)return motion.stamina;return -1;}
    if(entity==6270){for(const auto& motion:crestfallen_source::kCosts)if(motion.clip==clip)return motion.stamina;return -1;}
    for(const auto& motion:humanoid_source::kCosts)if(motion.clip==clip)return motion.stamina;
    return -1;
}
inline bool sourceHumanoidResourceReady(const CharacterData& data,uint32_t entity=6024) {
    // A human of the loaded roster: the clip check of its attack list says what it can do.
    if(people::byKey(entity))return data.bones && data.anims && characterHasEvents(data);
    if(!data.bones || !data.anims || !characterHasEvents(data) || !data.attacks || !data.dummies || !data.hit_volumes || !data.batches)return false;
    int right=-1,left=-1;
    for(unsigned i=0;i<data.bone_count;++i) {
        if(!std::strcmp(data.bones[i].name,"R_Weapon"))right=int(i);
        if(!std::strcmp(data.bones[i].name,"L_Weapon"))left=int(i);
    }
    if(right<0 || left<0)return false;
    for(unsigned ref:{100u,110u,120u,130u}) {
        bool found=false;
        for(unsigned i=0;i<data.dummy_count;++i)
            found|=data.dummies[i].ref_id==int(ref) && data.dummies[i].bone==right;
        if(!found)return false;
    }
    for(uint32_t id:{0u,1u,5u,30u,40u,86u,91u,100u,104u,110u,140u,141u,142u,150u,151u,152u,695u,
                    720u,721u,722u,723u,2000u,6065u,233000u,233001u,233002u,233300u,234000u,234001u,234002u,234300u}) {
        bool found=false;
        for(unsigned i=0;i<data.anim_count;++i)found|=data.anims[i].id==id && data.anims[i].duration>0;
        if(!found)return false;
    }
    bool sword=false,shield=false;
    char sword_name[16];const auto* profile=humanoidProfile(entity);
    if(!profile)return false;
    if(entity==6001)for(uint32_t id:{6000u,6100u,6001u,6101u,6010u,6110u,6011u,6111u,6020u,6120u,6021u,6121u,6030u,6130u,6031u,6131u,6055u,6155u}) {
        bool found=false;for(unsigned i=0;i<data.anim_count;++i)found|=data.anims[i].id==id&&data.anims[i].duration>0;
        if(!found)return false;
    }
    std::snprintf(sword_name,sizeof(sword_name),"WP_A_%04u",unsigned(profile->sword_model));
    for(unsigned i=0;i<data.hit_volume_count;++i) {
        sword|=!std::strcmp(data.hit_volumes[i].name,sword_name) && data.hit_volumes[i].bone==right;
    }
    // A defensive shield is a rigid source mesh, not a sword HITV. The
    // converter binds WP_A_1535 exclusively to L_Weapon; its draw batch survives
    // CPU upload-data release. Do not invent an attack volume for that mesh.
    for(unsigned i=0;i<data.batch_count;++i) {
        const auto& b=data.batches[i];
        shield|=b.palette_count==1 && b.palette[0]==left && b.vertex_count && b.index_count;
    }
    return sword && shield;
}
} // namespace ds::gameplay
