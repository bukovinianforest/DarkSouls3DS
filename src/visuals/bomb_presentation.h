#pragma once
#include "gameplay/combat/projectiles.h"
#include "engine/core/finite.h"

namespace ds::visuals {
// Presentation follows confirmed projectile detonations. It never emits combat
// contacts, consumes goods or changes projectile lifetime. One event per carrier.
class BombPresentation {
public:
    static constexpr unsigned kCapacity=8; // explosions shown at once, and bombs in the air
    BombPresentation() { for(int& s:seen_)s=-1; }
    struct Instance { Vec3 position;float age=0;int variant=-1; };
    unsigned update(const gameplay::ProjectilePool::Shot* shots,float dt,Vec3 sounds[kCapacity]) {
        if(!isFinite(dt) || dt<0)dt=0;
        for(auto& x:instances)if(x.variant>=0){x.age+=dt;if(x.age>=76.f/30)x.variant=-1;}
        unsigned count=0;
        for(unsigned i=0;i<gameplay::ProjectilePool::kCapacity;++i) {
            const auto& s=shots[i];const int variant=bombVariant(s.spec.source_bullet);
            if(!s.active || !s.detonated || variant<0){seen_[i]=-1;continue;}
            if(seen_[i]==s.carrier_swing)continue;
            seen_[i]=s.carrier_swing;
            if(count==kCapacity){++overflow;continue;}
            sounds[count++]=s.position;
            unsigned slot=0;while(slot<kCapacity && instances[slot].variant>=0)++slot;
            if(slot==kCapacity){++overflow;continue;}
            instances[slot]={s.position,s.time,variant};++started;
        }
        return count;
    }
    // Bullet25400 -> FXR12540/2121 -> 22719 (flight), child25402 -> 22819.
    // Both bindings were checked in the owner's original m10/CommonEffects banks.
    static int bombVariant(uint32_t bullet){return bullet==110 || bullet==25400?0:bullet==115?1:-1;}
    Instance instances[kCapacity]{};
    uint32_t started=0,overflow=0;
private:
    int seen_[gameplay::ProjectilePool::kCapacity];
};
} // namespace ds::visuals
