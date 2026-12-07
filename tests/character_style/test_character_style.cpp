// Uses the real runtime DSA loader/evaluator. No synthetic gameplay acceptance.
#include "engine/anim/character.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

static unsigned checks=0, failures=0;
#define CHECK(x) do { ++checks; if(!(x)) { ++failures; std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); } } while(0)
using Key=std::array<int32_t,14>;
static Key key(const uint8_t* v,const dsf::SkinBatch& b) {
    Key out{};int16_t pos[4],uv[2];std::memcpy(pos,v,8);std::memcpy(uv,v+20,4);
    for(int i=0;i<3;++i)out[i]=pos[i];
    out[3]=b.material;
    for(int i=0;i<2;++i) {float f=uv[i]*b.uv_scale;std::memcpy(&out[4+i],&f,4);}
    std::vector<std::pair<int,int>> skin;
    for(int i=0;i<4;++i)if(v[16+i])skin.emplace_back(b.palette[v[12+i]/3],v[16+i]);
    std::sort(skin.begin(),skin.end());
    for(size_t i=0;i<4;++i) {out[6+2*i]=i<skin.size()?skin[i].first:-1;out[7+2*i]=i<skin.size()?skin[i].second:0;}
    return out;
}

int main(int argc,char** argv) {
    if(argc<3) {std::fprintf(stderr,"usage: character_style_check SOURCE_BUNDLE PSX_BUNDLE [POSE_DIR]\n");return 2;}
    for(const char* model:{"c0000","c2500","c2232"}) {
        ds::CharacterData before,after;
        std::string suffix=std::string("/maps/m18_01_00_00/chars/")+model+"/"+model+".dsa";
        CHECK(ds::loadCharacter((argv[1]+suffix).c_str(),&before)==ds::LoadError::None);
        CHECK(ds::loadCharacter((argv[2]+suffix).c_str(),&after)==ds::LoadError::None);
        if(!before.info || !after.info)return 1;
        CHECK(before.bone_count==after.bone_count);
        CHECK(before.anim_count==after.anim_count);
        CHECK(before.event_count==after.event_count);
        CHECK(std::memcmp(before.bones,after.bones,before.bone_count*sizeof(dsf::CharBone))==0);
        CHECK(std::memcmp(before.anims,after.anims,before.anim_count*sizeof(dsf::CharAnim))==0);
        CHECK(before.key_count==after.key_count);
        CHECK(std::memcmp(before.keys,after.keys,before.key_count*sizeof(dsf::AnimKey))==0);
        CHECK(std::memcmp(before.events,after.events,before.event_count*sizeof(dsf::TaeEvent))==0);
        std::set<Key> vertices;
        for(uint32_t b=0;b<before.batch_count;++b) {
            const auto& batch=before.batches[b];
            for(uint32_t v=0;v<batch.vertex_count;++v)
                vertices.insert(key(before.vdat+batch.vertex_offset+v*dsf::kSkinnedStride,batch));
        }
        uint32_t tris=0;
        for(uint32_t b=0;b<after.batch_count;++b) {
            const auto& batch=after.batches[b];tris+=batch.index_count/3;
            CHECK(batch.palette_count<=dsf::kMaxPalette);
            for(uint32_t v=0;v<batch.vertex_count;++v)
                CHECK(vertices.count(key(after.vdat+batch.vertex_offset+v*dsf::kSkinnedStride,batch))==1);
        }
        // Conservative silhouette-preserving profile; the initial aggressive
        // 1500/900 budget failed visual review (thin limbs collapsed).
        CHECK(tris<=(std::strcmp(model,"c0000")==0?3000u:std::strcmp(model,"c2232")==0?6500u:1200u));
        std::vector<ds::Mat34> m0(before.bone_count),s0(before.bone_count),m1(after.bone_count),s1(after.bone_count);
        // Every supported animation at start, middle and end; all palettes remain
        // compatible with the exact runtime pose evaluator, including attachment bones.
        for(uint32_t a=0;a<before.anim_count;++a)for(float fraction:{0.f,.5f,1.f}) {
            float t=before.anims[a].duration*fraction;
            ds::evaluatePose(before,int(a),t,m0.data(),s0.data());
            ds::evaluatePose(after,int(a),t,m1.data(),s1.data());
            for(uint32_t b=0;b<before.bone_count;++b)for(int i=0;i<3;++i)for(int j=0;j<4;++j) {
                CHECK(std::isfinite(s1[b].m[i][j]));
                CHECK(std::fabs(s0[b].m[i][j]-s1[b].m[i][j])<1e-6f);
            }
            // Optional host-visualization data: raw runtime skin matrices only,
            // not a new runtime format. Python preview does not resample HKX/DSA.
            const auto id=before.anims[a].id;
            if(argc>3 && fraction==.5f && (id==0 || id==200 || id==233000 || id==3000 || id==3001 || id==3008 || id==2200)) {
                std::filesystem::create_directories(argv[3]);
                std::string file=std::string(argv[3])+"/"+model+"-"+std::to_string(id)+".bin";
                FILE* f=std::fopen(file.c_str(),"wb");CHECK(f!=nullptr);
                if(f) {CHECK(std::fwrite(s0.data(),sizeof(ds::Mat34),s0.size(),f)==s0.size());CHECK(std::fclose(f)==0);}
            }
        }
        std::printf("%s: %u triangles, %u bones, %u clips, %u events\n",model,tris,after.bone_count,after.anim_count,after.event_count);
        ds::freeCharacter(&before);ds::freeCharacter(&after);
    }
    std::printf("%u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
