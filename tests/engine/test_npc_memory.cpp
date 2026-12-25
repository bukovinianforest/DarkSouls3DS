#include "anim_test_util.h"
#include "engine/anim/animation.h"
#include "engine/scene/character_world.h"
#include "engine/renderer/geometry_allocation_trace.h"
#include "engine/anim/pose.h"
#include "engine/anim/composite_character.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>
using namespace ds;
static int fail_after=-1;
static int shrink_mode=0;
extern "C" void* __real_malloc(size_t);
extern "C" void* __real_realloc(void*,size_t);
extern "C" void* __wrap_malloc(size_t n) {
    if(fail_after>=0 && fail_after--==0)return nullptr;
    return __real_malloc(n);
}
extern "C" void* __wrap_realloc(void* block,size_t n) {
    const int mode=shrink_mode;shrink_mode=0;
    if(mode==1)return nullptr;
    if(mode==2){void* next=__real_malloc(n);if(next){std::memcpy(next,block,n);std::free(block);}return next;}
    return __real_realloc(block,n);
}
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"NPC memory %d: %s\n",__LINE__,#x);}}while(0)
static void exercise(const CharacterData& data,unsigned copies) {
    AnimationSystem anim;CharacterWorld world;
    CHECK(anim.memory().total()==0 && world.memoryBytes()==0);
    AnimSystemConfig cfg;cfg.max_models=2;cfg.max_instances=copies;cfg.event_capacity=64;
    CHECK(anim.init(cfg));CHECK(world.init(&anim,12,2));
    const auto registry=anim.memory();const auto world_bytes=world.memoryBytes();
    CHECK(registry.registry_bytes>0 && registry.event_bytes==sizeof(AnimEvent)*64);
    for(int cycle=0;cycle<5;++cycle) {
        const int model=world.addModel(&data,"shared");CHECK(model>=0);
        const auto one=anim.memory();CHECK(one.models==1 && one.instances==0 && one.skeleton_bytes>0);
        CharHandle handles[12]{};uint32_t pose=0;
        for(unsigned i=0;i<copies;++i) {
            handles[i]=world.create(model);CHECK(bool(handles[i]));
            CHECK(world.modelData(world.model(handles[i]))==&data);
            const auto m=anim.memory();if(!i)pose=m.pose_bytes;
            CHECK(m.models==1 && m.instances==i+1 && m.pose_bytes==pose*(i+1));
            CHECK(m.skeleton_bytes==one.skeleton_bytes && m.boundary_bytes==one.boundary_bytes);
            CHECK(world.memoryBytes()==world_bytes);
            AnimPlayParams p;p.loop=AnimLoop::Loop;
            CHECK(anim.play(world.animation(handles[i]),0,p));
        }
        for(unsigned frame=0;frame<120;++frame){anim.update(1.f/30);anim.evaluate();}
        const auto dense=anim.memory();
        CHECK(dense.instances==copies && dense.pose_bytes==pose*copies);
        CHECK(!world.create(model));CHECK(anim.memory().total()==dense.total() && world.count()==copies);
        // Death visibility does not free resources that respawn will reuse.
        for(unsigned i=0;i<copies;++i)CHECK(world.setVisible(handles[i],false));
        CHECK(anim.memory().total()==dense.total());
        for(unsigned i=0;i<copies;++i)CHECK(world.setVisible(handles[i],true));
        for(unsigned i=0;i<copies;++i)world.destroy(handles[i]);
        CHECK(anim.memory().instances==0 && anim.memory().pose_bytes==0);
        world.removeModel(model);
        const auto empty=anim.memory();CHECK(empty.models==0 && empty.skeleton_bytes==0 && empty.boundary_bytes==0);
        CHECK(empty.total()==registry.total()+empty.scratch_bytes); // scratch capacity is intentionally retained
    }
    world.shutdown();anim.shutdown();world.shutdown();anim.shutdown();
    CHECK(world.memoryBytes()==0 && anim.memory().total()==0);
    // Partial initialization / capacity failure must leave no live registry.
    cfg.max_instances=0;CHECK(!anim.init(cfg));CHECK(anim.memory().total()==0);
}
static void allocationFailures(const CharacterData& data) {
    AnimSystemConfig cfg;cfg.max_instances=12;cfg.max_models=2;cfg.event_capacity=64;
    for(int failure=0;failure<3;++failure) {
        AnimationSystem anim;fail_after=failure;const bool ok=anim.init(cfg);fail_after=-1;
        CHECK(!ok && anim.memory().total()==0);anim.shutdown();
    }
    for(int failure=0;failure<3;++failure) {
        AnimationSystem anim;CHECK(anim.init(cfg));CharacterWorld world;CHECK(world.init(&anim,12,2));
        fail_after=failure;const int model=world.addModel(&data,"failed");fail_after=-1;
        CHECK(model<0 && anim.memory().models==0 && world.count()==0);
        CHECK(anim.memory().skeleton_bytes==0 && anim.memory().boundary_bytes==0);
        const int retry=world.addModel(&data,"retry");CHECK(retry>=0);
        const auto before=anim.memory();fail_after=0;const auto actor=world.create(retry);fail_after=-1;
        CHECK(!actor && world.count()==0 && anim.memory().total()==before.total());
        CHECK(bool(world.create(retry)));world.shutdown();anim.shutdown();
        CHECK(world.memoryBytes()==0 && anim.memory().total()==0);
    }
    for(int failure=0;failure<2;++failure) {
        AnimationSystem anim;CHECK(anim.init(cfg));CharacterWorld world;
        fail_after=failure;const bool ok=world.init(&anim,12,2);fail_after=-1;
        CHECK(!ok && world.memoryBytes()==0);world.shutdown();anim.shutdown();
    }
}
static void segmented(const CharacterData& source) {
    CharacterData split;CHECK(cloneSegmentedCharacter(source,&split)==LoadError::None);
    if(!split.data)return;
    CHECK(split.clip_keys && split.data!=source.data && split.size==source.size);
    CHECK(!std::memcmp(split.info,source.info,sizeof(*source.info)));
    CHECK(!std::memcmp(split.vdat,source.vdat,source.vdat_size));
    std::vector<Mat34> a(source.bone_count),b(source.bone_count),sa(source.bone_count),sb(source.bone_count);
    uint32_t largest=0;
    for(uint32_t i=0;i<source.anim_count;++i) {
        const auto& clip=source.anims[i];const auto bytes=clip.frame_count*source.info->track_count*sizeof(dsf::AnimKey);
        if(bytes>largest)largest=bytes;
        CHECK(!std::memcmp(characterClipKeys(source,i),characterClipKeys(split,i),bytes));
        for(uint32_t frame=0;frame<clip.frame_count;++frame) {
            const float time=(float(frame)+.375f)/clip.fps;
            evaluatePose(source,int(i),time,a.data(),sa.data());evaluatePose(split,int(i),time,b.data(),sb.data());
            CHECK(!std::memcmp(a.data(),b.data(),a.size()*sizeof(Mat34)));
            CHECK(!std::memcmp(sa.data(),sb.data(),sa.size()*sizeof(Mat34)));
            ClipSample x,y;CHECK(sampleClip(source,int(i),time,true,&x)&&sampleClip(split,int(i),time,true,&y));
            CHECK(x.frac==y.frac && x.trans_scale==y.trans_scale);
            for(uint32_t t=0;t<source.info->track_count;++t) {
                const KeyRef kx=x.key0(t),ky=y.key0(t);
                CHECK(!std::memcmp(kx.q,ky.q,4*sizeof(int16_t)) && !std::memcmp(kx.t,ky.t,3*sizeof(int16_t)));
            }
            Vec3 rx,ry;float ax=0,ay=0;const bool mx=rootMotionDelta(source,i,0,time,&rx,&ax),my=rootMotionDelta(split,i,0,time,&ry,&ay);
            CHECK(mx==my);if(mx)CHECK(!std::memcmp(&rx,&ry,sizeof(rx))&&ax==ay);
        }
    }
    printf("Segmented exact poses: source=%u B clips=%u largest_key_block=%u B\n",source.size,source.anim_count,largest);
    freeCharacter(&split);freeCharacter(&split);
    // Every allocation boundary, including metadata/table/partial clip ownership.
    for(uint32_t failure=0;failure<source.anim_count+3;++failure) {
        fail_after=int(failure);const auto error=cloneSegmentedCharacter(source,&split);fail_after=-1;
        CHECK(error==LoadError::None || error==LoadError::OutOfMemory);
        if(error!=LoadError::None)CHECK(!split.data&&!split.clip_keys);
        freeCharacter(&split);
    }
    CharacterData bad=source;bad.key_count=UINT32_MAX;
    CHECK(cloneSegmentedCharacter(bad,&split)==LoadError::BadReference);CHECK(!split.data);
}
static void* mallocKeys(size_t n,void*){return std::malloc(n);}
static void borrowedKeys(const CharacterData& source) {
    CharacterData donor;CHECK(cloneSegmentedCharacter(source,&donor)==LoadError::None);
    if(!donor.data)return;
    const uint32_t tracks=source.info->track_count;
    uint64_t distinct=0;
    for(uint32_t i=0;i<source.anim_count;++i) {
        bool repeat=false;
        for(uint32_t j=0;j<i;++j)repeat|=source.anims[j].key_offset==source.anims[i].key_offset && source.anims[j].frame_count==source.anims[i].frame_count;
        if(!repeat)distinct+=uint64_t(source.anims[i].frame_count)*tracks*sizeof(dsf::AnimKey);
    }
    // Identical donor: nothing is copied, and freeing the borrower leaves the donor intact.
    CharacterData all;uint32_t borrowed=0;
    CHECK(cloneSegmentedCharacter(source,&all,mallocKeys,std::free,nullptr,&donor,&borrowed)==LoadError::None);
    CHECK(borrowed==distinct);
    for(uint32_t i=0;i<source.anim_count;++i)CHECK(characterClipKeys(all,i)==characterClipKeys(donor,i));
    freeCharacter(&all);CHECK(!all.borrowed_clip_keys);
    for(uint32_t i=0;i<source.anim_count;++i)
        CHECK(!std::memcmp(characterClipKeys(donor,i),characterClipKeys(source,i),size_t(source.anims[i].frame_count)*tracks*sizeof(dsf::AnimKey)));
    // One changed key: that clip gets its own exact copy, the others still borrow.
    auto* edited=const_cast<dsf::AnimKey*>(donor.clip_keys[0]);edited->q[0]^=1;
    CharacterData mixed;
    CHECK(cloneSegmentedCharacter(source,&mixed,mallocKeys,std::free,nullptr,&donor,&borrowed)==LoadError::None);
    const uint64_t first=uint64_t(source.anims[0].frame_count)*tracks*sizeof(dsf::AnimKey);
    CHECK(borrowed==distinct-first);
    CHECK(characterClipKeys(mixed,0)!=characterClipKeys(donor,0));
    CHECK(!std::memcmp(characterClipKeys(mixed,0),characterClipKeys(source,0),size_t(first)));
    for(uint32_t i=0;i<source.anim_count;++i)
        CHECK(!std::memcmp(characterClipKeys(mixed,i),characterClipKeys(source,i),size_t(source.anims[i].frame_count)*tracks*sizeof(dsf::AnimKey)));
    freeCharacter(&mixed);
    // Every allocation boundary with a donor, including the flag table and an owned clip.
    for(uint32_t failure=0;failure<6;++failure) {
        CharacterData partial;
        fail_after=int(failure);
        const auto error=cloneSegmentedCharacter(source,&partial,mallocKeys,std::free,nullptr,&donor,&borrowed);
        fail_after=-1;
        CHECK(error==LoadError::None || error==LoadError::OutOfMemory);
        if(error!=LoadError::None)CHECK(!partial.data && !partial.clip_keys && !partial.borrowed_clip_keys);
        freeCharacter(&partial);
    }
    edited->q[0]^=1;
    // The donor may be released first at map teardown: the borrower must not touch its blocks.
    CharacterData late;
    CHECK(cloneSegmentedCharacter(source,&late,mallocKeys,std::free,nullptr,&donor,&borrowed)==LoadError::None);
    freeCharacter(&donor);freeCharacter(&late);
}
// Every key and every pose path of `copy` is bit-identical to the contiguous source.
static void samePoses(const CharacterData& source,const CharacterData& copy) {
    const uint32_t tracks=source.info->track_count,bones=source.bone_count;
    std::vector<Mat34> a(bones),b(bones),sa(bones),sb(bones);
    std::vector<LocalTq> la(tracks),lb(tracks);
    std::vector<uint8_t> mask(bones);boneSubtreeMask(source,int(bones/2),mask.data());
    Skeleton ska,skb;CHECK(buildSkeleton(source,&ska) && buildSkeleton(copy,&skb));
    for(uint32_t i=0;i<bones;++i){trackBone(&ska,i);trackBone(&skb,i);}
    for(uint32_t i=0;i<source.anim_count;++i) {
        const auto& clip=source.anims[i];
        const auto* keys=characterClipKeys(source,i);
        const ClipKeyRows rows=characterClipRows(copy,i);
        for(uint32_t frame=0;frame<clip.frame_count;++frame) {
            for(uint32_t t=0;t<tracks;++t)
                CHECK(sameKey(clipFrameKey(rows,frame,t),keys[frame*tracks+t]));
            const float time=(float(frame)+.375f)/clip.fps;
            evaluatePose(source,int(i),time,a.data(),sa.data());evaluatePose(copy,int(i),time,b.data(),sb.data());
            CHECK(!std::memcmp(a.data(),b.data(),bones*sizeof(Mat34)) && !std::memcmp(sa.data(),sb.data(),bones*sizeof(Mat34)));
            const int layer=int((i+1)%source.anim_count);
            evaluatePoseLayered(source,int(i),time,layer,time*.5f,.6f,mask.data(),a.data(),sa.data());
            evaluatePoseLayered(copy,int(i),time,layer,time*.5f,.6f,mask.data(),b.data(),sb.data());
            CHECK(!std::memcmp(a.data(),b.data(),bones*sizeof(Mat34)) && !std::memcmp(sa.data(),sb.data(),bones*sizeof(Mat34)));
            for(bool loop:{false,true}) {
                ClipSample x,y;CHECK(sampleClip(source,int(i),time,loop,&x) && sampleClip(copy,int(i),time,loop,&y));
                CHECK(x.frac==y.frac && x.trans_scale==y.trans_scale);
                sampleLocals(x,tracks,la.data());sampleLocals(y,tracks,lb.data());
                CHECK(!std::memcmp(la.data(),lb.data(),tracks*sizeof(LocalTq)));
                buildPose(ska,&x,a.data(),sa.data());buildPose(skb,&y,b.data(),sb.data());
                CHECK(!std::memcmp(a.data(),b.data(),bones*sizeof(Mat34)) && !std::memcmp(sa.data(),sb.data(),bones*sizeof(Mat34)));
            }
        }
    }
    freeSkeleton(&ska);freeSkeleton(&skb);
}
static void compactKeys(const CharacterData& source) {
    CharacterData compact;uint32_t saved=0,borrowed=0;
    CHECK(cloneSegmentedCharacter(source,&compact,mallocKeys,std::free,nullptr,nullptr,nullptr,true,&saved)==LoadError::None);
    if(!compact.data)return;
    const uint32_t tracks=source.info->track_count;
    uint64_t distinct=0,stored=0;uint32_t compact_clips=0;
    for(uint32_t i=0;i<source.anim_count;++i) {
        bool repeat=false;
        for(uint32_t j=0;j<i;++j)repeat|=source.anims[j].key_offset==source.anims[i].key_offset && source.anims[j].frame_count==source.anims[i].frame_count;
        if(repeat)continue;
        distinct+=uint64_t(source.anims[i].frame_count)*tracks*sizeof(dsf::AnimKey);
        stored+=compactClipKeyBytes(source,i);
        if(compact.compact_clips[i].slots){++compact_clips;CHECK(!characterClipKeys(compact,i));}
    }
    CHECK(saved==distinct-stored);
    samePoses(source,compact);
    printf("Compact keys: clips=%u compact=%u full=%llu B stored=%llu B saved=%u B\n",source.anim_count,compact_clips,
           (unsigned long long)distinct,(unsigned long long)stored,saved);
    // A compact donor serves both a full and a compact borrower without any copy.
    for(bool borrower_compact:{false,true}) {
        CharacterData late;uint32_t late_saved=7;
        CHECK(cloneSegmentedCharacter(source,&late,mallocKeys,std::free,nullptr,&compact,&borrowed,borrower_compact,&late_saved)==LoadError::None);
        CHECK(borrowed==distinct && late_saved==0);
        for(uint32_t i=0;i<source.anim_count;++i)CHECK(late.clip_keys[i]==compact.clip_keys[i]);
        samePoses(source,late);freeCharacter(&late);
    }
    // A changed key must not borrow; its clip keeps its own exact copy.
    auto* edited=const_cast<int16_t*>(compact.compact_clips[0].slots?compact.compact_clips[0].rot_constants:compact.clip_keys[0]->q);
    edited[0]^=1;
    CharacterData mixed;
    CHECK(cloneSegmentedCharacter(source,&mixed,mallocKeys,std::free,nullptr,&compact,&borrowed,true,&saved)==LoadError::None);
    CHECK(borrowed<distinct && mixed.clip_keys[0]!=compact.clip_keys[0]);
    samePoses(source,mixed);freeCharacter(&mixed);
    edited[0]^=1;
    // Every allocation boundary, alone and with a compact donor.
    for(uint32_t failure=0;failure<source.anim_count+4;++failure)for(bool with_donor:{false,true}) {
        CharacterData partial;fail_after=int(failure);
        const auto error=cloneSegmentedCharacter(source,&partial,mallocKeys,std::free,nullptr,with_donor?&compact:nullptr,&borrowed,true,&saved);
        fail_after=-1;
        CHECK(error==LoadError::None || error==LoadError::OutOfMemory);
        if(error!=LoadError::None)CHECK(!partial.data && !partial.clip_keys && !partial.compact_clips);
        freeCharacter(&partial);
    }
    // The renderer's upload release keeps compact keys valid.
    CharacterData released;
    CHECK(cloneSegmentedCharacter(source,&released,mallocKeys,std::free,nullptr,nullptr,nullptr,true)==LoadError::None);
    CHECK(releaseCharacterUploadData(&released)==source.vdat_size);
    samePoses(source,released);freeCharacter(&released);
    // The donor may be released first at map teardown.
    CharacterData late;
    CHECK(cloneSegmentedCharacter(source,&late,mallocKeys,std::free,nullptr,&compact,&borrowed,true)==LoadError::None);
    freeCharacter(&compact);CHECK(!compact.compact_clips);freeCharacter(&late);
}
static void* mallocScratch(size_t n){return std::malloc(n);}
// Same core bytes, same offsets into them, same key blocks and the same sharing between clips.
static void sameSegmented(const CharacterData& a,const CharacterData& b) {
    CHECK(a.size==b.size && a.key_count==b.key_count && a.anim_count==b.anim_count && a.format_version==b.format_version);
    if(!a.data || !b.data || a.size!=b.size || a.key_count!=b.key_count || a.anim_count!=b.anim_count)return;
    CHECK(!std::memcmp(a.data,b.data,a.size-a.key_count*sizeof(dsf::AnimKey)));
#define SAME_AT(field,count) CHECK(a.count==b.count && (a.field==nullptr)==(b.field==nullptr) && \
    (!a.field || reinterpret_cast<const uint8_t*>(a.field)-a.data==reinterpret_cast<const uint8_t*>(b.field)-b.data))
    SAME_AT(info,anim_count);SAME_AT(bones,bone_count);SAME_AT(textures,texture_count);SAME_AT(materials,material_count);
    SAME_AT(batches,batch_count);SAME_AT(vdat,vdat_size);SAME_AT(anims,anim_count);SAME_AT(events,event_count);
    SAME_AT(instances,instance_count);SAME_AT(root_motion,anim_count);SAME_AT(root_samples,root_sample_count);
    SAME_AT(obj_action,anim_count);SAME_AT(hit_volumes,hit_volume_count);SAME_AT(combat,anim_count);
    SAME_AT(dummies,dummy_count);SAME_AT(attacks,attack_count);SAME_AT(body_volumes,body_volume_count);
