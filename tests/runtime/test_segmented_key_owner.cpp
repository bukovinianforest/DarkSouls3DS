#include "runtime/segmented_key_owner.h"
#include "engine/anim/character.h"
#include <cerrno>
#include <cstdio>
#include <cstring>

namespace {
struct Block { void* p=nullptr; size_t bytes=0; bool linear=false; } blocks[1024];
bool observing=false;
size_t normal=0,linear=0,normal_limit=2u<<20;
int fail_after=-1;
unsigned checks=0,failures=0;
bool deny(size_t n,bool is_linear) {
    if(!observing)return false;
    if(fail_after>=0 && fail_after--==0)return true;
    return !is_linear && n>normal_limit-normal;
}
void record(void* p,size_t n,bool is_linear) {
    if(!observing || !p)return;
    for(auto& b:blocks)if(!b.p){b={p,n,is_linear};(is_linear?linear:normal)+=n;return;}
    std::abort();
}
}
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);}}while(0)
extern "C" void* __real_malloc(size_t);
extern "C" void __real_free(void*);
extern "C" int __real_posix_memalign(void**,size_t,size_t);
extern "C" void* __wrap_malloc(size_t n) {
    if(deny(n,false))return nullptr;
    void* p=__real_malloc(n);record(p,n,false);return p;
}
extern "C" int __wrap_posix_memalign(void** p,size_t a,size_t n) {
    if(deny(n,true))return ENOMEM;
    const int result=__real_posix_memalign(p,a,n);
    if(!result)record(*p,n,true);
    return result;
}
extern "C" void __wrap_free(void* p) {
    if(p)for(auto& b:blocks)if(b.p==p){(b.linear?linear:normal)-=b.bytes;b={};break;}
    __real_free(p);
}
int main(int argc,char** argv) {
    using namespace ds;using namespace ds::runtime;
    CHECK(argc==3);if(argc!=3)return 1;
    CharacterData source[2];
    for(unsigned m=0;m<2;++m)CHECK(loadCharacter(argv[m+1],&source[m])==LoadError::None);
    if(!source[0].data || !source[1].data)return 1;
    // Reproduce exhaustion of the old all-normal neutral clone with a bounded
    // normal pool; linear allocations remain a separate, measured CPU owner.
    observing=true;CharacterData old;
    CHECK(cloneSegmentedCharacter(source[0],&old)==LoadError::OutOfMemory);
    CHECK(!old.data && !old.clip_keys && normal==0 && linear==0);
    for(unsigned cycle=0;cycle<3;++cycle) {
        CharacterData data[2];
        for(unsigned m=0;m<2;++m) {
            size_t budget=0;
            CHECK(cloneSegmentedCharacter(source[m],&data[m],allocateAmbushKeys,releaseAmbushKeys,&budget)==LoadError::None);
            CHECK(data[m].data && data[m].clip_keys && data[m].release_clip_keys==releaseAmbushKeys);
            if(!data[m].data)continue;
            for(uint32_t i=0;i<source[m].anim_count;++i) {
                const auto& a=source[m].anims[i];
                CHECK(!std::memcmp(characterClipKeys(source[m],i),characterClipKeys(data[m],i),
                    size_t(a.frame_count)*source[m].info->track_count*sizeof(dsf::AnimKey)));
                for(uint32_t j=0;j<i;++j)if(a.key_offset==source[m].anims[j].key_offset && a.frame_count==source[m].anims[j].frame_count)
                    CHECK(data[m].clip_keys[i]==data[m].clip_keys[j]);
            }
            std::printf("source=%s bytes=%u core=%zu keys=%zu clips=%u live_normal=%zu live_linear=%zu\n",
                argv[m+1],source[m].size,source[m].size-size_t(source[m].key_count)*sizeof(dsf::AnimKey),
                size_t(source[m].key_count)*sizeof(dsf::AnimKey),source[m].anim_count,normal,linear);
        }
        // Normal memory is still available after both required CPU resources.
        void* scratch=std::malloc(512u<<10);CHECK(scratch);std::free(scratch);
        for(auto& d:data){freeCharacter(&d);freeCharacter(&d);}
        CHECK(normal==0 && linear==0);
    }
    // Fail every metadata, pointer-table and distinct linear clip allocation.
    for(unsigned m=0;m<2;++m)for(uint32_t failure=0;failure<source[m].anim_count+3;++failure) {
        CharacterData data;size_t budget=0;fail_after=int(failure);
        const auto result=cloneSegmentedCharacter(source[m],&data,allocateAmbushKeys,releaseAmbushKeys,&budget);
        fail_after=-1;CHECK(result==LoadError::None || result==LoadError::OutOfMemory);
        if(result!=LoadError::None)CHECK(!data.data && !data.clip_keys);
        freeCharacter(&data);CHECK(normal==0 && linear==0);
    }
    // Weapon pack keys (allocatePackKeys): normal heap while the budget lasts, block by block in load
    // order, then linear; a release returns each block to its own heap and a normal block's bytes to
    // the budget, so the next pack load gets the same placement.
    for(unsigned m=0;m<2;++m)for(size_t limit:{size_t(0),size_t(24u<<10),size_t(256u<<10),size_t(1u<<20)}) {
        PackKeyBudget budget;budget.limit=budget.remaining=limit;
        bool first_pass=true;uint32_t placement[2][256]={};uint32_t placed=0;
        for(unsigned pass=0;pass<2;++pass) {
            CharacterData data;
            CHECK(cloneSegmentedCharacter(source[m],&data,allocatePackKeys,releasePackKeys,&budget)==LoadError::None);
            CHECK(data.release_clip_keys==releasePackKeys);
            CHECK(budget.normal_bytes<=limit && budget.remaining==limit-budget.normal_bytes);
            size_t normal_blocks=0,linear_blocks=0;uint32_t n=0;
            for(uint32_t i=0;i<data.anim_count && data.clip_keys;++i) {
                bool repeat=false;for(uint32_t j=0;j<i;++j)repeat|=data.clip_keys[j]==data.clip_keys[i];
                if(repeat || !data.clip_keys[i])continue;
                void* raw=const_cast<dsf::AnimKey*>(data.clip_keys[i]);
                const auto* prefix=static_cast<const AmbushKeyBlock*>(raw)-1;
                const Block* b=nullptr;for(const auto& x:blocks)if(x.p==prefix)b=&x;
                CHECK(b && b->linear==(prefix->linear!=0));
                if(!b)continue;
                (b->linear?linear_blocks:normal_blocks)+=b->bytes;
                // A block went linear only when it did not fit what the budget had left.
                if(b->linear)CHECK(b->bytes>budget.remaining);
                if(n<256)placement[pass][n++]=b->linear;
            }
            placed=n;
            CHECK(normal_blocks==budget.normal_bytes && linear_blocks==budget.linear_bytes);
            if(!pass)std::printf("pack keys source=%s limit=%zu normal=%zu linear=%zu\n",argv[m+1],limit,budget.normal_bytes,budget.linear_bytes);
            if(limit==0)CHECK(budget.normal_bytes==0);
            freeCharacter(&data);
            CHECK(budget.remaining==limit && budget.normal_bytes==0 && budget.linear_bytes==0);
            CHECK(normal==0 && linear==0);
            first_pass=false;
        }
        (void)first_pass;
        CHECK(!std::memcmp(placement[0],placement[1],sizeof(placement[0])));  // deterministic after a release
        std::printf("pack keys source=%s limit=%zu blocks=%u\n",argv[m+1],limit,placed);
    }
    observing=false;for(auto& d:source)freeCharacter(&d);
    std::printf("segmented owner: %u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
