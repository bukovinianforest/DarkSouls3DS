#include "strike_feed.h"
#include "engine/combat/character_volumes.h"

namespace ds::runtime {
bool StrikeFeed::point(CharHandle who,AnimHandle clip,int dummy,const CharacterWorld& world,const AnimationSystem& anim,Vec3* out) {
    CharTransform t;
    if(!world.getTransform(who,&t))return false;
    *out=t.position;
    const auto* data=dummy>=0 ? world.modelData(world.model(who)) : nullptr;
    const PoseSource pose{&anim,clip,nullptr};
    for(uint32_t d=0;data && d<data->dummy_count;++d)if(data->dummies[d].ref_id==dummy) {
        dummyWorldPosition(*data,d,pose,transformMatrix(t),out);break;
    }
    return true;
}
void StrikeFeed::event(CharHandle who,const AnimEvent& e,const CharacterWorld& world,const AnimationSystem& anim) {
    StrikeCue cue;
    if(!data_ || (e.kind!=AnimEventKind::Begin && e.kind!=AnimEventKind::End) || !decodeStrike(e.type,e.payload,e.payload_size,&cue))return;
    if(e.kind==AnimEventKind::End) {
        if(cue.stands)for(auto& f:followers_)if(f.key && f.who==who && f.effect==cue.effect && f.dummy==cue.dummy){pool_.release(f.key);f=Follower();}
        return;
    }
    const int book=visuals::findStrikeBook(*data_,cue.effect,cue.stands);
    Vec3 at;
    if(book<0 || !point(who,e.instance,cue.dummy,world,anim,&at))return;
    Follower* slot=nullptr;
    for(auto& f:followers_)if(!f.key || !pool_.holds(f.key)){slot=&f;break;}
    const uint32_t key=slot ? next_=next_%(kShotKey-1)+1 : 0;
    const float p[3]={at.x,at.y,at.z};
    if(!pool_.spawn(uint32_t(book),p,1,key))return;
    ++spawned_;
    if(slot)*slot={key,cue.effect,who,e.instance,cue.dummy};
}
void StrikeFeed::update(const CharacterWorld& world,const AnimationSystem& anim,const gameplay::ProjectilePool* shots,float dt) {
    if(!data_)return;
    for(auto& f:followers_)if(f.key) {
        Vec3 at;
        if(!pool_.holds(f.key))f=Follower();
        else if(point(f.who,f.clip,f.dummy,world,anim,&at)){const float p[3]={at.x,at.y,at.z};pool_.move(f.key,p);}
        else {pool_.release(f.key);f=Follower();}                                     // its character is gone
    }
    for(uint32_t i=0;shots && i<gameplay::ProjectilePool::kCapacity;++i) {
        const auto& s=shots->shots()[i];Shot& mine=shots_[i];
        const uint32_t bullet=s.active ? s.spec.source_bullet : 0;
        const float p[3]={s.position.x,s.position.y,s.position.z};
        const auto show=[&](int book,float size) {                                    // one that stands goes with the shot
            if(book<0)return;
            const bool stands=data_->books[book].flags&visuals::kStrikeLoop;
            if(!pool_.spawn(uint32_t(book),p,size,stands ? kShotKey+i : 0))return;
            ++spawned_;mine.held|=stands;
        };
        const auto drop=[&]{if(mine.held)pool_.release(kShotKey+i);mine.held=false;};
        const auto hit=[&]{if(const auto* row=visuals::findStrikeBullet(*data_,int32_t(mine.bullet)))show(row->hit,row->size);};
        // The slot is free or has another shot. One that something stopped before its time was up has struck.
        if(mine.bullet && (bullet!=mine.bullet || (mine.burst && !s.detonated))) {
            drop();
            if(!s.active && !mine.burst && s.spec.source_bullet==mine.bullet && s.time<s.spec.lifetime)hit();
            mine=Shot();
        }
        if(!bullet)continue;
        if(!mine.bullet) {
            mine.bullet=bullet;
            if(const auto* row=s.detonated ? nullptr : visuals::findStrikeBullet(*data_,int32_t(bullet)))show(row->flight,row->size);
        }
        if(s.detonated && !mine.burst) {                                              // the blast is a bullet of its own
            mine.burst=true;drop();hit();
            if(const auto* row=visuals::findStrikeBullet(*data_,int32_t(s.spec.hit_bullet)))show(row->flight,row->size);
        }
        if(mine.held)pool_.move(kShotKey+i,p);
    }
    pool_.update(dt);
}
} // namespace ds::runtime