#undef SAME_AT
    CHECK(a.release_clip_keys==b.release_clip_keys && a.keys==a.clip_keys[0] && b.keys==b.clip_keys[0]);
    CHECK((a.borrowed_clip_keys==nullptr)==(b.borrowed_clip_keys==nullptr) && (a.compact_clips==nullptr)==(b.compact_clips==nullptr));
    const uint32_t tracks=a.info->track_count;
    for(uint32_t i=0;i<a.anim_count;++i) {
        for(uint32_t j=0;j<i;++j)CHECK((a.clip_keys[i]==a.clip_keys[j])==(b.clip_keys[i]==b.clip_keys[j]));
        const bool borrowed=a.borrowed_clip_keys && a.borrowed_clip_keys[i];
        CHECK(borrowed==(b.borrowed_clip_keys && b.borrowed_clip_keys[i]));
        if(borrowed)CHECK(a.clip_keys[i]==b.clip_keys[i]);
        const uint32_t frames=a.anims[i].frame_count;
        const CompactClipKeys* ka=a.compact_clips?&a.compact_clips[i]:nullptr;
        const CompactClipKeys* kb=b.compact_clips?&b.compact_clips[i]:nullptr;
        if(ka && ka->slots) {
            const bool same_shape=kb && kb->slots && ka->rot_animated==kb->rot_animated && ka->pos_animated==kb->pos_animated;
            CHECK(same_shape);
            if(!same_shape)continue;
            CHECK(reinterpret_cast<const uint8_t*>(ka->slots)==reinterpret_cast<const uint8_t*>(a.clip_keys[i]));
            CHECK(reinterpret_cast<const uint8_t*>(kb->slots)==reinterpret_cast<const uint8_t*>(b.clip_keys[i]));
            const auto end=[frames](const CompactClipKeys* k){return reinterpret_cast<const uint8_t*>(k->pos_rows+size_t(frames)*k->pos_animated*3);};
            const auto bytes=size_t(end(ka)-reinterpret_cast<const uint8_t*>(ka->slots));
            CHECK(end(kb)-reinterpret_cast<const uint8_t*>(kb->slots)==ptrdiff_t(bytes));
            CHECK(ka->rot_constants-reinterpret_cast<const int16_t*>(ka->slots)==kb->rot_constants-reinterpret_cast<const int16_t*>(kb->slots));
            CHECK(ka->pos_constants-reinterpret_cast<const int16_t*>(ka->slots)==kb->pos_constants-reinterpret_cast<const int16_t*>(kb->slots));
            CHECK(!std::memcmp(ka->slots,kb->slots,bytes));
        } else {
            CHECK(!kb || !kb->slots);
            CHECK(!std::memcmp(a.clip_keys[i],b.clip_keys[i],size_t(frames)*tracks*sizeof(dsf::AnimKey)));
        }
    }
}
// Every key of every clip of `copy` reads as the contiguous source's (through the compact form too).
static void sameKeys(const CharacterData& source,const CharacterData& copy) {
    const uint32_t tracks=source.info->track_count;
    for(uint32_t i=0;i<source.anim_count;++i) {
        const auto* keys=characterClipKeys(source,i);const ClipKeyRows rows=characterClipRows(copy,i);
        bool same=true;
        for(uint32_t f=0;f<source.anims[i].frame_count;++f)for(uint32_t t=0;t<tracks;++t)
            same&=sameKey(clipFrameKey(rows,f,t),keys[f*tracks+t]);
        CHECK(same);
    }
}
static std::vector<uint8_t> fileBytes(const char* path) {
    std::vector<uint8_t> b;FILE* f=std::fopen(path,"rb");if(!f)return b;
    std::fseek(f,0,SEEK_END);b.resize(size_t(std::ftell(f)));std::fseek(f,0,SEEK_SET);
    if(std::fread(b.data(),1,b.size(),f)!=b.size())b.clear();
    std::fclose(f);return b;
}
static std::string writeTemp(const std::vector<uint8_t>& bytes) {
    char name[]="/tmp/dsa_streamXXXXXX";const int fd=mkstemp(name);CHECK(fd>=0);if(fd<0)return "";
    CHECK(write(fd,bytes.data(),bytes.size())==ssize_t(bytes.size()));close(fd);return name;
}
static void resealCrc(std::vector<uint8_t>& b) {
    dsf::FileHeader h;std::memcpy(&h,b.data(),sizeof(h));
    h.meta_crc32=crc32(b.data()+sizeof(h),h.meta_end-sizeof(h));std::memcpy(b.data(),&h,sizeof(h));
}
// The same file with its distinct clip blocks in reverse order and unused bytes before, between and
// after them (the converter writes them in clip order, back to back): reads out of file order.
static std::vector<uint8_t> relaid(const std::vector<uint8_t>& file,const CharacterData& source) {
    dsf::FileHeader h;std::memcpy(&h,file.data(),sizeof(h));
    std::vector<dsf::SectionEntry> table(h.section_count);
    std::memcpy(table.data(),file.data()+sizeof(h),table.size()*sizeof(dsf::SectionEntry));
    uint32_t keys=0;for(uint32_t i=0;i<h.section_count;++i)if(table[i].type==dsf::kSecCharKeys)keys=i;
    const uint32_t ko=table[keys].offset,ks=table[keys].size,tracks=source.info->track_count;
    std::vector<uint32_t> first;   // distinct clips
    for(uint32_t i=0;i<source.anim_count;++i) {
        bool repeat=false;
        for(uint32_t j=0;j<i;++j)repeat|=source.anims[j].key_offset==source.anims[i].key_offset && source.anims[j].frame_count==source.anims[i].frame_count;
        if(!repeat)first.push_back(i);
    }
    std::vector<uint8_t> block(32,0xA5);std::vector<uint32_t> moved(source.anim_count,0);
    for(size_t k=first.size();k-->0;) {
        const auto& a=source.anims[first[k]];const size_t bytes=size_t(a.frame_count)*tracks*sizeof(dsf::AnimKey);
        moved[first[k]]=uint32_t(block.size());
        block.insert(block.end(),file.data()+ko+a.key_offset,file.data()+ko+a.key_offset+bytes);
        block.insert(block.end(),16,0x5A);
    }
    const int64_t delta=int64_t(block.size())-ks;
    std::vector<uint8_t> out(file.begin(),file.begin()+ko);
    out.insert(out.end(),block.begin(),block.end());
    out.insert(out.end(),file.begin()+ko+ks,file.end());
    h.file_size=uint32_t(out.size());if(h.meta_end>=ko+ks)h.meta_end=uint32_t(h.meta_end+delta);
    for(auto& e:table)if(e.offset>=ko+ks)e.offset=uint32_t(e.offset+delta);
    table[keys].size=uint32_t(block.size());table[keys].count=uint32_t(block.size()/sizeof(dsf::AnimKey));
    std::memcpy(out.data(),&h,sizeof(h));std::memcpy(out.data()+sizeof(h),table.data(),table.size()*sizeof(dsf::SectionEntry));
    uint32_t anims=0;for(uint32_t i=0;i<h.section_count;++i)if(table[i].type==dsf::kSecCharAnims)anims=table[i].offset;
    for(uint32_t i=0;i<source.anim_count;++i) {
        uint32_t shared=i;
        for(uint32_t j=0;j<i && shared==i;++j)if(source.anims[j].key_offset==source.anims[i].key_offset && source.anims[j].frame_count==source.anims[i].frame_count)shared=j;
        dsf::CharAnim a;std::memcpy(&a,out.data()+anims+i*sizeof(a),sizeof(a));a.key_offset=moved[shared];
        std::memcpy(out.data()+anims+i*sizeof(a),&a,sizeof(a));
    }
    resealCrc(out);return out;
}
static LoadError streamFile(const char* path,CharacterData* out,bool compact,const CharacterData* donor=nullptr,
                            uint32_t* saved=nullptr,uint32_t* scratch=nullptr,uint32_t* borrowed=nullptr) {
    return loadSegmentedCharacter(path,out,mallocKeys,std::free,nullptr,mallocScratch,std::free,donor,borrowed,compact,saved,scratch);
}
// loadSegmentedCharacter: the result of cloneSegmentedCharacter on the whole file, read clip by clip.
static void streamed(const char* path,const CharacterData& source) {
    const uint32_t tracks=source.info->track_count;
    uint32_t largest=0,distinct=0;
    for(uint32_t i=0;i<source.anim_count;++i) {
        const uint32_t bytes=source.anims[i].frame_count*tracks*uint32_t(sizeof(dsf::AnimKey));largest=bytes>largest?bytes:largest;
        bool repeat=false;
        for(uint32_t j=0;j<i;++j)repeat|=source.anims[j].key_offset==source.anims[i].key_offset && source.anims[j].frame_count==source.anims[i].frame_count;
        distinct+=!repeat;
    }
    for(bool compact:{false,true}) {
        CharacterData cloned,read;uint32_t clone_saved=1,read_saved=2,scratch=0;
        CHECK(cloneSegmentedCharacter(source,&cloned,mallocKeys,std::free,nullptr,nullptr,nullptr,compact,&clone_saved)==LoadError::None);
        CHECK(streamFile(path,&read,compact,nullptr,&read_saved,&scratch)==LoadError::None);
        CHECK(clone_saved==read_saved && scratch==largest);
        sameSegmented(cloned,read);sameKeys(source,read);
        if(compact)samePoses(source,read);
        // A donor with every clip: all borrowed, as the clone borrows.
        CharacterData lent,lent_clone;uint32_t b0=1,b1=2;
        CHECK(streamFile(path,&lent,compact,&cloned,nullptr,nullptr,&b1)==LoadError::None);
        CHECK(cloneSegmentedCharacter(source,&lent_clone,mallocKeys,std::free,nullptr,&cloned,&b0,compact)==LoadError::None);
        CHECK(b0==b1);sameSegmented(lent_clone,lent);
        freeCharacter(&lent);freeCharacter(&lent_clone);
        freeCharacter(&cloned);freeCharacter(&read);
    }
    // SegmentedCharacterStream: any budget gives the whole-file result; budget 1 stores one distinct
    // clip per step; abort() mid-way releases the clips read so far (ASan reports a leak otherwise).
    for(uint32_t budget:{1u,largest,largest*3u,UINT32_MAX}) {
        CharacterData whole,stepped;CHECK(streamFile(path,&whole,true)==LoadError::None);
        SegmentedCharacterStream stream;bool done=false;uint32_t steps=0;
        LoadError e=stream.begin(path,mallocKeys,std::free,nullptr,mallocScratch,std::free,nullptr,true);
        CHECK(stream.active() && stream.scratchBytes()==largest);
        while(e==LoadError::None && !done){e=stream.step(budget,&stepped,&done);++steps;}
        CHECK(e==LoadError::None && done && !stream.active() && stepped.data);
        if(budget==1)CHECK(steps==distinct);
        if(budget==UINT32_MAX)CHECK(steps==1);
        sameSegmented(whole,stepped);samePoses(source,stepped);
        freeCharacter(&whole);freeCharacter(&stepped);
    }
    if(distinct>1) {
        SegmentedCharacterStream stream;CharacterData none;bool done=true;
        CHECK(stream.begin(path,mallocKeys,std::free,nullptr,mallocScratch,std::free,nullptr,true)==LoadError::None);
        CHECK(stream.step(1,&none,&done)==LoadError::None && !done && stream.active() && !none.data);
        stream.abort();CHECK(!stream.active() && !none.data);
    }
    {   // What the load asks for, kept after a refusal: the KEYS section and the scratch block requested
        // (the weapon pack residency's geometry claim estimates a refused pack's whole load from them).
        const uint32_t section=source.key_count*uint32_t(sizeof(dsf::AnimKey));
        SegmentedCharacterStream stream;
        CHECK(stream.keySectionBytes()==0 && stream.scratchRequested()==0);
        CHECK(stream.begin(path,mallocKeys,std::free,nullptr,mallocScratch,std::free,nullptr,true)==LoadError::None);
        CHECK(stream.keySectionBytes()==section && stream.scratchRequested()==largest && stream.scratchBytes()==largest);
        stream.abort();
        CHECK(stream.begin(path,mallocKeys,std::free,nullptr,[](size_t)->void*{return nullptr;},std::free,nullptr,true)==
              LoadError::OutOfMemory);
        CHECK(!stream.active() && stream.scratchBytes()==0);
        CHECK(stream.keySectionBytes()==section && stream.scratchRequested()==largest);
    }
    {   // A core block of the caller's own allocator goes back to it, whoever frees the character.
        static int cores;cores=0;
        const auto take=[](size_t n)->void*{++cores;auto* p=static_cast<uint8_t*>(std::malloc(n+16));return p?p+16:nullptr;};
        const auto give=[](void* p){if(p){--cores;std::free(static_cast<uint8_t*>(p)-16);}};
        for(int end=0;end<3;++end) {
            SegmentedCharacterStream stream;CharacterData fresh,core;bool done=false;
            CHECK(stream.begin(path,mallocKeys,std::free,nullptr,mallocScratch,std::free,nullptr,true,take,give)==LoadError::None && cores==1);
            if(end==0){stream.abort();CHECK(cores==0);continue;}
            while(!done)CHECK(stream.step(UINT32_MAX,&fresh,&done)==LoadError::None);
            CHECK(cores==1 && releaseCharacterUploadData(&fresh)==0); // its realloc is not this block's
            if(end==1)freeCharacter(&fresh);
            else {
                CHECK(streamFile(path,&core,true)==LoadError::None && releaseCharacterKeys(&core)>0);
                CHECK(adoptCharacterKeys(&core,&fresh)==LoadError::None && !fresh.data);
                freeCharacter(&core);
            }
            CHECK(cores==0);
        }
        SegmentedCharacterStream refused;
        CHECK(refused.begin(path,mallocKeys,std::free,nullptr,mallocScratch,std::free,nullptr,true,[](size_t)->void*{return nullptr;},give)==
              LoadError::OutOfMemory && !refused.active());
    }
    // Every allocation boundary: core, tables, scratch, each owned clip.
    for(uint32_t failure=0;failure<distinct+6;++failure) {
        CharacterData partial;fail_after=int(failure);
        const auto error=streamFile(path,&partial,true);fail_after=-1;
        CHECK(error==LoadError::None || error==LoadError::OutOfMemory);
        if(error!=LoadError::None)CHECK(!partial.data && !partial.clip_keys && !partial.compact_clips);
        freeCharacter(&partial);
    }
    const std::vector<uint8_t> file=fileBytes(path);CHECK(file.size()==source.size);
    if(file.size()!=source.size)return;
    dsf::FileHeader h;std::memcpy(&h,file.data(),sizeof(h));
    const uint32_t key_offset=uint32_t(reinterpret_cast<const uint8_t*>(source.keys)-source.data);
    const uint32_t key_bytes=source.key_count*uint32_t(sizeof(dsf::AnimKey));
    // meta_crc32 covers every KEYS byte and the core on both sides of it.
    for(uint32_t at:{key_offset,key_offset+key_bytes/2,key_offset+key_bytes-1,key_offset-1,h.meta_end-1}) {
        std::vector<uint8_t> bad=file;bad[at]^=0x10;const std::string name=writeTemp(bad);
        CharacterData x,y;std::vector<uint8_t> copy=bad;
        const auto contiguous=parseCharacter(copy.data(),uint32_t(copy.size()),&y);
        const auto error=streamFile(name.c_str(),&x,true);
        CHECK(contiguous!=LoadError::None && error!=LoadError::None && !x.data);
        if(at>=key_offset && at<key_offset+key_bytes)CHECK(error==LoadError::CrcMismatch);
        unlink(name.c_str());
    }
    {   // A section moved into the KEYS bytes parses as a contiguous file, but the core block has no
        // such bytes: refused, never read from the wrong place.
        std::vector<uint8_t> moved=file;std::vector<dsf::SectionEntry> table(h.section_count);
        std::memcpy(table.data(),moved.data()+sizeof(h),table.size()*sizeof(dsf::SectionEntry));
        for(auto& e:table)if(e.type==dsf::kSecCharEvents && e.size<=key_bytes)e.offset=key_offset;
        std::memcpy(moved.data()+sizeof(h),table.data(),table.size()*sizeof(dsf::SectionEntry));resealCrc(moved);
        std::vector<uint8_t> copy=moved;CharacterData y;
        const bool accepted=parseCharacter(copy.data(),uint32_t(copy.size()),&y)==LoadError::None;
        const std::string name=writeTemp(moved);CharacterData x;
        CHECK(streamFile(name.c_str(),&x,true)==(accepted?LoadError::BadSectionTable:streamFile(name.c_str(),&x,true)) && !x.data);
        if(accepted)std::printf("Streamed load refuses a section inside KEYS (contiguous parse accepts it)\n");
        unlink(name.c_str());
    }
    if(source.anim_count>1) {   // Clip 1 starting at clip 0's last row: read again, its new bytes checked once.
        std::vector<uint8_t> overlap=file;
        const uint32_t anims=uint32_t(reinterpret_cast<const uint8_t*>(source.anims)-source.data);
        dsf::CharAnim a0,a1;std::memcpy(&a0,overlap.data()+anims,sizeof(a0));std::memcpy(&a1,overlap.data()+anims+sizeof(a1),sizeof(a1));
        const uint32_t start=a0.key_offset+(a0.frame_count-1u)*tracks*uint32_t(sizeof(dsf::AnimKey));
        const uint64_t end=start+uint64_t(a1.frame_count)*tracks*sizeof(dsf::AnimKey);
        const uint64_t end0=a0.key_offset+uint64_t(a0.frame_count)*tracks*sizeof(dsf::AnimKey);
        if(start>a0.key_offset && end>end0 && end<=key_bytes) {
            a1.key_offset=start;std::memcpy(overlap.data()+anims+sizeof(a1),&a1,sizeof(a1));resealCrc(overlap);
            std::vector<uint8_t> copy=overlap;CharacterData contiguous;
            CHECK(parseCharacter(copy.data(),uint32_t(copy.size()),&contiguous)==LoadError::None);
            const std::string name=writeTemp(overlap);CharacterData cloned,read;
            if(contiguous.data)CHECK(cloneSegmentedCharacter(contiguous,&cloned,mallocKeys,std::free,nullptr,nullptr,nullptr,true)==LoadError::None);
            CHECK(streamFile(name.c_str(),&read,true)==LoadError::None);
            sameSegmented(cloned,read);freeCharacter(&cloned);freeCharacter(&read);unlink(name.c_str());
            std::printf("Streamed load of overlapping clip ranges matches the clone\n");
        }
    }
    {   // A shorter file.
        std::vector<uint8_t> cut(file.begin(),file.end()-16);const std::string name=writeTemp(cut);
        CharacterData x;CHECK(streamFile(name.c_str(),&x,true)!=LoadError::None && !x.data);unlink(name.c_str());
    }
    // Clips out of file order with unused bytes around them: same keys, and the unused bytes are checked.
    std::vector<uint8_t> moved=relaid(file,source);const std::string name=writeTemp(moved);
    std::vector<uint8_t> copy=moved;CharacterData contiguous;
    CHECK(parseCharacter(copy.data(),uint32_t(copy.size()),&contiguous)==LoadError::None);
    if(contiguous.data) {
        CharacterData cloned,read;
        CHECK(cloneSegmentedCharacter(contiguous,&cloned,mallocKeys,std::free,nullptr,nullptr,nullptr,true)==LoadError::None);
        CHECK(streamFile(name.c_str(),&read,true)==LoadError::None);
        sameSegmented(cloned,read);if(read.data)sameKeys(source,read);
        freeCharacter(&cloned);freeCharacter(&read);
    }
    unlink(name.c_str());
    dsf::FileHeader mh;std::memcpy(&mh,moved.data(),sizeof(mh));
    for(uint32_t at:{key_offset+3u,key_offset+uint32_t(moved.size()-file.size())+key_bytes-5u}) {   // padding before / after the blocks
        std::vector<uint8_t> bad=moved;bad[at]^=0x01;const std::string bad_name=writeTemp(bad);
        CharacterData x;CHECK(streamFile(bad_name.c_str(),&x,true)==LoadError::CrcMismatch && !x.data);unlink(bad_name.c_str());
    }
    std::printf("Streamed segmented load: clips=%u distinct=%u scratch=%u B key_bytes=%u B, identical to the clone\n",
                source.anim_count,distinct,largest,key_bytes);
}
// A clip whose keys lie in another character's file (kAnimExternal): the loader that takes no donor refuses the file, for
// nothing could be posed from it; with the donor every key reads as the source's.
static void externalClips(const char* path,const CharacterData& source) {
    std::vector<uint8_t> file=fileBytes(path);
    const uint32_t anims=uint32_t(reinterpret_cast<const uint8_t*>(source.anims)-source.data);
    dsf::CharAnim a;std::memcpy(&a,file.data()+anims,sizeof(a));
    a.flags|=dsf::kAnimExternal;
    a.key_offset=crc32(reinterpret_cast<const uint8_t*>(characterClipKeys(source,0)),size_t(a.frame_count)*source.info->track_count*sizeof(dsf::AnimKey));
    std::memcpy(file.data()+anims,&a,sizeof(a));resealCrc(file);
    const std::string name=writeTemp(file);
    CharacterData plain,alone,bound,donor;
    CHECK(loadCharacter(name.c_str(),&plain)==LoadError::BadReference && !plain.data && !plain.anims);
    CHECK(streamFile(name.c_str(),&alone,true)==LoadError::BadReference && !alone.data);
    CHECK(streamFile(path,&donor,true)==LoadError::None);
    CHECK(streamFile(name.c_str(),&bound,true,&donor)==LoadError::None);
    if(bound.data)sameKeys(source,bound);
    freeCharacter(&plain);freeCharacter(&bound);freeCharacter(&donor);unlink(name.c_str());
}
static void uploadLifetime(const CharacterData& source,bool split,int mode) {
    CharacterData data;
    if(split)CHECK(cloneSegmentedCharacter(source,&data)==LoadError::None);
    else {
        auto* copy=static_cast<uint8_t*>(std::malloc(source.size));CHECK(copy);if(!copy)return;
        std::memcpy(copy,source.data,source.size);CHECK(parseCharacter(copy,source.size,&data)==LoadError::None);
    }
    if(!data.data)return;
    const uint32_t original_size=data.size,mesh=data.vdat_size;
    std::vector<uint8_t> gpu(data.vdat,data.vdat+mesh); // renderer's independent upload owner
    shrink_mode=mode;const auto released=releaseCharacterUploadData(&data);shrink_mode=0;
    CHECK(released==(mode==1?0:mesh));CHECK(data.size==original_size-released);
    CHECK(!data.vdat && data.vdat_size==0);CHECK(releaseCharacterUploadData(&data)==0);
    CHECK(!std::memcmp(gpu.data(),source.vdat,mesh));
#define SAME_UPLOAD(field,count) CHECK(!(count) || !std::memcmp(data.field,source.field,size_t(count)*sizeof(*source.field)))
    SAME_UPLOAD(info,1);SAME_UPLOAD(bones,source.bone_count);SAME_UPLOAD(batches,source.batch_count);
    SAME_UPLOAD(textures,source.texture_count);SAME_UPLOAD(materials,source.material_count);
    SAME_UPLOAD(anims,source.anim_count);SAME_UPLOAD(events,source.event_count);SAME_UPLOAD(instances,source.instance_count);
    SAME_UPLOAD(root_motion,source.root_motion?source.anim_count:0);SAME_UPLOAD(root_samples,source.root_sample_count);
    SAME_UPLOAD(obj_action,source.obj_action?1:0);SAME_UPLOAD(combat,source.combat?1:0);
    SAME_UPLOAD(hit_volumes,source.hit_volume_count);SAME_UPLOAD(dummies,source.dummy_count);
    SAME_UPLOAD(attacks,source.attack_count);SAME_UPLOAD(body_volumes,source.body_volume_count);
#undef SAME_UPLOAD
    std::vector<Mat34> a(source.bone_count),b(source.bone_count),sa(source.bone_count),sb(source.bone_count);
    for(unsigned i=0;i<source.anim_count;++i) {
        const auto& clip=source.anims[i];
        CHECK(!std::memcmp(characterClipKeys(source,i),characterClipKeys(data,i),size_t(clip.frame_count)*source.info->track_count*sizeof(dsf::AnimKey)));
        for(unsigned f=0;f<clip.frame_count;++f) {
            const float time=(float(f)+.375f)/clip.fps;
            evaluatePose(source,int(i),time,a.data(),sa.data());evaluatePose(data,int(i),time,b.data(),sb.data());
            CHECK(!std::memcmp(a.data(),b.data(),a.size()*sizeof(Mat34)));
            CHECK(!std::memcmp(sa.data(),sb.data(),sa.size()*sizeof(Mat34)));
            Vec3 x,y;float ax=0,ay=0;bool hx=rootMotionDelta(source,i,0,time,&x,&ax),hy=rootMotionDelta(data,i,0,time,&y,&ay);
            CHECK(hx==hy);if(hx)CHECK(!std::memcmp(&x,&y,sizeof(x))&&ax==ay);
        }
    }
    evaluatePose(source,-1,0,a.data(),sa.data());evaluatePose(data,-1,0,b.data(),sb.data());
    CHECK(!std::memcmp(a.data(),b.data(),a.size()*sizeof(Mat34)));
    CHECK(!std::memcmp(sa.data(),sb.data(),sa.size()*sizeof(Mat34)));
    if(data.anim_count && data.key_count){exercise(data,9);allocationFailures(data);}
    freeCharacter(&data);freeCharacter(&data);
    std::printf("Character upload lifetime segmented=%u shrink_mode=%d released=%u\n",unsigned(split),mode,released);
}
// CompositeCharacter: an allocation failure keeps the previous view; on a real character, a compact
// segmented copy as a part repeats every clip identically (all skipped, the view samples the base).
static void compositeCharacter(const CharacterData& base) {
    CharacterData copy;
    CHECK(cloneSegmentedCharacter(base,&copy,mallocKeys,std::free,nullptr,nullptr,nullptr,true)==LoadError::None);
    if(!copy.data)return;
    for(int order=0;order<2;++order) {
        const CharacterData& b=order?copy:base;const CharacterData* part[1]={order?&base:&copy};
        CompositeCharacter comp;CHECK(comp.build(b,part,1)==LoadError::None);
        const CharacterData& v=comp.view();uint64_t clip_events=0,view_events=0;
        for(uint32_t i=0;i<b.anim_count;++i)clip_events+=b.anims[i].event_count;
        for(uint32_t i=0;i<v.anim_count;++i)view_events+=v.anims[i].event_count;
        CHECK(v.anim_count==b.anim_count && view_events==clip_events); // the skipped duplicates add no events
        bool owners=true;for(uint32_t i=0;i<v.anim_count;++i)owners=owners && comp.partOfClip(i)==0 && v.anims[i].id==b.anims[i].id &&
            characterClipEvents(v,i)==characterClipEvents(b,i);  // the base's events, not a copy
        CHECK(owners);
        std::vector<Mat34> a(b.bone_count),sa(b.bone_count),m(b.bone_count),sm(b.bone_count);
        for(uint32_t i=0;i<v.anim_count;i+=1+v.anim_count/16)for(float t:{0.f,.37f,1.1f}) {
            evaluatePose(v,int(i),t,a.data(),sa.data());evaluatePose(*part[0],int(i),t,m.data(),sm.data());
            CHECK(!std::memcmp(sa.data(),sm.data(),sa.size()*sizeof(Mat34)));
            Vec3 dv,dp;float yv=0,yp=0;
            const bool hv=rootMotionDelta(v,i,0,t,&dv,&yv),hp=rootMotionDelta(*part[0],i,0,t,&dp,&yp);
            CHECK(hv==hp);if(hv)CHECK(dv.x==dp.x && dv.y==dp.y && dv.z==dp.z && yv==yp);
        }
        CompositeCharacter alone;CHECK(alone.build(b,nullptr,0)==LoadError::None);
        // The part adds only hit volumes (HITV: the base's, then the parts'; the base's alone are not copied).
        const size_t hit_bytes=part[0]->hit_volume_count?(b.hit_volume_count+part[0]->hit_volume_count)*sizeof(dsf::CharHitVolume):0;
        CHECK(alone.memoryBytes()+hit_bytes==comp.memoryBytes() && alone.view().hit_volumes==b.hit_volumes);
        CHECK(v.hit_volume_count==b.hit_volume_count+part[0]->hit_volume_count);
        CHECK(alone.view().anim_count==v.anim_count && !v.events && !v.root_samples);
        const CharacterData before=v;const uint32_t bytes=comp.memoryBytes();
        fail_after=0;const LoadError oom=comp.build(b,part,1);fail_after=-1;
        CHECK(oom==LoadError::OutOfMemory && !std::memcmp(&before,&comp.view(),sizeof(before)) && comp.memoryBytes()==bytes);
        std::printf("Composite %s base: %u clips, %u events, %u root samples, view block %u B (base alone %u B)\n",
                    order?"compact":"contiguous",unsigned(v.anim_count),unsigned(view_events),unsigned(b.root_sample_count),
                    unsigned(bytes),unsigned(alone.memoryBytes()));
    }
    freeCharacter(&copy);
}
int main(int argc,char**argv) {
    animtest::SyntheticCharacter synthetic;exercise(synthetic.data,9);allocationFailures(synthetic.data);
    {CompositeCharacter empty;fail_after=0;CHECK(empty.build(synthetic.data,nullptr,0)==LoadError::OutOfMemory);fail_after=-1;
     CHECK(empty.view().anim_count==0 && empty.memoryBytes()==0);CHECK(empty.build(synthetic.data,nullptr,0)==LoadError::None);}
    for(int i=1;i<argc;++i){CharacterData data;CHECK(loadCharacter(argv[i],&data)==LoadError::None);if(data.data){
        const bool animated=data.anim_count && data.key_count && data.info->track_count;
        if(animated){exercise(data,9);allocationFailures(data);segmented(data);borrowedKeys(data);compactKeys(data);compositeCharacter(data);streamed(argv[i],data);externalClips(argv[i],data);}
        for(bool split:{false,true})if(!split || animated)for(int mode=0;mode<3;++mode)uploadLifetime(data,split,mode);
        CharacterData invalid=data;invalid.vdat=reinterpret_cast<const uint8_t*>(data.anims);invalid.vdat_size=16;
        CHECK(releaseCharacterUploadData(&invalid)==0 && invalid.vdat_size==16);
        freeCharacter(&data);}}
    GeometryAllocationTrace trace;CHECK(trace.count()==0);
    for(uint32_t i=0;i<20;++i)trace.push({i,100+i,1248896,4432224,25000000,1000,20000000,3});
    CHECK(trace.count()==8 && trace.overwritten()==12);
    for(uint32_t i=0;i<trace.count();++i){CHECK(trace.at(i).sequence==12+i);CHECK(trace.at(i).requested==1248896);}
    trace.clear();CHECK(trace.count()==0 && trace.overwritten()==0);
    LinearMemorySnapshot memory;memory.complete=true;memory.free=4096;memory.largest=512;
    CHECK(shouldDeferGeometry(1024,2,memory,false));
    CHECK(!shouldDeferGeometry(1024,0,memory,false));
    CHECK(!shouldDeferGeometry(1024,2,memory,true)); // repeated physical pressure needs its separate guarded reclaim path
    CHECK(!shouldDeferGeometry(512,2,memory,false));
    CHECK(!shouldDeferGeometry(0,2,memory,false));
    memory.complete=false;CHECK(!shouldDeferGeometry(1024,2,memory,false));
    trace.request(304,0);GeometryAllocationFailure wait{};wait.frame=100;wait.deferred=2;trace.push(wait,1);
    CHECK(trace.unresolved()==1 && trace.observedThisOrPreviousFrame(304,0,100));
    CHECK(trace.observedThisOrPreviousFrame(304,0,101) && !trace.observedThisOrPreviousFrame(304,0,102));
    CHECK(!trace.observedThisOrPreviousFrame(304,1,101));
    trace.allocated(19,0,101);trace.ready(304,0,102);CHECK(trace.unresolved()==1); // wrong owner/no allocation
    trace.allocated(304,0,101);CHECK(trace.unresolved()==1 && trace.failureClass(0).allocated);
    trace.ready(304,0,103);CHECK(trace.unresolved()==0 && !trace.failureClass(0).pending);
    CHECK(trace.failureClass(0).max_allocate_delay==1 && trace.failureClass(0).max_ready_delay==3);
    wait.frame=200;trace.push(wait,2);CHECK(trace.unresolved()==1 && !trace.failureClass(0).allocated);
    trace.allocated(304,0,202);trace.ready(304,0,204);CHECK(trace.unresolved()==0 && trace.failureClass(0).resolved==2);
    CHECK(trace.failureClass(0).max_allocate_delay==2 && trace.failureClass(0).max_ready_delay==4);
    CHECK(trace.failureClass(0).gpu_waits==1 && trace.failureClass(0).pressure_waits==1);
    trace.clear();CHECK(trace.unresolved()==0 && !trace.observedThisOrPreviousFrame(304,0,204));
    trace.request(304,0);wait.frame=100;trace.push(wait,1);
    trace.cancel(19,0,101,1);CHECK(trace.unresolved()==1);
    trace.cancel(304,0,101,1);CHECK(trace.unresolved()==0 && trace.failureClass(0).resolved==0 && trace.failureClass(0).cancelled==1);
    wait.frame=200;trace.push(wait,2);trace.allocated(304,0,201);
    trace.cancel(304,0,202,1);CHECK(trace.unresolved()==1); // candidate skip cannot cancel an allocated owner
    trace.cancel(304,0,202,2,true);CHECK(trace.unresolved()==0 && trace.failureClass(0).cancelled==2);
    wait.frame=300;trace.push(wait,2);trace.closeScope(302);
    CHECK(trace.unresolved()==0 && trace.failureClass(0).cancelled==3 && trace.failureClass(0).max_cancel_delay==2);
    wait.frame=400;trace.push(wait,2);trace.allocated(304,0,401);trace.ready(304,0,402);
    CHECK(trace.unresolved()==0 && trace.failureClass(0).resolved==1 && trace.failureClass(0).cancelled==3);
    std::printf("Geometry readiness trace ARM-layout-compatible bytes=%zu, bounded wait/retry/recovery checks passed\n",sizeof(GeometryAllocationTrace));
    std::printf("NPC resource ownership: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
