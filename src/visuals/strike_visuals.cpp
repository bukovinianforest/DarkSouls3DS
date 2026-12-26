#include "strike_visuals.h"
#include <cstdio>

namespace ds::visuals {
bool StrikeVisuals::init(const char* dir) {
    char path[512];snprintf(path,sizeof(path),"%s/strikes.dfa",dir);
    const LoadError error=loadStrikes(path,&data_);
    if(error!=LoadError::None) {
        if(error!=LoadError::FileNotFound)printf("attack effects unavailable: data error=%u\n",unsigned(error));
        return false;
    }
    for(uint32_t i=0;i<data_.book_count;++i) {
        char name[24];snprintf(name,sizeof(name),"strike_%lu.t3x",(unsigned long)i);
        C3D_Tex& tex=textures_[i];const auto& b=data_.books[i];
        if(!MapEffects::loadPicture(dir,name,&tex,&texture_bytes_)){shutdown();return false;}
        ++textures_ready_;
        if(tex.width!=b.columns*b.pixels || tex.height!=b.rows*b.pixels){shutdown();return false;}
    }
    vertices_=static_cast<SurfaceVertex*>(linearAlloc(kVertices*sizeof(SurfaceVertex)));
    if(!vertices_){shutdown();return false;}
    printf("attack effects: books=%lu bullets=%lu GPU=%lu\n",(unsigned long)data_.book_count,(unsigned long)data_.bullet_count,(unsigned long)gpuBytes());
    return true;
}
void StrikeVisuals::shutdown() {
    if(vertices_)linearFree(vertices_);
    vertices_=nullptr;
    for(uint32_t i=0;i<textures_ready_;++i)C3D_TexDelete(&textures_[i]);
    textures_ready_=texture_bytes_=0;
    freeStrikes(&data_);forget();
}
uint32_t StrikeVisuals::draw(const StrikePool& cards,const Mat4& view,const VisParams& vis,const RenderSettings& settings,const float* visibility,
                             RenderStats* stats,bool replay) {
    if(!ready())return 0;
    if(!replay) {
        forget();
        struct Shown { StrikeBook book;PlacedEffect at;float frame,seen,distance; } shown[StrikePool::kCards];
        uint8_t order[StrikePool::kCards];uint32_t count=0;
        cards.forEach([&](const StrikeView& v) {
            Shown& s=shown[count];s.book=data_.books[v.book];s.book.width=v.width;s.book.height=v.height;s.book.bottom=0;
            s.at=PlacedEffect{};s.at.book=v.book;for(int i=0;i<3;++i)s.at.position[i]=v.position[i];
            const float half=v.width*.5f,lo[3]={v.position[0]-half,v.position[1],v.position[2]-half},hi[3]={v.position[0]+half,v.position[1]+v.height,v.position[2]+half};
            const Vec3 middle(v.position[0],v.position[1]+v.height*.5f,v.position[2]);
            s.distance=length(middle-vis.eye);
            if(s.distance>vis.draw_distance+v.width || !vis.frustum.intersectsAabb(lo,hi))return;
            s.frame=v.frame;s.seen=v.opacity;
            uint32_t k=count++;
            for(;k>0 && shown[order[k-1]].distance>s.distance;--k)order[k]=order[k-1];      // the nearest first
            order[k]=uint8_t(count-1);
        });
        const Vec3 right(view.m[0][0],0,view.m[0][2]);
        const float focal=.5f/std::tan(settings.fovy_deg*float(M_PI)/360);
        EffectFill fill;
        for(uint32_t i=0;i<count;++i) {
            Shown& s=shown[order[i]];const float* p=s.at.position;
            const float deep=-(view.m[2][0]*p[0]+view.m[2][1]*p[1]+view.m[2][2]*p[2]+view.m[2][3]);
            s.seen*=(visibility ? fogVisibilityAt(visibility,deep,settings.znear,settings.zfar,settings.fog_depth) : 1.f)*effectNear(s.book,s.at,vis.eye);
            if(s.seen>=.02f)s.seen*=fill.take(s.book,s.distance,focal,400.f/240.f);
        }
        uint32_t used=0;
        for(uint32_t book=0;book<data_.book_count;++book) {
            Batch& b=batches_[book];b.first=used;
            for(uint32_t i=count;i-->0;) {
                const Shown& s=shown[order[i]];
                if(s.at.book!=book || s.seen<.02f)continue;
                Vec3 corner[4];effectCorners(s.book,s.at,vis.eye,right,corner);
                flipCard(s.book,corner,s.frame,s.book.flags&kStrikeLoop,s.seen,vertices_+used);
                used+=kEffectCardVertices;
            }
            b.count=used-b.first;
        }
        if(used)GSPGPU_FlushDataCache(vertices_,used*sizeof(SurfaceVertex));
    }
    uint32_t drawn=0;
    for(uint32_t book=0;book<data_.book_count;++book)if(const Batch& b=batches_[book];b.count) {
        if(!drawn)MapEffects::bindCards(vertices_,stats);
        C3D_TexBind(0,&textures_[book]);C3D_DrawArrays(GPU_TRIANGLES,b.first,b.count);
        if(stats){++stats->draw_calls;++stats->texture_binds;stats->vertices+=b.count;stats->triangles+=b.count/3;}
        drawn+=b.count/kEffectCardVertices;
    }
    return drawn;
}
} // namespace ds::visuals
