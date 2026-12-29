#include "original_ai.h"
#include "engine/assets/scene_file.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <initializer_list>
#include <algorithm>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include "ds_lua_symbols.h"
}

namespace ds::gameplay {
namespace {
uint32_t u32(const unsigned char* p) {
    return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);
}
bool identifier(const char* p,size_t n) {
    if(!p[0] || !std::memchr(p,0,n) || std::strstr(p,".."))return false;
    for(;*p;++p)if(!((*p>='0'&&*p<='9')||(*p>='A'&&*p<='Z')||(*p>='a'&&*p<='z')||*p=='_'||*p=='-'||*p=='.'))return false;
    return true;
}
bool chunkHeader(const unsigned char* p,size_t n) {
    const unsigned char expected[]={27,'L','u','a',0x50,1,4,8,4,6,8,9,9,8};
    return n>=22 && std::memcmp(p,expected,sizeof(expected))==0;
}
bool validInput(const OriginalAiInput& in) {
    // Native GetDist subtracts the self radius and may be negative on overlap.
    if(!std::isfinite(in.distance)||!std::isfinite(in.distance_y)||!std::isfinite(in.seconds)||
       !std::isfinite(in.health_ratio)||!std::isfinite(in.player_health_ratio)||!std::isfinite(in.target_angle)||in.region_count>8 ||
       (in.distance_xz_known&&!std::isfinite(in.distance_xz)))return false;
    if(in.positions_valid) {
        for(const Vec3* p:{&in.feet,&in.player,&in.home,&in.host,&in.friend_feet})if(!std::isfinite(p->x)||!std::isfinite(p->y)||!std::isfinite(p->z))return false;
        if(!std::isfinite(in.yaw)||!std::isfinite(in.player_yaw))return false;
    }
    return true;
}
}

struct OriginalAi::Impl {
    static constexpr uint32_t kModuleLimit=160,kSymbolLimit=8192;
    struct Record {char archive[32],name[64];uint32_t entry,offset,size,crc;};
    struct Actor {
        uint32_t entity=0,goal=0,think=0,rng=1,seed=1;
        uint32_t script=0;
        int env=-1;
        bool dirty=false,usable=true;
        uint8_t loaded[kModuleLimit]{};
        char prefix[96]{};
        float numbers[16]{},timers[16]{};
        float goal_numbers[16]{},goal_timers[16]{};
        OriginalAiInput in{};
        OriginalGoalPlan plan{};
        const OriginalThink* profile=nullptr;
        const OriginalBinding* binding=nullptr;
        const OriginalGoal* child=nullptr; // the script goal inside the battle goal that is being asked
        uint32_t event_target=0;
        bool dashing=false;
        uint8_t magic=0; // the spell slot of the next cast
        struct Observation {uint8_t type=0;int target=0;uint32_t region=0;float direction=0,angle=0,distance=0;bool inside=false;} observation[32];
    };
    Actor* actors=nullptr;
    uint32_t actor_capacity=0;
    OriginalAiData source_data;
    bool data_loaded=false;
    char data_map[32]{};
    struct Cache {
        uint32_t offset=0;int ref=-1;uint32_t record=0;
        bool constants=false; // sharedConstants: its globals live in shared_env, not in each actor's environment
        bool shared=false;    // and are there already
    } cache[kModuleLimit];
    // The source's tables of numbers (GOAL_*, AI_*: about 630 globals of every actor) exist once, in shared_env.
    // An actor's environment falls back to it, and shared_env to globalIndex; a script's own write stays its own.
    int shared_env=-1,environment_meta=-1;
    uint32_t sharing=0;
    struct Symbol {const char* name=nullptr;uint16_t module=0;} symbols[kSymbolLimit];
    uint32_t symbol_count=0;
    char prepared_map[32]{};
    bool symbol_overflow=false;
    FILE* file=nullptr;
    Record* index=nullptr;
    uint32_t count=0,actor_count=0,cache_count=0;
    lua_State* L=nullptr;
    Actor* active=nullptr;
    char error[192]{};
    const unsigned char* compiling=nullptr;
    uint32_t compiling_size=0;
    const char* compiling_name=nullptr;
    int compiled_ref=-1;
    const void* goal_table=nullptr;

    // Garbage accounting in KiB, the units of the Lua 5.0 API. armed_kb is the threshold
    // this adapter last left; Lua replaces it whenever it collects by itself.
    int budget_kb=0,armed_kb=-1,live_kb=0;
    uint32_t source_calls=0,collections=0;

    int allowance()const {return budget_kb?budget_kb:64;}
    void boundGarbageGrowth(bool collect,int allowance_kb) {
        // Lua 5.0 normally doubles its post-collection threshold. The retained
        // source prototypes/environments occupy about 2.3 MiB in Burg; that
        // default permits as much garbage again on a nearly full Old 3DS normal
        // heap. Collect when asked or when garbage above the heap that survived
        // the last collection reached the allowance, then re-arm the existing
        // collector at that bound. The bound is fixed between collections, so
        // it cannot creep forward with every small decision. Without a budget
        // the threshold is only ever lowered, as before; a budget may also
        // raise one armed earlier with a smaller allowance.
        const int threshold=lua_getgcthreshold(L);
        if(armed_kb>=0&&threshold!=armed_kb){live_kb=threshold/2;++collections;} // 2*survivors after a collection
        if(collect||lua_getgccount(L)-live_kb>=allowance_kb) {
            lua_setgcthreshold(L,0);live_kb=lua_getgccount(L);++collections;
        }
        const int target=live_kb+allowance_kb,armed=lua_getgcthreshold(L);
        if(armed>target||(budget_kb&&armed<target))lua_setgcthreshold(L,target);
        armed_kb=lua_getgcthreshold(L);
    }
    // At a protected source-call return, after the Lua stack is restored and no
    // actor is active. Without a budget every call ends with a full collection,
    // which walks the whole VM: about 40 ms on an Old 3DS with the Burg roster.
    void afterSourceCall() {
        ++source_calls;
        boundGarbageGrowth(!budget_kb,allowance());
    }

