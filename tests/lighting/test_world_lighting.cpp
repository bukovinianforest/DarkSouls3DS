#include "lighting/lighting_system.h"
#include "lighting/preview/lighting_views.h"
#include "engine/collision/collision_world.h"
#include "visuals/bonfire_quad.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace ds;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"world lighting %d: %s\n",__LINE__,#x);}}while(0)
static const char* name(const void* p,uint32_t i){return static_cast<const CollisionData*>(p)->parts[i].name;}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    char path[1024];std::snprintf(path,sizeof(path),"%s/lighting.dsl",argv[1]);
    LightingData data;CHECK(loadLighting(path,&data)==LoadError::None);if(!data.data)return 1;
    std::snprintf(path,sizeof(path),"%s/collision.dsc",argv[1]);CollisionData coll;
    CHECK(loadCollision(path,&coll)==LoadError::None);if(!coll.data){freeLighting(&data);return 1;}
    CollisionWorld world;CHECK(world.init(&coll));LightingSystem sys;
    CHECK(sys.init(&data,name,&coll,coll.part_count,{}));
    {
        // Do not silently load the rejected gamma2 colour policy with legacy
        // shaders. The matching corrected manifest must select fresh assets.
        std::vector<uint8_t> b(data.data,data.data+data.size);
        auto* in=reinterpret_cast<dsl::LightingInfo*>(b.data()+(reinterpret_cast<const uint8_t*>(data.info)-data.data));
        in->flags=1;
        auto* h=reinterpret_cast<dsf::FileHeader*>(b.data());h->meta_crc32=crc32(b.data()+sizeof(*h),h->meta_end-sizeof(*h));
        LightingData rejected;CHECK(parseLighting(b.data(),uint32_t(b.size()),&rejected)==LoadError::BadVersion);
    }
    CHECK(!sys.worldZone("not a source part"));
    const float env[3][4]={{0,.1f,0,.2f},{0,.1f,0,.3f},{0,.1f,0,.4f}};
    for(uint32_t i=0;i<data.world_zone_count;++i) {
        const auto& z=data.world_zones[i];CHECK(sys.worldZone(z.part_name)==&z);
        lighting::CharacterLight actual;
        const bool ok=sys.worldLight(&z,env,&actual);
        CHECK(ok==(z.char_light!=dsl::kNoRecord));
        if(ok) {
            const auto& source=data.char_lights[z.char_light];
            for(int c=0;c<3;++c) {
                for(int k=0;k<4;++k)CHECK(std::fabs(actual.sh[c][k]-(source.sh[c][k]+source.env_scale[c]*env[c][k]))<1e-6f);
                CHECK(actual.key_color[c]==source.key_color[c]);
            }
            // A different player's zone cannot overwrite a static part's binding.
            sys.update(0,1);lighting::CharacterLight other;
            CHECK(sys.worldLight(&z,env,&other));CHECK(!std::memcmp(&actual,&other,sizeof(actual)));
        }
        FogOverride fog;
        const bool got_fog=sys.worldFogRecord(z.world_fog,&fog);
        CHECK(got_fog==(z.world_fog!=dsl::kNoRecord && bool(data.fogs[z.world_fog].flags&dsl::kFogActive)));
        if(got_fog) {
            for(int c=0;c<3;++c)CHECK(fog.color[c]==data.fogs[z.world_fog].color[c]);
        }
    }
    sys.setEnabled(false);lighting::CharacterLight light;FogOverride fog;
    CHECK(!sys.worldZone("m0000B2_0000"));CHECK(!sys.worldFogRecord(0,&fog));
    CHECK(!sys.worldLight(data.world_zones,env,&light));sys.setEnabled(true);
    for(uint32_t i=0;i<data.flame_count;++i) {
        const auto& f=data.flames[i];visuals::SurfaceVertex q[6];
        for(int frame=0;frame<256;++frame) {
            CHECK(visuals::bonfireQuad(f,float(frame)/60,Vec3(1,1,1),q));
            for(const auto& v:q) {
                CHECK(std::isfinite(v.position[0]) && v.position[1]>=f.pos[1] && v.position[1]<=f.pos[1]+f.height+.001f);
                CHECK(v.uv[0]>0 && v.uv[0]<1 && v.uv[1]>0 && v.uv[1]<1);
                CHECK(!std::memcmp(v.color,f.color,4));
            }
            CHECK(std::fabs(length(Vec3(q[1].position[0]-q[0].position[0],0,q[1].position[2]-q[0].position[2]))-f.width)<.001f);
        }
        CHECK(visuals::bonfireQuad(f,0,Vec3(),q));
        CHECK(!visuals::bonfireQuad(f,NAN,Vec3(),q));
        CHECK(!visuals::bonfireQuad(f,-1,Vec3(),q));
        const auto off=reinterpret_cast<const uint8_t*>(data.flames)-data.data;
        for(int field=0;field<4;++field) {
            std::vector<uint8_t> b(data.data,data.data+data.size);
            auto* bad=reinterpret_cast<dsl::FlameRecord*>(b.data()+off)+i;
            if(field==0)bad->cycle_seconds=NAN;
            if(field==1)bad->rows=0;
            if(field==2)bad->height=-1;
            if(field==3)bad->lit_flag=0;
            auto* h=reinterpret_cast<dsf::FileHeader*>(b.data());h->meta_crc32=crc32(b.data()+sizeof(*h),h->meta_end-sizeof(*h));
            LightingData rejected;CHECK(parseLighting(b.data(),uint32_t(b.size()),&rejected)==LoadError::BadReference);
        }
    }
    if(data.world_zone_count) {
        // Corrupt only the new optional references and repair CRC. The parser
        // must reject them, rather than silently selecting another source row.
        const auto off=reinterpret_cast<const uint8_t*>(data.world_zones)-data.data;
        for(bool light_ref:{true,false}) {
            std::vector<uint8_t> b(data.data,data.data+data.size);
            auto* z=reinterpret_cast<dsl::LightZone*>(b.data()+off);
            if(light_ref)z->char_light=uint16_t(data.char_light_count);else z->world_fog=uint16_t(data.fog_count);
            auto* h=reinterpret_cast<dsf::FileHeader*>(b.data());h->meta_crc32=crc32(b.data()+sizeof(*h),h->meta_end-sizeof(*h));
            LightingData rejected;CHECK(parseLighting(b.data(),uint32_t(b.size()),&rejected)==LoadError::BadReference);
        }
    }
    if(!std::strcmp(data.info->map_id,"m10_02_00_00")) {
        CHECK(data.world_zone_count>0);
        const auto* outdoor=sys.worldZone("m0000B2_0000");CHECK(outdoor && outdoor->src_light==20);
        if(outdoor)CHECK(data.char_lights[outdoor->char_light].src_row==20);
        for(int v=0;v<preview::firelinkViewCount();++v) {
            const auto& view=preview::firelinkView(v);
            const int part=preview::mapPartBelow(world,{view.anchor[0],view.anchor[1]+1.6f,view.anchor[2]});
            CHECK(part>=0);
            if(part>=0)CHECK(!std::strcmp(coll.parts[part].name,view.part));
            for(int c=0;c<view.char_count;++c) {
                const auto& ch=view.chars[c];const Vec3 hint(ch.pos[0],ch.pos[1],ch.pos[2]);
                const float floor=preview::floorBelow(world,hint,3,NAN);
                CHECK(std::isfinite(floor) && std::fabs(floor-hint.y)<.4f);
                Vec3 eye(view.eye[0],view.eye[1],view.eye[2]),head(hint.x,floor+1.5f,hint.z);
                const auto delta=head-eye;const float distance=length(delta);RayHit hit;
                const bool seen=distance>.5f && (!world.raycast(eye,delta*(1/distance),distance,&hit)||hit.t>=distance-.03f);
                if(!seen)std::fprintf(stderr,"occluded diagnostic camera: %s\n",view.id);
                CHECK(seen);
            }
        }
    }
    {
        LightingSystem gentle;LightingConfig cfg;
        cfg.zfar=100;cfg.fog_depth=FogDepthMode::Linear;cfg.distance_fog=true;
        CHECK(gentle.init(&data,name,&coll,coll.part_count,cfg));
        // Full uses original source ramps, without an opaque engine tail.
        auto verify=[&](const FogOverride* fog) {
            if(!fog)return;
            for(int i=0;i<kFogLutEntries;++i) {
                CHECK(std::isfinite(fog->visibility[i]));
                CHECK(fog->visibility[i]>=-.00001f && fog->visibility[i]<=1.00001f);
            }
        };
        for(uint32_t i=0;i<data.fog_count;++i) {
            FogOverride fog;
            if(!gentle.worldFogRecord(uint16_t(i),&fog))continue;
            for(int c=0;c<3;++c)CHECK(fog.color[c]==data.fogs[i].color[c]);
            verify(&fog);
            const auto& f=data.fogs[i];
            for(float far:{cfg.zfar,7000.f}) {
                FogOverride actual;CHECK(gentle.worldFogRecord(uint16_t(i),&actual,far==cfg.zfar?0:far));
                for(int k=0;k<kFogLutEntries;++k){
                    const float z=fogLutDepth(k/128.f,far==cfg.zfar?cfg.znear:1.f,far,FogDepthMode::Linear);
                    const float amount=std::clamp((z-f.begin)/(f.end-f.begin),0.f,1.f)*f.density;
                    CHECK(std::fabs(actual.visibility[k]-(1-amount))<.00001f);
                }
            }
        }
        for(uint32_t p=0;p<coll.part_count;++p) {
            gentle.update(int(p),0);verify(gentle.worldFog());verify(gentle.characterFog());
            gentle.update(int(p),.1f);verify(gentle.worldFog());verify(gentle.characterFog());
            gentle.update(int(p),1);verify(gentle.worldFog());verify(gentle.characterFog());
        }
        gentle.shutdown();
    }
    {
        LightingSystem wall;LightingConfig cfg;
        cfg.zfar=65;cfg.fog_far=31.6f;cfg.fog_depth=FogDepthMode::Linear;cfg.distance_fog=cfg.fog_wall=true;
        CHECK(wall.init(&data,name,&coll,coll.part_count,cfg));
        // Fog wall: every zone, blends included, is opaque from fog_far on, and characters
        // fade into the world's colour, so nothing differs from the fog-coloured backdrop there.
        unsigned fogged=0;
        for(uint32_t p=0;p<coll.part_count;++p)
            for(float dt:{0.f,.1f,1.f}) {
                wall.update(int(p),dt);
                const FogOverride* w=wall.worldFog();const FogOverride* c=wall.characterFog();
                CHECK(c==w || (c && w));
                if(!w || !c)continue;
                ++fogged;
                for(int k=0;k<kFogLutEntries;++k) {
                    CHECK(c->visibility[k]==w->visibility[k]);
                    if(fogLutDepth(k/128.f,cfg.znear,cfg.zfar,cfg.fog_depth)>=cfg.fog_far)CHECK(w->visibility[k]<.00001f);
                }
                for(int k=0;k<3;++k)CHECK(c->color[k]==w->color[k]);
            }
        CHECK(fogged>0);
        wall.shutdown();
    }
    for(uint32_t i=0;i<data.tone_count;++i) {
        const auto& t=data.tones[i];CHECK(ds::SourceTone(t.tone).supported());
        int part=-1;for(uint32_t k=0;k<coll.part_count;++k)if(!std::strcmp(coll.parts[k].name,t.part_name)){part=int(k);break;}
        if(part>=0){sys.update(part,2);const auto got=sys.sourceTone();
            CHECK(got.saturation==t.tone.saturation);for(int c=0;c<3;++c)CHECK(std::fabs(got.brightness[c]-t.tone.brightness[c])<1e-6f);}
        const auto off=reinterpret_cast<const uint8_t*>(data.tones)-data.data;
        for(int bad=0;bad<3;++bad){std::vector<uint8_t> b(data.data,data.data+data.size);
            auto* t2=reinterpret_cast<dsl::ToneBinding*>(b.data()+off)+i;
            if(bad==0)t2->tone.saturation=NAN;
            if(bad==1)std::memset(t2->part_name,'X',16);
            if(bad==2)t2->source_row=-1;
            auto* h=reinterpret_cast<dsf::FileHeader*>(b.data());h->meta_crc32=crc32(b.data()+sizeof(*h),h->meta_end-sizeof(*h));
            LightingData rejected;CHECK(parseLighting(b.data(),uint32_t(b.size()),&rejected)==LoadError::BadReference);
        }
    }
    sys.setEnabled(false);CHECK(sys.sourceTone().neutral());sys.setEnabled(true);
    sys.shutdown();world.shutdown();freeCollision(&coll);freeLighting(&data);
    std::printf("world lighting: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
