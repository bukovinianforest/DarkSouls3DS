// Strike effects (DFA1): the loader, the lookups and StrikePool. Optional arguments: real strikes.dfa files to load.
#include "visuals/strike_effects_file.h"
#include "visuals/strike_pool.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace ds;
using namespace ds::visuals;
static int g_fail=0,g_checks=0;
#define CHECK(c) do{++g_checks;if(!(c)){++g_fail;std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#c);}}while(0)

static StrikeBook book(uint8_t flags,float seconds=1,uint16_t pixels=32) {
    StrikeBook b{};b.source=100;b.width=2;b.height=3;b.bottom=-.5f;b.seconds=seconds;b.brightness=.5f;
    b.frames=16;b.columns=4;b.rows=4;b.pixels=pixels;b.flags=flags;return b;
}
static bool write(const char* path,const std::vector<StrikeBook>& b,const std::vector<StrikeBullet>& u,
                  bool badCrc=false,bool extra=false) {
    std::vector<uint8_t> p;
    auto add=[&](const void* d,size_t n){const uint8_t* s=static_cast<const uint8_t*>(d);p.insert(p.end(),s,s+n);};
    add(b.data(),b.size()*sizeof(StrikeBook));add(u.data(),u.size()*sizeof(StrikeBullet));
    StrikesHeader h{};std::memcpy(h.magic,"DFA1",4);h.version=1;h.books=uint16_t(b.size());h.bullets=uint32_t(u.size());
    h.crc=crc32(p.data(),uint32_t(p.size()))^(badCrc?1u:0u);
    FILE* f=std::fopen(path,"wb");if(!f)return false;
    std::fwrite(&h,sizeof(h),1,f);if(!p.empty())std::fwrite(p.data(),1,p.size(),f);if(extra)std::fputc(0,f);
    std::fclose(f);return true;
}
static LoadError load(const std::vector<StrikeBook>& b,const std::vector<StrikeBullet>& u,StrikesData* d,
                      bool badCrc=false,bool extra=false) {
    write("strike_test.dfa",b,u,badCrc,extra);
    return loadStrikes("strike_test.dfa",d);
}