    static Impl* self(lua_State* l) {return static_cast<Impl*>(lua_touserdata(l,lua_upvalueindex(1)));}
    static int missing(lua_State* l) {
        // Bind once; the method still fails unless a native implementation or a real world
        // provider handles it. No neutral-value stubs are manufactured for unknown APIs.
        auto* s=self(l);lua_pushvalue(l,2);lua_pushlightuserdata(l,s);lua_pushvalue(l,2);
        lua_pushcclosure(l,native,2);lua_pushvalue(l,-1);lua_insert(l,-3);lua_rawset(l,1);return 1;
    }
    static constexpr uint32_t kScriptGoals=10000;  // from here on goals are of the maps' scripts, below native or common
    static void goalKey(char (&key)[24],uint32_t id) {std::snprintf(key,sizeof(key),"#goal%lu",(unsigned long)id);}
    static int registration(lua_State* l) {
        auto* s=self(l);
        if(s->active && lua_isnumber(l,1) && uint32_t(lua_tonumber(l,1))==s->active->goal) {
            const char* p=luaL_checkstring(l,2);
            if(std::strlen(p)>=sizeof(s->active->prefix))return luaL_error(l,"AI goal name too long");
            std::strcpy(s->active->prefix,p);
        } else if(s->active && s->active->env>=0 && lua_isnumber(l,1) && lua_tonumber(l,1)>=kScriptGoals && lua_isstring(l,2)) {
            // A goal of its own inside the battle goal: its functions are found by this name when it is queued.
            char key[24];goalKey(key,uint32_t(lua_tonumber(l,1)));
            lua_getref(l,s->active->env);lua_pushstring(l,key);lua_pushvalue(l,2);lua_rawset(l,-3);lua_pop(l,1);
        }
        return 0;
    }
    static int registrationHint(lua_State*) {return 0;} // engine scheduling hints; adapter owns scheduling
    static void budget(lua_State* l,lua_Debug*) {luaL_error(l,"AI instruction budget exceeded");}
    static constexpr int kFriend=10;   // TARGET_FRI_0
    static constexpr int kMovePoint=103; // POINT_MOVE_POINT: where its route leads now
    bool targetPoint(const Actor& a,int target,const OriginalAiInput& in,Vec3& p)const {
        if(in.positions_valid) {
            if(target==-1){p=in.feet;return true;}
            if(target==21&&in.escort){p=in.host;return true;}
            if(target==kFriend){p=in.friend_feet;return in.friend_known;}
            if(target==0||target==21){p=in.player;return true;}
            if(target==kMovePoint){p=in.home;return in.on_route;}
            if(target==100||target==111){p=in.home;return true;}
        }
        if((target==100||target==111)&&a.binding){p=Vec3(a.binding->position[0],a.binding->position[1],a.binding->position[2]);return true;}
        return target==102&&a.event_target&&source_data.point(a.event_target,p);
    }
    bool observed(Actor& a,unsigned i,bool& value) {
        const auto& o=a.observation[i];
        if(o.type==1) {
            Vec3 p;if(!targetPoint(a,o.target,a.in,p))return false;
            return source_data.contains(o.region,p,value);
        }
        if(o.type==2 && o.target==kFriend) {
            Vec3 p;value=targetPoint(a,kFriend,a.in,p) && a.in.friend_distance<=o.distance;
            if(value) {
                const Vec3 to=p-a.in.feet;
                const float angle=std::remainder(std::atan2(to.x,to.z)-a.in.yaw,6.28318530718f);
                value=std::fabs(std::remainder(angle-o.direction,6.28318530718f))<=o.angle*0.00872664626f;
            }
            return true;
        }
        if(o.type==2) {
            value=a.in.distance<=o.distance && std::fabs(std::remainder(a.in.target_angle-o.direction,6.28318530718f))<=o.angle*0.00872664626f;return true;
        }
        if(o.type==3){value=((a.in.observe_mask>>i)&1) || (i<3 && a.in.observe[i]);return true;}
        return false;
    }
    int owner(const char* name)const {
        int best=-1;unsigned rank=0;
        // prepareMap sorts immutable exports once. Reset/prewarm visits hundreds of
        // global references per actor; scanning every export for each reference
        // makes respawn unnecessarily quadratic in the source symbol count.
        uint32_t first=0,last=symbol_count;
        while(first<last) {
            const uint32_t middle=first+(last-first)/2;
            if(std::strcmp(symbols[middle].name,name)<0)first=middle+1;
            else last=middle;
        }
        for(uint32_t i=first;i<symbol_count&&!std::strcmp(name,symbols[i].name);++i) {
            const auto module=symbols[i].module;const auto& r=index[cache[module].record];
            const bool selected=active && r.offset==index[active->script].offset;
            const unsigned candidate=(selected?3000000u:!std::strcmp(r.archive,prepared_map)?2000000u:1000000u)+r.entry;
            if(best<0||candidate>=rank){best=module;rank=candidate;}
        }
        return best;
    }
    static int globalIndex(lua_State* l) {
        auto* s=self(l);const char* name=lua_tostring(l,2);
        lua_pushvalue(l,2);lua_rawget(l,LUA_GLOBALSINDEX);
        if(!lua_isnil(l,-1)||!name)return 1;
        lua_pop(l,1);
        const int module=s->owner(name);
        if(module>=0 && s->active && !s->active->loaded[module]) {
            if(!s->module(uint32_t(module),false))return luaL_error(l,"AI module dependency: %s",s->error);
        }
        // `l`'s first argument is shared_env; the module above wrote into the actor's environment or into it.
        if(s->active && s->active->env>=0) {
            lua_getref(l,s->active->env);lua_pushvalue(l,2);lua_rawget(l,-2);
            if(!lua_isnil(l,-1))return 1;
        }
        lua_pushvalue(l,2);lua_rawget(l,1);return 1;
    }
    static int native(lua_State* l) {
        Impl* s=self(l);Actor* a=s->active;
        if(!a)return luaL_error(l,"AI call without actor");
        const char* method=lua_tostring(l,lua_upvalueindex(2));
        const bool goal=lua_topointer(l,1)==s->goal_table;
        auto number=[&](int i){const float v=float(luaL_checknumber(l,i));if(!std::isfinite(v))luaL_error(l,"nonfinite native AI argument");return v;};
        auto push=[&](double v){lua_pushnumber(l,v);return 1;};
        auto boolean=[&](bool v){lua_pushboolean(l,v);return 1;};
        auto slot=[&](){const int i=luaL_checkint(l,2);if(i<0||i>=16)luaL_error(l,"AI state slot out of bounds");return i;};
        if(!std::strcmp(method,"GetRandam_Int") || !std::strcmp(method,"GetRandam_Float")) {
            const double lo=number(2),hi=number(3);
            const bool whole=!std::strcmp(method,"GetRandam_Int");
            if(!std::isfinite(lo)||!std::isfinite(hi)||(hi<lo&&!whole)||std::fabs(hi-lo)>10000000)return luaL_error(l,"invalid AI random interval");
            a->rng=a->rng*1664525u+1013904223u;
            const uint32_t r=a->rng>>8;
            // Native 0x5B1CD0: lo+int((hi-lo+1)*random), so an empty interval (odds that add up to 0) gives its lower end.
            if(hi<lo)return push(lo+std::trunc((hi-lo+1)*(double(r)/16777216.0)));
            return push(!std::strcmp(method,"GetRandam_Int") ? lo+r%uint32_t(hi-lo+1) : lo+(hi-lo)*(double(r)/16777215.0));
        }
        if(!std::strcmp(method,"GetDist")) {
            const int target=luaL_checkint(l,2);
            if(target==21&&a->in.escort)return push(a->in.host_distance);
            if(target==kFriend)return push(a->in.friend_known?a->in.friend_distance:-1);  // native 0x5B2A30: nobody is -1
            if(target!=0) {
                Vec3 p;if(!s->targetPoint(*a,target,a->in,p)||!a->in.positions_valid)return luaL_error(l,"unsupported AI distance target");
                return push(length(p-a->in.feet));
            }
            return push(a->in.distance);
        }
        if(!std::strcmp(method,"GetDistXZ"))return push(a->in.distance_xz_known?a->in.distance_xz:a->in.distance);
        if(!std::strcmp(method,"GetDistY"))return push(std::fabs(a->in.distance_y));
        if(!std::strcmp(method,"GetDistAtoB")) {
            Vec3 first,second;
            if(!s->targetPoint(*a,luaL_checkint(l,2),a->in,first)||!s->targetPoint(*a,luaL_checkint(l,3),a->in,second))return luaL_error(l,"AI target positions unavailable");
            return push(length(second-first));
        }
        if(!std::strcmp(method,"GetDistYSigned"))return push(a->in.distance_y);
        if(!std::strcmp(method,"GetHpRate")) {
            const int target=luaL_checkint(l,2);
            if(target!=-1&&target!=0&&target!=21)return luaL_error(l,"unsupported HP target");
            if(target==21&&a->in.escort)return push(a->in.host_health_ratio);
            return push(target==-1?a->in.health_ratio:a->in.player_health_ratio);
        }
        if(!std::strcmp(method,"GetEventRequest")) {
            const int slot=lua_isnumber(l,2)?int(lua_tonumber(l,2)):0;
            return push(slot>=0 && slot<int(a->in.event_request.size())?a->in.event_request[slot]:0);
        }
        if(!std::strcmp(method,"GetPartsDmg")) {
            // Native 0x5B13F0: what the event script last told it in that slot (AICommand), 10: lost, 20: for good. The
            // hand-written fights say themselves which of their parts are gone.
            const int part=luaL_checkint(l,2);
            const bool asked=part>=0 && part<int(a->in.event_request.size());
            const int told=asked?a->in.event_request[part]:0;
            const bool gone=part>=0 && part<8 && (a->in.known_parts&a->in.broken_parts&(1u<<part));
            lua_getref(l,a->env);
            lua_pushstring(l,told==20 || gone?"PARTS_DMG_FINAL":told==10?"PARTS_DMG_LV1":"PARTS_DMG_NONE");
            lua_gettable(l,-2);
            if(!lua_isnumber(l,-1))return luaL_error(l,"source part enum unavailable");
            return 1;
        }
        if(!std::strcmp(method,"GetNpcThinkParamID"))return push(a->think);
        if(!std::strcmp(method,"GetNumber"))return push((goal?a->goal_numbers:a->numbers)[slot()]);
        if(!std::strcmp(method,"SetNumber")){(goal?a->goal_numbers:a->numbers)[slot()]=number(3);return 0;}
        if(!std::strcmp(method,"SetTimer")){(goal?a->goal_timers:a->timers)[slot()]=a->in.seconds+number(3);return 0;}
        if(!std::strcmp(method,"GetTimer"))return push(std::fmax(0.0f,(goal?a->goal_timers:a->timers)[slot()]-a->in.seconds));
        if(!std::strcmp(method,"IsFinishTimer"))return boolean(a->in.seconds>=(goal?a->goal_timers:a->timers)[slot()]);
        if(!std::strcmp(method,"GetBattleGoalId"))return push(a->goal);
        if(!std::strcmp(method,"GetSubGoalNum"))return push((a->plan.cleared?0:a->in.subgoal_count)+a->plan.count);
        if(!std::strcmp(method,"GetLastSubGoalResult"))return push(a->in.last_goal_result);
        if(goal && a->child && !std::strcmp(method,"GetLife"))return push(a->child->life);
        if(goal && a->child && !std::strcmp(method,"GetParam")) {
            const int i=luaL_checkint(l,2);const auto& g=*a->child;
            if(i<0||i>=g.count||(g.nil_mask>>i&1)){lua_pushnil(l);return 1;}
            return g.boolean_mask>>i&1?boolean(g.params[i]!=0):push(g.params[i]);
        }
        if(!std::strcmp(method,"IsExistParam"))return boolean(false); // battle-root has no explicit parameters
        if(!std::strcmp(method,"GetParam")){lua_pushnil(l);return 1;}
        if(!std::strcmp(method,"IsTargetGuard"))return boolean(a->in.target_guarding);
        if(!std::strcmp(method,"ChangeEquipMagic")) {
            const int choice=luaL_checkint(l,2);
            if(choice<0||choice>6)return luaL_error(l,"AI spell slot out of bounds");
            a->magic=uint8_t(choice);return 0;
        }
        if(!std::strcmp(method,"ChangeEquipItem"))return 0; // using it (NPC_ATK_Item) is what the port refuses
        if(!std::strcmp(method,"GetMp"))return push(0);      // CharaInitParam.baseMp of every character
        // No poison, toxin or curse reaches a character of this port.
        if(!std::strcmp(method,"HasSpecialEffectAttribute"))return boolean(false);
        if(!std::strcmp(method,"IsBothHandMode")) {
            const int target=lua_gettop(l)>1?luaL_checkint(l,2):-1;
            if(!a->in.equipment_valid||(target!=-1&&target!=0))return luaL_error(l,"AI equipment state unavailable");
            return boolean(a->in.two_handed[target==0?1:0]);
        }
        if(!std::strcmp(method,"GetEquipWeaponIndex")) {
            const int arm=luaL_checkint(l,2);
            if(!a->in.equipment_valid||arm<0||arm>1)return luaL_error(l,"AI equipment selection unavailable");
            return push(a->in.weapon_slot[arm]);
        }
        if(!std::strcmp(method,"GetWepCateRight")) {
            if(a->in.category_right>=0)return push(a->in.category_right);
            if(!a->binding||a->binding->category_right<0)return luaL_error(l,"source NPC weapon category unavailable");
            return push(a->binding->category_right);
        }
        if(!std::strcmp(method,"HasSpecialEffectId")) {
            const int target=luaL_checkint(l,2),id=luaL_checkint(l,3);
            // Of the one it fights: what its clips and the script gave it. The player gets none of the effects asked for.
            if(target==0)return boolean(a->in.target_effects.has(uint32_t(id)));
            if(target!=-1||!a->binding)return luaL_error(l,"source status effects unavailable");
            for(uint32_t effect:a->in.effect_group)if(effect && effect==uint32_t(id))
                return boolean(effect==a->in.active_group_effect);
            for(uint32_t i=0;i<a->in.stance_count;++i)if(a->in.stances[i].effect==uint32_t(id))
                return boolean(uint32_t(id)==a->in.stance||(a->in.stances[i].flags&dsf::kStanceWet)); // it carries that one, asleep or not
            for(int effect:a->binding->effects)if(effect>0&&effect==id)return boolean(true);
            return boolean(a->in.effects.has(uint32_t(id)));
        }
        // Native 0x5B31E0 -> 0x403D30: it carries the effect, and the effect does nothing now. Here only the effects of a
        // wet floor (SpEffectParam.stateInfo 122, 0x408430) fall asleep; every other one is awake, so its owner fights on.
        if(!std::strcmp(method,"IsSleepSpecialEffectId")) {
            if(luaL_checkint(l,2)!=-1)return luaL_error(l,"source status effects unavailable");
            const uint32_t id=uint32_t(luaL_checkint(l,3));
            for(uint32_t i=0;i<a->in.stance_count;++i)if(a->in.stances[i].effect==id&&(a->in.stances[i].flags&dsf::kStanceWet))
                return boolean(id!=a->in.stance);
            return boolean(false);
        }
        if(!std::strcmp(method,"PrintText"))return 0;        // 0x5B3F80: text for the developers
        if(!std::strcmp(method,"KickLuaCall"))return 0;      // 0x5B1360 wakes proxy:LuaCall listeners; no map script has one
        if(!std::strcmp(method,"GetDist_Point")) {           // 0x5B2DF0: from its own body to the point, -1 without one
            Vec3 p;
            if(!a->in.positions_valid||!s->targetPoint(*a,luaL_checkint(l,2),a->in,p))return push(-1);
            return push(length(p-a->in.feet)-(a->binding&&a->binding->radius>0?a->binding->radius:0));
        }
        if(!std::strcmp(method,"IsRideEdgeFlag")||!std::strcmp(method,"IsRideLargeSpaceFlag")) {
            const int target=luaL_checkint(l,2),index=target==0?1:0;
            if(target!=-1&&target!=0)return luaL_error(l,"invalid AI NVM target");
            // Native 5c5560 -> 604260 returns false for an absent NVM polygon
            // (index -1); it is a supported negative query, not a missing API.
            return boolean(a->in.nav_valid[index] &&
                (a->in.nav_flags[index]&(!std::strcmp(method,"IsRideEdgeFlag")?0x0100:0x0200))!=0);
        }
        if(!std::strcmp(method,"IsInsideTarget")) {
            const int target=luaL_checkint(l,2),dir=luaL_checkint(l,3);const float width=number(4);
            if(dir<0||dir>4||width<0||width>360)return luaL_error(l,"unsupported directional target test");
            float angle=a->in.target_angle;
            if(target==kFriend && !a->in.friend_known)return boolean(false);
            if(target!=0) {
                Vec3 point;
                if(!a->in.positions_valid||!s->targetPoint(*a,target,a->in,point))
                    return luaL_error(l,"directional target position unavailable");
                const Vec3 delta=point-a->in.feet;
                angle=std::remainder(std::atan2(delta.x,delta.z)-a->in.yaw,6.28318530718f);
            }
            const float centre=dir==2?3.14159265359f:dir==3?-1.57079632679f:dir==4?1.57079632679f:0;
            return boolean(std::fabs(std::remainder(angle-centre,6.28318530718f))<=width*0.00872664626f);
        }
        if(!std::strcmp(method,"SetEventMoveTarget")){a->event_target=uint32_t(number(2));return 0;}
        if(!std::strcmp(method,"StartDash")||!std::strcmp(method,"EndDash")) {
            a->dashing=!std::strcmp(method,"StartDash");return 0;
        }
        if(!std::strcmp(method,"GetDistParam")) {
            const int i=-luaL_checkint(l,2)-1;
            if(!a->profile||i<0||i>=4)return luaL_error(l,"source think distance unavailable");
            return push(a->profile->distance[i]);
        }
        if(!std::strcmp(method,"GetMovePointEffectRange")) {
            if(!a->in.positions_valid)return luaL_error(l,"AI home transform unavailable");
            return push(length(a->in.feet-a->in.home));
        }
        if(!std::strcmp(method,"IsBattleState"))return boolean(a->in.battle_state==2);
        if(!std::strcmp(method,"IsCautionState"))return boolean(a->in.battle_state==1);
        if(!std::strcmp(method,"IsFindState"))return boolean(a->in.battle_state==0);
        if(!std::strcmp(method,"IsChangeState"))return boolean(a->in.state_changed);
        if(!std::strcmp(method,"IsSearchTarget"))return boolean(a->in.battle_state!=0);
        if(!std::strcmp(method,"LastPathFindingIsFailed")||!std::strcmp(method,"CannotMove"))return boolean(a->in.path_failed);
        if(!std::strcmp(method,"GetEzStateAnimId"))return push(a->in.animation);
        if(!std::strcmp(method,"IsFinishAttack"))return boolean(a->in.attack_finished);
        if(!std::strcmp(method,"IsStartAttack"))return boolean(a->in.attacking);
        if(!std::strcmp(method,"IsHitAttack"))return boolean(a->in.hit_attack);
        if(!std::strcmp(method,"IsEnableComboAttack"))return boolean(a->in.can_combo);
        if(!std::strcmp(method,"IsEnableCancelMove"))return boolean(a->in.can_move_cancel);
        if(!std::strcmp(method,"IsLadderAct"))return boolean(false); // existing walk-only agents never use ladders
        if(!std::strcmp(method,"GetTeamOrder"))return push(a->in.role);
        if(!std::strcmp(method,"GetExcelParam")) {
            const int id=luaL_checkint(l,2);
            if(a->profile&&id>0&&id<=23&&(a->profile->excel_mask&(1u<<(id-1))))return push(a->profile->excel[id-1]);
            lua_getref(l,a->env);lua_pushstring(l,"AI_EXCEL_THINK_PARAM_TYPE__thinkAttr_doAdmirer");lua_gettable(l,-2);
            const bool known=lua_isnumber(l,-1)&&number(2)==float(lua_tonumber(l,-1));lua_pop(l,2);
            if(!known)return luaL_error(l,"unsupported NpcThink Excel parameter");
            return push(a->in.admirer?1:0); // NpcThinkParam; role ownership stays with NpcAttackGroup
        }
        if(!std::strcmp(method,"GetTeamRecordCount"))return push(a->in.friends);
        if(!std::strcmp(method,"DbgGetForceActIdx"))return push(0);
        if(!std::strcmp(method,"DbgSetLastActIdx")){a->plan.action=luaL_checkint(l,2);return 0;}
        if(!std::strcmp(method,"IsInterupt")) {
            const int bit=luaL_checkint(l,2);return boolean(bit>=0&&bit<32&&(a->in.interrupts&(1u<<bit)));
        }
        if(!std::strcmp(method,"IsInsideObserve")) {
            const int i=luaL_checkint(l,2);bool inside=false;
            if(i<0||i>=32||!s->observed(*a,unsigned(i),inside))return luaL_error(l,"AI observation unavailable");
            return boolean(inside);
        }
        if(!std::strcmp(method,"IsInsideTargetRegion")) {
            const uint32_t id=uint32_t(number(3));
            Vec3 p;bool inside=false;
            if(s->targetPoint(*a,luaL_checkint(l,2),a->in,p)&&s->source_data.contains(id,p,inside))return boolean(inside);
            for(uint8_t i=0;i<a->in.region_count;++i)if(a->in.regions[i]==id)return boolean(true);
            return boolean(false);
        }
        if(!std::strcmp(method,"IsInsideMsbRegion")) {
            // Gargoyle 535000 OnIf step safety. HYPOTHESIS (not native-verified): the point
            // `distance` metres from the target along AI_DIR_TYPE (centres as IsInsideTarget)
            // is tested against the MSB region. Only the owner's own yaw is known here.
            const int target=luaL_checkint(l,2),dir=luaL_checkint(l,3);const float distance=number(4);
            const uint32_t id=uint32_t(number(5));
            if(dir<0||dir>4||!(distance>=0&&distance<=100)||(dir!=0&&target!=-1))
                return luaL_error(l,"unsupported MSB region test");
            Vec3 p;bool inside=false;
            if(!a->in.positions_valid||!s->targetPoint(*a,target,a->in,p))return luaL_error(l,"MSB region target unavailable");
            if(dir) {
                const float angle=a->in.yaw+(dir==2?3.14159265359f:dir==3?-1.57079632679f:dir==4?1.57079632679f:0);
                p.x+=std::sin(angle)*distance;p.z+=std::cos(angle)*distance;
            }
            if(!s->source_data.contains(id,p,inside))return luaL_error(l,"MSB region unavailable");
            return boolean(inside);
        }
        if(!std::strcmp(method,"AddObserveChrDmySphere") || !std::strcmp(method,"AddObserveRegion")) {
            const int i=luaL_checkint(l,2);if(i<0||i>=32)return luaL_error(l,"AI observation capacity exceeded");
            auto& o=a->observation[i];o.type=!std::strcmp(method,"AddObserveRegion")?1:3;
            o.target=luaL_checkint(l,3);o.region=uint32_t(number(4)); // the region, or the owner's dummy
            if(o.type==3)o.distance=number(5);
            return 0;
        }
        if(!std::strcmp(method,"AddObserveArea")) {
            const int i=luaL_checkint(l,2);if(i<0||i>=32)return luaL_error(l,"AI observation capacity exceeded");
            auto& o=a->observation[i];o.type=2;o.target=luaL_checkint(l,3);
            const int dir=luaL_checkint(l,5);o.direction=dir==2?3.14159265359f:dir==3?-1.57079632679f:dir==4?1.57079632679f:0;
            o.angle=number(6);o.distance=number(7);return 0;
        }
        if(!std::strcmp(method,"Replaning")){a->plan.replan=true;return 0;}
        if(!std::strcmp(method,"ClearSubGoal")){a->plan={};a->plan.cleared=true;return 0;}
        if(!std::strcmp(method,"AddSubGoal")||!std::strcmp(method,"AddSubGoal_Front")) {
            if(a->plan.count>=24)return luaL_error(l,"AI goal queue full");
            const bool front=!std::strcmp(method,"AddSubGoal_Front");
            if(front){
                for(int i=a->plan.count;i>0;--i)a->plan.goals[i]=a->plan.goals[i-1];
                ++a->plan.front_count;
            }
            auto& g=a->plan.goals[front?0:a->plan.count];g={};++a->plan.count;
            g.id=uint32_t(number(2));g.life=number(3);
            g.dash=a->dashing;
            g.event_target=a->event_target;
            if(!std::isfinite(g.life)||(g.life<0&&g.life!=-1)||lua_gettop(l)>15)return luaL_error(l,"invalid AI goal arguments");
            g.count=uint8_t(lua_gettop(l)-3);
            for(uint8_t i=0;i<g.count;++i) {
                if(lua_isboolean(l,4+i)){g.params[i]=float(lua_toboolean(l,4+i));g.boolean_mask|=1u<<i;}
                else if(lua_isnil(l,4+i)){g.params[i]=0;g.nil_mask|=1u<<i;}
                else g.params[i]=number(4+i);
                if(!std::isfinite(g.params[i]))return luaL_error(l,"nonfinite AI goal argument");
            }
            lua_pushvalue(l,1);return 1;
        }
        OriginalAiCall call;call.method=method;
        if(lua_gettop(l)>17)return luaL_error(l,"native AI argument capacity exceeded");
        call.count=uint8_t(lua_gettop(l)-1);
        for(uint8_t i=0;i<call.count;++i) {
            auto& v=call.args[i];const int n=2+i;
            if(lua_isboolean(l,n)){v.type=OriginalAiValue::Type::Boolean;v.number=lua_toboolean(l,n);}
            else if(lua_isnumber(l,n)){v.type=OriginalAiValue::Type::Number;v.number=lua_tonumber(l,n);}
            else if(lua_isstring(l,n)){v.type=OriginalAiValue::Type::String;v.string=lua_tostring(l,n);}
            else if(!lua_isnil(l,n))return luaL_error(l,"unsupported native AI argument type");
        }
        if(a->in.world_query&&a->in.world_query(a->in.world_context,call)) {
            const auto& v=call.result;
            if(v.type==OriginalAiValue::Type::Boolean)return boolean(v.number!=0);
            if(v.type==OriginalAiValue::Type::Number&&std::isfinite(v.number))return push(v.number);
            if(v.type==OriginalAiValue::Type::String){lua_pushstring(l,v.string?v.string:"");return 1;}
            if(v.type==OriginalAiValue::Type::Nil)return 0;
        }
        return luaL_error(l,"unimplemented native AI call: %s",method);
    }
    void function(const char* name,lua_CFunction f) {
        lua_pushlightuserdata(L,this);lua_pushcclosure(L,f,1);lua_setglobal(L,name);
    }
    static int setup(lua_State* l) {
        auto* s=static_cast<Impl*>(lua_touserdata(l,1));
        luaopen_base(l);lua_settop(l,1);luaopen_table(l);lua_settop(l,1);luaopen_math(l);lua_settop(l,1);
        // There is no script-owned filesystem, process, module loading, coroutine or debug API.
        for(const char* n: {"dofile","loadfile","loadstring","require","print","collectgarbage","newproxy","coroutine"}) {
            lua_pushnil(l);lua_setglobal(l,n);
        }
        s->function("REGISTER_GOAL",registration);
        s->function("REGISTER_LOGIC_FUNC",registrationHint);
        for(const char* n: {"REGISTER_GOAL_NO_UPDATE","REGISTER_GOAL_NO_INTERUPT","REGISTER_GOAL_UPDATE_TIME","REGISTER_DBG_GOAL_PARAM"})
            s->function(n,registrationHint);
        lua_newtable(l);
        for(const char* n: {"GetDist","GetDistYSigned","GetHpRate","GetEventRequest","GetNpcThinkParamID",
            "GetRandam_Int","GetRandam_Float","GetNumber","SetNumber","SetTimer","GetTimer","IsFinishTimer",
            "IsTargetGuard","IsLadderAct","GetTeamOrder","GetExcelParam","GetTeamRecordCount",
            "DbgGetForceActIdx","DbgSetLastActIdx","IsInterupt","IsInsideObserve","IsInsideTargetRegion",
            "AddObserveChrDmySphere","AddObserveRegion","ClearSubGoal","AddSubGoal"}) {
            lua_pushstring(l,n);lua_pushlightuserdata(l,s);lua_pushstring(l,n);lua_pushcclosure(l,native,2);lua_settable(l,-3);
        }
        lua_newtable(l);lua_pushstring(l,"__index");lua_pushlightuserdata(l,s);lua_pushcclosure(l,missing,1);lua_settable(l,-3);lua_setmetatable(l,-2);
        lua_setglobal(l,"__native_ai");
        lua_newtable(l);s->goal_table=lua_topointer(l,-1);
        lua_newtable(l);lua_pushstring(l,"__index");lua_pushlightuserdata(l,s);lua_pushcclosure(l,missing,1);lua_settable(l,-3);lua_setmetatable(l,-2);
        lua_setglobal(l,"__native_goal");
        lua_newtable(l);
        lua_newtable(l);lua_pushstring(l,"__index");lua_pushlightuserdata(l,s);lua_pushcclosure(l,globalIndex,1);lua_settable(l,-3);lua_setmetatable(l,-2);
        lua_newtable(l);lua_pushstring(l,"__index");lua_pushvalue(l,-3);lua_settable(l,-3);
        s->environment_meta=luaL_ref(l,LUA_REGISTRYINDEX);s->shared_env=luaL_ref(l,LUA_REGISTRYINDEX);
        return 0;
    }
    bool status(int code) {
        if(!code)return true;
        std::snprintf(error,sizeof(error),"%s",lua_tostring(L,-1) ? lua_tostring(L,-1) : "Lua failure");lua_pop(L,1);return false;
    }
    int find(const char* map,const char* name)const {
        for(uint32_t i=0;i<count;++i)if(!std::strcmp(map,index[i].archive)&&!std::strcmp(name,index[i].name))return int(i);
        return -1;
    }
    static int compileProtected(lua_State* l) {
        auto* s=static_cast<Impl*>(lua_touserdata(l,1));
        if(luaL_loadbuffer(l,reinterpret_cast<const char*>(s->compiling),s->compiling_size,s->compiling_name))return lua_error(l);
        s->compiled_ref=luaL_ref(l,LUA_REGISTRYINDEX);return 0;
    }
    static int environmentProtected(lua_State* l) {
        auto* s=static_cast<Impl*>(lua_touserdata(l,1));
        if(s->active->env>=0) {
            // Reset invalidates every script global. Reuse its table capacity:
            // retaining the old environment while prewarming a second one can
            // exhaust Old3DS normal heap at a bonfire/death reset. No source
            // function from this actor may survive; other actor tables and the
            // shared immutable bytecode prototypes remain independently owned.
            lua_getref(l,s->active->env);lua_pushnil(l);
            while(lua_next(l,-2)) {
                lua_pop(l,1);lua_pushvalue(l,-1);lua_pushnil(l);lua_rawset(l,-4);
            }
            lua_pushstring(l,"_G");lua_pushvalue(l,-2);lua_rawset(l,-3);
            s->boundGarbageGrowth(true,s->allowance());
            return 0;
        }
        lua_newtable(l);lua_pushstring(l,"_G");lua_pushvalue(l,-2);lua_rawset(l,-3);
        lua_getref(l,s->environment_meta);lua_setmetatable(l,-2);s->active->env=luaL_ref(l,LUA_REGISTRYINDEX);return 0;
    }
    static void exported(void* user,const char* name,int written) {
        auto* s=static_cast<Impl*>(user);if(!written)return;
        if(s->symbol_count>=kSymbolLimit){s->symbol_overflow=true;return;}
        s->symbols[s->symbol_count++]={name,uint16_t(s->cache_count-1)};
    }
    int compile(uint32_t n,bool collect=true) {
        const auto& r=index[n];
        for(uint32_t i=0;i<cache_count;++i)if(cache[i].offset==r.offset)return cache[i].ref;
        if(cache_count>=kModuleLimit){std::strcpy(error,"AI chunk cache full");return -1;}
        auto* data=static_cast<unsigned char*>(std::malloc(r.size));
        if(!data){std::snprintf(error,sizeof(error),"AI chunk buffer allocation failed bytes=%lu script=%.48s",(unsigned long)r.size,r.name);return -1;}
        const bool read=std::fseek(file,r.offset,SEEK_SET)==0&&std::fread(data,1,r.size,file)==r.size;
        if(!read || ds::crc32(data,r.size)!=r.crc || !chunkHeader(data,r.size)) {
            std::free(data);std::strcpy(error,"invalid AI chunk bounds/checksum/header");return -1;
        }
        compiling=data;compiling_size=r.size;compiling_name=r.name;compiled_ref=-1;
        const int code=lua_cpcall(L,compileProtected,this);std::free(data);compiling=nullptr;
        if(!status(code))return -1;
        const int ref=compiled_ref;cache[cache_count++]={r.offset,ref,n};
        if(collect){lua_getref(L,ref);ds_lua_visit_globals(L,-1,0,exported,this);lua_pop(L,1);}
        return ref;
    }
    bool execute(int ref,int env,bool own_budget=true) {
        lua_getref(L,ref);lua_getref(L,env);lua_setfenv(L,-2);
        if(own_budget)lua_sethook(L,budget,LUA_MASKCOUNT,200000);
        const int code=lua_pcall(L,0,0,0);
        if(own_budget)lua_sethook(L,nullptr,0,0);
        return status(code);
    }
    // Whether a module's globals may live in shared_env, where an actor that never ran the module sees them too:
    // it only sets numbers, and any other module that exports one of its names sets the same number, so running
    // that name's owner on the first read (globalIndex) would give the actor nothing else.
    struct Constant {const char* name;lua_Number value;bool found=false;};
    static void lastValue(void* user,const char* name,lua_Number value) {
        auto& c=*static_cast<Constant*>(user);if(!std::strcmp(c.name,name)){c.value=value;c.found=true;}
    }
    struct SharedCheck {Impl* self;uint32_t module;bool ok=true;};
    static void sameEverywhere(void* user,const char* name,lua_Number) {
        auto& check=*static_cast<SharedCheck*>(user);auto* s=check.self;
        if(!check.ok)return;
        Constant own{name,0};
        const auto end=s->symbols+s->symbol_count;
        auto first=std::lower_bound(s->symbols,end,name,[](const Symbol& a,const char* n){return std::strcmp(a.name,n)<0;});
        for(;first!=end&&!std::strcmp(first->name,name);++first) {
            if(first->module==check.module)continue;
            if(!own.found){lua_getref(s->L,s->cache[check.module].ref);ds_lua_visit_constants(s->L,-1,lastValue,&own);lua_pop(s->L,1);}
            Constant other{name,0};
            lua_getref(s->L,s->cache[first->module].ref);ds_lua_visit_constants(s->L,-1,lastValue,&other);lua_pop(s->L,1);
            if(!other.found||other.value!=own.value){check.ok=false;return;}
        }
    }
    bool sharedConstants(uint32_t i) {
        SharedCheck check{this,i};lua_getref(L,cache[i].ref);
        const bool constants=ds_lua_visit_constants(L,-1,sameEverywhere,&check);lua_pop(L,1);
        return constants&&check.ok;
    }
    // Running such a module for the active actor: the numbers go to shared_env the first time, and whatever the
    // actor has under those names goes, as the module's assignments would have replaced it.
    static void assignConstant(void* user,const char* name,lua_Number value) {
        auto* s=static_cast<Impl*>(user);lua_State* l=s->L;
        lua_pushstring(l,name);
        if(!s->cache[s->sharing].shared){lua_pushvalue(l,-1);lua_pushnumber(l,value);lua_rawset(l,2);}
        lua_pushvalue(l,-1);lua_rawget(l,3);
        const bool own=!lua_isnil(l,-1);lua_pop(l,1);
        if(own){lua_pushnil(l);lua_rawset(l,3);}else lua_pop(l,1);
    }
    static int shareProtected(lua_State* l) {
        auto* s=static_cast<Impl*>(lua_touserdata(l,1));
        lua_getref(l,s->shared_env);lua_getref(l,s->active->env);lua_getref(l,s->cache[s->sharing].ref);
        ds_lua_visit_constants(l,4,assignConstant,s);s->cache[s->sharing].shared=true;return 0;
    }
    bool share(uint32_t i){sharing=i;return status(lua_cpcall(L,shareProtected,this));}
    struct Dependencies {Impl* self;bool ok=true;};
    static void dependency(void* ptr,const char* name,int written) {
        auto& d=*static_cast<Dependencies*>(ptr);if(!d.ok||written)return;
        const int i=d.self->owner(name);
        if(i>=0)d.ok=d.self->module(uint32_t(i),true);
    }
    bool module(uint32_t i,bool prewarm) {
        if(!active||i>=cache_count)return false;
        if(active->loaded[i])return true;
        active->loaded[i]=1;
        if(!(cache[i].constants?share(i):execute(cache[i].ref,active->env,prewarm))){active->loaded[i]=0;return false;}
        if(prewarm) {
            Dependencies deps{this};lua_getref(L,cache[i].ref);
            ds_lua_visit_globals(L,-1,1,dependency,&deps);lua_pop(L,1);
            if(!deps.ok){active->loaded[i]=0;return false;}
        }
        active->loaded[i]=2;return true;
    }
    bool environment(Actor& a) {
        const int previous=a.env;active=&a;a.prefix[0]=0;
        std::memset(a.loaded,0,sizeof(a.loaded));
        bool ok=status(lua_cpcall(L,environmentProtected,this));
        if(ok) {
            uint32_t i=0;while(i<cache_count&&cache[i].offset!=index[a.script].offset)++i;
            ok=i<cache_count&&module(i,true)&&a.prefix[0];
        }
        active=nullptr;
        if(ok){if(previous>=0&&previous!=a.env)luaL_unref(L,LUA_REGISTRYINDEX,previous);a.dirty=false;}
        else {if(a.env!=previous&&a.env>=0)luaL_unref(L,LUA_REGISTRYINDEX,a.env);a.env=previous;}
        a.usable=ok;return ok;
    }
};

