#pragma once
// Which cards of attack effects are up (visuals/strike_pool.h): the animation events of the characters spawn them, the
// bullets carry theirs and burst at the hit. Fixed storage, no allocation; it draws nothing, host tests run it.
#include "engine/anim/animation.h"
#include "engine/scene/character_world.h"
#include "gameplay/combat/projectiles.h"
#include "visuals/strike_pool.h"

namespace ds::runtime {
// The effect an animation event spawns. DS1 TAE template: 96 SpawnOneShotFFX, 119 Body_ForEventDuration; 99, 100, 104, 108,
// 109 and 121 have the same fields and no name of their own.
struct StrikeCue { uint32_t effect=0;int dummy=-1;bool stands=false; };
inline bool decodeStrike(uint32_t type,const uint8_t* bytes,uint32_t size,StrikeCue* out) {
    const bool narrow=type==119 || type==121;
    if(!(narrow || type==96 || type==99 || type==100 || type==104 || type==108 || type==109) || !bytes || size<8)return false;
    int32_t effect,dummy;std::memcpy(&effect,bytes,4);
    if(narrow){int16_t d;std::memcpy(&d,bytes+4,2);dummy=d;}else std::memcpy(&dummy,bytes+4,4);
    if(effect<=0)return false;
    *out={uint32_t(effect),dummy<0 ? -1 : int(dummy),type==119};
    return true;
}

class StrikeFeed {
public:
    void bind(const visuals::StrikesData* data) {
        data_=data;pool_.bind(data ? data->books : nullptr,data ? data->book_count : 0);
        for(auto& f:followers_)f=Follower();
        for(auto& s:shots_)s=Shot();
    }
    bool ready() const{return data_!=nullptr;}
    // One event of a character's clip; `begin` false: it ended or was cut short.
    void event(CharHandle who,const AnimEvent& e,const CharacterWorld& world,const AnimationSystem& anim);
    // After the poses of the frame: the cards go with what they hang on, then all grow older by `dt`.
    void update(const CharacterWorld& world,const AnimationSystem& anim,const gameplay::ProjectilePool* shots,float dt);
    const visuals::StrikePool& cards() const{return pool_;}
    uint32_t spawned() const{return spawned_;}
private:
    static constexpr uint32_t kFollowers=visuals::StrikePool::kCards,kShotKey=0x40000000u;
    struct Follower { uint32_t key=0,effect=0;CharHandle who;AnimHandle clip;int dummy=-1; };
    struct Shot { uint32_t bullet=0;bool burst=false,held=false; };
    static bool point(CharHandle who,AnimHandle clip,int dummy,const CharacterWorld& world,const AnimationSystem& anim,Vec3* out);
    const visuals::StrikesData* data_=nullptr;
    visuals::StrikePool pool_;
    Follower followers_[kFollowers];
    Shot shots_[gameplay::ProjectilePool::kCapacity];
    uint32_t next_=0,spawned_=0;
};
} // namespace ds::runtime