int main(int argc,char** argv) {
    const float inf=INFINITY,nan=NAN;
    std::vector<StrikeBook> books{book(0,1),book(kStrikeLoop,2),book(0,.5f,64)};
    std::vector<StrikeBullet> bullets{{1000,0,-1,1},{1005,-1,2,1.5f},{35370,1,2,1}};
    StrikesData d;
    CHECK(load(books,bullets,&d)==LoadError::None);
    CHECK(d.book_count==3 && d.bullet_count==3);
    CHECK(findStrikeBullet(d,1005) && findStrikeBullet(d,1005)->hit==2);
    CHECK(!findStrikeBullet(d,1001) && !findStrikeBullet(d,999) && !findStrikeBullet(d,99999));

    // by effect and by how it goes: 100 is there as both, an unknown one is not
    CHECK(findStrikeBook(d,100,false)==0 && findStrikeBook(d,100,true)==1 && findStrikeBook(d,101,false)==-1);
    freeStrikes(&d);CHECK(!d.bytes && !d.books);

    // the loader refuses what is wrong
    CHECK(load(books,bullets,&d,true)==LoadError::CrcMismatch);
    CHECK(load(books,bullets,&d,false,true)==LoadError::BadSectionTable);
    CHECK(load({},bullets,&d)==LoadError::BadSectionTable);
    { auto b=books;b[0].pixels=48;CHECK(load(b,bullets,&d)==LoadError::BadReference); }
    { auto b=books;b[0].width=nan;CHECK(load(b,bullets,&d)==LoadError::BadReference); }
    { auto b=books;b[0].frames=17;CHECK(load(b,bullets,&d)==LoadError::BadReference); }
    { auto b=books;b[0].flags=2;CHECK(load(b,bullets,&d)==LoadError::BadReference); }
    { auto u=bullets;u[1].id=1000;CHECK(load(books,u,&d)==LoadError::BadSectionTable); }                 // not strictly sorted
    { auto u=bullets;u[0].flight=3;CHECK(load(books,u,&d)==LoadError::BadReference); }
    { auto u=bullets;u[0].flight=-1;u[0].hit=-1;CHECK(load(books,u,&d)==LoadError::BadReference); }       // a row with no look
    { auto u=bullets;u[0].size=0;CHECK(load(books,u,&d)==LoadError::BadReference); }
    CHECK(!d.bytes);
    CHECK(loadStrikes("no_such_strikes.dfa",&d)==LoadError::FileNotFound);
    { FILE* f=std::fopen("strike_test.dfa","wb");std::fwrite("XXXX",1,4,f);std::fclose(f);CHECK(loadStrikes("strike_test.dfa",&d)!=LoadError::None); }
    freeStrikes(&d);

    // StrikePool
    StrikePool pool;
    const float at[3]={1,2,3};
    CHECK(!pool.spawn(0,at,1,0));                               // no books bound
    pool.bind(books.data(),3);
    CHECK(!pool.spawn(3,at,1,0) && !pool.spawn(0,at,0,0) && !pool.spawn(0,at,nan,0) && !pool.spawn(0,nullptr,1,0));
    { const float bad[3]={1,nan,3};CHECK(!pool.spawn(0,bad,1,0)); }
    CHECK(pool.live()==0);
    CHECK(pool.spawn(0,at,2,7) && pool.live()==1);
    auto view=[&](std::vector<StrikeView>* out){out->clear();pool.forEach([&](const StrikeView& v){out->push_back(v);});};
    std::vector<StrikeView> v;view(&v);
    CHECK(v.size()==1 && v[0].book==0 && v[0].frame==0 && v[0].opacity==1);
    CHECK(v[0].width==4 && v[0].height==6 && v[0].position[0]==1 && v[0].position[1]==2+(-.5f)*2 && v[0].position[2]==3);   // bottom * scale
    pool.update(.5f);view(&v);CHECK(v.size()==1 && v[0].frame==8);
    pool.update(0);pool.update(nan);pool.update(-1);view(&v);CHECK(v[0].frame==8);
    const float to[3]={5,6,7};
    pool.move(7,to);view(&v);CHECK(v[0].position[0]==5 && v[0].position[2]==7);
    { const float bad[3]={nan,0,0};pool.move(7,bad);view(&v);CHECK(v[0].position[0]==5); }
    pool.move(0,at);pool.move(8,at);view(&v);CHECK(v[0].position[0]==5);                    // key 0 and other keys are not moved
    pool.update(.49f);view(&v);CHECK(v.size()==1 && v[0].frame>15 && v[0].frame<16);
    pool.update(.02f);CHECK(pool.live()==0);                  // one life is over
    // a loop card stays until released, then fades out
    CHECK(pool.spawn(1,at,1,9));
    pool.update(5.3f);view(&v);CHECK(v.size()==1 && std::fabs(v[0].frame-std::fmod(5.3f,2.f)/2*16)<1e-3f);
    pool.release(8);pool.update(10);CHECK(pool.live()==1);   // another key
    pool.release(9);pool.update(.075f);view(&v);CHECK(v.size()==1 && std::fabs(v[0].opacity-.5f)<1e-3f);
    pool.update(.1f);CHECK(pool.live()==0);
    // one-shot cards are not stopped by release
    CHECK(pool.spawn(0,at,1,4));pool.release(4);pool.update(.1f);CHECK(pool.live()==1);
    pool.clear();
    // full pool: the oldest one-shot gives way; loop cards stay
    for(uint32_t i=0;i<StrikePool::kCards;++i){float p[3]={float(i),0,0};CHECK(pool.spawn(i%4==0?1:0,p,1,100+i));}
    CHECK(pool.live()==StrikePool::kCards);
    { float p[3]={99,0,0};CHECK(pool.spawn(0,p,1,500));}
    CHECK(pool.live()==StrikePool::kCards);
    view(&v);
    bool oldestGone=true,newest=false,loopKept=false;
    for(auto& s:v){if(s.position[0]==1)oldestGone=false;if(s.position[0]==99)newest=true;if(s.position[0]==0)loopKept=true;}
    CHECK(oldestGone && newest && loopKept);                 // card 1 (the oldest one-shot) went, card 0 is a loop and stays
    pool.update(.1f);{ float p[3]={98,0,0};CHECK(pool.spawn(0,p,1,501));}
    view(&v);oldestGone=true;for(auto& s:v)if(s.position[0]==2)oldestGone=false;CHECK(oldestGone);          // then the next oldest
    pool.clear();
    for(uint32_t i=0;i<StrikePool::kCards;++i)pool.spawn(1,at,1,i+1);                       // all loops: refused, nothing taken
    CHECK(!pool.spawn(0,at,1,0) && pool.live()==StrikePool::kCards);
    for(uint32_t i=0;i<1000;++i){pool.update(.037f);const float p[3]={float(i),1,2};pool.spawn(i%3,p,1,i);}   // churn
    CHECK(pool.live()<=StrikePool::kCards);

    // real files
    for(int i=1;i<argc;++i) {
        StrikesData r;const LoadError e=loadStrikes(argv[i],&r);
        CHECK(e==LoadError::None);
        if(e!=LoadError::None){std::printf("%s: %s\n",argv[i],loadErrorString(e));continue;}
        for(uint32_t k=0;k<r.book_count;++k)CHECK(findStrikeBook(r,r.books[k].source,r.books[k].flags&kStrikeLoop)==int(k));
        std::printf("%s: %u books, %u bullet rows\n",argv[i],r.book_count,r.bullet_count);
        for(uint32_t k=0;k<r.bullet_count;++k)CHECK(findStrikeBullet(r,r.bullets[k].id)==&r.bullets[k]);
        freeStrikes(&r);
    }
    std::printf("%d checks, %d failed\n",g_checks,g_fail);
    return g_fail?1:0;
}
