#pragma once
// Cards of attack effects: what a clip's events and a bullet's flight and hit spawn (strike_effects_file.h). Header only,
// fixed storage, no allocation. One-shot cards run once through their book's frames and die; loop cards stay until
// release(key) lets them fade. When the pool is full the oldest one-shot gives way; a loop card is never taken.
#include "strike_effects_file.h"
#include "engine/core/finite.h"
#include <cmath>

namespace ds::visuals {
// What a card shows: the book, its frame, the point of its bottom centre, the size of the card, the opacity.
// `frame`: with its fraction, the way to the next one.
struct StrikeView { uint16_t book;float frame,position[3],width,height,opacity; };

class StrikePool {
public:
    static constexpr uint32_t kCards=32;
    static constexpr float kFade=0.15f;   // seconds a released loop card takes to go
    void bind(const StrikeBook* books,uint32_t count){books_=books;count_=count;clear();}
    void clear(){for(auto& c:cards_)c=Card();serial_=0;}
    uint32_t live() const{uint32_t n=0;for(const auto& c:cards_)n+=c.live;return n;}
    // `key` 0: it stays where it was born; else move(key, ...) carries it. False when it was refused (bad numbers, no book,
    // or the pool is full of loop cards).
    bool spawn(uint32_t book,const float position[3],float scale,uint32_t key) {
        if(!books_ || book>=count_ || !position || !isFinite(scale) || scale<=0 || scale>100)return false;
        for(int i=0;i<3;++i)if(!isFinite(position[i]))return false;
        Card* slot=nullptr;
        for(auto& c:cards_)if(!c.live){slot=&c;break;}
        if(!slot) {   // the oldest one-shot gives way
            for(auto& c:cards_)if(!(books_[c.book].flags&kStrikeLoop) && (!slot || c.serial<slot->serial))slot=&c;
            if(!slot)return false;
        }
        *slot=Card();
        slot->live=true;slot->book=uint16_t(book);slot->scale=scale;slot->key=key;slot->serial=++serial_;
        for(int i=0;i<3;++i)slot->position[i]=position[i];
        return true;
    }
    void move(uint32_t key,const float position[3]) {
        if(!key || !position)return;
        for(int i=0;i<3;++i)if(!isFinite(position[i]))return;
        for(auto& c:cards_)if(c.live && c.key==key)for(int i=0;i<3;++i)c.position[i]=position[i];
    }
    bool holds(uint32_t key) const{for(const auto& c:cards_)if(c.live && c.key==key)return true;return false;}
    // The event that kept loop cards of `key` alive is over: they fade out. One-shot cards play on.
    void release(uint32_t key) {
        for(auto& c:cards_)if(c.live && c.key==key && (books_[c.book].flags&kStrikeLoop) && c.fade<0)c.fade=0;
    }
    void update(float dt) {
        if(!isFinite(dt) || dt<=0)return;
        for(auto& c:cards_) {
            if(!c.live)continue;
            const StrikeBook& b=books_[c.book];
            c.age+=dt;
            if(c.fade>=0) {c.fade+=dt;if(c.fade>=kFade)c=Card();continue;}
            if(!(b.flags&kStrikeLoop) && c.age>=b.seconds)c=Card();
        }
    }
    template<class F> void forEach(F&& draw) const {
        for(const auto& c:cards_) {
            if(!c.live)continue;
            const StrikeBook& b=books_[c.book];
            float phase=c.age/b.seconds;
            if(b.flags&kStrikeLoop)phase-=std::floor(phase);
            if(phase>=1)phase=.999f;
            StrikeView v{c.book,phase*b.frames,{c.position[0],c.position[1]+b.bottom*c.scale,c.position[2]},b.width*c.scale,b.height*c.scale,
                         c.fade>=0 ? 1-c.fade/kFade : 1.f};
            draw(v);
        }
    }
private:
    struct Card { bool live=false;uint16_t book=0;float position[3]={0,0,0},scale=1,age=0,fade=-1;uint32_t key=0,serial=0; };
    const StrikeBook* books_=nullptr;
    uint32_t count_=0,serial_=0;
    Card cards_[kCards];
};
} // namespace ds::visuals