OriginalAi::~OriginalAi(){shutdown();}
void OriginalAi::shutdown(){if(impl_){if(impl_->L)lua_close(impl_->L);if(impl_->file)std::fclose(impl_->file);std::free(impl_->index);delete[] impl_->actors;delete impl_;impl_=nullptr;}}
bool OriginalAi::load(const char* path) {
    return load(path,24);
}
bool OriginalAi::load(const char* path,uint32_t actor_capacity) {
    shutdown();error_[0]=0;impl_=new(std::nothrow) Impl;
    auto fail=[&](const char* e){std::snprintf(error_,sizeof(error_),"%s",e);shutdown();return false;};
    if(!impl_)return fail("AI runtime allocation failed");
    if(!actor_capacity || actor_capacity>kMaxActorCapacity)return fail("AI actor capacity outside its limit");
    impl_->actors=new(std::nothrow) Impl::Actor[actor_capacity];
    if(!impl_->actors)return fail("AI actor roster allocation failed");
    impl_->actor_capacity=actor_capacity;
    if(!path)return fail("AI pack path missing");
    auto* s=impl_;s->file=std::fopen(path,"rb");if(!s->file)return fail("AI pack missing");
    unsigned char h[32];
    if(std::fread(h,1,32,s->file)!=32||std::memcmp(h,"DSAI",4)||u32(h+4)!=1||u32(h+8)!=32||u32(h+12)!=112)
        return fail("AI pack header/version invalid");
    const uint32_t n=u32(h+16),size=u32(h+20);
    if(!n||n>1024||size<32+n*112||size>16*1024*1024)return fail("AI pack bounds invalid");
    if(std::fseek(s->file,0,SEEK_END)||std::ftell(s->file)!=long(size)||std::fseek(s->file,32,SEEK_SET))return fail("AI pack size mismatch");
    s->index=static_cast<Impl::Record*>(std::calloc(n,sizeof(Impl::Record)));if(!s->index)return fail("AI directory allocation failed");
    s->count=n;uint32_t crc=0;
    for(uint32_t i=0;i<n;++i) {
        unsigned char b[112];if(std::fread(b,1,112,s->file)!=112)return fail("truncated AI directory");crc=ds::crc32(b,112,crc);
        auto& r=s->index[i];std::memcpy(r.archive,b,32);std::memcpy(r.name,b+32,64);
        r.entry=u32(b+96);r.offset=u32(b+100);r.size=u32(b+104);r.crc=u32(b+108);
        if(!identifier(r.archive,32)||!identifier(r.name,64)||r.offset<32+n*112||r.offset>size||r.size<22||r.size>1<<20||r.size>size-r.offset)
            return fail("invalid AI directory record");
        for(uint32_t j=0;j<i;++j)if(!std::strcmp(r.archive,s->index[j].archive)&&
            (r.entry==s->index[j].entry||!std::strcmp(r.name,s->index[j].name)))return fail("duplicate AI record");
    }
    if(crc!=u32(h+24))return fail("AI directory checksum mismatch");
    unsigned char block[4096];crc=0;
    for(uint32_t left=size-(32+n*112);left;) {
        const uint32_t bytes=left<sizeof(block)?left:sizeof(block);
        if(std::fread(block,1,bytes,s->file)!=bytes)return fail("AI payload truncated");
        crc=ds::crc32(block,bytes,crc);left-=bytes;
    }
    if(crc!=u32(h+28))return fail("AI payload checksum mismatch");
    s->L=lua_open();if(!s->L)return fail("Lua allocation failed");
    if(!s->status(lua_cpcall(s->L,Impl::setup,s)))return fail(s->error);
    return true;
}
int OriginalAi::attach(const char* map,uint32_t entity,uint32_t goal,uint32_t think,const char* part) {
    error_[0]=0;
    if(!impl_||!map||impl_->actor_count>=impl_->actor_capacity){std::strcpy(error_,"AI actor/map unavailable or capacity exceeded");return -1;}
    if(!prepareMap(map))return -1;
    auto* s=impl_;auto& a=s->actors[s->actor_count];
    a={};a.entity=entity;a.goal=goal;a.think=think;a.rng=entity?entity:1;
    a.profile=s->source_data.think(think);a.binding=part?s->source_data.bindingByPart(part):s->source_data.binding(entity);
    if((part&&!a.binding)||(a.binding&&(a.binding->goal!=goal||a.binding->think!=think||a.binding->entity!=entity))) {
        std::strcpy(error_,"AI binding disagrees with original MSB/NpcThink");return -1;
    }
    if(part&&(!entity||entity==0xffffffffu)) {
        a.rng=2166136261u;for(const char* p=part;*p;++p)a.rng=(a.rng^uint8_t(*p))*16777619u;
    }
    a.seed=a.rng;
    char name[64];std::snprintf(name,sizeof(name),"%06lu_battle.lua",(unsigned long)goal);
    int script=s->find(map,name);if(script<0)script=s->find("aiCommon",name);
    if(script<0){std::snprintf(error_,sizeof(error_),"source goal %lu absent in %s",(unsigned long)goal,map);return -1;}
    // Each actor owns globals, numeric slots, timers and RNG. Bytecode prototypes and tables of numbers are shared.
    a.script=uint32_t(script);
    if(!s->environment(a)){std::snprintf(error_,sizeof(error_),"%s",s->error[0]?s->error:"source goal registration missing");a={};return -1;}
    s->boundGarbageGrowth(true,s->allowance());
    return int(s->actor_count++);
}
bool OriginalAi::loadData(const char* path,const char* map) {
    if(!impl_||impl_->actor_count){std::strcpy(error_,"load AI source data before attaching actors");return false;}
    if(!map||std::strlen(map)>=32||!identifier(map,std::strlen(map)+1)||
       (impl_->prepared_map[0]&&std::strcmp(impl_->prepared_map,map))){std::strcpy(error_,"AI profile map mismatch");return false;}
    impl_->data_loaded=false;impl_->data_map[0]=0;
    if(!impl_->source_data.load(path,map)){std::snprintf(error_,sizeof(error_),"%s",impl_->source_data.error());return false;}
    std::strcpy(impl_->data_map,map);impl_->data_loaded=true;return true;
}
const OriginalAiData* OriginalAi::data()const{return impl_&&impl_->data_loaded?&impl_->source_data:nullptr;}
bool OriginalAi::prepareMap(const char* map) {
    if(!impl_||!map||std::strlen(map)>=32||!identifier(map,std::strlen(map)+1)){std::strcpy(error_,"invalid AI map");return false;}
    auto* s=impl_;
    if(s->data_loaded&&std::strcmp(map,s->data_map)){std::strcpy(error_,"AI source profile/map mismatch");return false;}
    if(s->prepared_map[0]) {
        if(!std::strcmp(s->prepared_map,map))return true;
        std::strcpy(error_,"reload AI library before changing map");return false;
    }
    bool found=false;
    for(uint32_t i=0;i<s->count;++i) {
        const auto& r=s->index[i];
        if(!std::strcmp(r.archive,map))found=true;
        if(std::strcmp(r.archive,map)&&std::strcmp(r.archive,"aiCommon")&&std::strcmp(r.archive,"eventCommon"))continue;
        if(s->compile(i)<0||s->symbol_overflow) {
            std::snprintf(error_,sizeof(error_),"source modules: %.170s",s->symbol_overflow?"symbol index full":s->error);return false;
        }
    }
    if(!found){std::strcpy(error_,"AI map archive missing");return false;}
    std::sort(s->symbols,s->symbols+s->symbol_count,[](const Impl::Symbol& a,const Impl::Symbol& b) {
        const int order=std::strcmp(a.name,b.name);
        // Equal-rank owners retain the previous export order: compile appends
        // exports module by module, and owner deliberately prefers the last tie.
        return order<0 || (!order && a.module<b.module);
    });
    for(uint32_t i=0;i<s->cache_count;++i)s->cache[i].constants=s->sharedConstants(i);
    std::strcpy(s->prepared_map,map);return true;
}
void OriginalAi::reset(int actor) {
    error_[0]=0;
    if(!impl_||actor<0||uint32_t(actor)>=impl_->actor_count)return;
    auto& a=impl_->actors[actor];std::memset(a.numbers,0,sizeof(a.numbers));std::memset(a.timers,0,sizeof(a.timers));a.rng=a.seed;a.plan={};
    std::memset(a.goal_numbers,0,sizeof(a.goal_numbers));std::memset(a.goal_timers,0,sizeof(a.goal_timers));
    for(auto& o:a.observation)o={};
    a.event_target=0;a.dashing=false;a.magic=0;
    if(a.dirty&&!impl_->environment(a))std::snprintf(error_,sizeof(error_),"AI reset failed: %.170s",impl_->error);
    // With a garbage budget the collection waits for it here too: a respawn resets every enemy in one frame.
    impl_->boundGarbageGrowth(!impl_->budget_kb,impl_->allowance());
}
uint8_t OriginalAi::magicSlot(int actor)const {
    return impl_ && actor>=0 && uint32_t(actor)<impl_->actor_count?impl_->actors[actor].magic:0;
}
void OriginalAi::release(int actor) {
    if(!impl_||actor<0||uint32_t(actor)>=impl_->actor_count)return;
    auto& a=impl_->actors[actor];
    if(a.env>=0)luaL_unref(impl_->L,LUA_REGISTRYINDEX,a.env);
    a.env=-1;a.usable=false;a.dirty=true;std::memset(a.loaded,0,sizeof(a.loaded));
}
bool OriginalAi::released(int actor)const {
    return impl_&&actor>=0&&uint32_t(actor)<impl_->actor_count&&impl_->actors[actor].env<0;
}
void OriginalAi::collect(){if(impl_&&impl_->L)impl_->boundGarbageGrowth(true,impl_->allowance());}
bool OriginalAi::decide(int actor,const OriginalAiInput& in,OriginalGoalPlan& out,bool interrupt) {
    return ask(actor,in,nullptr,interrupt?"Interupt":"Activate",out);
}
bool OriginalAi::expand(int actor,const OriginalAiInput& in,const OriginalGoal& goal,OriginalGoalPlan& out) {
    return goal.id>=Impl::kScriptGoals && ask(actor,in,&goal,"Activate",out);
}
int OriginalAi::childFailed(int actor,OriginalAiInput in,const OriginalGoal& goal) {
    OriginalGoalPlan plan;in.last_goal_result=-1;
    return ask(actor,in,&goal,"Update",plan)?plan.action:-1;
}
bool OriginalAi::ask(int actor,const OriginalAiInput& in,const OriginalGoal* child,const char* what,OriginalGoalPlan& out) {
    const bool interrupt=what[0]=='I';
    out={};
    error_[0]=0;
    if(!impl_||actor<0||uint32_t(actor)>=impl_->actor_count){std::strcpy(error_,"invalid AI actor");return false;}
    if(!validInput(in)){std::strcpy(error_,"invalid AI observation");return false;}
    auto* s=impl_;auto& a=s->actors[actor];
    if(!a.usable){std::strcpy(error_,"AI actor environment unavailable after reset");return false;}
    const auto saved=a;a.dirty=true;
    a.in=in;a.plan={};s->active=&a;
    const int top=lua_gettop(s->L);char name[128];const char* prefix=a.prefix;
    if(child) {
        char key[24];Impl::goalKey(key,child->id);
        lua_getref(s->L,a.env);lua_pushstring(s->L,key);lua_rawget(s->L,-2);
        prefix=lua_isstring(s->L,-1)?lua_tostring(s->L,-1):"";  // the environment keeps the string alive
        lua_pop(s->L,2);
    }
    a.child=child;std::snprintf(name,sizeof(name),"%s_%s",prefix,what);
    lua_getref(s->L,a.env);lua_pushstring(s->L,name);lua_gettable(s->L,-2);lua_remove(s->L,-2);
    if(!lua_isfunction(s->L,-1)){lua_settop(s->L,top);s->active=nullptr;a.child=nullptr;std::snprintf(error_,sizeof(error_),"source entrypoint missing: %s",name);return false;}
    lua_getglobal(s->L,"__native_ai");lua_getglobal(s->L,"__native_goal");
    lua_sethook(s->L,Impl::budget,LUA_MASKCOUNT,200000);
    const bool ok=s->status(lua_pcall(s->L,2,1,0));
    // The original hands a script's own error on and rolls nothing back (KB gameplay_semantics 230): the sub-goals it
    // made before stay. A gap of the port (a native it lacks, the instruction budget) still drops the decision.
    const bool kept=!ok && std::strstr(s->error,"attempt to ");
    if((ok||kept)&&interrupt)a.plan.handled=(ok&&lua_toboolean(s->L,-1))||a.plan.count||a.plan.cleared||a.plan.replan;
    if(ok&&what[0]=='U')a.plan.action=int(lua_tonumber(s->L,-1));  // GOAL_RESULT_Failed -1, Continue 0, Success 1
    lua_sethook(s->L,nullptr,0,0);lua_settop(s->L,top);s->active=nullptr;a.child=nullptr;
    // Protected source decisions are sparse lifecycle boundaries, not a
    // per-frame GC hook. With two live Hollow/nav owners, Old3DS normal heap
    // once ran out before a 64 KiB garbage threshold, so without a budget the
    // call scratch is reclaimed here; keep source state/RNG/GOALs.
    s->afterSourceCall();
    if(kept)++script_errors_;
    else if(!ok){a=saved;a.dirty=true;std::snprintf(error_,sizeof(error_),"entity %lu: %.150s",(unsigned long)a.entity,s->error);return false;}
    out=a.plan;return true;
}
bool OriginalAi::onIf(int actor,const OriginalAiInput& in,int code,OriginalGoalPlan& out) {
    out={};error_[0]=0;
    if(!impl_||actor<0||uint32_t(actor)>=impl_->actor_count){std::strcpy(error_,"invalid AI actor");return false;}
    if(!validInput(in)){std::strcpy(error_,"invalid If observation");return false;}
    auto* s=impl_;auto& a=s->actors[actor];
    if(!a.usable){std::strcpy(error_,"AI actor environment unavailable after reset");return false;}
    const auto saved=a;a.in=in;a.plan={};a.dirty=true;s->active=&a;
    char name[64];std::snprintf(name,sizeof(name),"OnIf_%lu",(unsigned long)a.goal);
    const int top=lua_gettop(s->L);lua_getref(s->L,a.env);lua_pushstring(s->L,name);lua_gettable(s->L,-2);lua_remove(s->L,-2);
    if(!lua_isfunction(s->L,-1)){lua_settop(s->L,top);s->active=nullptr;std::snprintf(error_,sizeof(error_),"source If callback missing: %s",name);return false;}
    lua_getglobal(s->L,"__native_ai");lua_getglobal(s->L,"__native_goal");lua_pushnumber(s->L,code);
    lua_sethook(s->L,Impl::budget,LUA_MASKCOUNT,200000);const bool ok=s->status(lua_pcall(s->L,3,0,0));lua_sethook(s->L,nullptr,0,0);
    lua_settop(s->L,top);s->active=nullptr;
    s->afterSourceCall(); // same boundary for source OnIf callbacks
    if(!ok){a=saved;a.dirty=true;std::snprintf(error_,sizeof(error_),"%s",s->error);return false;}out=a.plan;return true;
}
void OriginalAi::setEventPoint(int actor,uint32_t region) {
    if(impl_ && actor>=0 && uint32_t(actor)<impl_->actor_count)impl_->actors[actor].event_target=region;
}
bool OriginalAi::point(int actor,int target,const OriginalAiInput& in,Vec3& out,uint32_t event_target)const {
    if(impl_ && target==102 && event_target)return impl_->source_data.point(event_target,out);
    return impl_&&actor>=0&&uint32_t(actor)<impl_->actor_count&&impl_->targetPoint(impl_->actors[actor],target,in,out);
}
bool OriginalAi::observedSphere(int actor,unsigned slot,uint32_t* dummy,float* radius)const {
    if(!impl_ || actor<0 || uint32_t(actor)>=impl_->actor_count || slot>=32)return false;
    const auto& o=impl_->actors[actor].observation[slot];
    if(o.type!=3)return false;
    *dummy=o.region;*radius=o.distance;return true;
}
uint32_t OriginalAi::observe(int actor,const OriginalAiInput& in) {
    if(!impl_||actor<0||uint32_t(actor)>=impl_->actor_count||!validInput(in))return 0;
    auto& a=impl_->actors[actor];a.in=in;uint32_t mask=0;
    for(unsigned i=0;i<32;++i) {
        bool inside=false;if(!impl_->observed(a,i,inside))continue;
        if(inside&&!a.observation[i].inside)mask|=1u<<16;
        a.observation[i].inside=inside;
    }
    return mask;
}
bool OriginalAi::validateAll(uint32_t& count) {
    count=0;if(!impl_)return false;auto* s=impl_;
    for(uint32_t i=0;i<s->count;++i) {
        bool duplicate=false;for(uint32_t j=0;j<i;++j)if(s->index[j].offset==s->index[i].offset){duplicate=true;break;}
        if(duplicate)continue;
        const uint32_t old=s->cache_count;const int ref=s->compile(i,false);if(ref<0){std::snprintf(error_,sizeof(error_),"%s",s->error);return false;}
        if(s->cache_count>old){luaL_unref(s->L,LUA_REGISTRYINDEX,ref);s->cache_count=old;}
        lua_setgcthreshold(s->L,0);++count;
    }
    return true;
}
size_t OriginalAi::memoryBytes()const{return impl_&&impl_->L?size_t(lua_getgccount(impl_->L))*1024:0;}
size_t OriginalAi::actorStorageBytes()const{return impl_?sizeof(Impl::Actor)*impl_->actor_capacity:0;}
size_t OriginalAi::collectionThresholdBytes()const{return impl_&&impl_->L?size_t(lua_getgcthreshold(impl_->L))*1024:0;}
void OriginalAi::setGarbageBudget(size_t bytes){if(impl_)impl_->budget_kb=int(std::min<size_t>(bytes,size_t(64)<<20)>>10);}
size_t OriginalAi::garbageBudget()const{return impl_?size_t(impl_->budget_kb)*1024:0;}
uint32_t OriginalAi::sourceCalls()const{return impl_?impl_->source_calls:0;}
uint32_t OriginalAi::collections()const{return impl_?impl_->collections:0;}
uint32_t OriginalAi::records()const{return impl_?impl_->count:0;}
bool OriginalAi::script(uint32_t record,char* map,size_t capacity,uint32_t* goal)const {
    if(!impl_||record>=impl_->count||!map||capacity<32||!goal)return false;
    const auto& r=impl_->index[record];char* end=nullptr;
    const unsigned long id=std::strtoul(r.name,&end,10);
    if(end==r.name||std::strcmp(end,"_battle.lua")||id>0xfffffffful)return false;
    std::strcpy(map,r.archive);*goal=uint32_t(id);return true;
}
} // namespace ds::gameplay
